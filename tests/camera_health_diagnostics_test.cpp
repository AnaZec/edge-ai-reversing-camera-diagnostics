#include "camera_health_diagnostics.hpp"

#include <cmath>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

using camera_health::DiagnosticConfig;
using camera_health::DiagnosticFault;
using camera_health::DiagnosticMonitor;
using camera_health::DiagnosticState;
using camera_health::InferenceRequest;

using State = DiagnosticState;
using Fault = DiagnosticFault;

DiagnosticMonitor::TimePoint at(int milliseconds) {
    return DiagnosticMonitor::TimePoint{} + std::chrono::milliseconds{milliseconds};
}

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void expect(const DiagnosticMonitor& monitor, State state, std::initializer_list<Fault> faults = {}) {
    std::uint8_t flags = 0;
    for (const auto fault : faults) {
        flags |= static_cast<std::uint8_t>(fault);
    }
    const auto status = monitor.status();
    require(status.state == state, "unexpected diagnostic state");
    require(status.fault_flags == flags, "unexpected active fault flags");
}

Frame image(std::uint64_t sequence, std::uint8_t pixel) {
    Frame frame{1, 1, {pixel}};
    frame.sequence = sequence;
    return frame;
}

std::uint64_t session(const DiagnosticMonitor& monitor) {
    return monitor.active_session().value();
}

InferenceRequest start(DiagnosticMonitor& monitor, std::uint64_t sequence, int milliseconds) {
    const auto request = monitor.start_inference(session(monitor), sequence, at(milliseconds));
    require(request.has_value(), "expected an inference request");
    return *request;
}

void submit(DiagnosticMonitor& monitor, std::uint64_t sequence, int milliseconds,
            const InferenceResult& result) {
    const auto frame = image(sequence, static_cast<std::uint8_t>(sequence));
    require(monitor.frame_arrived(session(monitor), frame, at(milliseconds)), "expected a fresh frame");
    const auto request = start(monitor, sequence, milliseconds);
    monitor.complete_inference(request, result, at(milliseconds + 1));
}

void standby_suppresses_work() {
    DiagnosticMonitor monitor;
    require(!monitor.active_session(), "standby exposed an active session");
    require(!monitor.frame_arrived(0, image(0, 0), at(0)), "standby accepted a frame");
    require(!monitor.start_inference(0, 0, at(0)), "standby started inference");
    monitor.complete_inference({0, 0}, InferenceError{"unexpected completion"}, at(1));
    monitor.advance(at(1000));
    expect(monitor, State::Standby);
}

void reverse_engagement_starts_checking() {
    DiagnosticMonitor monitor;
    monitor.set_reverse(true, at(100));
    expect(monitor, State::Checking);
    monitor.advance(at(349));
    expect(monitor, State::Checking);
}

void disengagement_resets_session_and_wins_timer_ties() {
    DiagnosticMonitor monitor;
    monitor.set_reverse(true, at(0));
    submit(monitor, 1, 10, Prediction{0.9f});
    submit(monitor, 2, 20, Prediction{0.9f});
    submit(monitor, 3, 30, Prediction{0.9f});
    expect(monitor, State::Blocked, {Fault::CameraBlocked});
    monitor.set_reverse(false, at(32));
    expect(monitor, State::Standby);

    monitor.set_reverse(true, at(40));
    require(monitor.frame_arrived(session(monitor), image(1, 1), at(41)), "first request frame rejected");
    const auto old = start(monitor, 1, 41);
    monitor.set_reverse(false, at(91));
    expect(monitor, State::Standby);
    monitor.set_reverse(true, at(91));
    require(session(monitor) != old.session, "reverse session was reused");
    require(!monitor.frame_arrived(old.session, image(99, 9), at(91)), "old frame crossed sessions");
    require(monitor.frame_arrived(session(monitor), image(1, 2), at(91)), "new session rejected frame 1");
    const auto current = start(monitor, 1, 91);
    monitor.complete_inference(old, InferenceError{"late"}, at(92));
    expect(monitor, State::Checking);
    monitor.complete_inference(current, Prediction{0.1f}, at(93));
    monitor.advance(at(341));
    expect(monitor, State::Unavailable, {Fault::FrameMissing});
    monitor.set_reverse(false, at(342));
    expect(monitor, State::Standby);
}

