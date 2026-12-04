#include "camera_health_can.hpp"

#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <optional>

namespace {

struct SocketHandle {
    int fd;
    ~SocketHandle() { ::close(fd); }
};

constexpr char can_device[] = "vcan0";
constexpr canid_t reverse_id = 0x180;
constexpr canid_t diagnostic_id = 0x280;
constexpr std::chrono::milliseconds reverse_timeout{300};
constexpr std::chrono::milliseconds publish_interval{100};

using Clock = std::chrono::steady_clock;
using DiagnosticPayload = std::array<std::uint8_t, 3>;

std::optional<bool> decode_reverse(const can_frame& frame) {
    if (frame.can_id != reverse_id || frame.can_dlc != 1 || frame.data[0] > 1) {
        return std::nullopt;
    }
    return frame.data[0] == 1;
}

std::uint8_t diagnostic_state_code(camera_health::DiagnosticState state) {
    using camera_health::DiagnosticState;
    switch (state) {
        case DiagnosticState::Standby: return 0x00;
        case DiagnosticState::Checking: return 0x01;
        case DiagnosticState::Clear: return 0x02;
        case DiagnosticState::Blocked: return 0x03;
        case DiagnosticState::Unavailable: return 0x04;
    }
    return 0x04;
}

class VehicleDiagnostics {
public:
    explicit VehicleDiagnostics(camera_health::DiagnosticMonitor& monitor) : monitor_(monitor) {}

    void update(std::optional<bool> reverse_update, Clock::time_point now) {
        if (reverse_ && now >= reverse_->deadline) {
            reverse_.reset();
            monitor_.set_reverse(false, now);
        }

        if (reverse_update.has_value()) {
            reverse_ = ReverseReading{*reverse_update, now + reverse_timeout};
            monitor_.set_reverse(*reverse_update, now);
        } else {
            monitor_.advance(now);
        }
    }

    DiagnosticPayload payload() const {
        const auto status = monitor_.status();
        std::uint8_t reverse_status = 0x00;
        if (reverse_) {
            reverse_status = reverse_->engaged ? 0x02 : 0x01;
        }
        return {diagnostic_state_code(status.state), status.fault_flags, reverse_status};
    }

private:
    struct ReverseReading {
        bool engaged;
        Clock::time_point deadline;
    };

    camera_health::DiagnosticMonitor& monitor_;
    std::optional<ReverseReading> reverse_;
};

int run_on_bus(int fd, unsigned int interface_index,
               const camera_health::MonitorTick& tick,
               const std::atomic<bool>& stop, int poll_interval_ms,
               const camera_health::DiagnosticPublished& published) {
    const can_filter filter{reverse_id, CAN_SFF_MASK | CAN_EFF_FLAG | CAN_RTR_FLAG};
    if (::setsockopt(fd, SOL_CAN_RAW, CAN_RAW_FILTER, &filter, sizeof(filter)) < 0) {
        std::perror("configure CAN filter");
        return 1;
    }

    sockaddr_can address{};
    address.can_family = AF_CAN;
    address.can_ifindex = static_cast<int>(interface_index);
    if (::bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0) {
        std::perror("bind vcan0");
        return 1;
    }

    camera_health::DiagnosticMonitor monitor;
    VehicleDiagnostics vehicle(monitor);
    std::optional<DiagnosticPayload> last_published;
    auto next_publish = Clock::now();
    std::optional<bool> reverse_update;
    std::printf("Listening on %s\n", can_device);
    std::fflush(stdout);

    while (!stop.load(std::memory_order_relaxed)) {
        const auto now = Clock::now();
        vehicle.update(reverse_update, now);
        if (tick) {
            tick(monitor, now);
        }
        const auto payload = vehicle.payload();

        if (last_published != payload || now >= next_publish) {
            can_frame frame{};
            frame.can_id = diagnostic_id;
            frame.can_dlc = static_cast<std::uint8_t>(payload.size());
            std::copy(payload.begin(), payload.end(), frame.data);

            const auto bytes = ::write(fd, &frame, sizeof(frame));
            if (bytes == CAN_MTU) {
                last_published = payload;
                next_publish = now + publish_interval;
                if (published) {
                    published(monitor.status(), Clock::now());
                }
            } else if (bytes >= 0) {
                std::fputs("unexpected CAN write size\n", stderr);
                return 1;
            } else if (errno != EINTR && errno != EAGAIN && errno != ENOBUFS) {
                std::perror("write diagnostic CAN frame");
                return 1;
            }
        }

        reverse_update.reset();
        pollfd ready{fd, POLLIN, 0};
        const int events = ::poll(&ready, 1, poll_interval_ms);
        if (events < 0 && errno != EINTR) {
            std::perror("poll CAN socket");
            return 1;
        }
        if (events <= 0) {
            continue;
        }
        if (ready.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            std::fputs("vcan0 socket is unavailable\n", stderr);
            return 1;
        }
        if (!(ready.revents & POLLIN)) {
            continue;
        }

        can_frame frame{};
        const auto bytes = ::read(fd, &frame, sizeof(frame));
        if (bytes < 0 && (errno == EINTR || errno == EAGAIN)) {
            continue;
        }
        if (bytes < 0) {
            std::perror("read CAN frame");
            return 1;
        }
        if (bytes != CAN_MTU) {
            std::fputs("unexpected CAN frame size\n", stderr);
            return 1;
        }

        reverse_update = decode_reverse(frame);
    }
    return 0;
}

} // namespace

int camera_health::run_camera_health_can(
    const MonitorTick& tick, const std::atomic<bool>& stop, int poll_interval_ms,
    const DiagnosticPublished& published) {
    const auto interface_index = ::if_nametoindex(can_device);
    if (interface_index == 0) {
        std::perror("find vcan0");
        return 1;
    }

    const int fd = ::socket(PF_CAN, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, CAN_RAW);
    if (fd < 0) {
        std::perror("open CAN socket");
        return 1;
    }

    const SocketHandle socket{fd};
    return run_on_bus(socket.fd, interface_index, tick, stop, poll_interval_ms, published);
}
