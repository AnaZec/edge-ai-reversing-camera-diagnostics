#include "camera_health_inference.hpp"
#include "recorded_image_source.hpp"

#include <charconv>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string_view>
#include <system_error>
#include <variant>

namespace {

bool parse_dimension(std::string_view text, std::uint32_t& value) {
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end && value != 0;
}

} // namespace

int main(int argc, char* argv[]) {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    if (argc != 5 || !parse_dimension(argv[2], width) || !parse_dimension(argv[3], height)) {
        std::cerr << "Usage: camera_health_inference_check MODEL.tflite WIDTH HEIGHT FRAME.gray\n";
        return 2;
    }

    try {
        const auto expected_bytes = static_cast<std::uint64_t>(width) * height;
        if (std::filesystem::file_size(argv[4]) != expected_bytes) {
            std::cerr << "Expected exactly " << expected_bytes << " grayscale bytes\n";
            return 1;
        }

        RecordedImageSource source(argv[4], width, height, 1);
        const auto result = source.next();
        const auto* frame = std::get_if<Frame>(&result);
        if (frame == nullptr) {
            const auto* error = std::get_if<ImageSourceError>(&result);
            std::cerr << (error != nullptr ? error->message : "expected one frame") << '\n';
            return 1;
        }

        CameraHealthInference inference(argv[1]);
        const auto prediction = inference.predict(*frame);
        if (const auto* error = std::get_if<InferenceError>(&prediction)) {
            std::cerr << error->message << '\n';
            return 1;
        }

        std::cout << std::setprecision(9)
                  << "blocked_score=" << std::get<Prediction>(prediction).blocked_score << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
