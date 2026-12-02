#include "v4l2_image_source.hpp"

#include <cerrno>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace {

int control(int fd, unsigned long operation, void* argument) {
    int status;
    do {
        status = ioctl(fd, operation, argument);
    } while (status < 0 && errno == EINTR);
    return status;
}

std::string describe_error(const char* operation, int error) {
    return std::string(operation) + ": " +
           std::error_code(error, std::generic_category()).message();
}

} // namespace

V4l2ImageSource::V4l2ImageSource(const std::string& path,
                               std::uint32_t requested_width,
                               std::uint32_t requested_height) {
    const auto fail = [this](std::string message) {
        release();
        initialization_error_ = std::move(message);
    };

    const auto fail_system = [&fail](const char* operation) {
        const int error = errno;
        fail(describe_error(operation, error));
    };

    try {
        fd_ = open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd_ < 0) {
            fail_system("open");
            return;
        }

        v4l2_capability caps{};
        if (control(fd_, VIDIOC_QUERYCAP, &caps) < 0) {
            fail_system("VIDIOC_QUERYCAP");
            return;
        }

        const auto flags = (caps.capabilities & V4L2_CAP_DEVICE_CAPS)
            ? caps.device_caps : caps.capabilities;
        if (!(flags & V4L2_CAP_VIDEO_CAPTURE) ||
            !(flags & V4L2_CAP_STREAMING)) {
            fail("Device does not support single-planar streaming capture");
            return;
        }

        v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        v4l2_format format{};
        format.type = type;
        format.fmt.pix.width = requested_width;
        format.fmt.pix.height = requested_height;
        format.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
        format.fmt.pix.field = V4L2_FIELD_NONE;

        if (control(fd_, VIDIOC_S_FMT, &format) < 0) {
            fail_system("VIDIOC_S_FMT");
            return;
        }

        const auto& pix = format.fmt.pix;
        if (pix.pixelformat != V4L2_PIX_FMT_YUYV ||
            pix.width == 0 || pix.height == 0 ||
            pix.bytesperline < std::uint64_t{pix.width} * 2) {
            fail("Driver returned an unsupported frame layout");
            return;
        }

        width_ = pix.width;
        height_ = pix.height;
        stride_ = pix.bytesperline;

        v4l2_requestbuffers request{};
        request.count = 4;
        request.type = type;
        request.memory = V4L2_MEMORY_MMAP;

        if (control(fd_, VIDIOC_REQBUFS, &request) < 0) {
            fail_system("VIDIOC_REQBUFS");
            return;
        }
        if (request.count == 0) {
            fail("Driver allocated no capture buffers");
            return;
        }

        buffers_.reserve(request.count);
        for (unsigned index = 0; index < request.count; ++index) {
            v4l2_buffer buffer{};
            buffer.type = type;
            buffer.memory = V4L2_MEMORY_MMAP;
            buffer.index = index;

            if (control(fd_, VIDIOC_QUERYBUF, &buffer) < 0) {
                fail_system("VIDIOC_QUERYBUF");
                return;
            }

            void* address = mmap(nullptr, buffer.length,
                                 PROT_READ | PROT_WRITE, MAP_SHARED,
                                 fd_, buffer.m.offset);
            if (address == MAP_FAILED) {
                fail_system("mmap");
                return;
            }
            buffers_.push_back({address, buffer.length});

            if (control(fd_, VIDIOC_QBUF, &buffer) < 0) {
                fail_system("VIDIOC_QBUF");
                return;
            }
        }

        if (control(fd_, VIDIOC_STREAMON, &type) < 0) {
            fail_system("VIDIOC_STREAMON");
            return;
        }
        stream_started_at_ = std::chrono::steady_clock::now();
        stream_started_ = true;
    } catch (...) {
        release();
        throw;
    }
}

V4l2ImageSource::~V4l2ImageSource() {
    release();
}

void V4l2ImageSource::release() noexcept {
    if (stream_started_) {
        v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        control(fd_, VIDIOC_STREAMOFF, &type);
        stream_started_ = false;
    }

    for (const auto& buffer : buffers_) {
        munmap(buffer.address, buffer.length);
    }
    buffers_.clear();

    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
}

ImageSourceResult V4l2ImageSource::next() {
    if (!initialization_error_.empty()) {
        return ImageSourceError{initialization_error_};
    }
    if (!stream_started_) {
        return ImageSourceError{"Camera stream is not active"};
    }

    using Clock = std::chrono::steady_clock;
    using Milliseconds = std::chrono::milliseconds;
    using Microseconds = std::chrono::microseconds;

    const auto deadline = Clock::now() + Milliseconds{2000};
    v4l2_buffer filled{};

    for (;;) {
        const auto remaining = std::chrono::ceil<Milliseconds>(
            deadline - Clock::now());
        if (remaining.count() <= 0) {
            return ImageSourceError{"Timed out waiting for a frame"};
        }

        pollfd camera{fd_, POLLIN, 0};
        const int ready = poll(&camera, 1, static_cast<int>(remaining.count()));
        if (ready < 0) {
            const int error = errno;
            if (error == EINTR) {
                continue;
            }
            release();
            return ImageSourceError{describe_error("poll", error)};
        }
        if (ready == 0) {
            return ImageSourceError{"Timed out waiting for a frame"};
        }
        if ((camera.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0 ||
            (camera.revents & POLLIN) == 0) {
            release();
            return ImageSourceError{"Camera did not become ready for capture"};
        }

        filled = {};
        filled.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        filled.memory = V4L2_MEMORY_MMAP;
        if (ioctl(fd_, VIDIOC_DQBUF, static_cast<void*>(&filled)) == 0) {
            break;
        }

        const int error = errno;
        if (error != EAGAIN && error != EINTR) {
            release();
            return ImageSourceError{describe_error("VIDIOC_DQBUF", error)};
        }
    }

    const auto timestamp =
        std::chrono::duration_cast<Microseconds>(Clock::now() - stream_started_at_);

    if (filled.index >= buffers_.size()) {
        release();
        return ImageSourceError{"Driver returned an invalid buffer index"};
    }

    const auto& buffer = buffers_[filled.index];
    const auto row_bytes = std::uint64_t{width_} * 2;
    const auto required_bytes = std::uint64_t{height_ - 1} * stride_ + row_bytes;
    const bool damaged = (filled.flags & V4L2_BUF_FLAG_ERROR) != 0 ||
                         filled.bytesused < required_bytes ||
                         filled.bytesused > buffer.length;

    Frame frame{width_, height_, {}};
    if (!damaged) {
        frame.sequence = filled.sequence;
        frame.timestamp = timestamp;

        try {
            frame.pixels.resize(static_cast<std::size_t>(width_) * height_);
        } catch (...) {
            release();
            throw;
        }

        // Copy luma out before returning the mapped buffer to the driver.
        const auto* pixels = static_cast<const unsigned char*>(buffer.address);
        for (std::size_t y = 0; y < height_; ++y) {
            const auto* row = pixels + y * stride_;
            for (std::size_t x = 0; x < width_; ++x) {
                frame.pixels[y * width_ + x] = row[2 * x];
            }
        }
    }

    v4l2_buffer queued{};
    queued.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    queued.memory = V4L2_MEMORY_MMAP;
    queued.index = filled.index;

    if (control(fd_, VIDIOC_QBUF, &queued) < 0) {
        const int error = errno;
        release();
        return ImageSourceError{describe_error("VIDIOC_QBUF", error)};
    }

    if (damaged) {
        return ImageSourceError{"Driver returned a damaged or incomplete frame"};
    }
    return frame;
}