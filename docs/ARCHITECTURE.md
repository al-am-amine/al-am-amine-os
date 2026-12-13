# Architecture

## Boot

```
bootloader ─▶ stock kernel 3.0.8 + our ramdisk
              init (Android's) reads our init.rc:
                mount /system (ro), /data, tmpfs /tmp
                start adbd, alm-splash
                run /data/alm/bin/boot.sh
boot.sh ─▶ alm-shell (UI)          storage, ownership and modes on /data/alm
        ─▶ zram swap (160 MB)      Bluetooth: patchram → dbus → bluetoothd → pocket-hidd
alm-shell ─▶ alm-audio (on demand, restarted if it dies), SD card watcher, Wi-Fi
```

### Our own init (alm-init), replacing Android's

`tools/build-boot.sh --own-init` makes `/init` our program (`src/init/alm-init.c`, static, ~280 KB) instead of
Android's. It does only what this system uses from Android's init and ueventd:

- `/proc`, `/sys`, `/dev` (tmpfs) and `/dev/pts`. Device nodes come from `/sys/devices/*/uevent` at boot and from
  kernel uevents after that, with the owners and modes of the `ueventd*.rc` rules in the ramdisk, the
  `/dev/block/platform/<host>/by-name` links and firmware requests answered.
- The mounts, environment, loopback and USB gadget that `init.rc` held.
- A property area in the exact format Android 4.1's bionic reads (`ANDROID_PROPERTY_WORKSPACE`), loaded from
  `/default.prop`, `build.prop`, `/data/property/persist.*` and `androidboot.*` on the kernel command line, plus a
  `property_service` socket. The binaries still taken from `/system` (adbd, bluetoothd, dhcpcd, wpa_supplicant)
  therefore run unchanged, `setprop ctl.start/ctl.stop adbd` still switches adbd, and dhcpcd still publishes DNS.
  Only root may start or stop services.
- adbd (restarted if it dies, every 5 s once it keeps dying), the splash and `boot.sh`; orphans are reaped.

Ways back, with no PC needed: hold **Volume Down** while the phone starts and Android's init (kept as
`/init.android`, reading the same `init.rc`) runs instead. After three boots in a row that never reach the shell's
first frame, alm-init stands aside by itself (`/data/alm/init.disabled`; delete it to try again). A boot is
counted as good 90 s in, when the shell has drawn and (on a cable, with adb on) USB is configured; otherwise
alm-init reboots and counts the try. If `/system` or `/data` cannot be mounted it hands over to Android's init at
once, and the kernel gets `panic=5` so a crash reboots (and is counted) instead of hanging. The stock Android in
the RECOVERY slot stays the last resort, with a copy of the previous boot image in `/data/alm/rollback/`.

Checks on a running phone, none of which touch the running system:
- `alm-init coldboot` lists device nodes that would differ from the current `/dev`;
- `alm-init devtest` builds a whole `/dev` for real in a private mount namespace and compares every node
  (type, number, mode, owner) with the running one;
- `alm-init props-test /system/bin/getprop` checks the property area with Android's own reader;
- `alm-init service-test "setprop a b; getprop a"` runs commands against its own property service.

Measured on the GT-S7262 (2026-12-13), booted by alm-init: 227 of 227 device nodes identical to what Android's
ueventd made, coldboot 198 ms, adbd/shell/audio up at 2.8/2.9/3.2 s (the same as with Android's init), Bluetooth,
A2DP, Wi-Fi (firmware load), setprop/getprop and orphan reaping working, health check "boot good".

What still comes from Android after this: the 3.0 kernel (it is the hardware driver layer; Samsung's source would
be needed to rebuild it), adbd, and the daemons kept in `tools/system-keep.txt`. Each is replaced on its own.

The ramdisk is tiny and changes rarely. Everything else is on `/data/alm`, so `tools/install.sh` updates the
system without flashing.

The splash keeps animating until the shell's first frame is ready; the shell then stops it. The shell's boot
screen opens on the splash's exact picture (`logo_backdrop()` and the same mark, name and place), and the mark and
name glide into the system check, so the screen never goes dark between the two. boot.sh does its housekeeping at
nice 10 while that animation plays. Animations never stand in the way of work: a touch or key skips the boot screen to
the lock at once, and slow frames cannot stretch it past ~4 s of real time, nor a page transition past 320 ms (both
hold back touches while they play).

## Power

The kernel is Android's 3.0 with earlysuspend and wakelocks. Ten seconds after the screen turns off (a quick
re-wake stays instant), the shell writes `mem` to `/sys/power/state`: the panel, touch controller, accelerometer and
memory clock power down, Wi-Fi enters power save, and the SoC suspends when no wakelock is held (never while USB is
connected). Wakelocks: `alm-shell` while the hotspot is on or a command runs in the terminal, `alm-audio` while its
output is open. Input devices use `EVIOCSSUSPENDBLOCK`, so a waking key is never lost. Waking from suspend costs
~0.5 s while the panel re-initialises. The re-lock delay is measured on `CLOCK_BOOTTIME`, which counts suspended time.
Background polling slows down with the screen off, and no poll starts a process.

