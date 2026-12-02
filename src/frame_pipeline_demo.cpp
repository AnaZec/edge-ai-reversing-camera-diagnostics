#include "frame_pipeline.hpp"
#include "recorded_image_source.hpp"

#include <charconv>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <numeric>
#include <ratio>
#include <string_view>
#include <system_error>
#include <thread>

namespace {

bool parse_unsigned(std::string_view text, std::uint32_t& value) {
    const char* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

} // namespace

int main(int argc, char* argv[]) {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t fps = 0;
    std::uint32_t capacity = 0;
    std::uint32_t process_ms = 0;

    if (argc != 7 ||
        !parse_unsigned(argv[1], width) || width == 0 ||
        !parse_unsigned(argv[2], height) || height == 0 ||
        !parse_unsigned(argv[3], fps) || fps == 0 ||
        !parse_unsigned(argv[5], capacity) || capacity == 0 ||
        !parse_unsigned(argv[6], process_ms)) {
        std::cerr
            << "Usage: frame_pipeline_demo WIDTH HEIGHT FPS FILE CAPACITY PROCESS_MS\n";
        return 2;
    }

    using Microseconds = std::chrono::duration<double, std::micro>;

    try {
        RecordedImageSource source(argv[4], width, height, fps);
        std::uint64_t pixel_sum = 0;

        const auto result = run_frame_pipeline(source, capacity, [&](const Frame& frame) {
            if (process_ms != 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds{process_ms});
            }
            pixel_sum = std::accumulate(
                frame.pixels.begin(), frame.pixels.end(), pixel_sum);
        });

        double mean_us = 0.0;
        if (result.processed_frames != 0) {
            mean_us = Microseconds(result.total_processing_time).count() /
                      result.processed_frames;
        }

        std::cout << "processed=" << result.processed_frames
                  << " dropped=" << result.queue.dropped
                  << " peak_depth=" << result.queue.peak_depth
                  << " final_depth=" << result.queue.depth
                  << " processing_mean_us=" << mean_us
                  << " processing_max_us="
                  << Microseconds(result.max_processing_time).count()
                  << " pixel_sum=" << pixel_sum << '\n';

        if (result.source_error) {
            std::cerr << result.source_error->message << '\n';
            return 1;
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }

    return 0;
}