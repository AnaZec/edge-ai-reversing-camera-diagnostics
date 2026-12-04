#pragma once

#include "camera_health_diagnostics.hpp"

#include <atomic>
#include <functional>

namespace camera_health {

using MonitorTick = std::function<void(DiagnosticMonitor&, DiagnosticMonitor::TimePoint)>;
using DiagnosticPublished = std::function<void(DiagnosticStatus, DiagnosticMonitor::TimePoint)>;

int run_camera_health_can(const MonitorTick& tick, const std::atomic<bool>& stop,
                          int poll_interval_ms = 10, const DiagnosticPublished& published = {});

} // namespace camera_health
