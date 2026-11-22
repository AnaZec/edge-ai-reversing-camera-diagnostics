# Raspberry Pi 3 Model B hardware

[Issue #2 · Investigate Raspberry Pi 3B hardware architecture](https://github.com/AnaZec/automotive-edge-ai-platform/issues/2)

## Board and CPU

The project board is a **Raspberry Pi 3 Model B Rev 1.2**. Its main chip, the **Broadcom BCM2837**, is a system on a chip (SoC) containing four Arm Cortex-A53 CPU cores. Linux reports all four cores online and reports `aarch64`, which means the running kernel uses 64-bit Arm. The CPU supports both 32-bit and 64-bit operation.

| Observation | Evidence from the board |
|---|---|
| Board name and revision | `cat /proc/device-tree/model` reported `Raspberry Pi 3 Model B Rev 1.2`. |
| Board and SoC identifiers | `tr '\000' '\n' < /proc/device-tree/compatible` printed `raspberrypi,3-model-b` and `brcm,bcm2837`. The command replaces zero-byte separators with newlines. |
| CPU core type, count, and architecture | `lscpu` reported `Cortex-A53`, four CPUs online (0–3), one thread per core, and `aarch64`. |

## Memory and storage

On this boot, free -h reported 905 MiB of usable RAM and 727 MiB available at the time of measurement. Separately, lsblk reported a 58.2 GiB microSD card with a 512 MiB FAT boot partition mounted at /boot/firmware and a 57.7 GiB ext4 root partition mounted at /.

```sh swapon --show``` confirmed that /dev/zram0 was the only active swap device. It provides compressed swap in RAM and had no swap in use at the time of measurement.

## Peripheral interfaces

### USB and onboard Ethernet

`lsusb` listed a USB 2.0 root hub, a Microchip/SMSC SMC9514 hub
(`0424:9514`), and a Microchip/SMSC Fast Ethernet adapter (`0424:ec00`).
The Ethernet adapter is visible to Linux as a USB device. The earlier
`ip -br link` check showed that `eth0` was enabled but had no active
Ethernet link.

`lsusb -t` showed the USB topology. The `dwc_otg` root hub connects to
the onboard SMC9514 USB hub, and the Fast Ethernet adapter appears
under that hub with the `smsc95xx` driver. The `480M` values describe
the USB links, which are separate from the Ethernet link at the jack.

### Network interfaces

`ip -br link` lists the network interfaces Linux detects and their link
status. The `-br` option gives one brief line per interface.

| Interface | Role | Observed status |
|---|---|---|
| `lo` | Loopback, used for communication within the Pi | Enabled. `UNKNOWN` is normal for this virtual interface. |
| `eth0` | Wired Ethernet | Enabled (`UP` in the flags), with no active link (`DOWN`, `NO-CARRIER`). |
| `wlan0` | Wireless networking | Active link (`UP`, `LOWER_UP`). |

This check shows link status. It does not show IP addresses or which
interface carried the SSH session.

## Boot sequence

1. **Pi firmware.** The Pi 3B starts from boot ROM and reads its early
   boot files from the FAT partition of the microSD card. That partition
   contains `bootcode.bin`, `start.elf`, and `config.txt`. The active
   `config.txt` sets `kernel=u-boot-hdmi.bin`, so the firmware hands
   control to U-Boot on this card.
2. **U-Boot.** `extlinux/extlinux.conf` selects `kernel8.img` (Linux),
   `initramfs8` (temporary files for early startup), and
   `bcm2710-rpi-3-b.dtb` (the board's hardware description).
3. **Linux and the root filesystem.** `cat /proc/cmdline` showed the
   same arguments as the `APPEND` line in `extlinux.conf`, including
   `root=PARTUUID=f96b5b3b-02`. `lsblk` mapped that ID to `mmcblk0p2`,
   the ext4 partition mounted at `/`. Linux exposes the first partition
   at `/boot/firmware` once the system is running.
4. **Debian userspace.** `ps -p 1 -o comm=` returned `systemd`, confirming
   the program running as PID 1 after startup.

The boot configuration and live Linux output support this sequence.
The early firmware and U-Boot messages were not captured.

References:
- [Raspberry Pi boot files](https://www.raspberrypi.com/documentation/computers/configuration.html)
- [U-Boot Extlinux configuration](https://docs.u-boot.org/en/stable/develop/bootstd/extlinux.html)

## Debugging interfaces

`ls -l /dev/serial0 /dev/ttyS0` found neither device path. The boot
arguments request a serial console on `ttyS0` at 115200 baud, but
`ttyS0` was absent from `/dev/` and from the active kernel console
list. SSH and the local text console were verified on this boot.

`ls /sys/class/tty | grep -E '^tty(AMA|S)[0-9]+$'` returned no matches.
This check looked for serial devices with names such as `ttyAMA0` and
`ttyS0`. SSH works for debugging after Linux and networking are up.
Serial boot logging remains unverified on this setup.


### Kernel consoles

`cat /proc/cmdline` showed that the boot configuration requested
`console=ttyS0,115200` for serial output and `console=tty1` for the local
text console. `cat /sys/class/tty/console/active` returned only `tty1`,
so the local text console was active and `ttyS0` was not listed as an
active kernel console. Serial output has not been verified.

## Current Linux environment

The Raspberry Pi runs Debian GNU/Linux 13 (Trixie) with kernel
`6.18.50+rpt-rpi-v8`. The running kernel reports `aarch64`, and Debian
reports `arm64` as its native package architecture. Both refer to 64-bit Arm.

| Evidence | Result | What it tells us |
|---|---|---|
| `cat /etc/os-release` | Debian GNU/Linux 13 (Trixie) | Identifies the installed Linux distribution. |
| SSH login banner | `6.18.50+rpt-rpi-v8` | Shows the running kernel version. |
| `lscpu` | `aarch64` | Shows the architecture of the running system. |
| `dpkg --print-architecture` | `arm64` | Shows Debian's native package architecture on the Pi. |

The Ubuntu laptop reported `amd64`. A native C++ build on the laptop
produces an x86-64 executable. For this Pi, build on the board or use
a cross-compiler that targets 64-bit Arm Linux.