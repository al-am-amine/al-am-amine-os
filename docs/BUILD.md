# Building

## Toolchain

Everything is cross-compiled with the **Android NDK r25–r28** (developed on r28) as **static armv7 + NEON**
binaries for API 21. They need no shared libraries on the phone, so they keep working after stock Android is removed.

> **Do not use NDK r29 or newer.** Its static libc aborts at start-up on the phone's 3.0 kernel
> (`arc4random … MADV_WIPEONFORK failed`). `tools/env.sh` picks the newest NDK ≤ r28 it finds and warns otherwise.

`tools/env.sh` finds the NDK and adb in the usual SDK locations. Override them if needed:

```sh
export NDK_BIN=$HOME/Android/Sdk/ndk/28.2.13676358/toolchains/llvm/prebuilt/linux-x86_64/bin
export ADB=/path/to/adb
export ANDROID_SERIAL=<serial>     # if more than one device is connected
```

## Programs

```sh
bash tools/build.sh                 # all programs (same as `make`)
bash tools/build.sh alm-shell       # just one
```

| Program | Source | Role |
|---|---|---|
| `alm-shell` | `src/*.c` | the whole interface: apps, lock, vault, SD crypto, terminal |
| `alm-audio` | `src/audio/` | audio daemon: A2DP sink, Wi-Fi PCM receiver, DSP, ALSA output |
| `alm-splash` | `src/splash.c` | boot animation, started by `init` from the ramdisk |
| `alm-run` | `src/alm-run.c` | daemon launcher: detach, log, groups, init-style sockets |
| `alm-hci` | `src/alm-hci.c` | small HCI tool: name, scan mode, power |
| `alm-wifi` | `src/alm-wifi.c` | Wi-Fi client/hotspot control used by scripts |
| `pocket-hidd` | `hidd/hidd.c` | Bluetooth HID keyboard daemon (talks to BlueZ 4) |
| `hidctl` | `hidd/hidctl.c` | command line for pocket-hidd |

## Tests

```sh
bash tools/build.sh check
```

These are unit tests for the vault (round trip, wrong password, tamper detection, throttle) and the audio DSP (exact
gain, balance, transparent flat EQ, limiter ceiling, mute). They build with your native `cc`. Where there is none,
the script builds them for the phone and runs them there.

`tests/` also holds on-device probes used during development (touch/key injection, framebuffer benchmark, ALSA
and dm-crypt probes, SBC comparison). Each file says what it does in its first line.

## Dev loop

```sh
bash tools/dev.sh build            # compile
bash tools/dev.sh run              # push + restart alm-shell, print its log
bash tools/dev.sh shot NAME        # screenshot -> out/scratch/NAME.png
bash tools/dev.sh tap X Y          # inject a tap
bash tools/dev.sh key back|home|power
```

Run `alm-shell` with `ALM_TRACE=1` to get per-frame timing lines (`frame draw=… present=…`, `trans …`,
`pan took=… since=…`). When measuring, inject input with one native process (`tests/touch.c`, `tests/key.c`).
A burst of `sendevent` processes skews the numbers on a single-core CPU.
