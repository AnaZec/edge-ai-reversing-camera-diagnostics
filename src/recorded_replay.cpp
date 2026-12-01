#include "recorded_image_source.hpp"

#include <charconv>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <string_view>
#include <system_error>
#include <thread>
#include <variant>

namespace {

bool parse_positive(std::string_view text, std::uint32_t& value) {
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end && value != 0;
}

} // namespace

int main(int argc, char* argv[]) {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t frames_per_second = 0;

    if ((argc != 5 && argc != 6) ||
        !parse_positive(argv[1], width) ||
        !parse_positive(argv[2], height) ||
        !parse_positive(argv[3], frames_per_second) ||
        (argc == 6 && std::string_view(argv[5]) != "--realtime")) {
        std::cerr << "Usage: recorded_replay WIDTH HEIGHT FPS FILE [--realtime]\n";
        return 2;
    }

    const bool realtime = argc == 6;
    RecordedImageSource source(argv[4], width, height, frames_per_second);
    const auto start = std::chrono::steady_clock::now();

    std::cout << "sequence,timestamp_us\n";
    while (true) {
        const auto result = source.next();

        if (std::holds_alternative<EndOfInput>(result)) {
            return 0;
        }

        if (const auto* error = std::get_if<ImageSourceError>(&result)) {
            std::cerr << error->message << '\n';
            return 1;
        }

        const auto& frame = std::get<Frame>(result);
        if (realtime) {
            std::this_thread::sleep_until(start + frame.timestamp);
        }
        std::cout << frame.sequence << ',' << frame.timestamp.count() << '\n';
    }
}
