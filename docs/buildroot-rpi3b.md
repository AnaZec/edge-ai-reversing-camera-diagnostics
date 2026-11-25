# Buildroot baseline for Raspberry Pi 3B

Buildroot `2026.08.2` was downloaded and extracted on the Ubuntu laptop.
The `raspberrypi3_64_defconfig` preset was selected for the Raspberry Pi 3B.

From the extracted Buildroot directory, run:

```sh
make raspberrypi3_64_defconfig
```

The command completed successfully and generated `.config`. Inspection
confirmed the following settings:

| Setting | Selected value |
|---|---|
| Target architecture and CPU | 64-bit Arm (`aarch64`), Cortex-A53 |
| Cross-toolchain | External Bootlin AArch64 glibc stable toolchain |
| Kernel | Raspberry Pi Linux at commit `21b410140c47ffab5668399f6f143c7d7b935c8b`, using the `bcm2711` kernel configuration |
| Pi 3B Device Tree | `broadcom/bcm2710-rpi-3-b` |
| Root filesystem | ext4, configured for 120 MiB |
| Local login | `getty` on `console` |
| Network access | DHCP on `eth0`. Dropbear and OpenSSH are disabled. |

The image has yet to be built or boot-tested. First-boot access is the
next decision.