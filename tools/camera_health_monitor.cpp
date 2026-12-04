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
#include <vector>

#include <sys/resource.h>

namespace {

using namespace std::chrono_literals;
using camera_health::DiagnosticMonitor;
using camera_health::DiagnosticState;
using camera_health::InferenceRequest;
using Clock = std::chrono::steady_clock;
using Micros = std::chrono::microseconds;

long long elapsed_us(Clock::time_point begin, Clock::time_point end) {
    return std::chrono::duration_cast<Micros>(end - begin).count();
}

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
                  CameraHealthInference& inference, bool profile)
        : source_(path, width, height, 10), inference_(inference), profile_(profile) {
        if (profile_) {
            samples_.reserve(256);
        }
    }

    void tick(DiagnosticMonitor& monitor, DiagnosticMonitor::TimePoint now) {
        if (pending_ && pending_->result.wait_for(0ms) == std::future_status::ready) {
            auto completed = pending_->result.get();
            const auto& result = completed.result;
            const auto previous = monitor.status().state;
            monitor.complete_inference(pending_->request, result, now);
            const auto state = monitor.status().state;
            if (profile_ && std::holds_alternative<Prediction>(result) && samples_.size() < 256) {
                samples_.push_back({pending_->request.frame_sequence, pending_->acquired_from,
                    pending_->acquire_us, completed.timings,
                    elapsed_us(completed.finished, Clock::now()), state, -1});
                if (state != previous && (state == DiagnosticState::Clear ||
                                           state == DiagnosticState::Blocked)) {
                    awaiting_publication_ = samples_.size() - 1;
                }
            }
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
        if (awaiting_publication_ && samples_[*awaiting_publication_].state != monitor.status().state) {
            awaiting_publication_.reset();
        }

        if (source_finished_ || !monitor.active_session() || now < next_frame_) {
            return;
        }
        next_frame_ = now + 100ms;
        const auto acquired_from = profile_ ? Clock::now() : Clock::time_point{};
        auto input = source_.next();
        const auto acquire_us = profile_ ? elapsed_us(acquired_from, Clock::now()) : 0;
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
            pending_.emplace(Pending{*request, acquired_from, acquire_us, std::async(std::launch::async,
                [&inference = inference_, profile = profile_, image = std::move(*frame)] {
                    auto result = camera_health::predict_camera_frame(inference, image);
                    return Completed{std::move(result), inference.last_timings(),
                        profile ? Clock::now() : Clock::time_point{}};
                })});
        } catch (const std::exception& error) {
            monitor.complete_inference(*request, InferenceError{error.what()}, now);
        }
    }

    void published(camera_health::DiagnosticStatus status, Clock::time_point now) {
        if (awaiting_publication_) {
            auto& sample = samples_[*awaiting_publication_];
            if (sample.state == status.state) {
                sample.diagnostic_us = elapsed_us(sample.acquired_from, now);
            }
            awaiting_publication_.reset();
        }
    }

    void print_profile(Clock::time_point started) const {
        rusage usage{};
        if (getrusage(RUSAGE_SELF, &usage) == 0) {
            const auto micros = [](timeval time) {
                return time.tv_sec * 1'000'000LL + time.tv_usec;
            };
            std::cout << "PROFILE_USAGE " << elapsed_us(started, Clock::now()) << ' '
                      << micros(usage.ru_utime) + micros(usage.ru_stime) << ' '
                      << usage.ru_maxrss << '\n';
        }
        for (const auto& sample : samples_) {
            std::cout << "PROFILE_FRAME " << sample.sequence << ' ' << sample.acquire_us << ' '
                      << sample.timings.preprocess.count() << ' ' << sample.timings.invoke.count() << ' '
                      << sample.completion_us << ' ' << sample.diagnostic_us << '\n';
        }
    }

private:
    struct Completed {
        InferenceResult result;
        CameraHealthInference::Timings timings;
        Clock::time_point finished;
    };

    struct Pending {
        InferenceRequest request;
        Clock::time_point acquired_from;
        long long acquire_us;
        std::future<Completed> result;
    };

    struct Sample {
        std::uint64_t sequence;
        Clock::time_point acquired_from;
        long long acquire_us;
        CameraHealthInference::Timings timings;
        long long completion_us;
        DiagnosticState state;
        long long diagnostic_us;
    };

    RecordedImageSource source_;
    CameraHealthInference& inference_;
    bool profile_;
    std::vector<Sample> samples_;
    std::optional<std::size_t> awaiting_publication_;
    DiagnosticMonitor::TimePoint next_frame_{};
    std::string last_inference_error_;
    bool source_finished_ = false;
    std::optional<Pending> pending_;
};

} // namespace

int main(int argc, char* argv[]) {
    const auto started = Clock::now();
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    const bool profile = argc == 6 && (std::string_view(argv[5]) == "--profile-10ms" ||
                                      std::string_view(argv[5]) == "--profile-1ms");
    if ((argc != 5 && !profile) || !parse_dimension(argv[2], width) || !parse_dimension(argv[3], height)) {
        std::cerr << "Usage: camera_health_monitor MODEL.tflite WIDTH HEIGHT RECORDING.gray "
                     "[--profile-10ms|--profile-1ms]\n";
        return 2;
    }

    if (std::signal(SIGINT, request_stop) == SIG_ERR ||
        std::signal(SIGTERM, request_stop) == SIG_ERR) {
        std::cerr << "Could not register shutdown signal handlers\n";
        return 1;
    }

    try {
        CameraHealthInference inference(argv[1], profile);
        ReplayMonitor replay(argv[4], width, height, inference, profile);
        const int poll_ms = profile && std::string_view(argv[5]) == "--profile-1ms" ? 1 : 10;
        camera_health::DiagnosticPublished published;
        if (profile) {
            published = [&replay](auto status, auto now) { replay.published(status, now); };
        }
        const int result = camera_health::run_camera_health_can(
            [&replay](DiagnosticMonitor& monitor, DiagnosticMonitor::TimePoint now) {
                replay.tick(monitor, now);
            }, stop_requested, poll_ms, published);
        if (profile) {
            replay.print_profile(started);
        }
        return result;
    } catch (const std::exception& error) {
        std::cerr << "Camera monitor: " << error.what() << '\n';
        return 1;
    }
}