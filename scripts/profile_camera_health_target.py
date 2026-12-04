"""Compare the replay monitor's baseline and shorter CAN poll intervals on the Pi."""

import argparse
import json
import math
import shlex
import statistics
import subprocess
import tempfile
from pathlib import Path

from test_camera_health_faults import (
    BLOCKED, CHECKING, CLEAR, REVERSE_OFF, UNKNOWN, diagnostic_changes,
)


RUN = r'''
set -eu
service=/etc/init.d/S95camera-health-monitor
lock=/tmp/camera-health-fault-test.lock
mkdir "$lock"
monitor_pid=
capture_pid=
restore=0
cleanup() {
    result=$?
    trap - EXIT
    for pid in "$monitor_pid" "$capture_pid"; do
        if [ -n "$pid" ]; then
            kill -TERM "$pid" 2>/dev/null || :
            wait "$pid" 2>/dev/null || :
        fi
    done
    if [ "$restore" -eq 1 ] && ! "$service" start >&2; then
        echo 'Could not restore the installed camera monitor' >&2
        result=1
    fi
    rm -f "$lock/monitor" "$lock/monitor.log" "$lock/can.log"
    rmdir "$lock"
    exit "$result"
}
trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

cat > "$lock/monitor"
chmod 700 "$lock/monitor"
if "$service" status >/dev/null; then
    "$service" stop >&2
    restore=1
fi

trial() {
    printf 'TRIAL %s %s\n' "$1" "$2"
    for metric in /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor \
                  /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq \
                  /sys/class/thermal/thermal_zone0/temp; do
        if [ -r "$metric" ]; then printf 'ENV %s=%s\n' "$metric" "$(cat "$metric")"; fi
    done
    candump -L vcan0,180:7FF,280:7FF > "$lock/can.log" &
    capture_pid=$!
    "$lock/monitor" /usr/share/camera-health/camera_health_float32.tflite \
        320 160 /usr/share/camera-health/replay.gray "--profile-$2ms" \
        > "$lock/monitor.log" 2>&1 &
    monitor_pid=$!
    sleep 1
    cat "$lock/monitor.log" >&2
    grep -q '^Listening on vcan0' "$lock/monitor.log"
    kill -0 "$monitor_pid" "$capture_pid"
    cangen vcan0 -g 100 -I 180 -L 1 -D 01 -n 34
    cansend vcan0 '180#00'
    sleep 1
    kill -TERM "$monitor_pid"
    if wait "$monitor_pid"; then
        monitor_pid=
    else
        monitor_pid=
        cat "$lock/monitor.log" >&2
        return 1
    fi
    kill -TERM "$capture_pid"
    wait "$capture_pid" || :
    capture_pid=
    cat "$lock/monitor.log" "$lock/can.log"
}

number=1
while [ "$number" -le "$1" ]; do
    if [ "$((number % 2))" -eq 1 ]; then
        trial "$number" 10
        trial "$number" 1
    else
        trial "$number" 1
        trial "$number" 10
    fi
    number=$((number + 1))
done
'''


def parse_trials(log):
    trials = {}
    for line in log.splitlines():
        fields = line.split()
        if fields and fields[0] == "TRIAL":
            key = tuple(map(int, fields[1:]))
            if key in trials:
                raise ValueError(f"duplicate trial {key}")
            trials[key] = []
        elif trials:
            trials[key].append(line)
    return trials


