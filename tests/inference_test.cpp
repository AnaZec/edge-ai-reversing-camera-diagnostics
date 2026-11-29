#include "inference.hpp"

class FixedInference : public Inference {
public:
    InferenceResult predict(const Frame& frame) override {
        if (frame.pixels.empty()) {
            return InferenceError{"empty frame"};
        }

        return Prediction{0.75f};
    }
};

int main() {
    FixedInference fake;
    Inference& inference = fake;

    const Frame frame{2, 2, {0, 64, 128, 255}};
    const auto result = inference.predict(frame);

    const auto* prediction = std::get_if<Prediction>(&result);
    if (prediction == nullptr || prediction->blocked_score != 0.75f) {
        return 1;
    }

    const auto failed = inference.predict(Frame{});
    const auto* error = std::get_if<InferenceError>(&failed);
    if (error == nullptr || error->message != "empty frame") {
        return 1;
    }

    return 0;
}