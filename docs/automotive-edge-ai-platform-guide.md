# Automotive Edge AI Platform

A Raspberry Pi 3B prototype for monitoring a reversing camera. The Pi boots a Buildroot image, runs a C++17 camera-health service, and reports diagnostics over Linux SocketCAN. The lab uses recorded grayscale frames and a virtual CAN interface, `vcan0`.

On the Pi, the 1 ms CAN poll experiment reduced median confirming-frame-to-CAN latency from **10.712 ms to 6.177 ms**. Process CPU usage rose from **4.921% to 7.396%**. The installed service uses a 10 ms poll.

## System architecture

```mermaid
flowchart TD
    G["Reverse command on CAN ID 0x180"] --> D["Diagnostic state machine"]
    D -->|"Reverse engaged"| R["Recorded grayscale frames"]
    R --> F["C++ preprocessing and TFLite inference"]
    F -->|"Score or error"| D
    D --> C["Diagnostic status on CAN ID 0x280"]
```

- **Acquisition.** The integrated monitor reads 320 × 160, 8-bit grayscale frames from a finite recording at roughly 10 Hz while reverse is engaged. The repo also contains a V4L2 capture path for camera development.
- **Inference.** The C++ backend downsamples each frame to 160 × 80, divides each selected byte by 255, and fills a float32 tensor shaped `[1, 80, 160, 1]`. It reuses the interpreter and buffers and returns one blockage score or an inference error.
- **Diagnostics.** The CAN loop owns the state machine while inference runs asynchronously with one request outstanding. Session and frame IDs prevent old completions from affecting a new reverse session. The state machine requires three consecutive blocked votes or five clear votes to confirm a state and reports missing frames, frozen frames, and inference failures separately.
- **Vehicle interface.** The simulator sends reverse state on standard CAN ID `0x180` every 100 ms. After 300 ms without a valid reverse update the monitor returns to standby. CAN ID `0x280` carries three bytes for state, active fault bits, and reverse-signal validity/state.

[Diagnostic requirements](camera-health-diagnostic-requirements.md) · [SocketCAN interface](socketcan-vehicle-interface.md)

## Build and deploy

### Prepare the Ubuntu host

Use the Git revision that contains the integrated monitor and performance runner. Run the laptop commands from the repository root. The reference build used **Buildroot 2026.08.2**, extracted at `~/embedded-lab/buildroot-2026.08.2`. Use the host prerequisites from the board guide. The Pi 3B needs a microSD card, a power supply, and Ethernet with DHCP.

| BSP input | Role |
|---|---|
| `buildroot/rpi3b_defconfig` | Selects AArch64/Cortex-A53, the Bootlin glibc toolchain, pinned Raspberry Pi Linux source, the Pi 3B Device Tree, packages, and image layout. |
| `buildroot/rpi3b-config.txt` and `buildroot/rpi3b-ikconfig.fragment` | Supply the Pi firmware configuration and the kernel configuration fragment used by the saved recipe. |
| `buildroot/external/` | Registers the application and model packages. The application is built from the checkout with the target toolchain. |
| `../rpi3b-overlay` relative to the Buildroot source tree | Supplies the developer's public SSH key for headless provisioning. Keep the private key on the laptop. |

The generated image has a FAT boot partition and an ext4 root filesystem. Pi firmware loads the Linux kernel and its hardware description. Buildroot userspace configures the network, starts Dropbear, and launches the monitor through `/etc/init.d/S95camera-health-monitor`.

[Board setup and host prerequisites](buildroot-rpi3b.md) · [Kernel configuration](rpi3b-kernel-config.md) · [Device Tree and firmware configuration](rpi3b-device-tree.md)

Choose your existing SSH public key, then stage the board inputs beside Buildroot.

```bash
br="$HOME/embedded-lab/buildroot-2026.08.2"
install -m 0644 buildroot/rpi3b-config.txt \
  buildroot/rpi3b-ikconfig.fragment "$(dirname "$br")/"
install -d -m 0700 "$(dirname "$br")/rpi3b-overlay/root/.ssh"
install -m 0600 "$HOME/.ssh/id_ed25519.pub" \
  "$(dirname "$br")/rpi3b-overlay/root/.ssh/authorized_keys"
```

### Prepare the replay and packaged model

The replay generator uses `build/camera-health/val/{clear,blocked}/make_00000.png`. Prepare these with the dataset guide. It specifies the Jungle, Make, and held-out Udacity Track 1 recordings, the input CSV format, and the seed used in the original run. Set the CSV recording paths to the extracted data on this laptop.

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

