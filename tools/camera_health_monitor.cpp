#include "camera_health_can.hpp"
#include "camera_health_inference.hpp"
#include "camera_health_pipeline.hpp"
#include "recorded_image_source.hpp"

#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <exception>
#include <future>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

namespace {

using namespace std::chrono_literals;
using camera_health::DiagnosticMonitor;
using camera_health::InferenceRequest;

static_assert(std::atomic<bool>::is_always_lock_free);
std::atomic<bool> stop_requested{false};

void request_stop(int) {
    stop_requested.store(true, std::memory_order_relaxed);
}

bool parse_dimension(std::string_view text, std::uint32_t& dimension) {
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, dimension);
    return result.ec == std::errc{} && result.ptr == end && dimension != 0;
}

class ReplayMonitor {
public:
    ReplayMonitor(const char* path, std::uint32_t width, std::uint32_t height,
                  Inference& inference)
        : source_(path, width, height, 10), inference_(inference) {}

    void tick(DiagnosticMonitor& monitor, DiagnosticMonitor::TimePoint now) {
        if (pending_ && pending_->result.wait_for(0ms) == std::future_status::ready) {
            auto result = pending_->result.get();
            monitor.complete_inference(pending_->request, result, now);
            pending_.reset();
            if (const auto* error = std::get_if<InferenceError>(&result)) {
                if (last_inference_error_ != error->message) {
                    std::cerr << "Inference: " << error->message << '\n';
                    last_inference_error_ = error->message;
                }
            } else {
                last_inference_error_.clear();
            }
        }

        if (source_finished_ || !monitor.active_session() || now < next_frame_) {
            return;
        }
        next_frame_ = now + 100ms;
        auto input = source_.next();
        auto* frame = std::get_if<Frame>(&input);
        if (!frame) {
            if (const auto* error = std::get_if<ImageSourceError>(&input)) {
                std::cerr << "Recording: " << error->message << '\n';
            } else {
                std::cerr << "Recording ended\n";
            }
            source_finished_ = true;
            return;
        }

        const auto request = camera_health::offer_camera_frame(monitor, *frame, now, !pending_);
        if (!request) {
            return;
        }
        try {
            pending_.emplace(Pending{*request, std::async(std::launch::async,
                [&inference = inference_, image = std::move(*frame)] {
                    return camera_health::predict_camera_frame(inference, image);
                })});
        } catch (const std::exception& error) {
            monitor.complete_inference(*request, InferenceError{error.what()}, now);
        }
    }

private:
    struct Pending {
        InferenceRequest request;
        std::future<InferenceResult> result;
    };

    RecordedImageSource source_;
    Inference& inference_;
    DiagnosticMonitor::TimePoint next_frame_{};
    std::string last_inference_error_;
    bool source_finished_ = false;
    std::optional<Pending> pending_;
};

} // namespace

int main(int argc, char* argv[]) {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    if (argc != 5 || !parse_dimension(argv[2], width) || !parse_dimension(argv[3], height)) {
        std::cerr << "Usage: camera_health_monitor MODEL.tflite WIDTH HEIGHT RECORDING.gray\n";
        return 2;
    }

    if (std::signal(SIGINT, request_stop) == SIG_ERR ||
        std::signal(SIGTERM, request_stop) == SIG_ERR) {
        std::cerr << "Could not register shutdown signal handlers\n";
        return 1;
    }

    try {
        CameraHealthInference inference(argv[1]);
        ReplayMonitor replay(argv[4], width, height, inference);
        return camera_health::run_camera_health_can(
            [&replay](DiagnosticMonitor& monitor, DiagnosticMonitor::TimePoint now) {
                replay.tick(monitor, now);
            }, stop_requested);
    } catch (const std::exception& error) {
        std::cerr << "Camera monitor: " << error.what() << '\n';
        return 1;
    }
}