def summarize(lines):
    rows = [list(map(int, line.split()[1:])) for line in lines
            if line.startswith("PROFILE_FRAME ")]
    usage = [list(map(int, line.split()[1:])) for line in lines
             if line.startswith("PROFILE_USAGE ")]
    expected = [UNKNOWN, CHECKING, CLEAR, BLOCKED, CLEAR, REVERSE_OFF, UNKNOWN]
    actual = diagnostic_changes("\n".join(lines))
    if actual != expected:
        raise ValueError(f"unexpected diagnostic trace: {actual}")
    if not rows or any(len(row) != 6 for row in rows) or len(usage) != 1:
        raise ValueError("missing or malformed timing data")
    if any(a[0] >= b[0] for a, b in zip(rows, rows[1:])):
        raise ValueError("frame sequences are out of order")
    if sum(row[-1] >= 0 for row in rows) != 3:
        raise ValueError("expected three measured diagnostic transitions")
    wall, cpu, rss = usage[0]
    if wall <= 0 or cpu < 0 or rss < 0:
        raise ValueError("invalid process resource measurements")
    metrics = {"frames": len(rows), "cpu_pct": round(100 * cpu / wall, 3),
               "peak_rss_kib": rss}
    for col, name in enumerate(("acquire", "preprocess", "invoke", "completion_wait",
                                "frame_to_can"), start=1):
        values = sorted(row[col] for row in rows if row[col] >= 0)
        metrics[f"{name}_p50_us"] = statistics.median(values)
        # There are only three state transitions per run. Report their maximum.
        label = "max" if name == "frame_to_can" else "p95"
        metrics[f"{name}_{label}_us"] = values[-1] if label == "max" else (
            values[math.ceil(0.95 * len(values)) - 1])
    return metrics


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--trials", type=int, default=3)
    parser.add_argument("--target", default="root@192.168.1.7")
    parser.add_argument("--host-key-alias", default="rpi3b-issue21")
    parser.add_argument("--identity", type=Path, default=Path.home() / ".ssh/id_ed25519")
    args = parser.parse_args()
    if args.trials < 1:
        parser.error("--trials must be positive")

    output = Path("build/camera-health-profile")
    output.mkdir(parents=True, exist_ok=True)
    report = Path(tempfile.mkdtemp(prefix="run-", dir=output))
    print(f"Profiling on {args.target}. Reports: {report}", flush=True)
    ssh = ["ssh", "-T", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5", "-o",
           "IdentitiesOnly=yes", "-o", f"HostKeyAlias={args.host_key_alias}",
           "-i", str(args.identity), "--", args.target]
    try:
        with args.binary.open("rb") as binary, (report / "target.log").open("wb") as log, (
                report / "ssh.log").open("wb") as errors:
            result = subprocess.run(ssh + [f"sh -c {shlex.quote(RUN)} profile {args.trials}"],
                                    stdin=binary, stdout=log, stderr=errors,
                                    timeout=30 + 20 * args.trials)
        if result.returncode:
            raise ValueError(f"target script exited {result.returncode}")
        trials = parse_trials((report / "target.log").read_text())
        if set(trials) != {(i, ms) for i in range(1, args.trials + 1) for ms in (10, 1)}:
            raise ValueError("missing trial output")
        results = {f"{i}-{ms}ms": summarize(lines) for (i, ms), lines in trials.items()}
        medians = {}
        for ms in (10, 1):
            mode = [values for key, values in results.items() if key.endswith(f"-{ms}ms")]
            medians[f"{ms}ms"] = {name: statistics.median(row[name] for row in mode)
                                   for name in mode[0]}
        (report / "results.json").write_text(json.dumps({"trials": results, "medians": medians},
                                                        indent=2) + "\n")
        for name, row in medians.items():
            print(name, " ".join(f"{field}={value:g}" for field, value in row.items()))
        baseline, shorter = medians["10ms"], medians["1ms"]
        print(f"1ms minus 10ms: frame_to_can_p50_us="
              f"{shorter['frame_to_can_p50_us'] - baseline['frame_to_can_p50_us']:+g}, "
              f"cpu_percentage_points={shorter['cpu_pct'] - baseline['cpu_pct']:+.3f}, "
              f"peak_rss_kib={shorter['peak_rss_kib'] - baseline['peak_rss_kib']:+g}")
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        parser.exit(1, f"Profile failed: {error}\nSee {report}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