Expect a **1,843,200-byte** replay with 36 frames arranged as 12 clear, 12 blocked, and 12 clear, and an **8,332-byte** reference FP32 model. The image build consumes the saved model in `models/`. The training guide covers the Python CNN and checkpoint, and the quantization guide covers TFLite export and validation when regenerating it.

[Dataset preparation and source recordings](camera-health-dataset.md) · [Training and cutoff selection](camera-health-cnn.md) · [Model export and quantization](camera-health-quantization.md)

### Build and boot the image

From the same shell, load the checked-in configuration and verify that `grep` prints five enabled package selections before building. The kernel also needs `vcan` support. If a selection is missing in a fresh configuration, reconcile the saved board recipe with the tested image before using it for deployment.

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

For an incremental rebuild when a new replay or an updated local app needs to be staged, run `make -C "$br" edge-ai-app-dirclean` before `make -C "$br"`.

Write `output/images/sdcard.img` to the identified microSD card as described in the board guide. Confirm the whole removable device with `lsblk` and unmount its partitions before writing. The image write replaces the card contents. Verify the written image bytes before booting. On the wired network, use the current DHCP address and verify the new image's SSH host key before connecting.

The image installs the runtime in `/usr/lib/`, the executable in `/usr/bin/`, and the model and replay in `/usr/share/camera-health/`. TensorFlow Lite 2.11.0 is linked through the C API. The init script loads the inputs and brings up `vcan0`. A first check after boot should show a running PID and an idle `280#000000` diagnostic.

[Flashing, Ethernet, and SSH](buildroot-rpi3b.md) · [Buildroot model deployment](camera-health-buildroot.md) · [Tensor contract and score comparison](camera-health-cpp-inference.md)

## Verification and benchmarks

Use the reference Buildroot image on the Pi for target tests. The Python runners default to the lab address and SSH host-key alias. Supply `--target`, `--host-key-alias`, and `--identity` as needed. The boot command requests actual Pi reboots. The fault and profiling commands pause the installed service for an isolated test and restore it when it was running initially.

```bash
cmake -S . -B build -DEDGE_AI_ENABLE_TFLITE=OFF &&
cmake --build build &&
ctest --test-dir build --output-on-failure

python3 scripts/test_camera_health_faults.py
python3 scripts/test_camera_health_faults.py --startup-faults
python3 scripts/validate_camera_health_boot.py --reboots 3
```

| Check | Recorded result | Evidence |
|---|---|---|
| C++ diagnostic logic | 15 scenarios passed in the local diagnostic fixture, including state transitions, deadlines, and freeze recovery. | `camera_health_diagnostics_test`, with per-scenario output from `ctest -R camera_health_diagnostics_test -V --test-dir build` |
| Target inference | Clear and blocked scores matched desktop TFLite within `1e-6`. | [C++ inference](camera-health-cpp-inference.md) |
| Replay faults | 4/4 passed on the Pi, covering normal replay, degradation and recovery, frame freeze and recovery, and acquisition timeout. | `build/camera-health-faults/run-*/<case>/{can.log,result.json}` |
| Startup faults and restart recovery | 4/4 passed on the Pi. Missing and truncated replay reported `FrameMissing`, and the corrupt model reported `InferenceFailed`. | [Startup and recovery](camera-health-startup-and-recovery.md) |
| Automatic boot and service restart | 3/3 reboots passed. Restart to first idle CAN frame took 60–70 ms, with a 70 ms median. | [Startup and recovery](camera-health-startup-and-recovery.md) |
| Warm model-only inference | FP32 p50 **2.131 ms**, INT8 p50 **1.758 ms** across five trials per model. FP32 remained the deployment choice because quantization worsened classification at the existing cutoff. | [Arm inference benchmark](camera-health-arm-benchmark.md) |

Run the separate whole-pipeline comparison from the repo root after building the image.

```bash
cmake -S . -B build/camera-health-inference-arm64 \
  -DCMAKE_BUILD_TYPE=Release -DEDGE_AI_ENABLE_TFLITE=ON \
  -DCMAKE_TOOLCHAIN_FILE="$br/output/host/share/buildroot/toolchainfile.cmake" \
  -DCMAKE_SKIP_RPATH=ON &&
cmake --build build/camera-health-inference-arm64 --target camera_health_monitor &&
python3 scripts/profile_camera_health_target.py \
  build/camera-health-inference-arm64/camera_health_monitor --trials 3
```

