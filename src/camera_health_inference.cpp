#include "camera_health_inference.hpp"

CameraHealthInference::CameraHealthInference(const std::string& model_path, bool profile)
    : model_(TfLiteModelCreateFromFile(model_path.c_str()), TfLiteModelDelete),
      interpreter_(nullptr, TfLiteInterpreterDelete), profile_(profile) {
    if (!model_) {
        initialization_error_ = InferenceError{"could not load TFLite model: " + model_path};
        return;
    }

    interpreter_.reset(TfLiteInterpreterCreate(model_.get(), nullptr));
    if (!interpreter_ || TfLiteInterpreterAllocateTensors(interpreter_.get()) != kTfLiteOk) {
        initialization_error_ = InferenceError{"could not allocate TFLite tensors"};
        return;
    }
    if (TfLiteInterpreterGetInputTensorCount(interpreter_.get()) != 1 ||
        TfLiteInterpreterGetOutputTensorCount(interpreter_.get()) != 1) {
        initialization_error_ = InferenceError{"expected one TFLite input and one output"};
        return;
    }

    const auto* input = TfLiteInterpreterGetInputTensor(interpreter_.get(), 0);
    if (input == nullptr || TfLiteTensorType(input) != kTfLiteFloat32 ||
        TfLiteTensorNumDims(input) != 4 || TfLiteTensorDim(input, 0) != 1 ||
        TfLiteTensorDim(input, 1) != static_cast<int>(camera_health::input_height) ||
        TfLiteTensorDim(input, 2) != static_cast<int>(camera_health::input_width) ||
        TfLiteTensorDim(input, 3) != 1) {
        initialization_error_ = InferenceError{"expected a float32 input of shape [1, 80, 160, 1]"};
        return;
    }

    const auto* output = TfLiteInterpreterGetOutputTensor(interpreter_.get(), 0);
    if (output == nullptr || TfLiteTensorType(output) != kTfLiteFloat32 ||
        TfLiteTensorNumDims(output) != 2 || TfLiteTensorDim(output, 0) != 1 ||
        TfLiteTensorDim(output, 1) != 1) {
        initialization_error_ = InferenceError{"expected a float32 output of shape [1, 1]"};
    }
}

InferenceResult CameraHealthInference::predict(const Frame& frame) {
    using Clock = std::chrono::steady_clock;
    using Micros = std::chrono::microseconds;
    timings_ = {};
    if (initialization_error_) {
        return *initialization_error_;
    }
    auto start = profile_ ? Clock::now() : Clock::time_point{};
    auto error = camera_health::preprocess(frame, input_);
    if (profile_) {
        timings_.preprocess = std::chrono::duration_cast<Micros>(Clock::now() - start);
    }
    if (error) {
        return *error;
    }

    auto* input = TfLiteInterpreterGetInputTensor(interpreter_.get(), 0);
    if (input == nullptr || TfLiteTensorCopyFromBuffer(
            input, input_.data(), input_.size() * sizeof(float)) != kTfLiteOk) {
        return InferenceError{"could not copy the TFLite input tensor"};
    }
    start = profile_ ? Clock::now() : Clock::time_point{};
    const auto result = TfLiteInterpreterInvoke(interpreter_.get());
    if (profile_) {
        timings_.invoke = std::chrono::duration_cast<Micros>(Clock::now() - start);
    }
    if (result != kTfLiteOk) {
        return InferenceError{"TFLite inference failed"};
    }

    const auto* output = TfLiteInterpreterGetOutputTensor(interpreter_.get(), 0);
    float score = 0.0f;
    if (output == nullptr || TfLiteTensorCopyToBuffer(output, &score, sizeof(score)) != kTfLiteOk ||
        !(score >= 0.0f && score <= 1.0f)) {
        return InferenceError{"expected one finite blockage score between zero and one"};
    }
    return Prediction{score};
}
