"""Run the Raspberry Pi camera-health fault scenarios over its virtual CAN bus."""

import argparse
import json
import shlex
import subprocess
import tempfile
from pathlib import Path


FRAME_BYTES = 320 * 160
REPLAY = "/usr/share/camera-health/replay.gray"
UNKNOWN = "280#000000"
CHECKING = "280#010002"
CLEAR = "280#020002"
BLOCKED = "280#030102"
FROZEN = "280#041002"
MISSING = "280#040202"
INFERENCE_FAILED = "280#040802"
REVERSE_OFF = "280#000001"

RUN_CASE = r'''
set -eu
service=/etc/init.d/S95camera-health-monitor
test -x "$service"
lock=/tmp/camera-health-fault-test.lock
if ! mkdir "$lock"; then
    echo 'Another camera-health fault test holds the Pi test directory.' >&2
    exit 1
fi
capture_pid=
monitor_pid=
restore_service=0

stop_child() {
    child=$1
    kill -TERM "$child" 2>/dev/null || :
    for attempt in 1 2 3; do
        if ! kill -0 "$child" 2>/dev/null; then
            wait "$child"
            return $?
        fi
        sleep 1
    done
    kill -KILL "$child" 2>/dev/null || :
    wait "$child" 2>/dev/null || :
    return 1
}

cleanup() {
    result=$?
    trap - EXIT
    if [ -n "$monitor_pid" ] && ! stop_child "$monitor_pid"; then
        echo 'The test monitor did not exit cleanly.' >&2
        result=1
    fi
    if [ -n "$capture_pid" ]; then
        stop_child "$capture_pid" || :
    fi
    if [ -f "$lock/can.log" ]; then cat "$lock/can.log"; fi
    if [ -f "$lock/monitor.log" ]; then cat "$lock/monitor.log" >&2; fi
    if [ "$restore_service" -eq 1 ] && ! "$service" start >&2; then
        echo 'Could not restore the camera-health service.' >&2
        result=1
    fi
    rm -f "$lock/replay.gray" "$lock/can.log" "$lock/monitor.log" "$lock/invalid.tflite"
    rmdir "$lock"
    exit "$result"
}
trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

recording="$lock/replay.gray"
model=/usr/share/camera-health/camera_health_float32.tflite
cat > "$recording"
case "$2" in
    normal) ;;
    missing_recording) recording="$lock/missing.gray" ;;
    invalid_model)
        model="$lock/invalid.tflite"
        printf 'invalid TFLite data\n' > "$model"
        ;;
    *) echo "Unknown fault setup: $2" >&2; exit 1 ;;
esac
if "$service" status >/dev/null; then
    restore_service=1
    "$service" stop >&2
fi
candump -L vcan0,180:7FF,280:7FF > "$lock/can.log" &
capture_pid=$!
/usr/bin/camera_health_monitor "$model" 320 160 "$recording" \
    > "$lock/monitor.log" 2>&1 &
monitor_pid=$!
sleep 1
grep -q '^Listening on vcan0' "$lock/monitor.log"
kill -0 "$capture_pid" "$monitor_pid"
cangen vcan0 -g 100 -I 180 -L 1 -D 01 -n "$1"
cansend vcan0 '180#00'
sleep 1
kill -0 "$capture_pid" "$monitor_pid"
'''


def scenarios(replay):
    clear = [replay[i * FRAME_BYTES:(i + 1) * FRAME_BYTES] for i in range(12)]
    start = [UNKNOWN, CHECKING, CLEAR]
    end = [REVERSE_OFF, UNKNOWN]
    yield "normal", b"".join(clear * 2), 14, start + end
    yield "degradation", replay, 34, start + [BLOCKED, CLEAR] + end
    yield ("freeze", b"".join(clear[:8] + [clear[7]] * 12 + clear * 2), 34,
           start + [FROZEN, CHECKING, CLEAR] + end)
    yield "acquisition_timeout", b"".join(clear[:8]), 16, start + [MISSING] + end


