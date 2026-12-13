# ESP32 inside the GT-S7262 (plan)

Goal: an ESP32 soldered in place of the unused camera, giving the system two more cores for offloaded work, a
second Wi-Fi radio and a second Bluetooth radio. Nothing here is built yet: this page holds what was measured on
the phone and the plan that follows from it.

## What the phone offers (measured 2026-12-13, kernel 3.0.8)

| Resource | State | Use |
|---|---|---|
| `ttyS0` | Bluetooth (BCM4330), busy | - |
| `ttyS1` | free (tx 0 / rx 0), but the kernel command line says `console=ttyS1` | debug console; usable once `console=` is dropped from our boot image |
| `ttyS2` | free (tx 0 / rx 0) | **the ESP32 link** |
| `i2c-1` | camera bus: sensors at 0x20 and 0x21 | free once the camera is out; a slow side channel |
| GPIO | `/sys/class/gpio` export works (`CONFIG_GPIO_SYSFS=y`); the camera's lines are not claimed | ESP32 reset (EN) and boot-mode (GPIO0), a wake line |
| SPI | `spi0.0`-`spi2.0` exist, but `CONFIG_SPI_SPIDEV` is off | not reachable from userspace without a kernel module |
| `/dev/tun` | present | the ESP32's Wi-Fi as a network interface |
| `CONFIG_BT_HCIUART_H4=y` | present | the ESP32's Bluetooth as `hci1` |
| `CONFIG_BT_HCIVHCI` | off | (no virtual HCI: the UART route above is the way) |
| `CONFIG_MODULES=y`, `MODVERSIONS=y` | present | modules are possible but must match this kernel's symbol versions |

## Limits, stated plainly

- The ESP32's two cores cannot become Linux CPUs: a different instruction set (Xtensa or RISC-V) and no shared
  memory. They run their own firmware and take work handed to them over the link (hashing, packet filtering, radio
  work, timing-critical I/O).
- Signal levels: the SC6820i's pads are most likely 1.8 V, the ESP32's 3.3 V. A level shifter (e.g. TXB0104) or a
  measurement proving 3.3 V is required before connecting anything.
- Power: from the battery line through a 3.3 V LDO able to give ~500 mA peaks (Wi-Fi transmit), with the ESP32
  held in reset or deep sleep when unused, or battery life suffers.
- UART speed bounds the extra Wi-Fi: ~3 Mbit/s at most on `ttyS2` (to be measured).

## Plan

1. Hardware: which ESP32 module (ESP32, -S3, -C3, -C6...) and photos of the board around the camera connector and
   `ttyS2`'s pads, to find the solder points.
2. ESP32 firmware (ESP-IDF; not installed on this PC yet): one UART carrying framed channels - control, network
   frames, HCI - or the stock ESP-Hosted / HCI-UART firmware where it fits.
3. Phone side, in this repo: `alm-espd` (opens `ttyS2`, resets the ESP32 through GPIO, splits the channels,
   creates a TAP interface on `/dev/tun` for its Wi-Fi), `hciattach`-style H4 attach for `hci1`, and a page in
   the shell (state, radios on/off, firmware update).
