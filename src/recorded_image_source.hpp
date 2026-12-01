#pragma once

#include "image_source.hpp"

#include <cstdint>
#include <fstream>
#include <string>

class RecordedImageSource : public ImageSource {
public:
    RecordedImageSource(const std::string& path,
                    std::uint32_t width,
                    std::uint32_t height,
                    std::uint32_t frames_per_second);

    ImageSourceResult next() override;

private:
    std::ifstream input_;
    std::uint32_t width_;
    std::uint32_t height_;
    std::uint32_t frames_per_second_;
    std::uint64_t next_sequence_ = 0;
};