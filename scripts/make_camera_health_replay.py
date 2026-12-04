"""Generate the 320x160 grayscale replay for the Buildroot lab image."""

from pathlib import Path

import numpy as np

from camera_health_data import load_image


def main():
    build_dir = Path(__file__).resolve().parents[1] / "build"
    dataset = build_dir / "camera-health" / "val"
    output = build_dir / "issue21-replay.gray"

    frames = []
    for label in ("clear", "blocked", "clear"):
        image = load_image(dataset / label / "make_00000.png")
        pixels = np.rint(image[:, :, 0] * 255).astype(np.uint8)
        frame = pixels.repeat(2, axis=0).repeat(2, axis=1)
        for tick in range(12):
            # The model samples even coordinates. Vary an unsampled pixel.
            frame[-1, -1] = tick
            frames.append(frame.tobytes())

    output.write_bytes(b"".join(frames))
    print(f"{output}: {len(frames)} frames, 320x160, {output.stat().st_size} bytes")


if __name__ == "__main__":
    main()
