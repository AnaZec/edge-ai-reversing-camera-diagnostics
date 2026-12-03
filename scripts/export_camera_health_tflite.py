"""Export the camera-health checkpoint to float32 TFLite and verify one inference."""

import argparse
from pathlib import Path

import numpy as np
import tensorflow as tf

from camera_health_data import load_image


def export_float(run, dataset):
    checkpoint = run / "camera_health.keras"
    model = tf.keras.models.load_model(checkpoint, compile=False)
    converter = tf.lite.TFLiteConverter.from_keras_model(model)
    model_bytes = converter.convert()

    frames = sorted((dataset / "val" / "clear").glob("*.png"))
    if not frames:
        raise FileNotFoundError(f"No clear validation frames in {dataset / 'val' / 'clear'}")
    frame = load_image(frames[0])[np.newaxis, ...]
    keras_score = model(frame, training=False).numpy()

    interpreter = tf.lite.Interpreter(model_content=model_bytes)
    interpreter.allocate_tensors()
    input_tensor = interpreter.get_input_details()[0]
    output_tensor = interpreter.get_output_details()[0]
    interpreter.set_tensor(input_tensor["index"], frame)
    interpreter.invoke()
    tflite_score = interpreter.get_tensor(output_tensor["index"])
    np.testing.assert_allclose(tflite_score, keras_score, rtol=0, atol=1e-6, equal_nan=False)

    output = run / "camera_health_float32.tflite"
    output.write_bytes(model_bytes)
    print(f"Frame: {frames[0].name}")
    print(f"Input: {frame.shape} {frame.dtype}")
    print(f"Keras score: {keras_score.item():.8f}")
    print(f"TFLite score: {tflite_score.item():.8f}")
    print(f"Absolute difference: {abs(tflite_score.item() - keras_score.item()):.2e}")
    print(f"Saved {output} ({len(model_bytes):,} bytes)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", type=Path, default=Path("build/camera-health-cnn"))
    parser.add_argument("--data", type=Path, default=Path("build/camera-health"))
    args = parser.parse_args()
    export_float(args.run, args.data)
