#pragma once

#include "frame.hpp"
#include "inference.hpp"

#include <array>
#include <cstddef>
#include <optional>

namespace camera_health {

inline constexpr std::size_t input_width = 160;
inline constexpr std::size_t input_height = 80;
using InputTensor = std::array<float, input_width * input_height>;

// Frame is tightly packed grayscale. A successful call fills the caller's tensor.
std::optional<InferenceError> preprocess(const Frame& frame, InputTensor& output);

} // namespace camera_health