def startup_faults(replay):
    start = [UNKNOWN, CHECKING]
    end = [REVERSE_OFF, UNKNOWN]
    yield ("missing_recording", b"", 12, start + [MISSING] + end, "missing_recording",
           "Recording: could not open recording")
    yield ("truncated_recording", replay[:8 * FRAME_BYTES + 1], 16,
           start + [CLEAR, MISSING] + end, "normal",
           "Recording: recording ends with an incomplete frame")
    yield ("inference_init_failure", replay, 14, start + [INFERENCE_FAILED] + end,
           "invalid_model", "Inference: could not load TFLite model")
    yield "restart_recovery", replay[:12 * FRAME_BYTES] * 2, 14, start + [CLEAR] + end


def diagnostic_changes(trace):
    states = []
    for line in trace.splitlines():
        fields = line.split()
        if len(fields) == 3 and fields[1] == "vcan0" and fields[2].startswith("280#"):
            frame = fields[2].upper()
            if not states or states[-1] != frame:
                states.append(frame)
    return states


def run_case(ssh, directory, name, recording, heartbeats, expected,
             setup="normal", expected_log=None):
    case_dir = directory / name
    case_dir.mkdir()
    command = f"sh -c {shlex.quote(RUN_CASE)} fault-test {heartbeats} {shlex.quote(setup)}"
    try:
        result = subprocess.run(ssh + [command], input=recording, capture_output=True, timeout=40)
        code, stdout, stderr = result.returncode, result.stdout, result.stderr
        error = None if code == 0 else f"remote process exited {code}"
    except subprocess.TimeoutExpired as exc:
        code, stdout, stderr = None, exc.stdout or b"", exc.stderr or b""
        error = "SSH case timed out after 40 seconds"

    trace = stdout.decode(errors="replace")
    actual = diagnostic_changes(trace)
    if error is None and actual != expected:
        error = "diagnostic transitions differed"
    if error is None and expected_log and expected_log not in stderr.decode(errors="replace"):
        error = f"expected runtime evidence: {expected_log}"
    (case_dir / "can.log").write_bytes(stdout)
    (case_dir / "remote.log").write_bytes(stderr)
    report = {"passed": error is None, "expected": expected, "actual": actual,
              "remote_exit": code, "expected_log": expected_log, "error": error}
    (case_dir / "result.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"{'PASS' if report['passed'] else 'FAIL'} {name}", flush=True)
    if error:
        print(f"  {error}\n  Expected: {' -> '.join(expected)}\n"
              f"  Actual:   {' -> '.join(actual) or '(no diagnostic frames)'}\n"
              f"  Logs: {case_dir}", flush=True)
    return report["passed"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", default="root@192.168.1.7")
    parser.add_argument("--host-key-alias", default="rpi3b-issue21")
    parser.add_argument("--identity", type=Path, default=Path.home() / ".ssh/id_ed25519")
    parser.add_argument("--output-dir", type=Path, default=Path("build/camera-health-faults"))
    parser.add_argument("--startup-faults", action="store_true",
                        help="test missing/truncated inputs and model initialization instead of the replay fault suite")
    args = parser.parse_args()

    ssh = ["ssh", "-T", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5", "-o",
           "IdentitiesOnly=yes", "-o", f"HostKeyAlias={args.host_key_alias}",
           "-i", str(args.identity), "--", args.target]
    try:
        source = subprocess.run(ssh + [f"cat {REPLAY}"], capture_output=True, timeout=15)
        if source.returncode != 0:
            raise RuntimeError(f"could not read the packaged replay: {source.stderr.decode(errors='replace').strip()}")
        if len(source.stdout) != 36 * FRAME_BYTES:
            raise ValueError(f"Expected 36 frames in the #21 replay, received {len(source.stdout)} bytes")
        case_factory = startup_faults if args.startup_faults else scenarios
        cases = list(case_factory(source.stdout))
        args.output_dir.mkdir(parents=True, exist_ok=True)
        directory = Path(tempfile.mkdtemp(prefix="run-", dir=args.output_dir))
        results = [run_case(ssh, directory, *case) for case in cases]
    except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired) as exc:
        parser.exit(1, f"Fault tests could not complete: {exc}\n")
    print(f"{sum(results)}/{len(results)} passed. Reports: {directory}")
    return 0 if all(results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
