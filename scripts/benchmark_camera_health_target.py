"""Run matched FP32 and INT8 benchmark trials on the Buildroot Pi."""

import argparse
import csv
import re
import shlex
import statistics
import subprocess
from pathlib import Path


def run_benchmark(args):
    uploads = {
        "benchmark": args.binary.read_bytes(),
        "fp32.tflite": args.fp32.read_bytes(),
        "int8.tflite": args.int8.read_bytes(),
        "frame.f32": args.frame.read_bytes(),
    }
    if len(uploads["frame.f32"]) != 51200:
        raise ValueError("Expected the 51,200-byte normalized frame from Issue #15")

    ssh = [
        "ssh", "-T", "-o", "ConnectTimeout=5", "-o", "IdentitiesOnly=yes",
        "-o", f"HostKeyAlias={args.host_key_alias}", "-i", str(args.identity), "--", args.target,
    ]
    directory = subprocess.check_output(
        [*ssh, "mktemp -d /tmp/camera-health-bench.XXXXXX"], input=b"",
    ).decode().strip()
    if not re.fullmatch(r"/tmp/camera-health-bench\.[A-Za-z0-9]{6}", directory):
        raise ValueError(f"Unexpected target directory: {directory!r}")

    rows = []
    board = {}
    try:
        for name, data in uploads.items():
            subprocess.run([*ssh, f"cat > {shlex.quote(f'{directory}/{name}')}"], input=data, check=True)

        trials = []
        for trial in range(1, args.repeats + 1):
            modes = ("fp32", "int8") if trial % 2 else ("int8", "fp32")
            for mode in modes:
                trials.append(f"run_case {trial} {mode}")

        command = f"""
set -e
cd {shlex.quote(directory)}
chmod 700 benchmark
cpufreq=/sys/devices/system/cpu/cpu0/cpufreq
thermal=/sys/class/thermal/thermal_zone0/temp
read_value() {{
    if [ -r "$1" ]; then
        cat "$1"
    else
        printf unavailable
    fi
}}
print_states() {{
    if [ -r "$cpufreq/stats/time_in_state" ]; then
        printf '%s ' "$1"
        awk '{{ printf "%s:%s ", $1, $2 }} END {{ print "" }}' "$cpufreq/stats/time_in_state"
    else
        printf '%s unavailable\\n' "$1"
    fi
}}
printf 'board arch=%s governor=%s min_khz=%s max_khz=%s\\n' \\
    "$(uname -m)" "$(read_value "$cpufreq/scaling_governor")" \\
    "$(read_value "$cpufreq/scaling_min_freq")" "$(read_value "$cpufreq/scaling_max_freq")"
print_states time_in_state_before
run_case() {{
    before_freq=$(read_value "$cpufreq/scaling_cur_freq")
    before_temp=$(read_value "$thermal")
    result=$(./benchmark "$2.tflite" frame.f32 {args.warmups} {args.runs})
    after_freq=$(read_value "$cpufreq/scaling_cur_freq")
    after_temp=$(read_value "$thermal")
    printf 'trial=%s freq_before_khz=%s freq_after_khz=%s temp_before_mc=%s temp_after_mc=%s %s\\n' \\
        "$1" "$before_freq" "$after_freq" "$before_temp" "$after_temp" "$result"
    sleep 1
}}
{chr(10).join(trials)}
print_states time_in_state_after
"""

        with subprocess.Popen(
            [*ssh, command], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, text=True,
        ) as process:
            for line in process.stdout:
                print(line, end="", flush=True)
                if line.startswith("board "):
                    board = dict(part.split("=", 1) for part in line.split()[1:])
                if line.startswith("trial="):
                    row = dict(part.split("=", 1) for part in line.split())
                    row["model_bytes"] = len(uploads[f"{row['mode']}.tflite"])
                    rows.append({**board, **row})
            if process.wait() != 0:
                raise RuntimeError(f"Target benchmark exited with status {process.returncode}")
    finally:
        paths = " ".join(shlex.quote(f"{directory}/{name}") for name in uploads)
        subprocess.run([*ssh, f"rm -f {paths} && rmdir {shlex.quote(directory)}"], input=b"")

    for mode in ("fp32", "int8"):
        trials = [row for row in rows if row["mode"] == mode]
        if len(trials) != args.repeats:
            raise RuntimeError(f"Expected {args.repeats} {mode} trials, got {len(trials)}")
        values = {
            key: statistics.median(float(row[key]) for row in trials)
            for key in ("init_ms", "p50_us", "p95_us", "peak_rss_kib", "cpu_pct")
        }
        print(f"{mode} medians: " + " ".join(f"{key}={value:.3f}" for key, value in values.items()))

    args.out.parent.mkdir(parents=True, exist_ok=True)
    with args.out.open("w", encoding="utf-8", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    print(f"Saved {args.out}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", default="root@192.168.1.7")
    parser.add_argument("--host-key-alias", default="rpi3b-issue15")
    parser.add_argument("--identity", type=Path, default=Path.home() / ".ssh/id_ed25519")
    parser.add_argument("--fp32", type=Path, default=Path("models/camera_health_float32.tflite"))
    parser.add_argument("--int8", type=Path, default=Path("build/camera-health-cnn/camera_health_int8.tflite"))
    parser.add_argument("--frame", type=Path, default=Path("build/make_00000.f32"))
    parser.add_argument(
        "--binary", type=Path, default=Path("build/camera-health-inference-arm64/camera_health_benchmark"),
    )
    parser.add_argument("--out", type=Path, default=Path("build/camera-health-arm-benchmark.csv"))
    parser.add_argument("--repeats", type=int, default=5)
    parser.add_argument("--warmups", type=int, default=30)
    parser.add_argument("--runs", type=int, default=1000)
    args = parser.parse_args()
    if min(args.repeats, args.warmups, args.runs) < 1:
        parser.error("repeats, warmups, and runs must be positive")
    try:
        run_benchmark(args)
    except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Benchmark failed: {error}\n")
