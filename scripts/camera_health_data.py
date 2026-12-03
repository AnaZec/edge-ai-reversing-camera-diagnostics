from pathlib import Path
import argparse

import numpy as np
from PIL import Image

WIDTH = 160
HEIGHT = 80
INPUT_SHAPE = (HEIGHT, WIDTH, 1)
CLASS_LABELS = {"clear": 0, "blocked": 1}


def load_image(path):
    with Image.open(path) as image:
        pixels = np.asarray(image.convert("L"), dtype=np.uint8)

    height, width = pixels.shape
    rows = np.arange(HEIGHT) * height // HEIGHT
    columns = np.arange(WIDTH) * width // WIDTH
    resized = pixels[np.ix_(rows, columns)]
    return resized[..., np.newaxis].astype(np.float32) / np.float32(255.0)


def load_split(dataset, split):
    images, labels = [], []
    for class_name, label in CLASS_LABELS.items():
        folder = dataset / split / class_name
        files = sorted(folder.glob("*.png"))
        if not files:
            raise ValueError(f"No PNG images found in {folder}")
        for path in files:
            images.append(load_image(path))
            labels.append(label)

    return np.stack(images), np.asarray(labels, dtype=np.float32).reshape(-1, 1)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("dataset", type=Path)
    args = parser.parse_args()
    for split in ("train", "val"):
        images, labels = load_split(args.dataset, split)
        clear = np.count_nonzero(labels == CLASS_LABELS["clear"])
        blocked = np.count_nonzero(labels == CLASS_LABELS["blocked"])
        print(f"{split}: {images.shape}, {clear} clear + {blocked} blocked")
