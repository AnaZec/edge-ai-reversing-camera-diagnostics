"""Evaluate the frozen camera-health checkpoint on the held-out test split."""

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
import tensorflow as tf

from camera_health_data import CLASS_LABELS, load_split


def classification_metrics(actual_blocked, predicted_blocked):
    true_clear = int(np.count_nonzero(~actual_blocked & ~predicted_blocked))
    false_alarms = int(np.count_nonzero(~actual_blocked & predicted_blocked))
    missed_blockages = int(np.count_nonzero(actual_blocked & ~predicted_blocked))
    true_blocked = int(np.count_nonzero(actual_blocked & predicted_blocked))

    return {
        "accuracy": (true_clear + true_blocked) / actual_blocked.size,
        "clear_recall": true_clear / (true_clear + false_alarms),
        "blocked_recall": true_blocked / (true_blocked + missed_blockages),
        "false_alarms": false_alarms,
        "missed_blockages": missed_blockages,
        "confusion_matrix": [[true_clear, false_alarms], [missed_blockages, true_blocked]],
    }


def evaluate(dataset, run, use_selected_threshold=False):
    training = json.loads((run / "training.json").read_text(encoding="utf-8"))
    manifest = dataset / "manifest.csv"
    manifest_hash = hashlib.sha256(manifest.read_bytes()).hexdigest() if manifest.is_file() else None
    expected = training.get("dataset_manifest_sha256")
    if expected is not None and expected != manifest_hash:
        raise ValueError("Dataset manifest differs from the training run")

    model_path = run / "camera_health.keras"
    checkpoint_hash = hashlib.sha256(model_path.read_bytes()).hexdigest()
    threshold = training["decision_threshold"]
    if use_selected_threshold:
        selection = json.loads((run / "threshold.json").read_text(encoding="utf-8"))
        if selection["split"] != "val":
            raise ValueError("Expected a threshold selected on the validation split")
        if selection["checkpoint_sha256"] != checkpoint_hash:
            raise ValueError("The selected threshold belongs to a different checkpoint")
        if selection["dataset_manifest_sha256"] != expected:
            raise ValueError("The selected threshold belongs to a different dataset")
        threshold = selection["decision_threshold"]

    threshold = float(threshold)
    if not 0 <= threshold <= 1:
        raise ValueError("Expected a decision threshold between 0 and 1")

    model = tf.keras.models.load_model(model_path, compile=False)
    images, labels = load_split(dataset, "test")
    scores = model.predict(images, batch_size=16, verbose=0).ravel().astype(np.float64)
    actual_blocked = labels.ravel() == CLASS_LABELS["blocked"]

    if scores.shape != actual_blocked.shape or not np.isfinite(scores).all():
        raise ValueError("Expected one finite score per test image")

    cnn = classification_metrics(actual_blocked, scores > threshold)
    baseline = classification_metrics(actual_blocked, np.zeros_like(actual_blocked))
    report = {
        "split": "test",
        "images": int(actual_blocked.size),
        "class_order": ["clear", "blocked"],
        "decision_threshold": threshold,
        "decision_rule": "blocked when score > threshold",
        "model_bytes": model_path.stat().st_size,
        "checkpoint_sha256": checkpoint_hash,
        "dataset_manifest_sha256": manifest_hash,
        "always_clear": baseline,
        "cnn": cnn,
    }

    output = run / ("test-selected.json" if use_selected_threshold else "test.json")
    output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    print(f"Held-out test images: {report['images']}")
    print(f"Decision threshold: score > {threshold:g}")
    print(f"Always-clear accuracy: {baseline['accuracy']:.1%}")
    print(f"CNN test accuracy: {cnn['accuracy']:.1%}")
    print(f"Clear recall: {cnn['clear_recall']:.1%}")
    print(f"Blocked recall: {cnn['blocked_recall']:.1%}")
    print(f"False alarms: {cnn['false_alarms']}")
    print(f"Missed blockages: {cnn['missed_blockages']}")
    print(f"Confusion matrix (rows actual, columns predicted): {cnn['confusion_matrix']}")
    print(f"Saved results: {output}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=Path("build/camera-health"))
    parser.add_argument("--run", type=Path, default=Path("build/camera-health-cnn"))
    parser.add_argument(
        "--use-selected-threshold",
        action="store_true",
        help="use the validation cutoff saved in threshold.json",
    )
    args = parser.parse_args()

    try:
        evaluate(args.data, args.run, args.use_selected_threshold)
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, f"Evaluation failed: {error}\n")
