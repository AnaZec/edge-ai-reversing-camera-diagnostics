#include "recorded_image_source.hpp"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <variant>
#include <vector>

int main() {
    const char* path = "recorded_source_test.gray";
    const std::vector<std::uint8_t> first_pixels{0, 64, 128, 255};
    const std::vector<std::uint8_t> second_pixels{255, 128, 64, 0};

    {
        std::ofstream output(path, std::ios::binary);
        output.write(reinterpret_cast<const char*>(first_pixels.data()), 4);
        output.write(reinterpret_cast<const char*>(second_pixels.data()), 4);
        output.close();
        if (!output) {
            std::cerr << "Could not write the two-frame fixture\n";
            return 1;
        }
    }

    RecordedImageSource source(path, 2, 2, 20);
    const auto first = source.next();
    const auto second = source.next();

    const auto* first_frame = std::get_if<Frame>(&first);
    if (first_frame == nullptr ||
        first_frame->width != 2 || first_frame->height != 2 ||
        first_frame->pixels != first_pixels ||
        first_frame->sequence != 0 || first_frame->timestamp.count() != 0) {
        std::cerr << "First frame did not match the expected pixels or metadata\n";
        return 1;
    }

    const auto* second_frame = std::get_if<Frame>(&second);
    if (second_frame == nullptr ||
        second_frame->width != 2 || second_frame->height != 2 ||
        second_frame->pixels != second_pixels ||
        second_frame->sequence != 1 ||
        second_frame->timestamp.count() != 50'000) {
        std::cerr << "Second frame did not match the expected pixels or metadata\n";
        return 1;
    }

    if (!std::holds_alternative<EndOfInput>(source.next())) {
        std::cerr << "Expected end of input after two complete frames\n";
        return 1;
    }

    const char* truncated_path = "recorded_source_truncated_test.gray";
    {
        std::ofstream output(truncated_path, std::ios::binary);
        output.write(reinterpret_cast<const char*>(first_pixels.data()), 4);
        output.write(reinterpret_cast<const char*>(second_pixels.data()), 2);
        output.close();
        if (!output) {
            std::cerr << "Could not write the truncated fixture\n";
            return 1;
        }
    }

    RecordedImageSource truncated(truncated_path, 2, 2, 20);
    if (!std::holds_alternative<Frame>(truncated.next())) {
        std::cerr << "Expected one complete frame before the truncated frame\n";
        return 1;
    }

    const auto failure = truncated.next();
    const auto* error = std::get_if<ImageSourceError>(&failure);
    if (error == nullptr ||
        error->message != "recording ends with an incomplete frame") {
        std::cerr << "Expected an incomplete-frame error\n";
        return 1;
    }

    RecordedImageSource invalid_rate(path, 2, 2, 0);
    const auto rate_failure = invalid_rate.next();
    const auto* rate_error = std::get_if<ImageSourceError>(&rate_failure);
    if (rate_error == nullptr ||
        rate_error->message != "frame rate must be greater than zero") {
        std::cerr << "Expected an error for a zero frame rate\n";
        return 1;
    }

    return 0;
}

