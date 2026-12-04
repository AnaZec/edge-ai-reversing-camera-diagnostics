#include "camera_health_preprocessing.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <vector>

#include <sys/resource.h>
#include <tensorflow/lite/c/c_api.h>

namespace {

using Clock = std::chrono::steady_clock;
using Microseconds = std::chrono::duration<double, std::micro>;

bool parse_count(std::string_view text, std::size_t& number) {
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, number);
    return result.ec == std::errc{} && result.ptr == end && number > 0;
}

rusage process_usage() {
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        throw std::system_error(errno, std::generic_category(), "getrusage");
    }
    return usage;
}

double cpu_microseconds(const rusage& usage) {
    return (static_cast<double>(usage.ru_utime.tv_sec) + usage.ru_stime.tv_sec) * 1e6
        + usage.ru_utime.tv_usec + usage.ru_stime.tv_usec;
}

TfLiteQuantizationParams quantization(const TfLiteTensor* tensor) {
    const auto params = TfLiteTensorQuantizationParams(tensor);
    if (!std::isfinite(params.scale) || params.scale <= 0.0f ||
        params.zero_point < -128 || params.zero_point > 127) {
        throw std::runtime_error("Invalid INT8 tensor quantization parameters");
    }
    return params;
}

void copy_input(TfLiteTensor* tensor, const camera_health::InputTensor& frame, bool int8) {
    auto status = kTfLiteError;
    if (int8) {
        const auto params = quantization(tensor);
        std::array<std::int8_t, camera_health::input_width * camera_health::input_height> encoded;
        for (std::size_t i = 0; i < frame.size(); ++i) {
            const auto value = std::nearbyint(frame[i] / params.scale + params.zero_point);
            encoded[i] = static_cast<std::int8_t>(std::clamp(value, -128.0f, 127.0f));
        }
        status = TfLiteTensorCopyFromBuffer(tensor, encoded.data(), encoded.size());
    } else {
        status = TfLiteTensorCopyFromBuffer(tensor, frame.data(), frame.size() * sizeof(float));
    }
    if (status != kTfLiteOk) {
        throw std::runtime_error("Could not copy the input tensor");
    }
}

float read_score(const TfLiteTensor* tensor, bool int8) {
    float score = 0.0f;
    if (int8) {
        std::int8_t encoded = 0;
        if (TfLiteTensorCopyToBuffer(tensor, &encoded, sizeof(encoded)) != kTfLiteOk) {
            throw std::runtime_error("Could not read the INT8 output");
        }
        const auto params = quantization(tensor);
        score = (encoded - params.zero_point) * params.scale;
    } else if (TfLiteTensorCopyToBuffer(tensor, &score, sizeof(score)) != kTfLiteOk) {
        throw std::runtime_error("Could not read the FP32 output");
    }
    if (!(score >= 0.0f && score <= 1.0f)) {
        throw std::runtime_error("Expected a finite blockage score in [0, 1]");
    }
    return score;
}

double timed_invoke(TfLiteInterpreter* interpreter) {
    const auto start = Clock::now();
    const auto status = TfLiteInterpreterInvoke(interpreter);
    const auto end = Clock::now();
    if (status != kTfLiteOk) {
        throw std::runtime_error("TensorFlow Lite inference failed");
    }
    return Microseconds(end - start).count();
}

} // namespace

