"""Plot CNN training loss and validation predictions."""

import argparse
import hashlib
import json
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.ticker import MaxNLocator
import numpy as np
import tensorflow as tf

from camera_health_data import load_split


DEFAULT_RUN = Path("build/camera-health-cnn")
DEFAULT_DATA = Path("build/camera-health")


def read_report(path):
    if path.is_dir():
        path = path / "training.json"

    report = json.loads(path.read_text(encoding="utf-8"))
    history = report["history"]
    count = len(history["loss"])

    if count == 0 or len(history["val_loss"]) != count:
        raise ValueError(f"Inconsistent loss history in {path}")
    if not 1 <= report["best_epoch"] <= count:
        raise ValueError(f"Invalid best epoch in {path}")

    return path, report


def plot_loss(reports, output):
    fig, ax = plt.subplots(figsize=(10, 6))

    for index, (path, report) in enumerate(reports):
        history = report["history"]
        epochs = range(1, len(history["loss"]) + 1)
        prefix = ""
        style = {}

        if len(reports) > 1:
            prefix = f"{path.parent.name} "
            style = {"color": f"C{index % 10}"}

        ax.plot(
            epochs, history["loss"], marker="o",
            label=f"{prefix}Training loss", **style,
        )
        validation_line, = ax.plot(
            epochs, history["val_loss"], marker="o",
            linestyle="--" if style else "-",
            label=f"{prefix}Validation loss", **style,
        )

        selected = report["best_epoch"]
        ax.scatter(
            selected, history["val_loss"][selected - 1], s=90,
            facecolors="none", edgecolors=validation_line.get_color(),
            zorder=3, label="Saved checkpoint" if index == 0 else None,
        )

    ax.set(
        xlabel="Epoch",
        ylabel="Binary cross-entropy",
        title="Training and Validation Loss",
    )
    ax.xaxis.set_major_locator(MaxNLocator(integer=True))
    ax.legend()
    ax.grid(True, alpha=0.3)
    fig.tight_layout()
    output.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(output, dpi=150)
    plt.close(fig)
    print(f"Saved {output}")


def plot_predictions(run, images, labels, threshold):
    model = tf.keras.models.load_model(run / "camera_health.keras", compile=False)
    scores = model.predict(images, batch_size=16, verbose=0).ravel()
    labels = labels.ravel()
    indices = np.arange(1, len(labels) + 1)

    if scores.shape != labels.shape or not np.isfinite(scores).all():
        raise ValueError(f"Expected one finite score per validation image in {run}")

    fig, ax = plt.subplots(figsize=(12, 6))
    ax.step(
        indices, labels, where="mid",
        label="Ground truth (clear = 0, blocked = 1)",
    )
    ax.plot(indices, scores, ".", markersize=4, label="Predicted blockage score")
    ax.axhline(
        threshold, color="0.4", linestyle="--",
        label=f"Decision threshold ({threshold:g})",
    )
    ax.set(
        xlabel="Validation image (grouped by class)",
        ylabel="Blockage score",
        title="Predicted Blockage Score vs Ground Truth",
        ylim=(-0.05, 1.05),
    )
    ax.xaxis.set_major_locator(MaxNLocator(integer=True))
    ax.legend()
    ax.grid(True, alpha=0.3)
    fig.tight_layout()

    output = run / "predicted_vs_true_blockage.png"
    fig.savefig(output, dpi=150)
    plt.close(fig)
    print(f"Saved {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", nargs="*", type=Path)
    parser.add_argument("--data", type=Path, default=DEFAULT_DATA)
    parser.add_argument("--out", type=Path, help="Output PNG for the loss plot")
    args = parser.parse_args()

    try:
        reports = [read_report(path) for path in args.runs or [DEFAULT_RUN]]
        manifest = args.data / "manifest.csv"
        manifest_hash = (
            hashlib.sha256(manifest.read_bytes()).hexdigest()
            if manifest.is_file() else None
        )

        for path, report in reports:
            expected = report.get("dataset_manifest_sha256")
            if expected is not None and expected != manifest_hash:
                raise ValueError(f"Dataset manifest differs from the run in {path.parent}")

        images, labels = load_split(args.data, "val")
        output = args.out
        if output is None:
            output = (
                reports[0][0].parent / "training_validation_loss.png"
                if len(reports) == 1 else Path("build/training-comparison.png")
            )

        plot_loss(reports, output)
        for path, report in reports:
            plot_predictions(path.parent, images, labels, report["decision_threshold"])

    except (OSError, KeyError, ValueError) as error:
        parser.exit(1, f"Cannot plot training results: {error}\n")


if __name__ == "__main__":
    main()