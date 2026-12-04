"""Compare a Pi's C++ inference results with desktop TensorFlow Lite."""

import argparse
import math
import re
import shlex
import subprocess
from pathlib import Path

import numpy as np
import tensorflow as tf
from PIL import Image

from camera_health_data import load_image


SCORE_TOLERANCE = 1e-6
TARGET_MODEL = "/usr/share/camera-health/camera_health_float32.tflite"


def remote(ssh, command, data=b"", *, expected_status=0):
    result = subprocess.run([*ssh, command], input=data, capture_output=True)
    stdout = result.stdout.decode(errors="replace").strip()
    stderr = result.stderr.decode(errors="replace").strip()
    if result.returncode != expected_status:
        raise RuntimeError(
            f"Expected remote exit {expected_status}, got {result.returncode}\n{stdout}\n{stderr}"
        )
    return stdout, stderr


def check(args):
    interpreter = tf.lite.Interpreter(model_path=str(args.model))
    interpreter.allocate_tensors()
    input_index = interpreter.get_input_details()[0]["index"]
    output_index = interpreter.get_output_details()[0]["index"]
    executable = args.binary.read_bytes()

    ssh = [
        "ssh", "-T", "-o", "ConnectTimeout=5", "-o", "IdentitiesOnly=yes",
        "-o", f"HostKeyAlias={args.host_key_alias}", "-i", str(args.identity), "--", args.target,
    ]
    directory, _ = remote(ssh, "mktemp -d /tmp/camera-health-check.XXXXXX")
    if not re.fullmatch(r"/tmp/camera-health-check\.[A-Za-z0-9]{6}", directory):
        raise RuntimeError(f"Unexpected target temporary directory: {directory!r}")

    target_binary = shlex.quote(f"{directory}/inference_check")
    target_frame = shlex.quote(f"{directory}/frame.gray")
    try:
        remote(ssh, f"cat > {target_binary} && chmod 700 {target_binary}", executable)
        print(f"Score tolerance: {SCORE_TOLERANCE:g} absolute")
        for label in ("clear", "blocked"):
            path = args.data / "val" / label / "make_00000.png"
            with Image.open(path) as image:
                gray = image.convert("L")
                pixels = gray.tobytes()
                width, height = gray.size

            interpreter.set_tensor(input_index, load_image(path)[np.newaxis, ...])
            interpreter.invoke()
            desktop_score = interpreter.get_tensor(output_index).item()

            command = (
                f"cat > {target_frame} && "
                f"{target_binary} {TARGET_MODEL} {width} {height} {target_frame}"
            )
            stdout, _ = remote(ssh, command, pixels)
            score_line = next(
                (line for line in stdout.splitlines() if line.startswith("blocked_score=")), None
            )
            if score_line is None:
                raise RuntimeError(f"No blockage score returned for {path}")
            target_score = float(score_line.split("=", 1)[1])
            error = abs(desktop_score - target_score)
            print(f"{label}: desktop={desktop_score:.9g} pi={target_score:.9g} abs_error={error:.3g}")
            if not math.isclose(desktop_score, target_score, rel_tol=0, abs_tol=SCORE_TOLERANCE):
                raise RuntimeError(f"Score mismatch for {path}")

        missing_model = shlex.quote(f"{directory}/missing.tflite")
        _, stderr = remote(
            ssh, f"cat > {target_frame} && {target_binary} {missing_model} 1 1 {target_frame}",
            b"\x00",
            expected_status=1,
        )
        if "could not load TFLite model" not in stderr:
            raise RuntimeError(f"Unexpected missing-model error: {stderr}")
        print("Missing model: returned exit status 1")

        _, stderr = remote(
            ssh, f"cat > {target_frame} && {target_binary} {TARGET_MODEL} 2 2 {target_frame}",
            b"\x00\x00\x00", expected_status=1,
        )
        if "Expected exactly 4 grayscale bytes" not in stderr:
            raise RuntimeError(f"Unexpected truncated-frame error: {stderr}")
        print("Truncated frame: returned exit status 1")
    finally:
        subprocess.run(
            [*ssh, f"rm -f {target_binary} {target_frame} && rmdir {shlex.quote(directory)}"],
            input=b"", capture_output=True,
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", default="root@192.168.1.7")
    parser.add_argument("--host-key-alias", default="rpi3b-issue15")
    parser.add_argument("--identity", type=Path, default=Path.home() / ".ssh/id_ed25519")
    parser.add_argument("--data", type=Path, default=Path("build/camera-health"))
    parser.add_argument("--model", type=Path, default=Path("models/camera_health_float32.tflite"))
    parser.add_argument(
        "--binary", type=Path,
        default=Path("build/camera-health-inference-arm64/camera_health_inference_check"),
    )
    try:
        check(parser.parse_args())
    except (OSError, RuntimeError, ValueError) as error:
        parser.exit(1, f"Target check failed: {error}\n")
