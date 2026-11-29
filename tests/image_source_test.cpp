#include "image_source.hpp"

class SingleFrameSource : public ImageSource {
public:
    ImageSourceResult next() override {
        // If sent_ is already true, return EndOfInput{}.
        // Otherwise, set sent_ to true and return the 2×2 Frame.
    }

private:
    bool sent_ = false;
};

int main() {
    SingleFrameSource fake;
    ImageSource& source = fake;

    const auto first = source.next();
    const auto second = source.next();

    const Frame* frame = std::get_if<Frame>(&first);
    if (frame == nullptr || frame->pixels.size() != 4) {
        return 1;
    }

    if (frame->pixels[2] != 128) {
        return 1;
    }

    return std::holds_alternative<EndOfInput>(second) ? 0 : 1;
}