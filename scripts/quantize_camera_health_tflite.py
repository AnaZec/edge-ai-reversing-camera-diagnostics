"""Export a full INT8 camera-health model and verify one inference."""

import argparse
from pathlib import Path

import numpy as np
import tensorflow as tf

from camera_health_data import load_image, load_split


def quantization(tensor):
    scale, zero_point = tensor["quantization"]
    if tensor["dtype"] != np.int8 or not np.isfinite(scale) or scale <= 0:
        raise ValueError("Expected an INT8 tensor with a positive quantization scale")
    return scale, zero_point


def encode_int8(frame, scale, zero_point):
    integers = np.rint(frame / scale + zero_point)
    return np.clip(integers, -128, 127).astype(np.int8)


def decode_int8(integers, scale, zero_point):
    return (integers.astype(np.float32) - zero_point) * scale


def export_int8(run, dataset):
    training_frames, _ = load_split(dataset, "train")

    def representative_dataset():
        for frame in training_frames:
            yield [frame[np.newaxis, ...]]

    model = tf.keras.models.load_model(run / "camera_health.keras", compile=False)
    converter = tf.lite.TFLiteConverter.from_keras_model(model)
    converter.optimizations = [tf.lite.Optimize.DEFAULT]
    converter.representative_dataset = representative_dataset
    converter.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS_INT8]
    converter.inference_input_type = tf.int8
    converter.inference_output_type = tf.int8
    model_bytes = converter.convert()

    frames = sorted((dataset / "val" / "clear").glob("*.png"))
    if not frames:
        raise FileNotFoundError(f"No clear validation frames in {dataset / 'val' / 'clear'}")
    frame = load_image(frames[0])[np.newaxis, ...]
    keras_score = model(frame, training=False).numpy().item()

    interpreter = tf.lite.Interpreter(model_content=model_bytes)
    interpreter.allocate_tensors()
    input_tensor = interpreter.get_input_details()[0]
    output_tensor = interpreter.get_output_details()[0]
    input_scale, input_zero = quantization(input_tensor)
    output_scale, output_zero = quantization(output_tensor)
    interpreter.set_tensor(input_tensor["index"], encode_int8(frame, input_scale, input_zero))
    interpreter.invoke()
    raw_score = interpreter.get_tensor(output_tensor["index"])
    score = decode_int8(raw_score, output_scale, output_zero).item()
    if not 0 <= score <= 1:
        raise ValueError(f"Decoded blockage score is outside [0, 1]: {score}")

    output = run / "camera_health_int8.tflite"
    output.write_bytes(model_bytes)
    print(f"Calibration frames: {len(training_frames)} (train)")
    print(f"Input int8: scale={input_scale:.8g}, zero point={input_zero}")
    print(f"Output int8: scale={output_scale:.8g}, zero point={output_zero}")
    print(f"Validation frame: {frames[0].name}")
    print(f"Keras score: {keras_score:.8f}")
    print(f"INT8 raw score: {raw_score.item()}, decoded score: {score:.8f}")
    print(f"Saved {output} ({len(model_bytes):,} bytes)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", type=Path, default=Path("build/camera-health-cnn"))
    parser.add_argument("--data", type=Path, default=Path("build/camera-health"))
    args = parser.parse_args()
    export_int8(args.run, args.data)
