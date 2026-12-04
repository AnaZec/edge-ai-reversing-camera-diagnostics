# Camera-health inference on Buildroot

Issue #15 integrated TensorFlow Lite and the float32 camera-health model into
the Raspberry Pi 3B image. The installed C++ test ran one Make validation
frame on the Pi and printed `blocked_score=0.265235275`. The same frame
scored `0.26523528` in the laptop TFLite test. [Model export and quantization](camera-health-quantization.md)

## Build and deployment inputs

| Input | Role |
|---|---|
| Buildroot 2026.08.2 | Supplies the AArch64 glibc toolchain, target filesystem, and TensorFlow Lite 2.11.0 package. |
| `buildroot/rpi3b_defconfig` | Records the board settings and package selections. |
| `buildroot/external/` | Registers the `camera-health-smoke` package and its `tensorflow-lite` build dependency. |
| `tools/camera-health-smoke/` | Builds the one-frame C++ test with the TensorFlow Lite C API. |
| `models/camera_health_float32.tflite` | Supplies the 8,332-byte float32 model selected in Issue #14. |

Enable `BR2_PACKAGE_TENSORFLOW_LITE=y` and
`BR2_PACKAGE_CAMERA_HEALTH_SMOKE=y` in the saved defconfig. Buildroot
installs the runtime in `/usr/lib/`, the executable in
`/usr/bin/camera_health_smoke`, and the model in
`/usr/share/camera-health/camera_health_float32.tflite`.

## Rebuild the image

Prepare the pinned Buildroot tree and its board-specific inputs using the
project's Raspberry Pi setup. Then run from the repository root on Ubuntu.
[Raspberry Pi Buildroot setup](buildroot-rpi3b.md)

```sh
project_dir="$PWD"
buildroot_dir="$HOME/embedded-lab/buildroot-2026.08.2"

make -C "$buildroot_dir" \
  BR2_EXTERNAL="$project_dir/buildroot/external" \
  BR2_DEFCONFIG="$project_dir/buildroot/rpi3b_defconfig" defconfig &&
make -C "$buildroot_dir"
```

Flash `output/images/sdcard.img` to the identified microSD card using the
board setup procedure. The verified run read back the image bytes before
booting the Pi. On the laptop, `file` reported the runtime as an AArch64
shared object and the test as an AArch64 executable.

## Repeat the one-frame test

The test reads a single contiguous little-endian float32 tensor of shape
`[1, 80, 160, 1]`. Produce it on Ubuntu with the same image loader used in
training. It converts the frame to grayscale, resizes to 160 × 80, and
normalizes the pixel values by 255.

```sh
PYTHONPATH=scripts build/camera-health-venv/bin/python - <<'PY'
from pathlib import Path
from camera_health_data import load_image

frame = Path("build/camera-health/val/clear/make_00000.png")
output = Path("build/make_00000.f32")
load_image(frame).astype("<f4").tofile(output)
print(f"{output}: {output.stat().st_size} bytes")
PY
```

The expected file size is 51,200 bytes. Boot the Pi with Ethernet connected.
Use the Pi's current address and the SSH host-key alias for that installation.
The verified run used `192.168.1.7` and `rpi3b-issue15`.

```sh
ssh -T -o ConnectTimeout=5 -o HostKeyAlias=rpi3b-issue15 \
  -o IdentitiesOnly=yes -i ~/.ssh/id_ed25519 root@192.168.1.7 \
  'cat > /tmp/make_00000.f32 &&
   /usr/bin/camera_health_smoke \
     /usr/share/camera-health/camera_health_float32.tflite \
     /tmp/make_00000.f32' \
  < build/make_00000.f32
```

The Pi used the runtime, program, and model from the image. SSH supplied
the input tensor and returned the score. This verifies model loading,
tensor allocation, and inference for one known frame on the target.