Nothing wakes the radios on a timer. The keyboard daemon used to rewrite the Bluetooth class and scan mode every 20 s
(bluetoothd resets them); each write kept the UART, and with it the `bluesleep` wakelock, busy for ~6 s. It now
watches the controller's Command Complete events on a raw HCI socket and answers only a change another program made.
What still wakes a sleeping phone is traffic from outside: a router that pings its clients costs one ~1 s
`wlan_rx_wake` per ping. The CPU clock is fixed at 1 GHz by this kernel's DVFS (it accepts no lower step), so idle
power comes from suspend, not from the governor. System shows the share of time spent fully suspended and the charge
used since the cable came out.

## The interface (`alm-shell`)

- **Rendering:** software rasteriser into a 480×800 back buffer (`gfx.c`). It does anti-aliased rounded rects with
  precomputed corner coverage, capsules and discs (`line_aa`, `disc_aa`), gradients, and TrueType text through
  stb_truetype with a glyph cache. A fallback font chain covers world scripts, with Arabic shaping and RTL runs.
- **Presenting:** on this panel `FBIOPAN_DISPLAY` blocks for ~16.5 ms while the frame is sent to the LCD. A flip thread
  does the pan while the UI thread draws the next frame (double buffering through the framebuffer's two pages).
- **Frame pacing:** the frame clock is quantised to whole panel periods, so animations advance in equal steps. A
  page transition never advances more than one period per frame: a slow first frame delays the slide by one frame
  instead of making it jump. The leaving page is captured once into a snapshot, so each transition frame
  draws only one live page.
- **Input:** multi-touch from the kernel's event stamps, resampled to the frame time (no judder from input/vsync
  beat). `ui_drag()` decides who owns a gesture: a scroll view takes vertical swipes, a slider takes horizontal
  drags, and a tap on a slider jumps the value.
- **Immediate-mode widgets** (`ui.c`): rows, cards, toggles, segmented controls, fields, scroll views with momentum,
  and an on-screen keyboard (multi-touch, Arabic layout, symbol pages).
- **Never block a frame:** anything that talks to a daemon or the disk runs on a worker thread: Settings status,
  the Audio app, the Argon2 key derivation of the lock, the SD card watcher.

## Daemons

| | |
|---|---|
| `alm-audio` | Three threads: the A2DP sink (L2CAP PSM 25, AVDTP signalling, SBC decode), the Wi-Fi receiver (UDP 4010, Scream format) and the output thread (SCHED_FIFO; jitter buffer; drift control drops or repeats one frame per period; DSP; raw ALSA ioctls). It is controlled through `/tmp/alm/audio.sock` (root only). See [AUDIO.md](AUDIO.md). |
| `pocket-hidd` | Registers an SDP keyboard record with BlueZ 4, sets the device class (keyboard + audio), and listens on HID PSMs 0x11/0x13. It types text from a local socket, with Unicode entry modes per PC OS. |
| SD watcher (in `alm-shell`) | Detects `mmcblk1`, opens the dm-crypt volume with the key handed over by the lock at unlock, mounts `/sdcard`, enables swap and keeps rolling backups of the vault and settings. On removal it tears everything down and wipes the key. |

## Files on the phone

```
/data/alm/alm-shell        the UI
/data/alm/bin/             alm-audio alm-run alm-hci alm-wifi busybox(+applets) boot.sh bt-up.sh ...
/data/alm/vault.alm        the vault (see SECURITY.md)
/data/alm/lock.conf        Argon2i hash of the lock code + back-off state
/data/alm/settings.conf    settings
/data/alm/audio.conf       audio settings
/data/alm/sd.key           device half of the SD card key
/data/pocket/pocket-hidd   Bluetooth keyboard daemon
/tmp/alm/                  logs, sockets, screenshots (tmpfs)
```
