#pragma once

#include "camera_health_preprocessing.hpp"
#include "inference.hpp"

#include <memory>
#include <optional>
#include <string>

#include <tensorflow/lite/c/c_api.h>

class CameraHealthInference final : public Inference {
public:
    explicit CameraHealthInference(const std::string& model_path);
    InferenceResult predict(const Frame& frame) override;

private:
    // Members are destroyed in reverse order, so the model outlives the interpreter.
    std::unique_ptr<TfLiteModel, decltype(&TfLiteModelDelete)> model_;
    std::unique_ptr<TfLiteInterpreter, decltype(&TfLiteInterpreterDelete)> interpreter_;
    std::optional<InferenceError> initialization_error_;
    camera_health::InputTensor input_{};
};
