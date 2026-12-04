# Camera-health pipeline performance

Run this benchmark on the Raspberry Pi 3B with the Issue #21 Buildroot
image. Use the same FP32 model and packaged Clear → Blocked → Clear replay in
both modes. The only experimental change is the CAN loop poll timeout, from
10 ms to 1 ms. The loop checks the inference future after each poll. A shorter
timeout can pick up a completed inference sooner, at the cost of more wakeups
when the bus is idle. The normal service still uses 10 ms.

Build the `camera_health_monitor` CMake target in Release mode with the
Buildroot ARM64 toolchain and `EDGE_AI_ENABLE_TFLITE=ON`. Then run this from
the repository root on the laptop.

```bash
python3 scripts/profile_camera_health_target.py \
  build/camera-health-inference-arm64/camera_health_monitor --trials 3
```

The runner pauses the installed service, sends the profiled executable to
a temporary directory, runs the same reverse-gear replay in each mode, and
restores the installed service if it was running. Trial order alternates.
The runner checks the CAN state transitions and records per-trial data and the
medians under `build/camera-health-profile/run-*/`.
The raw log also captures the governor, CPU frequency, and temperature when
the corresponding system files are available.

| Metric | Measurement |
|---|---|
| Acquisition | Elapsed time inside `RecordedImageSource::next()` for a replay frame, including allocation and read |
| Preprocessing | Resize and normalize the grayscale frame |
| Inference | `TfLiteInterpreterInvoke()`, measured separately from tensor copies |
| Completion wait | Worker result ready to the CAN loop taking the result, including scheduling |
| Frame to CAN | Start of the read for the frame that confirmed a Clear or Blocked transition to successful CAN write |
| CPU and memory | Process user plus system CPU time relative to wall time, and peak process RSS from `getrusage` |

Frame timings are captured with the Pi's monotonic clock and buffered until
shutdown. The runner reports median and p95 for the per-frame stages and
median and maximum across the three CAN transitions per trial. Frame-to-CAN
latency begins with the confirming frame. The complete detection delay also
includes the replay cadence and the earlier votes required by the diagnostic
state machine. These results characterize packaged file replay and `vcan0`.

Compare completion wait and frame-to-CAN latency between modes and record the
change in CPU usage in percentage points. Peak RSS tracks process footprint.
The profiling run does not measure memory bandwidth or individual allocator
costs.

## Raspberry Pi 3B results

Three paired trials used the same FP32 model, recorded replay, and `vcan0`.
Each run processed 34 frames and produced the expected diagnostic transitions.

| Metric | 10 ms poll | 1 ms poll |
|---|---:|---:|
| Frame-to-CAN latency, p50 | 10.712 ms | 6.177 ms |
| Inference completion wait, p50 | 5.184 ms | 0.575 ms |
| Model invocation, p50 | 4.212 ms | 4.224 ms |
| Process CPU usage | 4.921% | 7.396% |
| Peak RSS | 8,252 KiB | 8,372 KiB |

The 1 ms poll reduced median frame-to-CAN latency by 4.535 ms (42.3%).
The reduction came primarily from the CAN loop picking up the completed
inference sooner. CPU usage increased by 2.475 percentage points and peak
RSS increased by 120 KiB. Keep 1 ms available in profiling mode and retain
the 10 ms service default.

Local run evidence: `build/camera-health-profile/run-j91a710k/results.json`.
