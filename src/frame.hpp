#pragma once

#include <cstdint>
#include <vector>
#include <chrono>

struct Frame{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels;
    
    std::uint64_t sequence = 0;
    std::chrono::microseconds timestamp{0};
};
