#pragma once

#include "camera_health_diagnostics.hpp"

#include <atomic>
#include <functional>

namespace camera_health {

using MonitorTick = std::function<void(DiagnosticMonitor&, DiagnosticMonitor::TimePoint)>;

int run_camera_health_can(const MonitorTick& tick, const std::atomic<bool>& stop);

} // namespace camera_health
