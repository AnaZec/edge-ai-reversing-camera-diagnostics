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

The generated `sdcard.img` booted successfully on the Raspberry Pi 3B.
I logged in over Ethernet using SSH public-key authentication, verified
Linux `6.12.61-v8` and Buildroot `2026.08.2`, and confirmed that the saved
defconfig regenerated the same active build settings.

## First-boot access

Before building the image, I verified wired access using the Pi's Debian
installation. `ip -br link show eth0` showed `LOWER_UP` after I connected
the cable. `ip -4 -br addr show dev eth0` showed `192.168.1.7/24`, and
`ssh -o ConnectTimeout=5 ana@192.168.1.7 hostname` from the Ubuntu laptop
returned `rpi3-lab`.

## Build result

The build generated `output/images/sdcard.img` (159,384,064 bytes).
`fdisk -l output/images/sdcard.img` showed a DOS partition table with a
32 MiB FAT32 boot partition and a 120 MiB Linux root filesystem partition.
The output also included the kernel `Image` and `bcm2710-rpi-3-b.dtb`.

## First boot verification

The Raspberry Pi 3B booted the generated `sdcard.img`. I logged in as
`root` over Ethernet using SSH public-key authentication.

- `uname -r` returned `6.12.61-v8`.
- `cat /etc/os-release` identified the running system as Buildroot `2026.08.2`.

## Reproduce the build

Use Buildroot `2026.08.2` and the project's `buildroot/rpi3b_defconfig`.
Place the `rpi3b-overlay` directory next to the extracted Buildroot source
directory. Put your own SSH public key in
`rpi3b-overlay/root/.ssh/authorized_keys`. Set the `.ssh` directory to
mode `700` and `authorized_keys` to mode `600`.

From the extracted Buildroot directory, run:

```sh
  make BR2_EXTERNAL="$project_dir/buildroot/external" \
  BR2_DEFCONFIG="$project_dir/buildroot/rpi3b_defconfig" defconfig
```

Replace `/path/to/automotive-edge-ai-platform` with your local repo path.
The build produces `output/images/sdcard.img`. The saved recipe was
reloaded in a fresh output directory, and its active settings matched
the configuration used for the successful Pi boot.

## Application package and boot verification

Buildroot cross-compiles the C++ application for AArch64 and installs it
as `/usr/bin/out`. The package installs `/etc/init.d/S99edge-ai-app`,
which runs the app once at boot.

After flashing the image and booting the Pi, I connected over SSH and ran:

```sh
cat /run/edge-ai-app.log
```

The log contained `First line!!` before any manual launch. The app ran
with the shared libraries already included in the image.