"""Select a camera-health decision threshold using the validation split."""

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
import tensorflow as tf

from camera_health_data import CLASS_LABELS, load_split
from evaluate_camera_health import classification_metrics


def select_threshold(actual, scores):
    blocked_count = np.count_nonzero(actual)
    clear_count = actual.size - blocked_count

    def rank(threshold):
        predicted = scores > threshold
        caught = np.count_nonzero(actual & predicted)
        true_clear = np.count_nonzero(~actual & ~predicted)
        # This ranks balanced accuracy exactly, with a tie favoring fewer misses.
        return true_clear * blocked_count + caught * clear_count, caught

    distinct = np.unique(scores)
    midpoints = (distinct[:-1] + distinct[1:]) / 2
    candidates = np.r_[0.0, midpoints, 1.0]
    return float(max(candidates, key=rank))


def calibrate(dataset, run):
    training = json.loads((run / "training.json").read_text(encoding="utf-8"))
    manifest = dataset / "manifest.csv"
    expected = training.get("dataset_manifest_sha256")
    if expected is not None:
        if not manifest.is_file() or hashlib.sha256(manifest.read_bytes()).hexdigest() != expected:
            raise ValueError("Dataset manifest differs from the training run")

    model_path = run / "camera_health.keras"
    model = tf.keras.models.load_model(model_path, compile=False)
    images, labels = load_split(dataset, "val")
    scores = model.predict(images, batch_size=16, verbose=0).ravel().astype(np.float64)
    actual = labels.ravel() == CLASS_LABELS["blocked"]

    if scores.shape != actual.shape or not np.all((0 <= scores) & (scores <= 1)):
        raise ValueError("Expected one score between 0 and 1 per validation image")

    original = float(training["decision_threshold"])
    selected = select_threshold(actual, scores)
    report = {
        "split": "val",
        "decision_threshold": selected,
        "decision_rule": "blocked when score > threshold",
        "selection_metric": "balanced accuracy, ties favor fewer missed blockages",
        "checkpoint_sha256": hashlib.sha256(model_path.read_bytes()).hexdigest(),
        "dataset_manifest_sha256": expected,
        "original_threshold": original,
        "original": classification_metrics(actual, scores > original),
        "selected": classification_metrics(actual, scores > selected),
    }
    output = run / "threshold.json"
    output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    print(f"Validation images: {actual.size}")
    for name, threshold in (("original", original), ("selected", selected)):
        result = report[name]
        print(
            f"{name} threshold {threshold:.6f}: "
            f"clear recall {result['clear_recall']:.1%}, "
            f"blocked recall {result['blocked_recall']:.1%}, "
            f"false alarms {result['false_alarms']}, missed {result['missed_blockages']}"
        )
    print(f"Saved {output}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=Path("build/camera-health"))
    parser.add_argument("--run", type=Path, default=Path("build/camera-health-cnn"))
    args = parser.parse_args()
    try:
        calibrate(args.data, args.run)
    except (OSError, KeyError, ValueError) as error:
        parser.exit(1, f"Threshold selection failed: {error}\n")
