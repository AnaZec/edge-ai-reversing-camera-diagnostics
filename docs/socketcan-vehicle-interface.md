mkdir -p docs
cat > docs/socketcan-vehicle-interface.md <<'MARKDOWN'
# Simulated vehicle CAN interface

The Linux `vcan0` interface carries simulated reverse-gear messages to
the camera-health monitor and diagnostic replies back to the test tools.
Both messages use standard 11-bit Classical CAN data frames.

| ID (hex) | Length | Payload |
|---|---:|---|
| `180` | 1 byte | `00` reverse off, `01` reverse on |
| `280` | 3 bytes | Diagnostic state, fault bitmask, reverse-signal status |

Diagnostic state codes are `00` Standby, `01` Checking, `02` Clear,
`03` Blocked, and `04` Unavailable. The fault byte uses masks `01` camera
blocked, `02` frame missing, `04` inference timeout, `08` inference failed,
and `10` frame frozen. Multiple flags can be active together.

The final byte is `00` when the gear signal is unknown, `01` when a valid
message reports reverse off, and `02` when a valid message reports reverse on.

## Timing

During continuous operation the simulator sends its gear state every 100 ms.
Each valid gear message restarts a 300 ms timeout. Frames with the wrong
identifier, type, length, or value leave that timeout untouched. When it
expires, the monitor enters Standby and reports the gear signal as unknown.

The adapter sends a diagnostic frame at startup, when its payload changes,
and 100 ms after the last successful send. The event loop checks for incoming
traffic and timers using a 10 ms poll timeout.

## Run the test on Ubuntu

Set up the interface if needed.

```bash
sudo apt install can-utils
sudo modprobe vcan
ip link show dev vcan0 >/dev/null 2>&1 || sudo ip link add dev vcan0 type vcan
sudo ip link set dev vcan0 up
```

Build and run the adapter from the repository root.

```bash
cmake -S . -B build
cmake --build build --target camera_health_can
./build/camera_health_can
```

In a second terminal, start `candump -L vcan0,180:7FF,280:7FF`. Then
send the following frames from a third terminal.

```bash
cansend vcan0 180#01
for i in {1..5}; do
    sleep 0.1
    cansend vcan0 180#02
done
cansend vcan0 180#01
sleep 0.05
cansend vcan0 180#00
```

| Reply | Meaning |
|---|---|
| `280#010002` | Checking, reverse engaged |
| `280#040202` | Unavailable, no camera frame arrived within 250 ms |
| `280#000000` | Standby, gear signal unknown |
| `280#000001` | Standby, explicit reverse-off received |

The adapter runs the diagnostic monitor without feeding it camera frames,
so the 250 ms frame deadline can expire. Check that `280#000000` appears
while invalid `180#02` frames are still arriving. That shows invalid traffic
did not extend the 300 ms gear timeout. Periodic replies can repeat the same
payload. Stop the adapter and `candump` with Ctrl+C.
MARKDOWN
