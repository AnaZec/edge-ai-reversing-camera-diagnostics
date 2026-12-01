#include "recorded_image_source.hpp"

#include <chrono>
#include <cstddef>
#include <limits>

RecordedImageSource::RecordedImageSource(const std::string& path,
                                         std::uint32_t width,
                                         std::uint32_t height,
                                         std::uint32_t frames_per_second)
    : input_(path, std::ios::binary),
      width_(width),
      height_(height),
      frames_per_second_(frames_per_second) {}

ImageSourceResult RecordedImageSource::next() {
    if (!input_.is_open()) {
        return ImageSourceError{"could not open recording"};
    }

    if (frames_per_second_ == 0) {
        return ImageSourceError{"frame rate must be greater than zero"};
    }

    const auto byte_count = static_cast<std::uint64_t>(width_) * height_;
    Frame frame{width_, height_, {}};

    if (byte_count == 0 || byte_count > frame.pixels.max_size() ||
        byte_count > static_cast<std::uint64_t>(
                         std::numeric_limits<std::streamsize>::max())) {
        return ImageSourceError{"invalid frame dimensions"};
    }

    // Keep gcount() from the last read after the stream reaches EOF or fails.
    if (input_) {
        frame.pixels.resize(static_cast<std::size_t>(byte_count));
        if (input_.read(reinterpret_cast<char*>(frame.pixels.data()),
                        static_cast<std::streamsize>(byte_count))) {
            using Timestamp = std::chrono::microseconds;
            constexpr std::uint64_t micros_per_second = 1'000'000;
            constexpr auto max_timestamp = static_cast<std::uint64_t>(
                std::numeric_limits<Timestamp::rep>::max());

            if (next_sequence_ > max_timestamp / micros_per_second) {
                return ImageSourceError{"recording timestamp out of range"};
            }

            const auto micros =
                next_sequence_ * micros_per_second / frames_per_second_;
            frame.sequence = next_sequence_;
            frame.timestamp = Timestamp{static_cast<Timestamp::rep>(micros)};
            ++next_sequence_;
            return frame;
        }
    }

    if (input_.bad() || !input_.eof()) {
        return ImageSourceError{"could not read recording"};
    }

    if (input_.gcount() == 0) {
        return EndOfInput{};
    }

    return ImageSourceError{"recording ends with an incomplete frame"};
}

