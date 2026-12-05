# Reversing Camera Diagnostics with Edge AI

**Repository** `edge-ai-reversing-camera-diagnostics`

A reversing camera can keep delivering frames even when an obstruction hides the view. This Raspberry Pi 3B prototype detects that condition and publishes camera health over CAN so a vehicle controller can act on it.

A custom AArch64 Buildroot image boots the Pi and starts the C++17 monitor automatically. A reverse-gear message triggers on-device TensorFlow Lite inference. The diagnostic state machine confirms blockage across frames, tracks acquisition and inference faults, and publishes camera state and fault flags through SocketCAN.

- **Embedded Linux deployment.** Cross-compiled and packaged the application, TensorFlow Lite runtime, model, replay, and init service into a bootable image with the Pi 3B board configuration.
- **On-target validation.** The installed service passed **3/3 reboot trials**, **4/4 replay and fault-injection checks**, and **4/4 startup fault and recovery checks**.
- **Measured latency trade-off.** Shortening the CAN poll interval from 10 ms to 1 ms reduced median confirming-frame-to-CAN latency from **10.712 ms to 6.177 ms** on the Pi, with **2.475 percentage points** more process CPU usage.

The bench demo uses prerecorded camera frames and virtual CAN (`vcan0`). The [captured trace](#verified-raspberry-pi-demonstration) shows the installed monitor detecting an obstruction and clearing the fault when visibility returns.

- [Verified Raspberry Pi demonstration](#verified-raspberry-pi-demonstration)
- [System architecture](#system-architecture) and [CAN protocol](#can-protocol)
- [Build and deploy](#build-and-deploy)
- [Tests and benchmarks](#tests-and-benchmarks)
- [Scope and next steps](#scope-and-next-steps)

## Verified Raspberry Pi demonstration

The capture below comes from the installed monitor on the Buildroot image. It shows diagnostic frames on CAN ID `0x280`. Repeated status frames are omitted from the table.

| Pi timestamp (s) | CAN frame | What the monitor reported |
|---:|---|---|
| 1631.635863 | `280#000000` | Standby before reverse engagement |
| 1639.839400 | `280#010002` | Reverse engaged and checking started |
| 1640.244049 | `280#020002` | Clear on the first replay segment |
| 1641.245584 | `280#030102` | Blocked with the camera-blocked fault bit set |
| 1642.648828 | `280#020002` | Clear again with the fault bit cleared |
| 1643.145614 | `280#000001` | Standby after explicit reverse-off |
| 1643.448774 | `280#000000` | Standby after the last gear message expired |

### Run the demo on an existing image

Open two SSH sessions to the same Pi. Use the address and authorized key for your build. The [deployment checks](#4-boot-and-verify-the-pi) show an example connection.

Use the **first Pi session** to check the service and watch the diagnostic frames.

```sh
/etc/init.d/S95camera-health-monitor status
candump -L vcan0,280:7FF
```

When the listener shows `280#000000`, switch to the **second Pi session**. Send 34 reverse-on frames at 100 ms intervals to keep reverse active during replay, followed by an explicit reverse-off message.

```sh
cangen vcan0 -g 100 -I 180 -L 1 -D 01 -n 34 &&
cansend vcan0 '180#00'
```

The sender normally returns to its prompt silently. The listener shows the diagnostic transitions. Press **Ctrl+C** in the listener after the return to standby. Before repeating the demo, run `/etc/init.d/S95camera-health-monitor restart` on the Pi to reopen the finite replay from frame one.

## System architecture

The Pi sits between a simulated vehicle that sends gear updates and a diagnostic listener that reads camera status. The service reports **Blocked** when consecutive model predictions confirm an obstruction. It reports **Unavailable** when frames are missing or frozen, or when inference fails or times out. The listener can use the fault bits to identify the condition.

```mermaid
flowchart TD
    Gear["Vehicle simulator"] -->|"Reverse gear on 0x180"| Diag["C++ diagnostic state machine"]
    Diag -->|"Reverse engaged"| Replay["Packaged frame replay"]
    Replay -->|"320 × 160 grayscale"| Inference["Preprocessing and TFLite"]
    Inference -->|"Blockage score or error"| Diag
    Diag -->|"Camera state and faults on 0x280"| CAN["Diagnostic listener"]
```

1. **Input and gating.** The CAN adapter receives the reverse signal. In standby the monitor publishes status without requesting inference. When reverse is engaged, the monitor starts a diagnostic session and schedules replay frames roughly every 100 ms.
2. **Frame and model input.** The replay contains tightly packed 320 × 160 grayscale frames with one byte per pixel. The preprocessor samples pixels using nearest-neighbor resizing to 160 × 80 and divides each input value by 255. TensorFlow Lite receives a float32 tensor shaped `[1, 80, 160, 1]`.
3. **Inference.** The C++ backend loads the FP32 model and allocates the interpreter tensors once. The inference worker returns a blockage score or an error. The main loop processes CAN traffic and diagnostic timers while one inference request is outstanding.
4. **Diagnostic state.** A request carries a session ID and frame sequence. This lets the monitor discard late completions from an old reverse session. Several consecutive predictions confirm a clear or blocked state. Missing, frozen, and failed inputs have separate fault flags.
5. **Publication.** The adapter sends status at startup, on changes, and approximately every 100 ms. The payload includes a state byte, a fault bitmask, and the reverse-signal status.

### Diagnostic policy

| Parameter | Value | Behavior |
|---|---:|---|
| Blockage cutoff | `0.30285145` | Scores strictly above the cutoff count as blocked votes |
| Blocked confirmation | 3 consecutive blocked votes | Enter Blocked and set the camera-blocked fault bit |
| Clear confirmation and blockage recovery | 5 consecutive clear votes | Enter Clear and clear the camera-blocked fault bit |
| Frame arrival deadline | 250 ms | Report a missing first frame or a gap between fresh frames |
| Inference deadline | 50 ms | Expire an outstanding request and report an inference timeout |
| Unchanged image threshold | 500 ms | Detect frozen image bytes across successive frames |
| Availability recovery | 3 consecutive successful predictions | Clear availability faults and return to Checking |
| Reverse signal timeout | 300 ms | Return to Standby if no valid gear update arrives |

[Diagnostic requirements](docs/camera-health-diagnostic-requirements.md)

### Camera blockage model

The deployed model is a 1,265-parameter image classifier that returns a blockage score for the current frame. The camera-health dataset pairs clear grayscale images from driving-simulator recordings with versions containing a synthetic obstruction. Jungle supplies training images, Make supplies validation images for cutoff selection, and Udacity Track 1 supplies held-out test images.

| Artifact or result | Details |
|---|---|
| Deployed model | `models/camera_health_float32.tflite`, 8,332 bytes in the reference export |
| Alternate export | INT8 TensorFlow Lite model, 5,600 bytes in the reference export |
| Held-out test set | 100 clear frames and 100 synthetically blocked frames |
| FP32 at the saved cutoff | 67.0% accuracy, 64 false alarms, 2 missed blockages |
| INT8 at the same cutoff | 50.0% accuracy, 100 false alarms, 0 missed blockages |

The FP32 export preserved the Keras model's decisions on the held-out test set. INT8 reduced model size and warm inference time but increased false alarms at the same cutoff. The Buildroot image therefore uses FP32.

[Dataset preparation](docs/camera-health-dataset.md) · [Training and cutoff selection](docs/camera-health-cnn.md) · [Export and quantization](docs/camera-health-quantization.md)

## CAN protocol

Both messages are standard 11-bit Classical CAN data frames. These IDs and payloads belong to the project's simulated vehicle interface.

| ID | Direction | Data |
|---|---|---|
| `0x180` | Vehicle simulator to monitor | One byte. `00` means reverse off and `01` means reverse on |
| `0x280` | Monitor to diagnostic listener | Three bytes. State, fault mask, and reverse-signal status |

| Byte in `0x280` | Values |
|---|---|
| 0 · State | `00` Standby, `01` Checking, `02` Clear, `03` Blocked, `04` Unavailable |
| 1 · Fault mask | `00` no active fault. Bits `01` camera blocked, `02` frame missing, `04` inference timeout, `08` inference failed, `10` frame frozen |
| 2 · Reverse status | `00` unknown or timed out, `01` valid and off, `02` valid and on |

For example, `280#030102` decodes to state `03` (Blocked), mask `01` (camera blocked), and gear status `02` (reverse on). The fault byte can combine multiple active bits.

[SocketCAN message and timing specification](docs/socketcan-vehicle-interface.md)

## Repository layout

| Path | Purpose |
|---|---|
| `CMakeLists.txt` | C++ application and test targets for native and cross-builds |
| `src/` | Frame sources, preprocessing, inference API, diagnostic state machine, and CAN adapter |
| `tools/camera_health_monitor.cpp` | Target entry point that integrates replay, inference, diagnosis, and CAN |
| `tests/` | Native checks for preprocessing, diagnostic behavior, and supporting components |
| `models/` | FP32 TensorFlow Lite deployment artifact |
| `scripts/` | Dataset preparation, model training and export, replay generation, target checks, and profiling |
| `buildroot/rpi3b_defconfig` | Saved board, toolchain, filesystem, and package selection |
| `buildroot/external/` | Buildroot application and model package definitions and the monitor's init script |
| `docs/` | Board setup, architecture, model evaluation, experiments, and reproduction notes |

## Build and deploy

Use an Ubuntu host with CMake, a C++17 compiler, Make, Python 3 with virtual environment support, and the Buildroot host prerequisites in the board guide. The target setup uses a Raspberry Pi 3B, a microSD card, a power supply, and wired networking with DHCP. Run host commands from the root of a checkout that includes the monitor and profiling runner.

### 1. Build and test natively

Use the Ubuntu host for the native build and tests.

```bash
cmake -S . -B build -DEDGE_AI_ENABLE_TFLITE=OFF &&
cmake --build build &&
ctest --test-dir build --output-on-failure
```

This configuration builds the native code and tests that run without the target TensorFlow Lite runtime. The Arm image enables `EDGE_AI_ENABLE_TFLITE` through the Buildroot application package.

### 2. Prepare the replay and board inputs

The replay generator reads the first Make validation image in both classes. Prepare the dataset using the recording assignments and CSV format in [the dataset guide](docs/camera-health-dataset.md). Set `recordings_csv` to your prepared CSV before running this block.

```bash
recordings_csv=/path/to/recordings.csv
python3 -m venv build/camera-health-venv
camera_python=build/camera-health-venv/bin/python
"$camera_python" -m pip install numpy Pillow
"$camera_python" scripts/prepare_camera_health.py \
  --recordings "$recordings_csv" --out build/camera-health \
  --per-recording 100 --seed 42
"$camera_python" scripts/make_camera_health_replay.py
wc -c build/issue21-replay.gray models/camera_health_float32.tflite
```

The expected replay contains 36 frames at 320 × 160 bytes each, for a total of **1,843,200 bytes**. It plays 12 clear frames, 12 blocked frames, then 12 clear frames. The image build uses the generated replay and the reference **8,332-byte** FP32 model.

Extract **Buildroot 2026.08.2** at `~/embedded-lab/buildroot-2026.08.2`, or choose another path and set `br` accordingly. The saved defconfig resolves the firmware configuration, kernel fragment, and SSH overlay relative to the Buildroot source tree. Install the firmware and kernel inputs alongside it. Place your existing SSH **public** key in the overlay so the image can be provisioned headlessly.

```bash
br="$HOME/embedded-lab/buildroot-2026.08.2"
install -m 0644 buildroot/rpi3b-config.txt \
  buildroot/rpi3b-ikconfig.fragment "$(dirname "$br")/"
install -d -m 0700 "$(dirname "$br")/rpi3b-overlay/root/.ssh"
install -m 0600 "$HOME/.ssh/id_ed25519.pub" \
  "$(dirname "$br")/rpi3b-overlay/root/.ssh/authorized_keys"
```

[Detailed Raspberry Pi and Buildroot setup](docs/buildroot-rpi3b.md)

### 3. Build the SD card image

The BSP selects 64-bit Arm for Cortex-A53, a Bootlin glibc cross-toolchain, a pinned Raspberry Pi Linux source, and the Pi 3B Device Tree. The generated image includes a FAT boot partition and an ext4 root filesystem. Buildroot packages TensorFlow Lite 2.11.0, the monitor, the model, the replay, CAN utilities, and Dropbear.

In the same host shell, load the saved defconfig and check that `grep` prints **five package selections**. Then build the image.

```bash
make -C "$br" BR2_EXTERNAL="$PWD/buildroot/external" \
  BR2_DEFCONFIG="$PWD/buildroot/rpi3b_defconfig" defconfig

grep -E '^(BR2_PACKAGE_EDGE_AI_APP(_CAMERA_MONITOR)?|BR2_PACKAGE_CAMERA_HEALTH_SMOKE|BR2_PACKAGE_TENSORFLOW_LITE|BR2_PACKAGE_CAN_UTILS)=y$' \
  "$br/.config"

make -C "$br"
file "$br/output/target/usr/bin/camera_health_monitor"
ls -lh "$br/output/images/sdcard.img" \
  "$br/output/target/etc/init.d/S95camera-health-monitor" \
  "$br/output/target/usr/share/camera-health/"{camera_health_float32.tflite,replay.gray}
```

The `file` check should report an AArch64 ELF executable. For an incremental image rebuild after changing the app or generated replay, run `make -C "$br" edge-ai-app-dirclean` before `make -C "$br"` to restage the local package. The kernel must support `vcan` for the demo.

### 4. Boot and verify the Pi

Identify the removable microSD device with `lsblk`. Unmount its mounted partitions, write `$br/output/images/sdcard.img` to the whole card, and verify the image readback using the [board setup procedure](docs/buildroot-rpi3b.md). Writing the image replaces the card's contents.

Power on the Pi with Ethernet connected. Find its DHCP address and use the SSH key whose public half you installed in the overlay. Verify the image's SSH host key when connecting for the first time. Substitute your address and host-key alias for the values from the reference lab setup below.

```bash
pi=192.168.1.7
ssh -o HostKeyAlias=rpi3b-issue21 \
  -o IdentitiesOnly=yes -i "$HOME/.ssh/id_ed25519" "root@$pi"
```

Once connected, check the architecture, image, service, and CAN output **on the Pi**.

```sh
uname -m
cat /etc/os-release
/etc/init.d/S95camera-health-monitor status
ls -lh /usr/share/camera-health/
ip link show dev vcan0
candump -L -n 1 -T 2000 vcan0,280:7FF
```

Expect `aarch64`, Buildroot release information, a running monitor PID, the model and replay files, and a standby frame ending in `280#000000` when no gear messages have been sent. The init script starts the service at boot, prepares `vcan0`, and tracks the process PID for status, stop, and restart.

| Installed path | Purpose |
|---|---|
| `/usr/bin/camera_health_monitor` | AArch64 monitor executable |
| `/usr/share/camera-health/camera_health_float32.tflite` | Deployed FP32 model |
| `/usr/share/camera-health/replay.gray` | 36-frame input for the demonstration |
| `/etc/init.d/S95camera-health-monitor` | Boot service and lifecycle commands |

[Buildroot model deployment](docs/camera-health-buildroot.md) · [C++ preprocessing and inference](docs/camera-health-cpp-inference.md)

## Tests and benchmarks

### Functional validation

| Check | Recorded result |
|---|---|
| Diagnostic state machine | 15 native scenarios passed, covering session handling, vote thresholds, timeouts, and frozen frames |
| C++ preprocessing | Resize, normalization, and malformed frame handling passed the native check |
| Laptop-to-Pi model agreement | Both selected Make validation inputs matched desktop TensorFlow Lite within an absolute tolerance of `1e-6` |
| On-target replay and fault injection | 4/4 passed, covering normal replay, blockage and recovery, frame freeze and recovery, and acquisition timeout |
| Startup fault handling | 4/4 passed, covering missing replay, truncated replay, corrupt model, and restart recovery |
| Automatic startup | 3/3 reboot trials passed. Service restart to first idle CAN frame was 60–70 ms, with a 70 ms median |

Repeat the target checks from the **Ubuntu host**. The first two commands temporarily pause the service during isolated checks. The third reboots the lab Pi three times. The scripts accept `--target`, `--host-key-alias`, and `--identity` for other SSH configurations.

```bash
python3 scripts/test_camera_health_faults.py
python3 scripts/test_camera_health_faults.py --startup-faults
python3 scripts/validate_camera_health_boot.py --reboots 3
```

Fault and boot reports are written under `build/camera-health-faults/` and `build/camera-health-boot/`. Inspect the generated logs and JSON files for individual cases. [Startup and recovery method](docs/camera-health-startup-and-recovery.md)

### Model-only benchmark

The Raspberry Pi benchmark ran five fresh processes per model with 30 warm-up calls and 1,000 timed calls per process. It timed the invocation of TensorFlow Lite on an already prepared input. Values are medians across trials.

| Metric | FP32 | INT8 |
|---|---:|---:|
| Warm inference p50 | 2.131 ms | 1.758 ms |
| Warm inference p95 | 2.268 ms | 1.791 ms |
| Peak RSS | 8,172 KiB | 7,816 KiB |
| Model size | 8,332 B | 5,600 B |

[Arm benchmark procedure and per-run output](docs/camera-health-arm-benchmark.md)

### Pipeline benchmark

Three paired trials measured the same FP32 replay with a 10 ms or 1 ms CAN poll interval. Each trial processed 34 frames and verified the diagnostic trace. Latency rows show the median of the per-trial p50 values.

| Metric | 10 ms poll | 1 ms poll |
|---|---:|---:|
| Frame acquisition | 173.5 µs | 172.5 µs |
| Preprocessing | 658.0 µs | 658.5 µs |
| TensorFlow Lite invocation | 4.212 ms | 4.224 ms |
| Inference completion wait | 5.184 ms | 0.575 ms |
| Confirming-frame-to-CAN latency | 10.712 ms | 6.177 ms |
| Process CPU usage | 4.921% | 7.396% |
| Peak RSS | 8,252 KiB | 8,372 KiB |

The shorter poll cut median confirming-frame-to-CAN latency by **4.535 ms (42.3%)** and increased process CPU usage by **2.475 percentage points**. The drop in completion wait accounts for most of the improvement. CPU usage is process CPU time divided by wall time, expressed as a share of one logical core. The interval measures the read of the confirming replay frame through the successful write to `vcan0`. Full detection time also includes collecting the earlier votes. The service uses 10 ms. Profiling mode supports both intervals.

To repeat the comparison, run this on Ubuntu after building the Buildroot image. The runner uploads the profiled executable, conducts the paired trials, and restores the installed service if it was running initially.

```bash
br="$HOME/embedded-lab/buildroot-2026.08.2"
cmake -S . -B build/camera-health-inference-arm64 \
  -DCMAKE_BUILD_TYPE=Release -DEDGE_AI_ENABLE_TFLITE=ON \
  -DCMAKE_TOOLCHAIN_FILE="$br/output/host/share/buildroot/toolchainfile.cmake" \
  -DCMAKE_SKIP_RPATH=ON &&
cmake --build build/camera-health-inference-arm64 --target camera_health_monitor &&
python3 scripts/profile_camera_health_target.py \
  build/camera-health-inference-arm64/camera_health_monitor --trials 3
```

The runner writes `target.log` and `results.json` under `build/camera-health-profile/run-*/`. The reference run was `run-j91a710k`. [Pipeline profiling method](docs/camera-health-pipeline-performance.md)

## Troubleshooting

| Symptom | What to check |
|---|---|
| Buildroot cannot find the firmware or kernel fragment | Check that the files were copied beside the Buildroot tree and that the paths agree with the saved defconfig |
| Buildroot uses old monitor code or replay data | Regenerate the replay if needed, then run `edge-ai-app-dirclean` and rebuild the image |
| SSH cannot connect after boot | Check the Ethernet link, the Pi's current DHCP address, and the authorized key in the overlay |
| The service reports stopped | Check that the executable, model, and replay are installed and that the kernel can create `vcan0` |
| The CAN trace only shows Standby | Start the listener before sending the reverse heartbeat. Verify that both SSH sessions point to the same Pi |
| The replay works only on the first attempt | Restart the service before the next attempt to reopen the recording from its first frame |

## Scope and next steps

- **Live camera input.** The system demo uses file replay. The project includes separate V4L2 acquisition work. Connect a live V4L2 camera to the monitor's frame-source interface and evaluate dropped, delayed, and frozen frames on the board.
- **Camera scenes and model accuracy.** The model learned from forward-facing simulator footage and synthetic obstructions. Build a dataset of actual reversing-camera captures with dirt, glare, darkness, and real occlusions. Re-evaluate by recording and tune the cutoff before making reliability claims across scenes.
- **Vehicle interface.** The demo runs on virtual CAN. Validate a physical CAN interface on an isolated bench and measure the interval from camera capture through receipt at another node.
- **Sustained performance.** The profiling results describe a short replay on one Pi. Measure throughput, latency tails, CPU load, and thermal behavior over longer runs with live input.

[Complete Raspberry Pi build, deployment, and validation guide](docs/automotive-edge-ai-platform-guide.md)