void duplicate_frames_requests_and_results_are_ignored() {
    DiagnosticMonitor monitor;
    monitor.set_reverse(true, at(0));
    const auto id = session(monitor);
    require(monitor.frame_arrived(id, image(2, 2), at(10)), "fresh frame 2 rejected");
    const auto first = start(monitor, 2, 10);
    require(monitor.frame_arrived(id, image(3, 3), at(11)), "fresh frame 3 rejected");
    require(!monitor.start_inference(id, 3, at(11)), "started a second request while busy");
    monitor.complete_inference(first, Prediction{0.9f}, at(12));
    monitor.complete_inference(first, Prediction{0.9f}, at(13));
    require(!monitor.start_inference(id, 2, at(13)), "admitted frame 2 twice");
    const auto second = start(monitor, 3, 14);
    monitor.complete_inference(second, Prediction{0.9f}, at(15));
    require(!monitor.start_inference(id, 3, at(16)), "admitted frame 3 twice");
    expect(monitor, State::Checking);

    require(!monitor.frame_arrived(id, image(3, 5), at(200)), "duplicate frame accepted");
    require(!monitor.frame_arrived(id, image(2, 5), at(210)), "out-of-order frame accepted");
    monitor.advance(at(260));
    expect(monitor, State::Checking);
    monitor.advance(at(261));
    expect(monitor, State::Unavailable, {Fault::FrameMissing});
}

void cutoff_is_strict() {
    DiagnosticConfig config;
    config.blocked_votes = 1;
    config.clear_votes = 1;
    DiagnosticMonitor monitor{config};
    monitor.set_reverse(true, at(0));
    submit(monitor, 1, 10, Prediction{std::nextafter(config.blocked_cutoff, 0.0f)});
    expect(monitor, State::Clear);
    submit(monitor, 2, 20, Prediction{config.blocked_cutoff});
    expect(monitor, State::Clear);
    submit(monitor, 3, 30, Prediction{std::nextafter(config.blocked_cutoff, 1.0f)});
    expect(monitor, State::Blocked, {Fault::CameraBlocked});
}

void clear_requires_five_votes() {
    DiagnosticMonitor monitor;
    monitor.set_reverse(true, at(0));
    for (int i = 1; i <= 4; ++i) {
        submit(monitor, i, i * 10, Prediction{0.1f});
        expect(monitor, State::Checking);
    }
    submit(monitor, 5, 50, Prediction{0.1f});
    expect(monitor, State::Clear);
}

void blocked_requires_three_consecutive_votes() {
    for (const auto initial : {State::Checking, State::Clear}) {
        DiagnosticMonitor monitor;
        monitor.set_reverse(true, at(0));
        int sequence = 0;
        if (initial == State::Clear) {
            for (int i = 0; i < 5; ++i) {
                ++sequence;
                submit(monitor, sequence, sequence * 10, Prediction{0.1f});
            }
        }
        for (const auto score : {0.9f, 0.9f, 0.1f, 0.9f, 0.9f}) {
            ++sequence;
            submit(monitor, sequence, sequence * 10, Prediction{score});
            expect(monitor, initial);
        }
        ++sequence;
        submit(monitor, sequence, sequence * 10, Prediction{0.9f});
        expect(monitor, State::Blocked, {Fault::CameraBlocked});
    }
}

void blockage_requires_five_clear_votes_to_recover() {
    DiagnosticMonitor monitor;
    monitor.set_reverse(true, at(0));
    for (int i = 1; i <= 3; ++i) {
        submit(monitor, i, i * 10, Prediction{0.9f});
    }
    for (int i = 4; i <= 7; ++i) {
        submit(monitor, i, i * 10, Prediction{0.1f});
        expect(monitor, State::Blocked, {Fault::CameraBlocked});
    }
    submit(monitor, 8, 80, Prediction{0.9f});
    for (int i = 9; i <= 12; ++i) {
        submit(monitor, i, i * 10, Prediction{0.1f});
        expect(monitor, State::Blocked, {Fault::CameraBlocked});
    }
    submit(monitor, 13, 130, Prediction{0.1f});
    expect(monitor, State::Clear);
}

