# C++ camera-health preprocessing and inference

Issue #16 implements `Inference::predict` for the float32 camera-health
model. The Raspberry Pi 3B processed one clear and one synthetically
blocked Make frame using the TensorFlow Lite runtime installed in
Issue #15. Both scores matched desktop TensorFlow Lite within the absolute
tolerance of `1e-6`. [Buildroot deployment](camera-health-buildroot.md)

## Frame and tensor contract

`CameraHealthInference` takes a `Frame` with one grayscale byte per pixel
in row-major order. `camera_health::preprocess` checks that width and height
are positive and that the buffer contains exactly `width × height` bytes.
It produces a float32 tensor with shape `[1, 80, 160, 1]`.

For each output pixel `(x, y)`, the preprocessor selects source coordinates
`(x * source_width / 160, y * source_height / 80)` using integer division.
It divides the selected byte by `255.0f`. This matches the resize and
normalization in `scripts/camera_health_data.py`.

The backend loads the model and allocates the interpreter tensors once.
Each call fills a reusable input buffer, copies it into TensorFlow Lite,
invokes inference, and decodes the float32 `[1, 1]` output as a blockage
score. `predict` returns `Prediction` for a finite score in `[0, 1]` and
`InferenceError` for model loading, tensor, frame, or runtime failures.

## Verification results

Both test inputs are named `make_00000.png`, one in `val/clear/` and the
other in `val/blocked/`. The desktop used the Python preprocessing loader.
The Pi received the same grayscale pixels at their original dimensions and
performed resize and normalization in C++.

| Input | Desktop score | Pi score | Reported absolute difference |
|---|---:|---:|---:|
| Clear | `0.265235275` | `0.265235275` | `3.01e-11` |
| Blocked | `0.323544681` | `0.323544681` | `7.22e-11` |

The comparison uses the printed Pi score and the desktop tensor value.
Both results pass `abs(desktop_score - pi_score) <= 1e-6`. Missing model
and truncated frame checks on the Pi both returned exit status `1` with
their expected error messages. A local mock also exercised the runtime
invocation failure path.

## Repeat the checks

Run from the repository root. Start with the native preprocessing unit test.

```sh
cmake -S . -B build &&
cmake --build build --target camera_health_preprocessing_test &&
ctest --test-dir build -R '^camera_health_preprocessing_test$' --output-on-failure
```

Use the Buildroot toolchain to build the on-target test executable.

```sh
cmake -S . -B build/camera-health-inference-arm64 \
  -DEDGE_AI_ENABLE_TFLITE=ON \
  -DCMAKE_TOOLCHAIN_FILE="$HOME/embedded-lab/buildroot-2026.08.2/output/host/share/buildroot/toolchainfile.cmake" \
  -DCMAKE_SKIP_RPATH=ON &&
cmake --build build/camera-health-inference-arm64 --target camera_health_inference_check &&
file build/camera-health-inference-arm64/camera_health_inference_check
```

Boot the Issue #15 image on the Pi and use the Issue #13 Python environment
and prepared dataset on the laptop. The check uses the model under
`models/` on the laptop and the packaged copy under
`/usr/share/camera-health/` on the Pi.

```sh
build/camera-health-venv/bin/python scripts/check_camera_health_target.py
```

The script uses SSH to stage the executable and frame in a temporary target
directory. It compares desktop and target scores, checks both failure cases,
and cleans up the temporary directory. Use `--target`, `--host-key-alias`,
and `--identity` if the Pi connection settings differ from the verified run.
