"""Compare Keras, float32 TFLite, and INT8 TFLite on the same test frames."""

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
import tensorflow as tf

from camera_health_data import CLASS_LABELS, load_split
from evaluate_camera_health import classification_metrics
from quantize_camera_health_tflite import decode_int8, encode_int8, quantization


def tflite_scores(model_bytes, frames, *, int8=False):
    interpreter = tf.lite.Interpreter(model_content=model_bytes)
    interpreter.allocate_tensors()
    input_tensor = interpreter.get_input_details()[0]
    output_tensor = interpreter.get_output_details()[0]

    if int8:
        frames = encode_int8(frames, *quantization(input_tensor))
        output_quantization = quantization(output_tensor)
    elif input_tensor["dtype"] != np.float32 or output_tensor["dtype"] != np.float32:
        raise ValueError("Expected float32 input and output for the float export")

    raw_scores = []
    for frame in frames:
        interpreter.set_tensor(input_tensor["index"], frame[np.newaxis, ...])
        interpreter.invoke()
        raw_scores.append(interpreter.get_tensor(output_tensor["index"]).item())

    scores = np.asarray(raw_scores)
    if int8:
        scores = decode_int8(scores, *output_quantization)
    return scores.astype(np.float64)


def compare(dataset, run):
    selection = json.loads((run / "threshold.json").read_text(encoding="utf-8"))
    checkpoint = run / "camera_health.keras"
    checkpoint_bytes = checkpoint.read_bytes()
    checkpoint_hash = hashlib.sha256(checkpoint_bytes).hexdigest()
    manifest_hash = hashlib.sha256((dataset / "manifest.csv").read_bytes()).hexdigest()
    if selection["split"] != "val" or selection["checkpoint_sha256"] != checkpoint_hash:
        raise ValueError("Expected a validation threshold for this Keras checkpoint")
    if selection["dataset_manifest_sha256"] != manifest_hash:
        raise ValueError("The selected threshold belongs to a different dataset")
    threshold = float(selection["decision_threshold"])
    if not 0 <= threshold <= 1:
        raise ValueError("Expected a decision threshold between 0 and 1")

    frames, labels = load_split(dataset, "test")
    actual = labels.ravel() == CLASS_LABELS["blocked"]
    keras = tf.keras.models.load_model(checkpoint, compile=False)
    reference = keras.predict(frames, batch_size=16, verbose=0).ravel().astype(np.float64)
    float_bytes = (run / "camera_health_float32.tflite").read_bytes()
    int8_bytes = (run / "camera_health_int8.tflite").read_bytes()
    models = {
        "keras": (checkpoint_bytes, reference),
        "float32": (float_bytes, tflite_scores(float_bytes, frames)),
        "int8": (int8_bytes, tflite_scores(int8_bytes, frames, int8=True)),
    }

    print(f"Test frames: {actual.size}")
    print(f"Blocked when score > {threshold:.8g}")
    results = {}
    for name, (model_bytes, scores) in models.items():
        if scores.shape != actual.shape or not np.all((0 <= scores) & (scores <= 1)):
            raise ValueError(f"Expected one score between 0 and 1 per test frame for {name}")

        predictions = scores > threshold
        differences = np.abs(scores - reference)
        metrics = classification_metrics(actual, predictions)
        results[name] = {
            "model_bytes": len(model_bytes),
            "sha256": hashlib.sha256(model_bytes).hexdigest(),
            "mean_absolute_score_error": float(differences.mean()),
            "max_absolute_score_error": float(differences.max()),
            "decisions_changed_vs_keras": int(np.count_nonzero(predictions != (reference > threshold))),
            **metrics,
        }
        print(
            f"{name}: {len(model_bytes):,} bytes, accuracy {metrics['accuracy']:.1%}, "
            f"false alarms {metrics['false_alarms']}, missed {metrics['missed_blockages']}, "
            f"changed vs Keras {results[name]['decisions_changed_vs_keras']}, "
            f"max score error {differences.max():.6g}"
        )

    report = {
        "split": "test",
        "images": int(actual.size),
        "class_order": ["clear", "blocked"],
        "decision_threshold": threshold,
        "dataset_manifest_sha256": manifest_hash,
        "models": results,
    }
    output = run / "tflite-comparison.json"
    output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Saved {output}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=Path("build/camera-health"))
    parser.add_argument("--run", type=Path, default=Path("build/camera-health-cnn"))
    args = parser.parse_args()
    try:
        compare(args.data, args.run)
    except (OSError, KeyError, ValueError) as error:
        parser.exit(1, f"Comparison failed: {error}\n")
