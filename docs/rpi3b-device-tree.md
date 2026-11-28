# Raspberry Pi 3B Device Tree and I²C

[Issue #6 · Explore Device Tree and integrate a platform interface](https://github.com/AnaZec/automotive-edge-ai-platform/issues/6)

## Objective

Enable the Raspberry Pi 3B's I²C controller through Device Tree and verify
that Linux binds the controller driver, registers the adapter, and exposes
it to userspace. The test covers controller initialization. No external
I²C peripheral was attached.

## Inspect the live Device Tree

The running Buildroot image identified the board as `Raspberry Pi 3 Model B
Rev 1.2`. The root `compatible` property contained `raspberrypi,3-model-b`
and `brcm,bcm2837`.

The live tree had an `i2c1` alias. I used it to find the controller and
inspect its properties on the Pi:

```sh
node=$(tr -d '\000' < /proc/device-tree/aliases/i2c1)
printf 'Node: %s\n' "$node"
tr '\000' '\n' < "/proc/device-tree${node}/compatible"
tr '\000' '\n' < "/proc/device-tree${node}/status"
```

| Item | Baseline value | Meaning |
|---|---|---|
| `i2c1` alias | `/soc/i2c@7e804000` | Points to the controller node in the Device Tree. |
| `compatible` | `brcm,bcm2835-i2c` | Identifies the controller for driver matching. |
| `status` | `disabled` | The controller was disabled in the live tree. |

A Device Tree node describes hardware. Its properties give Linux
information about that hardware. The `compatible` property helps Linux
match the node to a driver, and `status` determines whether the node is
available for use.

## Check kernel support

I read `/proc/config.gz` on the Pi and confirmed that the running kernel
already included the required support:

| Kernel setting | Value | Role |
|---|---|---|
| `CONFIG_I2C` | `y` | Core I²C support built into the kernel. |
| `CONFIG_I2C_BCM2835` | `m` | Loadable driver for the Broadcom I²C controller. |
| `CONFIG_I2C_CHARDEV` | `m` | Loadable module that exposes adapters as `/dev/i2c-*`. |

The driver was already available, so enabling the controller required a
firmware configuration change.

## Enable the controller

I mounted the SD card's FAT boot partition (`/dev/mmcblk0p1`) on the Pi
over SSH, backed up its `config.txt`, and added one line:

```ini
dtparam=i2c_arm=on
```

`i2c_arm` is the firmware parameter name. `i2c1` is the alias I used to
inspect the resulting controller node in Linux. After unmounting the boot
partition and rebooting, the same node reported `status = "okay"`.

## Verify initialization on the Pi

I ran these commands on the Pi after reboot:

```sh
modprobe i2c-bcm2835
modprobe i2c-dev
ls -l /sys/bus/i2c/devices/
ls -l /dev/i2c-1
ls -l /sys/bus/platform/devices/3f804000.i2c/driver
dmesg | grep -iE 'i2c|3f804000'
```

| Evidence | Observed result |
|---|---|
| Live Device Tree | `/soc/i2c@7e804000/status` changed from `disabled` to `okay`. |
| Controller driver binding | The `driver` symlink for `3f804000.i2c` pointed to `i2c-bcm2835`. |
| Adapter registration | `/sys/bus/i2c/devices/i2c-1` pointed to the adapter under `3f804000.i2c`. |
| Userspace interface | `/dev/i2c-1` existed after loading `i2c-dev`. |
| Kernel log | `i2c_dev: i2c /dev entries driver` confirmed initialization of the userspace I²C access module. |

The kernel log showed `i2c-dev` initialization. The sysfs links verified
the controller-specific driver binding and adapter registration. No
controller-specific probe message was captured, and no I²C transaction
with an external device was tested.

## Reproduce the change

`buildroot/rpi3b-config.txt` is based on Buildroot's
`board/raspberrypi3-64/config_3_64bit.txt` template. Its only functional
addition is `dtparam=i2c_arm=on`. The project defconfig selects the file
through:

```text
BR2_PACKAGE_RPI_FIRMWARE_CONFIG_FILE="../rpi3b-config.txt"
```

Before building, copy `buildroot/rpi3b-config.txt` from the project repo
to the directory directly above the extracted Buildroot source tree.
See [the Buildroot guide](buildroot-rpi3b.md) for the full build procedure.

I loaded the project defconfig into a fresh output directory and ran
`make rpi-firmware`. The staged `images/rpi-firmware/config.txt` contained
`dtparam=i2c_arm=on`. This verified that the saved recipe picks up the
same setting that was tested directly on the Pi's SD card.

[Reference · Raspberry Pi Device Tree configuration](https://www.raspberrypi.com/documentation/computers/configuration.html#device-trees-overlays-and-parameters)