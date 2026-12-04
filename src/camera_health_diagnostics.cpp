#include "camera_health_diagnostics.hpp"

#include <stdexcept>
#include <variant>

namespace camera_health {
namespace {

constexpr std::uint8_t flag(DiagnosticFault fault) noexcept {
    return static_cast<std::uint8_t>(fault);
}

bool valid_score(float score) noexcept {
    return score >= 0.0f && score <= 1.0f;
}

bool valid_image(const Frame& frame) noexcept {
    return frame.width > 0 && frame.height > 0 &&
        static_cast<std::uint64_t>(frame.width) * frame.height == frame.pixels.size();
}

} // namespace

bool DiagnosticStatus::has_fault(DiagnosticFault fault) const noexcept {
    return (fault_flags & flag(fault)) != 0;
}

DiagnosticMonitor::DiagnosticMonitor(DiagnosticConfig config) : config_(config) {
    if (!valid_score(config_.blocked_cutoff) || config_.blocked_votes == 0 ||
        config_.clear_votes == 0 || config_.recovery_predictions == 0 ||
        config_.frame_deadline.count() <= 0 || config_.inference_deadline.count() <= 0 ||
        config_.frozen_after.count() <= 0) {
        throw std::invalid_argument("invalid camera diagnostic configuration");
    }
}

DiagnosticStatus DiagnosticMonitor::status() const noexcept {
    const auto flags = state_ == DiagnosticState::Blocked
        ? flag(DiagnosticFault::CameraBlocked) : availability_flags_;
    return {state_, flags};
}

std::optional<std::uint64_t> DiagnosticMonitor::active_session() const noexcept {
    if (state_ == DiagnosticState::Standby) {
        return std::nullopt;
    }
    return session_;
}

void DiagnosticMonitor::set_reverse(bool engaged, TimePoint now) {
    if (!engaged) {
        state_ = DiagnosticState::Standby;
        availability_flags_ = 0;
        frame_deadline_.reset();
        last_sequence_.reset();
        frame_ready_ = false;
        pending_.reset();
        last_image_.reset();
        unchanged_since_.reset();
        frozen_ = false;
        last_blocked_vote_.reset();
        votes_ = 0;
        recovery_successes_ = 0;
    } else if (state_ == DiagnosticState::Standby) {
        ++session_;
        state_ = DiagnosticState::Checking;
        frame_deadline_ = now + config_.frame_deadline;
    } else {
        advance(now);
    }
}

void DiagnosticMonitor::advance(TimePoint now) {
    std::uint8_t flags = 0;
    if (frame_deadline_ && now >= *frame_deadline_) {
        flags |= flag(DiagnosticFault::FrameMissing);
        frame_deadline_.reset();
        unchanged_since_.reset();
    }
    if (pending_ && now >= pending_->deadline) {
        flags |= flag(DiagnosticFault::InferenceTimeout);
    }
    if (flags != 0) {
        raise_faults(flags);
    }
}

bool DiagnosticMonitor::frame_arrived(std::uint64_t session, const Frame& frame, TimePoint now) {
    advance(now);
    if (active_session() != session || (last_sequence_ && frame.sequence <= *last_sequence_)) {
        return false;
    }

    last_sequence_ = frame.sequence;
    frame_deadline_ = now + config_.frame_deadline;
    frame_ready_ = false;
    if (!valid_image(frame)) {
        unchanged_since_.reset();
        frame_ready_ = !frozen_;
        return true;
    }

    if (!last_image_ || last_image_->width != frame.width || last_image_->height != frame.height ||
        last_image_->pixels != frame.pixels) {
        last_image_ = frame;
        unchanged_since_ = now;
        frozen_ = false;
    } else if (!unchanged_since_) {
        unchanged_since_ = now;
    } else if (!frozen_ && now - *unchanged_since_ >= config_.frozen_after) {
        frozen_ = true;
        raise_faults(flag(DiagnosticFault::FrameFrozen));
    }
    frame_ready_ = !frozen_;
    return true;
}

std::optional<InferenceRequest> DiagnosticMonitor::start_inference(
    std::uint64_t session, std::uint64_t sequence, TimePoint now) {
    advance(now);
    if (active_session() != session || pending_ || !frame_ready_ || last_sequence_ != sequence) {
        return std::nullopt;
    }

    frame_ready_ = false;
    const InferenceRequest request{session, sequence};
    pending_ = PendingInference{request, now + config_.inference_deadline};
    return request;
}

void DiagnosticMonitor::complete_inference(InferenceRequest request, const InferenceResult& result,
                                            TimePoint now) {
    advance(now);
    if (!pending_ || pending_->request.session != request.session ||
        pending_->request.frame_sequence != request.frame_sequence) {
        return;
    }

    pending_.reset();
    const auto* prediction = std::get_if<Prediction>(&result);
    if (!prediction || !valid_score(prediction->blocked_score)) {
        raise_faults(flag(DiagnosticFault::InferenceFailed));
        return;
    }

    if (state_ == DiagnosticState::Unavailable) {
        ++recovery_successes_;
        if (recovery_successes_ == config_.recovery_predictions) {
            recovery_successes_ = 0;
            availability_flags_ = 0;
            state_ = DiagnosticState::Checking;
        }
        return;
    }
    record_prediction(prediction->blocked_score);
}

void DiagnosticMonitor::raise_faults(std::uint8_t flags) noexcept {
    availability_flags_ |= flags;
    state_ = DiagnosticState::Unavailable;
    pending_.reset();
    frame_ready_ = false;
    last_blocked_vote_.reset();
    votes_ = 0;
    recovery_successes_ = 0;
}

void DiagnosticMonitor::record_prediction(float score) noexcept {
    const bool blocked = score > config_.blocked_cutoff;
    if (last_blocked_vote_ != blocked) {
        last_blocked_vote_ = blocked;
        votes_ = 0;
    }

    const auto limit = blocked ? config_.blocked_votes : config_.clear_votes;
    if (votes_ < limit) {
        ++votes_;
    }
    if (votes_ == limit) {
        state_ = blocked ? DiagnosticState::Blocked : DiagnosticState::Clear;
    }
}

} // namespace camera_health
