#include <array>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>

#include <tensorflow/lite/c/c_api.h>

int main(int argc, char* argv[]) {
    if (argc != 3) {
        std::cerr << "Usage: camera_health_smoke MODEL.tflite FRAME.f32\n";
        return 2;
    }

    std::unique_ptr<TfLiteModel, decltype(&TfLiteModelDelete)> model(
        TfLiteModelCreateFromFile(argv[1]), TfLiteModelDelete);
    if (!model) {
        std::cerr << "Cannot load model: " << argv[1] << '\n';
        return 1;
    }

    std::unique_ptr<TfLiteInterpreter, decltype(&TfLiteInterpreterDelete)> interpreter(
        TfLiteInterpreterCreate(model.get(), nullptr), TfLiteInterpreterDelete);
    if (!interpreter || TfLiteInterpreterAllocateTensors(interpreter.get()) != kTfLiteOk) {
        std::cerr << "Cannot initialize the TFLite interpreter\n";
        return 1;
    }

    if (TfLiteInterpreterGetInputTensorCount(interpreter.get()) != 1 ||
        TfLiteInterpreterGetOutputTensorCount(interpreter.get()) != 1) {
        std::cerr << "Expected one model input and one output\n";
        return 1;
    }

    TfLiteTensor* input = TfLiteInterpreterGetInputTensor(interpreter.get(), 0);
    if (TfLiteTensorType(input) != kTfLiteFloat32 || TfLiteTensorNumDims(input) != 4 ||
        TfLiteTensorDim(input, 0) != 1 || TfLiteTensorDim(input, 1) != 80 ||
        TfLiteTensorDim(input, 2) != 160 || TfLiteTensorDim(input, 3) != 1) {
        std::cerr << "Expected a float32 input of shape [1, 80, 160, 1]\n";
        return 1;
    }

    std::array<float, 80 * 160> frame;
    const auto frame_bytes = frame.size() * sizeof(float);
    std::ifstream frame_file(argv[2], std::ios::binary);
    if (!frame_file.read(reinterpret_cast<char*>(frame.data()), frame_bytes) ||
        frame_file.peek() != std::char_traits<char>::eof()) {
        std::cerr << "Expected " << frame_bytes << " input bytes in " << argv[2] << '\n';
        return 1;
    }

    if (TfLiteTensorCopyFromBuffer(input, frame.data(), frame_bytes) != kTfLiteOk ||
        TfLiteInterpreterInvoke(interpreter.get()) != kTfLiteOk) {
        std::cerr << "TFLite inference failed\n";
        return 1;
    }

    const TfLiteTensor* output = TfLiteInterpreterGetOutputTensor(interpreter.get(), 0);
    float score = 0;
    if (TfLiteTensorType(output) != kTfLiteFloat32 ||
        TfLiteTensorCopyToBuffer(output, &score, sizeof(score)) != kTfLiteOk ||
        !std::isfinite(score)) {
        std::cerr << "Expected one finite float32 blockage score\n";
        return 1;
    }

    std::cout << std::setprecision(9) << "blocked_score=" << score << '\n';
}
