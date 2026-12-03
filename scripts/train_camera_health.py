"""Train the camera-health CNN on the training and validation recordings."""

import argparse
import hashlib
import json
import platform
import tempfile
from pathlib import Path

import numpy as np
import tensorflow as tf
from PIL import __version__ as pillow_version

from camera_health_data import CLASS_LABELS, INPUT_SHAPE, load_split
from camera_health_model import build_model


SEED = 42
BATCH_SIZE = 16
LEARNING_RATE = 0.001
PATIENCE = 6
THRESHOLD = 0.5


def train(dataset, output, epochs):
    if output.exists():
        raise FileExistsError(f"Choose a new training output directory: {output}")

    tf.keras.utils.set_random_seed(SEED)
    tf.config.experimental.enable_op_determinism()

    train_images, train_labels = load_split(dataset, "train")
    val_images, val_labels = load_split(dataset, "val")

    model = build_model()
    model.compile(
        optimizer=tf.keras.optimizers.Adam(learning_rate=LEARNING_RATE),
        loss=tf.keras.losses.BinaryCrossentropy(),
        metrics=[
            tf.keras.metrics.BinaryAccuracy(name="accuracy", threshold=THRESHOLD)
        ],
    )

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temporary:
        run = Path(temporary) / "run"
        run.mkdir()
        model_path = run / "camera_health.keras"

        history = model.fit(
            train_images,
            train_labels,
            validation_data=(val_images, val_labels),
            epochs=epochs,
            batch_size=BATCH_SIZE,
            shuffle=True,
            verbose=2,
            callbacks=[
                tf.keras.callbacks.ModelCheckpoint(
                    str(model_path),
                    monitor="val_loss",
                    mode="min",
                    save_best_only=True,
                ),
                tf.keras.callbacks.EarlyStopping(
                    monitor="val_loss", mode="min", patience=PATIENCE,
                ),
            ],
        ).history

        val_losses = np.asarray(history["val_loss"])
        if not np.isfinite(val_losses).all():
            raise ValueError("Training produced a non-finite validation loss")

        best = int(np.argmin(val_losses))
        manifest = dataset / "manifest.csv"
        report = {
            "seed": SEED,
            "batch_size": BATCH_SIZE,
            "learning_rate": LEARNING_RATE,
            "max_epochs": epochs,
            "early_stopping_patience": PATIENCE,
            "best_epoch": best + 1,
            "val_loss": float(val_losses[best]),
            "val_accuracy": float(history["val_accuracy"][best]),
            "val_always_clear_accuracy": float(
                np.mean(val_labels == CLASS_LABELS["clear"])
            ),
            "decision_threshold": THRESHOLD,
            "decision_rule": "blocked when score > threshold",
            "labels": CLASS_LABELS,
            "input_shape_hwc": INPUT_SHAPE,
            "preprocessing": "grayscale; integer floor nearest-neighbor; float32 / 255",
            "parameter_count": model.count_params(),
            "model_bytes": model_path.stat().st_size,
            "dataset_manifest_sha256": (
                hashlib.sha256(manifest.read_bytes()).hexdigest()
                if manifest.is_file() else None
            ),
            "versions": {
                "python": platform.python_version(),
                "tensorflow": tf.__version__,
                "numpy": np.__version__,
                "pillow": pillow_version,
            },
            "history": history,
        }
        (run / "training.json").write_text(
            json.dumps(report, indent=2) + "\n", encoding="utf-8"
        )
        run.rename(output)

    print(f"Best epoch: {report['best_epoch']}")
    print(f"Validation loss: {report['val_loss']:.4f}")
    print(f"Validation accuracy: {report['val_accuracy']:.1%}")
    print(f"Always-clear baseline: {report['val_always_clear_accuracy']:.1%}")
    print(f"Saved model: {output / 'camera_health.keras'} ({report['model_bytes']:,} bytes)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=Path("build/camera-health"))
    parser.add_argument("--out", type=Path, default=Path("build/camera-health-cnn"))
    parser.add_argument("--epochs", type=int, default=30)
    args = parser.parse_args()

    if args.epochs < 1:
        parser.error("--epochs must be positive")
    if args.out.exists():
        parser.error(f"choose a new training output directory: {args.out}")

    train(args.data, args.out, args.epochs)
