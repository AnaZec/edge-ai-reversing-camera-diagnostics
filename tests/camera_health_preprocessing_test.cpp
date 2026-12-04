#include "camera_health_preprocessing.hpp"

#include <iostream>

int main() {
    camera_health::InputTensor tensor{};
    const Frame frame{3, 2, {0, 64, 128, 192, 224, 255}};
    if (const auto error = camera_health::preprocess(frame, tensor)) {
        std::cerr << error->message << '\n';
        return 1;
    }

    const auto pixel = [&tensor](std::size_t x, std::size_t y) {
        return tensor[y * camera_health::input_width + x];
    };
    if (pixel(53, 0) != 0.0f || pixel(54, 0) != 64.0f / 255.0f ||
        pixel(106, 0) != 64.0f / 255.0f || pixel(107, 0) != 128.0f / 255.0f ||
        pixel(0, 39) != 0.0f || pixel(0, 40) != 192.0f / 255.0f ||
        pixel(159, 79) != 1.0f) {
        std::cerr << "Unexpected resized or normalized pixel\n";
        return 1;
    }

    const Frame missing_pixel{2, 2, {0, 64, 128}};
    const Frame extra_pixel{1, 1, {0, 64}};
    if (!camera_health::preprocess(Frame{}, tensor) ||
        !camera_health::preprocess(missing_pixel, tensor) ||
        !camera_health::preprocess(extra_pixel, tensor)) {
        std::cerr << "Malformed frame was accepted\n";
        return 1;
    }
}