int main(int argc, char* argv[]) {
    std::size_t warmups = 0;
    std::size_t runs = 0;
    if (argc != 5 || !parse_count(argv[3], warmups) || !parse_count(argv[4], runs)) {
        std::cerr << "Usage: camera_health_benchmark MODEL.tflite FRAME.f32 WARMUPS RUNS\n";
        return 2;
    }

    try {
        camera_health::InputTensor frame;
        const auto frame_bytes = frame.size() * sizeof(float);
        std::ifstream input_file(argv[2], std::ios::binary);
        if (!input_file.read(reinterpret_cast<char*>(frame.data()), frame_bytes) ||
            input_file.peek() != std::char_traits<char>::eof()) {
            throw std::runtime_error("Expected a single 51,200-byte FP32 input frame");
        }
        if (std::any_of(frame.begin(), frame.end(), [](float value) {
                return !(value >= 0.0f && value <= 1.0f);
            })) {
            throw std::runtime_error("Expected normalized FP32 inputs in [0, 1]");
        }

        const auto init_start = Clock::now();
        std::unique_ptr<TfLiteModel, decltype(&TfLiteModelDelete)> model(
            TfLiteModelCreateFromFile(argv[1]), TfLiteModelDelete);
        if (!model) {
            throw std::runtime_error("Could not load the TFLite model");
        }
        std::unique_ptr<TfLiteInterpreterOptions, decltype(&TfLiteInterpreterOptionsDelete)> options(
            TfLiteInterpreterOptionsCreate(), TfLiteInterpreterOptionsDelete);
        if (!options) {
            throw std::runtime_error("Could not create interpreter options");
        }
        TfLiteInterpreterOptionsSetNumThreads(options.get(), 1);
        std::unique_ptr<TfLiteInterpreter, decltype(&TfLiteInterpreterDelete)> interpreter(
            TfLiteInterpreterCreate(model.get(), options.get()), TfLiteInterpreterDelete);
        if (!interpreter || TfLiteInterpreterAllocateTensors(interpreter.get()) != kTfLiteOk) {
            throw std::runtime_error("Could not initialize the TFLite interpreter");
        }
        const auto init_us = Microseconds(Clock::now() - init_start).count();

        if (TfLiteInterpreterGetInputTensorCount(interpreter.get()) != 1 ||
            TfLiteInterpreterGetOutputTensorCount(interpreter.get()) != 1) {
            throw std::runtime_error("Expected one input tensor and one output tensor");
        }
        auto* input = TfLiteInterpreterGetInputTensor(interpreter.get(), 0);
        const auto* output = TfLiteInterpreterGetOutputTensor(interpreter.get(), 0);
        if (!input || !output || TfLiteTensorNumDims(input) != 4 || TfLiteTensorDim(input, 0) != 1 ||
            TfLiteTensorDim(input, 1) != static_cast<int>(camera_health::input_height) ||
            TfLiteTensorDim(input, 2) != static_cast<int>(camera_health::input_width) ||
            TfLiteTensorDim(input, 3) != 1 ||
            TfLiteTensorNumDims(output) != 2 || TfLiteTensorDim(output, 0) != 1 ||
            TfLiteTensorDim(output, 1) != 1) {
            throw std::runtime_error("Expected input [1, 80, 160, 1] and output [1, 1]");
        }
        const auto dtype = TfLiteTensorType(input);
        if ((dtype != kTfLiteFloat32 && dtype != kTfLiteInt8) || TfLiteTensorType(output) != dtype) {
            throw std::runtime_error("Expected matching FP32 or INT8 input and output types");
        }
        const bool int8 = dtype == kTfLiteInt8;
        copy_input(input, frame, int8);

        const double first_us = timed_invoke(interpreter.get());
        for (std::size_t i = 1; i < warmups; ++i) {
            timed_invoke(interpreter.get());
        }

        std::vector<double> latency_us(runs);
        const auto wall_start = Clock::now();
        const auto cpu_start = process_usage();
        for (auto& sample : latency_us) {
            sample = timed_invoke(interpreter.get());
        }
        const auto cpu_end = process_usage();
        const auto wall_us = Microseconds(Clock::now() - wall_start).count();
        const auto cpu_us = cpu_microseconds(cpu_end) - cpu_microseconds(cpu_start);

        output = TfLiteInterpreterGetOutputTensor(interpreter.get(), 0);
        if (!output) {
            throw std::runtime_error("Could not get the output tensor");
        }
        const auto score = read_score(output, int8);
        const auto mean_us = std::accumulate(latency_us.begin(), latency_us.end(), 0.0) / runs;
        std::sort(latency_us.begin(), latency_us.end());
        const auto p95 = runs - runs / 20 - 1;
        const auto median_us = (latency_us[(runs - 1) / 2] + latency_us[runs / 2]) / 2.0;

        std::cout << "mode=" << (int8 ? "int8" : "fp32") << " threads=1"
                  << " warmups=" << warmups << " runs=" << runs
                  << std::fixed << std::setprecision(3)
                  << " init_ms=" << init_us / 1000.0
                  << " first_us=" << first_us
                  << " mean_us=" << mean_us
                  << " p50_us=" << median_us
                  << " p95_us=" << latency_us[p95]
                  << " peak_rss_kib=" << process_usage().ru_maxrss
                  << " cpu_pct=" << (wall_us > 0.0 ? 100.0 * cpu_us / wall_us : 0.0)
                  << std::setprecision(9) << " blocked_score=" << score << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
