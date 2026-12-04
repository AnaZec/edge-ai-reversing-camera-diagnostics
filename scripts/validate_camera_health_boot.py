"""Verify automatic startup across reboots and time monitor restarts on the Pi."""

import argparse
import json
import shlex
import statistics
import subprocess
import tempfile
import time
import uuid
from pathlib import Path


BOOT_PROBE = r'''
set -eu
boot_id=$(cat /proc/sys/kernel/random/boot_id)
printf 'boot_id=%s\n' "$boot_id"
[ "$boot_id" != "$1" ] || exit 42
/etc/init.d/S95camera-health-monitor status >&2
printf 'pid=%s\n' "$(cat /run/camera-health-monitor/monitor.pid)"
frame=$(candump -L -n 1 -T 1500 vcan0,280:7FF)
printf 'frame=%s\n' "$frame"
printf 'uptime_s=%s\n' "$(awk '{print $1}' /proc/uptime)"
'''


RESTART_PROBE = r'''
set -eu
service=/etc/init.d/S95camera-health-monitor
pidfile=/run/camera-health-monitor/monitor.pid
lock="${pidfile%/*}/control.lock"
attempt=0
while [ -d "$lock" ]; do
    if [ "$attempt" -ge 5 ]; then
        echo "Timed out waiting for camera monitor service lock: $lock" >&2
        exit 1
    fi
    sleep 1
    attempt=$((attempt + 1))
done

scratch=$(mktemp -d /tmp/camera-health-startup.XXXXXX)
reader=
starter=
cleanup() {
    result=$?
    trap - EXIT
    if [ -n "$reader" ]; then
        kill "$reader" 2>/dev/null || :
        wait "$reader" 2>/dev/null || :
    fi
    if [ -n "$starter" ]; then wait "$starter" || :; fi
    if ! "$service" status >/dev/null 2>&1 && ! "$service" start >&2; then
        echo 'Could not restore the camera-health service.' >&2
        result=1
    fi
    rm -f "$scratch/frame"
    rmdir "$scratch"
    exit "$result"
}
trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

"$service" status >&2
printf 'old_pid=%s\n' "$(cat "$pidfile")"
"$service" stop >&2
candump -L -n 1 -T 6000 vcan0,280:7FF > "$scratch/frame" &
reader=$!
sleep 1
kill -0 "$reader"
start=$(awk '{print $1}' /proc/uptime)
"$service" start >&2 &
starter=$!
wait "$reader"
ready=$(awk '{print $1}' /proc/uptime)
reader=
wait "$starter"
starter=
"$service" status >&2
printf 'start_s=%s\nready_s=%s\n' "$start" "$ready"
printf 'frame=%s\nnew_pid=%s\n' "$(cat "$scratch/frame")" "$(cat "$pidfile")"
'''


def ssh_run(ssh, command, timeout):
    return subprocess.run(ssh + [command], capture_output=True, text=True, timeout=timeout)


def save_log(path, result):
    with path.open("a") as stream:
        stream.write(f"exit={result.returncode}\n{result.stdout}{result.stderr}\n")


def fields(text):
    return dict(line.split("=", 1) for line in text.splitlines() if "=" in line)


def require_idle_frame(text):
    parts = text.split()
    if len(parts) != 3 or parts[1:] != ["vcan0", "280#000000"]:
        raise ValueError(f"expected a standby diagnostic on vcan0, got {text!r}")


