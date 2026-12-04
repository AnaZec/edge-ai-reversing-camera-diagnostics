#pragma once

#include "camera_health_diagnostics.hpp"

#include <exception>
#include <optional>

namespace camera_health {

inline std::optional<InferenceRequest> offer_camera_frame(
    DiagnosticMonitor& monitor, const Frame& frame,
    DiagnosticMonitor::TimePoint now, bool inference_worker_idle) {
    const auto session = monitor.active_session();
    if (!session || !monitor.frame_arrived(*session, frame, now) || !inference_worker_idle) {
        return std::nullopt;
    }
    return monitor.start_inference(*session, frame.sequence, now);
}

inline InferenceResult predict_camera_frame(Inference& inference, const Frame& frame) {
    try {
        return inference.predict(frame);
    } catch (const std::exception& error) {
        return InferenceError{error.what()};
    } catch (...) {
        return InferenceError{"unexpected inference exception"};
    }
}

} // namespace camera_health