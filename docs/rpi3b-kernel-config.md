# Raspberry Pi 3B kernel configuration

[Issue #5](https://github.com/AnaZec/automotive-edge-ai-platform/issues/5)

## Baseline kernel

The starting point is the Buildroot image from Issue #4, which booted
Linux `6.12.61-v8` on the Raspberry Pi 3B. Before editing the kernel
configuration, I saved a local copy from the Buildroot directory:

```sh
cp -i output/build/linux-custom/.config \
  "$HOME/embedded-lab/rpi3b-kernel-baseline.config"
```

## Baseline video support

The baseline builds the media subsystem, the video device interface,
and the Vivid virtual video driver as loadable modules:

```text
CONFIG_MEDIA_SUPPORT=m
CONFIG_VIDEO_DEV=m
CONFIG_VIDEO_VIVID=m
```

On the Pi, `modprobe vivid && ls -l /dev/video*` succeeded and listed
`/dev/video0` through `/dev/video3`. This verified that Vivid could load
and that video device nodes were present. Frame capture has yet to be
tested.

## Baseline kernel configuration access

The baseline had `CONFIG_IKCONFIG=m` and `CONFIG_IKCONFIG_PROC=y`.
On the Pi, `ls -l /proc/config.gz` reported that the file was missing,
and `grep '^configs ' /proc/modules` returned no match. The planned
change is to build IKCONFIG into the kernel so `/proc/config.gz` is
available immediately after boot.

## Kernel configuration change

Using `make linux-menuconfig`, I changed `CONFIG_IKCONFIG` from `m`
(loadable module) to `y` (built into the kernel). `CONFIG_IKCONFIG_PROC`
remained enabled. `diff -u` against the saved baseline showed that
`CONFIG_IKCONFIG` was the only changed setting.

## On-board verification

The rebuilt image matched the microSD card byte for byte over the
length of the image. The Pi booted successfully and reported kernel
release `6.12.61-v8`. On the running Pi, `/proc/config.gz` was readable
without loading a module. It reported `CONFIG_IKCONFIG=y` and
`CONFIG_IKCONFIG_PROC=y`. No `configs` entry appeared in `/proc/modules`.
After booting the customized kernel, `modprobe vivid && ls -l /dev/video*`
succeeded and listed `/dev/video0` through `/dev/video3`. The virtual video
driver remained available after the kernel change.

The baseline configured `CONFIG_CAN`, `CONFIG_CAN_RAW`, and
`CONFIG_CAN_VCAN` as modules. On the rebuilt image, `modprobe vcan`
succeeded and `vcan0` already existed. After `ip link set dev vcan0 up`,
`ip link show dev vcan0` reported `UP,LOWER_UP`. CAN frame exchange was
not tested.

## Reproduce the kernel change

`buildroot/rpi3b-ikconfig.fragment` sets `CONFIG_IKCONFIG=y`.
`buildroot/rpi3b_defconfig` tells Buildroot to apply that fragment on top
of the `bcm2711` kernel preset. Copy the fragment next to the extracted
Buildroot source directory, where the defconfig expects it at
`../rpi3b-ikconfig.fragment`.

I loaded the saved defconfig in a fresh output directory and ran
`make linux-configure` there. The generated kernel `.config` contained
`CONFIG_IKCONFIG=y` and `CONFIG_IKCONFIG_PROC=y`, matching the settings
verified on the Pi.
