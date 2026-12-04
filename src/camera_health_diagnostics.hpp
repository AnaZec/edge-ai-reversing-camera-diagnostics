#pragma once

#include "frame.hpp"
#include "inference.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace camera_health {

enum class DiagnosticState { Standby, Checking, Clear, Blocked, Unavailable };

enum class DiagnosticFault : std::uint8_t {
    CameraBlocked = 1 << 0,
    FrameMissing = 1 << 1,
    InferenceTimeout = 1 << 2,
    InferenceFailed = 1 << 3,
    FrameFrozen = 1 << 4,
};

struct DiagnosticStatus {
    DiagnosticState state;
    std::uint8_t fault_flags;

    bool has_fault(DiagnosticFault fault) const noexcept;
};

struct DiagnosticConfig {
    float blocked_cutoff = 0.30285145f;
    std::size_t blocked_votes = 3;
    std::size_t clear_votes = 5;
    std::size_t recovery_predictions = 3;
    std::chrono::milliseconds frame_deadline{250};
    std::chrono::milliseconds inference_deadline{50};
    std::chrono::milliseconds frozen_after{500};
};

struct InferenceRequest {
    std::uint64_t session;
    std::uint64_t frame_sequence;
};

// Serialize calls with nondecreasing timestamps. Apply reverse changes first
// when several inputs have the same timestamp.
class DiagnosticMonitor {
public:
    using TimePoint = std::chrono::steady_clock::time_point;

    explicit DiagnosticMonitor(DiagnosticConfig config = {});

    DiagnosticStatus status() const noexcept;
    std::optional<std::uint64_t> active_session() const noexcept;

    void set_reverse(bool engaged, TimePoint now);
    void advance(TimePoint now);
    bool frame_arrived(std::uint64_t session, const Frame& frame, TimePoint now);

    // Admit the latest eligible frame when the inference worker is available.
    std::optional<InferenceRequest> start_inference(std::uint64_t session,
                                                    std::uint64_t sequence,
                                                    TimePoint now);
    void complete_inference(InferenceRequest request, const InferenceResult& result,
                            TimePoint now);

private:
    struct PendingInference {
        InferenceRequest request;
        TimePoint deadline;
    };

    void raise_faults(std::uint8_t flags) noexcept;
    void record_prediction(float score) noexcept;

    DiagnosticConfig config_;
    DiagnosticState state_ = DiagnosticState::Standby;
    std::uint64_t session_ = 0;
    std::uint8_t availability_flags_ = 0;
    std::optional<TimePoint> frame_deadline_;
    std::optional<std::uint64_t> last_sequence_;
    bool frame_ready_ = false;
    std::optional<PendingInference> pending_;

    std::optional<Frame> last_image_;
    std::optional<TimePoint> unchanged_since_;
    bool frozen_ = false;

    std::optional<bool> last_blocked_vote_;
    std::size_t votes_ = 0;
    std::size_t recovery_successes_ = 0;
};

} // namespace camera_health