| Median across the paired trials | 10 ms poll | 1 ms poll |
|---|---:|---:|
| Per-trial median replay acquisition | 0.174 ms | 0.173 ms |
| Per-trial median preprocessing | 0.658 ms | 0.659 ms |
| Per-trial median TFLite invocation | 4.212 ms | 4.224 ms |
| Per-trial median completion wait | 5.184 ms | 0.575 ms |
| Per-trial median confirming-frame-to-CAN latency | 10.712 ms | 6.177 ms |
| Process CPU time as a share of one core | 4.921% | 7.396% |
| Peak process RSS | 8,252 KiB | 8,372 KiB |

Each trial processed 34 frames and verified the expected CAN transitions. The 1 ms poll shortened the wait for the CAN loop to collect a completed inference. The confirming-frame-to-CAN improvement was 4.535 ms (42.3%), with a 2.475 percentage-point CPU increase and a 120 KiB peak RSS increase. Acquisition, preprocessing, and inference times were comparable. The measurement starts at the read for the confirming frame and ends at a successful SocketCAN write. Time spent collecting earlier votes and the reverse-to-first-decision delay are outside that interval. Keep 1 ms available for profiling and retain the service's 10 ms default.

[Whole-pipeline measurement method](camera-health-pipeline-performance.md). The Pi run saved `target.log` and `results.json` under `build/camera-health-profile/run-j91a710k/`. Fresh runs create a new directory. The tables above make the results readable from the repository. Attach the selected per-run reports to the issue or release if the raw outputs need to be downloaded by another developer.

## Demonstration

Record the **installed service** on the Raspberry Pi 3B in a short screen recording of two SSH terminals. Start on a freshly booted lab image so the first status check shows automatic startup. Use the currently deployed image when it already contains the service, model, and replay.

1. In the first Pi terminal, show the board, Buildroot release, running service, and input files.

   ```sh
   tr -d '\000' </proc/device-tree/model
   printf '\n'
   cat /etc/os-release
   /etc/init.d/S95camera-health-monitor status
   ls -lh /usr/share/camera-health/
   ```

2. In that terminal, watch the simulated reverse messages and monitor diagnostics. The filter shows changes per CAN identifier so periodic repeats do not scroll the states offscreen.

   ```sh
   candump -L vcan0,180:7FF,280:7FF | awk '
     {
       id = substr($NF, 1, 3)
       if ($NF != last[id]) {
         print
         fflush()
         last[id] = $NF
       }
     }
   '
   ```

3. After the first terminal shows idle `280#000000`, send the reverse heartbeat and explicit reverse-off in the second Pi terminal.

   ```sh
   cangen vcan0 -g 100 -I 180 -L 1 -D 01 -n 34 &&
   cansend vcan0 '180#00'
   ```

   | Monitor output | What to point out while recording |
   |---|---|
   | `280#000000` | The service has booted and is in standby with no valid reverse signal yet. |
   | `280#010002` | Reverse is on. The monitor starts collecting evidence. |
   | `280#020002` | The first replay segment confirms a clear view. |
   | `280#030102` | The next segment confirms blockage and sets fault bit `01`. |
   | `280#020002` | Clear frames recover the view and clear the fault. |
   | `280#000001` | Explicit reverse-off returns to standby. The signal later expires to `280#000000`. |

4. Stop the capture with Ctrl+C. For another take, restart the installed service with `/etc/init.d/S95camera-health-monitor restart` before sending reverse again so playback begins from frame one. Save the recording and link it from the README. Open the saved video and check that the `Blocked → Clear → Standby` sequence is readable.

The expected recording shows real inference running on the Pi with a repeatable recording and virtual CAN traffic. To demonstrate an availability fault separately, run the fault suite and show the freeze case's recorded `Unavailable → Checking → Clear` transitions.

## Limitations and next extensions

- **Camera and vehicle I/O.** The integrated validation uses replay and virtual CAN. The next integration steps are to connect a V4L2 camera at the frame-source interface and validate a physical CAN adapter on an isolated bench.
- **Model generalization.** Blockage is synthetic and the source dataset uses forward-facing recordings. The FP32 classifier achieved 67% accuracy with 64 false alarms among 100 clear frames on the held-out Track 1 recording at the saved cutoff. Collect rear-camera captures with real obstruction, glare, dirt, and low light, then re-evaluate by recording before revisiting the cutoff or INT8 deployment.
- **Timing coverage.** The reported latency and CPU numbers are from a short replay on one board. Measure physical capture-to-receiver latency, sustained load, and thermal behavior when adding live I/O.