void frame_deadline_expires_at_equality_and_rearms() {
    DiagnosticMonitor first;
    first.set_reverse(true, at(0));
    first.advance(at(249));
    expect(first, State::Checking);
    first.advance(at(250));
    expect(first, State::Unavailable, {Fault::FrameMissing});

    DiagnosticMonitor later;
    later.set_reverse(true, at(0));
    submit(later, 1, 200, Prediction{0.1f});
    later.advance(at(449));
    expect(later, State::Checking);
    require(later.frame_arrived(session(later), image(2, 2), at(450)), "deadline frame rejected");
    expect(later, State::Unavailable, {Fault::FrameMissing});
    start(later, 2, 450);
}

void inference_deadline_expires_with_or_without_a_result() {
    for (const auto finish : {149, 150, 0}) {
        DiagnosticConfig config;
        config.blocked_votes = 1;
        DiagnosticMonitor monitor{config};
        monitor.set_reverse(true, at(0));
        require(monitor.frame_arrived(session(monitor), image(1, 1), at(100)), "fresh frame rejected");
        const auto request = start(monitor, 1, 100);
        if (finish == 0) {
            monitor.advance(at(150));
        } else {
            monitor.complete_inference(request, Prediction{0.9f}, at(finish));
        }
        if (finish == 149) {
            expect(monitor, State::Blocked, {Fault::CameraBlocked});
        } else {
            expect(monitor, State::Unavailable, {Fault::InferenceTimeout});
            monitor.complete_inference(request, InferenceError{"late"}, at(151));
            expect(monitor, State::Unavailable, {Fault::InferenceTimeout});
        }
    }
}

void invalid_predictions_raise_inference_failed() {
    const InferenceResult results[] = {
        InferenceError{"backend failed"},
        Prediction{std::numeric_limits<float>::quiet_NaN()},
        Prediction{std::numeric_limits<float>::infinity()},
        Prediction{-0.1f},
        Prediction{1.1f},
    };
    for (const auto& result : results) {
        DiagnosticMonitor monitor;
        monitor.set_reverse(true, at(0));
        submit(monitor, 1, 10, result);
        expect(monitor, State::Unavailable, {Fault::InferenceFailed});
    }
}

void simultaneous_deadlines_both_override_blockage() {
    DiagnosticMonitor monitor;
    monitor.set_reverse(true, at(0));
    for (int i = 1; i <= 3; ++i) {
        submit(monitor, i, i * 10, Prediction{0.9f});
    }
    expect(monitor, State::Blocked, {Fault::CameraBlocked});
    require(monitor.frame_arrived(session(monitor), image(4, 4), at(200)), "fresh frame rejected");
    start(monitor, 4, 400);
    monitor.advance(at(450));
    expect(monitor, State::Unavailable, {Fault::FrameMissing, Fault::InferenceTimeout});
}

void recovery_needs_three_fresh_successes_after_last_fault() {
    DiagnosticMonitor monitor;
    monitor.set_reverse(true, at(0));
    monitor.advance(at(250));
    submit(monitor, 1, 260, Prediction{0.9f});
    submit(monitor, 2, 270, Prediction{0.9f});
    expect(monitor, State::Unavailable, {Fault::FrameMissing});

    require(monitor.frame_arrived(session(monitor), image(3, 3), at(280)), "fresh frame rejected");
    const auto failing = start(monitor, 3, 280);
    require(monitor.frame_arrived(session(monitor), image(4, 4), at(281)), "queued frame rejected");
    monitor.complete_inference(failing, InferenceError{"reset"}, at(282));
    require(!monitor.start_inference(session(monitor), 4, at(282)), "pre-fault frame could recover");
    for (int i = 5; i <= 6; ++i) {
        submit(monitor, i, 250 + i * 10, Prediction{0.9f});
        expect(monitor, State::Unavailable, {Fault::FrameMissing, Fault::InferenceFailed});
    }
    submit(monitor, 7, 320, Prediction{0.9f});
    expect(monitor, State::Checking);
    submit(monitor, 8, 330, Prediction{0.9f});
    expect(monitor, State::Checking);
    submit(monitor, 9, 340, Prediction{0.9f});
    expect(monitor, State::Checking);
    submit(monitor, 10, 350, Prediction{0.9f});
    expect(monitor, State::Blocked, {Fault::CameraBlocked});
}

