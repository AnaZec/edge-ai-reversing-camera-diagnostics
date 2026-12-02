"""Prepare paired clear and simulated-blockage images from Udacity recordings."""

import argparse
import csv
import hashlib
import math
import random
import re
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageOps


SPLITS = ("train", "val", "test")
RECORDING_FIELDS = ("split", "recording_id", "drive_dir", "source")
MANIFEST_FIELDS = (
    "path", "split", "label", "recording_id", "original_frame", "original_sha256",
    "source", "obstruction", "central_coverage", "mask_seed",
)


def center_frames(drive):
    """Read the first CSV column and find the images in the local IMG folder."""
    paths = []
    missing = 0
    with (drive / "driving_log.csv").open(encoding="utf-8-sig", newline="") as file:
        for row in csv.reader(file):
            if not row or not row[0].strip():
                continue
            value = row[0].strip()
            if value.lower() in {"center", "centercam", "center_camera"}:
                continue
            name = value.replace("\\", "/").rsplit("/", 1)[-1]
            path = drive / "IMG" / name
            if path.is_file():
                paths.append(path)
            else:
                missing += 1
    if missing:
        print(f"{drive}: skipped {missing} center images missing from IMG/", file=sys.stderr)
    if not paths:
        raise ValueError(f"{drive}: no center images found beside driving_log.csv in IMG/")
    return list(dict.fromkeys(paths))


