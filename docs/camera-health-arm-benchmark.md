# Camera-health inference benchmark on Arm

Issue #17 compared the FP32 and INT8 camera-health exports on the Raspberry
Pi 3B running Buildroot 2026.08.2 with TensorFlow Lite 2.11.0. INT8 reduced
latency and peak process memory. **FP32 remains the preferred deployment
model** because it preserved the original classifier's decisions and produced
fewer false alarms at the saved cutoff. [Quantization and accuracy results](camera-health-quantization.md)

## Method

The AArch64 benchmark was built in Release mode. The runner staged both
model files and the same normalized `make_00000.f32` frame in one temporary
directory on the Pi. It launched five fresh benchmark processes per model
and alternated which model ran first in each pair. Each process used one
inference thread, 30 warm-up calls, and 1,000 timed calls.

| Metric | Measurement |
|---|---|
| Initialization | Elapsed time to load the model, create the interpreter, and allocate tensors. |
| Inference latency | Elapsed time of `TfLiteInterpreterInvoke()` measured with a steady clock after warm-up. Input preparation and copying take place before this loop. |
| Peak RSS | Highest resident memory for the benchmark process, in KiB, reported by Linux `getrusage`. |
| CPU utilization | Benchmark process CPU time divided by elapsed wall time over the timed loop, expressed as a percentage of one logical core. |
| Frequency and temperature | Values sampled immediately before and after each benchmark process. CPUFreq residency counters are also printed before and after the trial series when available. |

The runner uses the configured CPU governor. The results are medians across
five trials per model. The p50 and p95 entries are medians of the per-trial
latency statistics. [Linux process usage](https://www.man7.org/linux/man-pages/man2/getrusage.2.html) · [Linux CPUFreq](https://www.kernel.org/doc/html/latest/admin-guide/pm/cpufreq.html)

## Results

| Metric | FP32 | INT8 |
|---|---:|---:|
| Initialization | 1.212 ms | 1.270 ms |
| Warm inference p50 | 2.131146 ms | 1.758125 ms |
| Warm inference p95 | 2.268125 ms | 1.790573 ms |
| Peak RSS | 8,172 KiB | 7,816 KiB |
| CPU utilization | 99.567% | 99.875% |
| Model size | 8,332 B | 5,600 B |

INT8 reduced warm p50 by 0.373 ms (17.5%), p95 by 0.478 ms (21.1%), and
peak RSS by 356 KiB (4.4%). The initialization median was 0.058 ms higher.
Both modes used about one logical core's worth of CPU time during the timed
loop. The final INT8 trial reported CPUFreq values of 600 MHz before and
1,200 MHz after execution, with temperature samples of about 44.0 °C and
44.5 °C. These are endpoint readings under the configured governor. The
benchmark uses an already-prepared frame and measures inference latency at
the runtime boundary.

At the Issue #13 cutoff, the earlier Track 1 comparison recorded 67% accuracy
and 64 false alarms for FP32. INT8 gave 50% accuracy and 100 false alarms.
FP32 keeps the earlier Keras decisions and has a measured warm p95 of
2.268 ms on the Pi. That trade-off favors FP32 for this prototype.

## Reproduce

From the repository root on Ubuntu, build against the Issue #15 Buildroot
toolchain and boot the same runtime image on the Pi.

```sh
cmake -S . -B build/camera-health-inference-arm64 \
  -DEDGE_AI_ENABLE_TFLITE=ON \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$HOME/embedded-lab/buildroot-2026.08.2/output/host/share/buildroot/toolchainfile.cmake" \
  -DCMAKE_SKIP_RPATH=ON &&
cmake --build build/camera-health-inference-arm64 --target camera_health_benchmark
```

Use the pinned FP32 model in `models/`, the INT8 export from Issue #14 in
`build/camera-health-cnn/`, and `build/make_00000.f32` prepared in Issue #15.
The script accepts path overrides and target SSH settings. [Buildroot and input setup](camera-health-buildroot.md)

```bash
(
  set -o pipefail
  python3 scripts/benchmark_camera_health_target.py |
    tee build/camera-health-arm-benchmark.log
)
```

The runner saves all trial rows to `build/camera-health-arm-benchmark.csv`.
The console log includes the governor, frequency limits, and optional
CPUFreq residency counters. Subtract the before counters from the after
counters to get residency during the entire series, including the pauses
between runs.
