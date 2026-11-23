# Raspberry Pi deployment and debugging

## SSH access

From the Ubuntu laptop, `ssh ana@rpi3-lab.lan 'hostname && uname -m'`
returned `rpi3-lab` and `aarch64`. This verified SSH access and confirmed
that the Pi runs a 64-bit Arm kernel.

## Cross-compilation

`aarch64-linux-gnu-g++ --version` reported GCC 13.3.0 on the Ubuntu laptop.
The compiler built the greeting app as `build/arm64/out` with debug
information. `file build/arm64/out` identified it as a dynamically linked
64-bit Arm executable.

From the repository root on the Ubuntu laptop, build and inspect the executable.

```sh
mkdir -p build/arm64
aarch64-linux-gnu-g++ -std=c++17 -g -O0 \
  src/main.cpp src/greetings.cpp -o build/arm64/out &&
file build/arm64/out
```

`-g` adds debug information. `-O0` disables optimization so the debugger
can follow the source more easily. `file` checks the binary's architecture
without running it.

## Deployment

From the repository root on the Ubuntu laptop, create a deployment directory
on the Pi, copy the Arm executable, then run it over SSH.

```sh
ssh ana@rpi3-lab.lan 'mkdir -p ~/edge-ai-lab'
scp build/arm64/out ana@rpi3-lab.lan:~/edge-ai-lab/out
ssh ana@rpi3-lab.lan '~/edge-ai-lab/out'
```

`scp` copies the laptop's executable to the Pi. The final `ssh` command
runs that copy on the Pi and sends its output back to the laptop terminal.
The deployed application printed `First line!!`.

## Remote debugging

Install `gdb-multiarch` on the Ubuntu laptop and `gdbserver` on the Pi.
The tested versions were GDB 15.1 and gdbserver 16.3.

In the first laptop terminal, open an SSH connection that GDB can reuse.
Enter the Pi password and leave the terminal open. `-N` keeps the
connection open without starting a remote shell.

```sh
ssh -M -S ~/.ssh/rpi3-gdb.sock -N ana@rpi3-lab.lan
```

In a second laptop terminal, from the repository root, open GDB with the
local copy of the exact executable deployed to the Pi.

```sh
gdb-multiarch build/arm64/out
```

At the `(gdb)` prompt, enter each command separately.

```gdb
target remote | ssh -T -S ~/.ssh/rpi3-gdb.sock -o BatchMode=yes ana@rpi3-lab.lan gdbserver - /home/ana/edge-ai-lab/out
break main
continue
break greeting
continue
bt
```

GDB on the laptop reads the local debug information. `gdbserver` starts
and controls the copy running on the Pi. Both SSH commands use the same
socket path so GDB can reuse the authenticated connection.

The app stopped at `main()` in `src/main.cpp:4` and then at `greeting()`
in `src/greetings.cpp:4`. The `bt` backtrace showed `greeting()` as frame
`#0` and its caller, `main()` at `src/main.cpp:6`, as frame `#1`.

To finish, enter `continue`, then `quit` after the app exits. Press Ctrl+C
in the first terminal to close the shared SSH connection.

## Collect kernel and service logs

Run these commands from the laptop.

```sh
ssh ana@rpi3-lab.lan 'journalctl -k -b --no-pager' > /tmp/rpi3-kernel.log
head -n 10 /tmp/rpi3-kernel.log

ssh ana@rpi3-lab.lan 'journalctl -b -u ssh.service --no-pager' > /tmp/rpi3-ssh-boot.log
head -n 10 /tmp/rpi3-ssh-boot.log
```

`-b` selects the current boot, `-k` selects kernel messages, and
`-u ssh.service` selects SSH service messages. The `>` redirections
are outside the SSH quotes, so both files are saved on the laptop.

The kernel capture showed Linux `6.18.50+rpt-rpi-v8` starting on the Pi 3B.
The service capture showed `systemd` starting SSH and `sshd` listening on
port 22. These logs cover Linux startup. Capturing firmware and U-Boot
messages would require a separate check.

## Recovery

| Symptom | First check and recovery |
|---|---|
| SSH or GDB disconnects | Check power and allow the Pi to boot. Run `ssh ana@rpi3-lab.lan '~/edge-ai-lab/out'` to verify SSH and the deployed binary before retrying GDB. This worked after the accidental power interruption. |
| Hostname lookup fails | Use `rpi3-lab.lan` on this network. If it stops resolving, look up the Pi's current IP in the router or extender's client list and try SSH by address. |
| GDB disconnects while regular SSH works | Run `ssh -T -o BatchMode=yes ana@rpi3-lab.lan 'gdbserver --version'`. If that reports `Permission denied` and ordinary SSH accepts your password, open the shared SSH connection above and retry through its socket. |
| SSH stays unreachable after power-on | Check the local HDMI console for signs of startup. Serial boot logging remains unverified on this setup. |