def sample(paths, limit):
    count = min(len(paths), limit)
    if count == 1:
        return paths[:1]
    return [paths[i * (len(paths) - 1) // (count - 1)] for i in range(count)]


def load_clear(path):
    with Image.open(path) as image:
        clear = ImageOps.exif_transpose(image).convert("L")
    if min(clear.size) < 16:
        raise ValueError(f"image must be at least 16 pixels in both dimensions: {path}")
    return clear


def simulate_blockage(clear, seed):
    rng = random.Random(seed)
    width, height = clear.size
    center = (width // 4, height // 4, 3 * width // 4, 3 * height // 4)
    center_area = (center[2] - center[0]) * (center[3] - center[1])

    for _ in range(50):
        cx = width * rng.uniform(0.39, 0.61)
        cy = height * rng.uniform(0.39, 0.61)
        rx = width * rng.uniform(0.23, 0.52)
        ry = height * rng.uniform(0.23, 0.52)
        points = []
        for i in range(20):
            theta = 2 * math.pi * i / 20
            radius = rng.uniform(0.65, 1.25)
            points.append((
                round(cx + math.cos(theta) * rx * radius),
                round(cy + math.sin(theta) * ry * radius),
            ))
        mask = Image.new("L", clear.size)
        ImageDraw.Draw(mask).polygon(points, fill=255)
        mask = mask.filter(ImageFilter.GaussianBlur(min(width, height) * 0.012))
        coverage = sum(mask.crop(center).histogram()[230:]) / center_area
        if coverage >= 0.5:
            break
    else:
        raise ValueError("could not generate a mask covering half the central region")

    gray = rng.randint(32, 175)
    texture = Image.new("L", (20, 12))
    texture.putdata([max(0, min(255, gray + rng.randint(-45, 45))) for _ in range(240)])
    texture = texture.resize(clear.size, Image.Resampling.BILINEAR)
    return Image.composite(texture, clear, mask), coverage


def read_recordings(source_csv):
    with source_csv.open(encoding="utf-8-sig", newline="") as file:
        reader = csv.DictReader(file)
        if not set(RECORDING_FIELDS).issubset(reader.fieldnames or ()):
            raise ValueError(f"{source_csv}: expected columns {', '.join(RECORDING_FIELDS)}")
        recordings = []
        seen_ids = set()
        seen_folders = set()
        for row in reader:
            record = {key: (row.get(key) or "").strip() for key in RECORDING_FIELDS}
            split, uid, folder, source = (record[key] for key in RECORDING_FIELDS)
            if split not in SPLITS or not re.fullmatch(r"[A-Za-z0-9_-]+", uid):
                raise ValueError(f"{source_csv}:{reader.line_num}: invalid split or recording ID")
            if not folder or not source:
                raise ValueError(f"{source_csv}:{reader.line_num}: drive_dir and source are required")
            drive = (source_csv.parent / Path(folder).expanduser()).resolve()
            if uid in seen_ids or drive in seen_folders:
                raise ValueError(f"recording listed more than once: {uid} ({drive})")
            seen_ids.add(uid)
            seen_folders.add(drive)
            recordings.append((split, uid, drive, source))
    if {row[0] for row in recordings} != set(SPLITS):
        raise ValueError("assign at least one separate recording to each of train, val and test")
    return recordings


def image_hash(image):
    digest = hashlib.sha256(f"{image.width}x{image.height}:".encode())
    digest.update(image.tobytes())
    return digest.hexdigest()


def build_dataset(recordings, output, limit, seed):
    rng = random.Random(seed)
    hashes = {}
    counts = {split: 0 for split in SPLITS}

    with tempfile.TemporaryDirectory(prefix=".camera-health-", dir=output.parent) as temp:
        stage = Path(temp) / "dataset"
        for split in SPLITS:
            for label in ("clear", "blocked"):
                (stage / split / label).mkdir(parents=True)

        with (stage / "manifest.csv").open("w", encoding="utf-8", newline="") as file:
            writer = csv.DictWriter(file, fieldnames=MANIFEST_FIELDS)
            writer.writeheader()
            for split, uid, drive, source in recordings:
                for frame_index, path in enumerate(sample(center_frames(drive), limit)):
                    clear = load_clear(path)
                    digest = image_hash(clear)
                    previous_split, previous_path = hashes.setdefault(digest, (split, path))
                    if previous_split != split:
                        raise ValueError(
                            f"identical original image in {previous_split} and {split}: "
                            f"{previous_path} and {path}"
                        )

                    mask_seed = rng.getrandbits(64)
                    blocked, coverage = simulate_blockage(clear, mask_seed)
                    name = f"{uid}_{frame_index:05d}.png"
                    for label, image in (("clear", clear), ("blocked", blocked)):
                        relative = Path(split) / label / name
                        image.save(stage / relative)
                        writer.writerow({
                            "path": relative.as_posix(),
                            "split": split,
                            "label": label,
                            "recording_id": uid,
                            "original_frame": path.name,
                            "original_sha256": digest,
                            "source": source,
                            "obstruction": "simulated" if label == "blocked" else "none",
                            "central_coverage": f"{coverage:.4f}" if label == "blocked" else "",
                            "mask_seed": mask_seed if label == "blocked" else "",
                        })
                    counts[split] += 1
        with (stage / "recordings.csv").open("w", encoding="utf-8", newline="") as file:
            writer = csv.writer(file)
            writer.writerow(RECORDING_FIELDS)
            writer.writerows(recordings)
        stage.rename(output)
    for split, count in counts.items():
        print(f"{split}: {count} clear + {count} blocked")


def make_preview(drive, output, seed):
    paths = sample(center_frames(drive), 4)
    rng = random.Random(seed)
    sheet = Image.new("L", (660, 28 + 180 * len(paths)), 25)
    draw = ImageDraw.Draw(sheet)
    draw.text((10, 8), "Original candidate", fill=255)
    draw.text((340, 8), "Simulated blockage", fill=255)

    for index, path in enumerate(paths):
        clear = load_clear(path)
        blocked, coverage = simulate_blockage(clear, rng.getrandbits(64))
        y = 28 + index * 180
        for x, image in ((10, clear), (340, blocked)):
            image.thumbnail((310, 155))
            sheet.paste(image, (x, y))
        draw.text((10, y + 158), path.name, fill=255)
        draw.text((340, y + 158), f"Central coverage: {coverage:.0%}", fill=255)

    with output.open("xb") as file:
        sheet.save(file, format="PNG")
    print(f"Preview written to {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--preview", type=Path, metavar="DRIVE_DIR")
    mode.add_argument("--recordings", type=Path, metavar="CSV")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--per-recording", type=int, default=100)
    parser.add_argument("--seed", type=int, default=42)
    args = parser.parse_args()

    if args.per_recording < 1:
        parser.error("--per-recording must be positive")
    output = args.out.expanduser().resolve()
    if output.exists():
        parser.error(f"choose a new output path: {output}")

    try:
        output.parent.mkdir(parents=True, exist_ok=True)
        if args.preview:
            make_preview(args.preview.expanduser().resolve(), output, args.seed)
        else:
            recordings = read_recordings(args.recordings.expanduser().resolve())
            build_dataset(recordings, output, args.per_recording, args.seed)
    except (OSError, ValueError, csv.Error) as error:
        parser.exit(1, f"Dataset preparation failed: {error}\n")


if __name__ == "__main__":
    main()
