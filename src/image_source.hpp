#pragma once

#include "frame.hpp"

#include <string>
#include <variant>

struct EndOfInput {};

struct ImageSourceError {
    std::string message;
};

using ImageSourceResult = std::variant<Frame, EndOfInput, ImageSourceError>;

class ImageSource {
public:
    virtual ~ImageSource() = default;
    virtual ImageSourceResult next() = 0;
};