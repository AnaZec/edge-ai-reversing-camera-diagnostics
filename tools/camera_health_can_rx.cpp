#include "camera_health_can.hpp"

int main() {
    const std::atomic<bool> stop{false};
    return camera_health::run_camera_health_can({}, stop);
}
