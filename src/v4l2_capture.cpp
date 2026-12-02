
    
  
#include "v4l2_image_source.hpp"

#include <charconv>
#include <cstdint>
#include <iostream>
#include <string_view>
#include <system_error>
#include <variant>

int main(int argc, char* argv[]) {
    if (argc != 3) {
        std::cerr << "Usage: v4l2_capture DEVICE FRAME_COUNT\n";
        return 2;
    }

    const std::string_view count_text(argv[2]);
    const char* end = count_text.data() + count_text.size();
    std::uint32_t frame_count = 0;
    const auto parsed = std::from_chars(count_text.data(), end, frame_count);
    if (parsed.ec != std::errc{} || parsed.ptr != end || frame_count == 0) {
        std::cerr << "FRAME_COUNT must be a positive integer\n";
        return 2;
    }

    V4l2ImageSource source(argv[1], 320, 240);
    for (std::uint32_t i = 0; i < frame_count; ++i) {
        const auto result = source.next();
        if (const auto* error = std::get_if<ImageSourceError>(&result)) {
            std::cerr << error->message << '\n';
            return 1;
        }

        const auto* frame = std::get_if<Frame>(&result);
        if (frame == nullptr) {
            std::cerr << "Video capture ended before the requested frame count\n";
            return 1;
        }

        std::cout << "sequence=" << frame->sequence
                  << " timestamp_us=" << frame->timestamp.count()
                  << " width=" << frame->width
                  << " height=" << frame->height
                  << " gray_bytes=" << frame->pixels.size()
                  << " first_y=" << static_cast<unsigned>(frame->pixels.front())
                  << '\n';
    }
    return 0;
}


