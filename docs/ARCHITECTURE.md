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

The ramdisk is tiny and changes rarely. Everything else is on `/data/alm`, so `tools/install.sh` updates the
system without flashing.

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
