#pragma once

#include "frame.hpp"

#include <string>
#include <variant>

struct Prediction {
    float blocked_score;
};

struct InferenceError {
    std::string message;
};

using InferenceResult = std::variant<Prediction, InferenceError>;

class Inference {
public:
    virtual ~Inference() = default;
    virtual InferenceResult predict(const Frame& frame) = 0;
};