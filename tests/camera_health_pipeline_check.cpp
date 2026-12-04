#include "camera_health_pipeline.hpp"
#include "recorded_image_source.hpp"

#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <variant>

namespace {

class TestInference final : public Inference {
public:
    InferenceResult predict(const Frame& frame) override {
        ++calls;
        const auto pixel = frame.pixels.at(0);
        if (pixel == 255) {
            throw std::runtime_error("simulated inference failure");
        }
        return Prediction{pixel < 128 ? 0.1f : 0.9f};
    }

    std::size_t calls = 0;
};

} // namespace

int main(int argc, char* argv[]) {
    using namespace camera_health;
    using State = DiagnosticState;
    constexpr State expected[] = {
        State::Standby,
        State::Checking, State::Checking, State::Checking, State::Checking,
        State::Clear, State::Clear, State::Clear,
        State::Blocked, State::Unavailable,
    };
    if (argc != 2) {
        std::cerr << "Usage: camera_health_pipeline_check RECORDING.gray\n";
        return 2;
    }

    RecordedImageSource source(argv[1], 1, 1, 10);
    DiagnosticMonitor monitor;
    TestInference inference;
    const DiagnosticMonitor::TimePoint start{};
    std::size_t index = 0;

    for (const State state : expected) {
        const auto input = source.next();
        const auto* frame = std::get_if<Frame>(&input);
        if (!frame) {
            const auto* error = std::get_if<ImageSourceError>(&input);
            std::cerr << (error ? error->message : "recording ended early") << '\n';
            return 1;
        }

        const auto now = start + frame->timestamp;
        if (index == 1) {
            monitor.set_reverse(true, now);
        }
        if (const auto request = offer_camera_frame(monitor, *frame, now, true)) {
            monitor.complete_inference(*request, predict_camera_frame(inference, *frame), now);
        }
        if (monitor.status().state != state) {
            std::cerr << "Unexpected diagnostic state at frame " << index << '\n';
            return 1;
        }
        ++index;
    }

    if (inference.calls != 9 || !monitor.status().has_fault(DiagnosticFault::InferenceFailed)) {
        std::cerr << "Expected nine inference calls and an inference-failed fault\n";
        return 1;
    }

    std::cout << "PASS: Standby -> Checking -> Clear -> Blocked -> Unavailable\n";
}