def run_trial(ssh, trial, boot_timeout):
    original = ssh_run(ssh, "cat /proc/sys/kernel/random/boot_id", timeout=10)
    save_log(trial / "reboot.log", original)
    if original.returncode:
        raise RuntimeError("could not read the current Pi boot ID")
    original_id = str(uuid.UUID(original.stdout.strip()))

    requested_at = time.monotonic()
    try:
        reboot = ssh_run(ssh, "sync && reboot", timeout=12)
        save_log(trial / "reboot.log", reboot)
        if reboot.returncode not in (0, 255):
            raise RuntimeError(f"reboot command exited {reboot.returncode}")
    except subprocess.TimeoutExpired:
        with (trial / "reboot.log").open("a") as log:
            log.write("Reboot SSH command timed out. Waiting for a changed boot ID.\n")

    probe_command = f"sh -c {shlex.quote(BOOT_PROBE)} boot-probe {original_id}"
    deadline = requested_at + boot_timeout
    while time.monotonic() < deadline:
        try:
            probe = ssh_run(ssh, probe_command, timeout=10)
        except subprocess.TimeoutExpired:
            with (trial / "boot.log").open("a") as log:
                log.write("SSH boot probe timed out.\n")
        else:
            save_log(trial / "boot.log", probe)
            if probe.returncode == 0:
                boot = fields(probe.stdout)
                new_id = str(uuid.UUID(boot["boot_id"]))
                require_idle_frame(boot["frame"])
                if new_id == original_id or int(boot["pid"]) <= 0:
                    raise ValueError("expected a new boot ID and a running service PID")
                observed_seconds = round(time.monotonic() - requested_at, 2)
                break
        time.sleep(1)
    else:
        raise RuntimeError("no new boot with a running monitor and standby CAN frame")

    restart = ssh_run(ssh, f"sh -c {shlex.quote(RESTART_PROBE)}", timeout=20)
    save_log(trial / "restart.log", restart)
    if restart.returncode:
        raise RuntimeError(f"restart probe exited {restart.returncode}")
    timing = fields(restart.stdout)
    require_idle_frame(timing["frame"])
    old_pid, new_pid = int(timing["old_pid"]), int(timing["new_pid"])
    if old_pid != int(boot["pid"]) or new_pid <= 0 or new_pid == old_pid:
        raise ValueError("expected restart to replace the automatically started monitor PID")
    restart_ms = round((float(timing["ready_s"]) - float(timing["start_s"])) * 1000)
    if restart_ms < 0:
        raise ValueError("Pi uptime went backwards during restart")

    return {"boot_id": new_id, "previous_boot_id": original_id, "boot_pid": old_pid,
            "restart_pid": new_pid, "reboot_request_to_observed_s": observed_seconds,
            "boot_uptime_at_observation_s": float(boot["uptime_s"]),
            "service_start_to_first_can_ms": restart_ms}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", default="root@192.168.1.7")
    parser.add_argument("--host-key-alias", default="rpi3b-issue21")
    parser.add_argument("--identity", type=Path, default=Path.home() / ".ssh/id_ed25519")
    parser.add_argument("--reboots", type=int, default=3)
    parser.add_argument("--boot-timeout", type=int, default=120)
    parser.add_argument("--output-dir", type=Path, default=Path("build/camera-health-boot"))
    args = parser.parse_args()
    if args.reboots < 1 or args.boot_timeout < 1:
        parser.error("--reboots and --boot-timeout must be positive")

    ssh = ["ssh", "-T", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5", "-o",
           "IdentitiesOnly=yes", "-o", f"HostKeyAlias={args.host_key_alias}",
           "-i", str(args.identity), "--", args.target]
    args.output_dir.mkdir(parents=True, exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix="run-", dir=args.output_dir))
    print(f"Rebooting the lab Pi at {args.target} {args.reboots} times. Reports: {directory}",
          flush=True)
    restarts = []
    for number in range(1, args.reboots + 1):
        trial = directory / f"trial-{number:02}"
        trial.mkdir()
        try:
            result = run_trial(ssh, trial, args.boot_timeout)
        except (OSError, ValueError, KeyError, RuntimeError, subprocess.TimeoutExpired) as exc:
            result = {"passed": False, "error": str(exc)}
            (trial / "result.json").write_text(json.dumps(result, indent=2) + "\n")
            parser.exit(1, f"FAIL trial {number}: {exc}\nSee logs under {trial}\n")
        result["passed"] = True
        (trial / "result.json").write_text(json.dumps(result, indent=2) + "\n")
        restarts.append(result["service_start_to_first_can_ms"])
        print(f"PASS trial {number}: boot reported ready at uptime "
              f"{result['boot_uptime_at_observation_s']:.2f} s, "
              f"service start to CAN {restarts[-1]} ms", flush=True)

    print(f"{len(restarts)}/{args.reboots} passed. Service start-to-CAN median "
          f"{statistics.median(restarts):g} ms, range {min(restarts)}–{max(restarts)} ms.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
