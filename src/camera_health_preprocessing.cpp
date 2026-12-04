#include "camera_health_preprocessing.hpp"

#include <cstdint>

namespace camera_health {

std::optional<InferenceError> preprocess(const Frame& frame, InputTensor& output) {
    const auto width = static_cast<std::uint64_t>(frame.width);
    const auto height = static_cast<std::uint64_t>(frame.height);
    if (width == 0 || height == 0 || width * height != frame.pixels.size()) {
        return InferenceError{"invalid grayscale frame dimensions or pixel count"};
    }

    for (std::size_t y = 0; y < input_height; ++y) {
        const auto source_row = (y * height / input_height) * width;
        for (std::size_t x = 0; x < input_width; ++x) {
            const auto source_x = x * width / input_width;
            output[y * input_width + x] = frame.pixels[source_row + source_x] / 255.0f;
        }
    }

    return std::nullopt;
}

} // namespace camera_health