void frozen_stream_needs_new_pixels_before_recovery() {
    DiagnosticMonitor monitor;
    monitor.set_reverse(true, at(0));
    const auto id = session(monitor);
    std::uint64_t sequence = 0;
    for (const auto time : {0, 100, 200, 300, 400, 499}) {
        require(monitor.frame_arrived(id, image(++sequence, 42), at(time)), "repeated image was not a fresh frame");
        expect(monitor, State::Checking);
    }
    const auto old = start(monitor, sequence, 499);
    require(monitor.frame_arrived(id, image(++sequence, 42), at(500)), "frame 500 rejected");
    expect(monitor, State::Unavailable, {Fault::FrameFrozen});
    monitor.complete_inference(old, InferenceError{"expired by freeze"}, at(501));
    require(!monitor.start_inference(id, sequence, at(501)), "frozen frame reached inference");
    require(monitor.frame_arrived(id, image(++sequence, 42), at(510)), "frozen arrival rejected");
    require(!monitor.start_inference(id, sequence, at(510)), "identical pixels started recovery");
    auto malformed = image(++sequence, 43);
    malformed.pixels.clear();
    require(monitor.frame_arrived(id, malformed, at(511)), "malformed arrival rejected");
    require(!monitor.start_inference(id, sequence, at(511)), "malformed pixels started recovery");
    expect(monitor, State::Unavailable, {Fault::FrameFrozen});

    submit(monitor, ++sequence, 520, Prediction{0.1f});
    expect(monitor, State::Unavailable, {Fault::FrameFrozen});
    submit(monitor, ++sequence, 530, Prediction{0.1f});
    expect(monitor, State::Unavailable, {Fault::FrameFrozen});
    submit(monitor, ++sequence, 540, Prediction{0.1f});
    expect(monitor, State::Checking);
}

void frame_gap_and_changed_pixels_restart_freeze_window() {
    for (const bool gap : {false, true}) {
        DiagnosticMonitor monitor;
        monitor.set_reverse(true, at(0));
        const auto id = session(monitor);
        std::uint64_t sequence = 0;
        for (const auto time : {0, 100, 200}) {
            require(monitor.frame_arrived(id, image(++sequence, 42), at(time)), "fresh frame rejected");
        }
        const auto restart = gap ? 460 : 300;
        const auto value = static_cast<std::uint8_t>(gap ? 42 : 43);
        for (const auto elapsed : {0, 100, 200, 300, 400, 499}) {
            require(monitor.frame_arrived(id, image(++sequence, value), at(restart + elapsed)),
                    "frame after restart rejected");
            require(!monitor.status().has_fault(Fault::FrameFrozen), "freeze window did not restart");
        }
        require(monitor.frame_arrived(id, image(++sequence, value), at(restart + 500)),
                "frame at freeze deadline rejected");
        require(monitor.status().has_fault(Fault::FrameFrozen), "freeze window did not expire");
    }
}

} // namespace

int main() {
    const struct Test {
        const char* name;
        void (*run)();
    } tests[] = {
        {"T-01 standby", standby_suppresses_work},
        {"T-02 reverse engagement", reverse_engagement_starts_checking},
        {"T-03 reverse disengagement", disengagement_resets_session_and_wins_timer_ties},
        {"T-04 duplicate and out-of-order events", duplicate_frames_requests_and_results_are_ignored},
        {"T-05 strict score cutoff", cutoff_is_strict},
        {"T-06 clear confirmation", clear_requires_five_votes},
        {"T-07 blocked confirmation", blocked_requires_three_consecutive_votes},
        {"T-08 blockage recovery", blockage_requires_five_clear_votes_to_recover},
        {"T-09 missing-frame deadline", frame_deadline_expires_at_equality_and_rearms},
        {"T-10 inference deadline", inference_deadline_expires_with_or_without_a_result},
        {"T-11 invalid predictions", invalid_predictions_raise_inference_failed},
        {"T-12 simultaneous faults", simultaneous_deadlines_both_override_blockage},
        {"T-13 availability recovery", recovery_needs_three_fresh_successes_after_last_fault},
        {"T-14 frozen stream and recovery", frozen_stream_needs_new_pixels_before_recovery},
        {"T-15 freeze window reset", frame_gap_and_changed_pixels_restart_freeze_window},
    };
    for (const auto& test : tests) {
        try {
            test.run();
            std::cout << "PASS " << test.name << '\n';
        } catch (const std::exception& error) {
            std::cerr << "FAIL " << test.name << ": " << error.what() << '\n';
            return 1;
        }
    }
}
