# Camera-health boot, startup, and recovery

Run the checks from Ubuntu against the Raspberry Pi with the Issue #21
Buildroot image. The image supplies the camera-health service, its model
and replay, and the CAN utilities. Both runners use the SSH host key alias
`rpi3b-issue21` by default. Use `--target`, `--host-key-alias`, and `--identity`
if your Pi uses different SSH settings.

## Repeated boot and service startup

```bash
python3 scripts/validate_camera_health_boot.py --reboots 3
```

The runner requests three Pi reboots. Each trial checks for a changed kernel
boot ID, a running init-script-managed PID, and the idle diagnostic frame
`280#000000` on `vcan0`. The boot probe only observes the service. It then
stops the monitor, arms a CAN listener, and starts the service. A new PID
and a fresh idle frame verify restart. A successful run leaves the service
running.

The monitor can publish CAN frames while the boot init script still holds its
service lock. The restart probe waits up to five seconds for that lock to
clear before stopping the service. Startup timing begins after this wait.

| Recorded field | Measurement |
|---|---|
| `reboot_request_to_observed_s` | Laptop elapsed time from the reboot request to a successful probe. Includes shutdown, reboot, SSH reconnection, and waiting for a diagnostic frame. |
| `boot_uptime_at_observation_s` | Pi uptime when the boot probe observed the idle diagnostic. This is an upper bound on when the service was ready during boot. |
| `service_start_to_first_can_ms` | Pi uptime difference between issuing `start` after a stop and receiving the first idle diagnostic. The listener is armed before timing begins. The result includes shell and scheduling overhead and has the granularity of `/proc/uptime`. |

See `build/camera-health-boot/run-*/trial-*/` for the reboot, boot, and restart
logs and each trial's `result.json`. The final console line summarizes median
and range for the service start-to-CAN measurement.

## Invalid input and model initialization

```bash
python3 scripts/test_camera_health_faults.py --startup-faults
```

The runner uses temporary copies of the inputs and creates one monitor
process per case. It pauses the installed service to isolate the diagnostic
publisher on `vcan0` and restores the service if it was running initially.

| Case | Expected runtime evidence | Recovery |
|---|---|---|
| Missing replay file | While reverse is engaged, the monitor logs `could not open recording` and publishes `280#040202` (`Unavailable`, `FrameMissing`). The installed init script checks for an executable and nonempty input files before launch. | Supply a readable replay and start a fresh monitor process. |
| Truncated replay | After valid clear frames, the monitor logs `recording ends with an incomplete frame` and publishes `280#040202`. This test corrupts the byte length so the raw frame reader can detect the problem. | Supply a complete replay and restart. A playback source that ended or returned an error stays finished for the life of that process. |
| Corrupt TensorFlow Lite model | The inference backend records its initialization error. After reverse requests a prediction, the monitor logs `could not load TFLite model` and publishes `280#040802` (`Unavailable`, `InferenceFailed`). An idle diagnostic alone demonstrates that the process and CAN adapter are alive. | Start a fresh process with the valid model. Its constructor initializes a new interpreter. |
| Restart recovery | The final case uses the original model and clear frames in a fresh process and expects `Checking` → `Clear` → reverse-off `Standby`. | The trace verifies that valid inputs restore ordinary monitoring. |

Every scenario stores the CAN trace, remote runtime log, and expected and
actual transitions under `build/camera-health-faults/run-*/`. The startup-fault
cases also check the error text. Running the script without `--startup-faults`
still runs the Issue #22 replay tests.

## Raspberry Pi 3B validation results

Three consecutive software reboots passed on the Issue #21 Buildroot image.
After each boot, the runner observed the automatically started monitor and an
idle CAN frame. Each subsequent service restart produced a new monitor PID
and a fresh idle frame.

| Trial | Pi uptime when standby was observed | Service start to first CAN frame |
|---|---:|---:|
| 1 | 19.48 s | 70 ms |
| 2 | 19.75 s | 60 ms |
| 3 | 18.70 s | 70 ms |

Median service start-to-CAN time was 70 ms across a range of 60–70 ms.
The boot uptime gives an upper bound on when the monitor was ready during
boot because the laptop observed the frame after reconnecting over SSH.

All four startup-fault cases passed. Missing and truncated recordings
reported `FrameMissing`, and the corrupt model reported `InferenceFailed`.
A fresh process with valid inputs returned to `Clear` while reverse was
engaged and returned to `Standby` when reverse was disengaged.
