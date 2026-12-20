<p align="center">
  <img src="brand/banner.svg" alt="AL-AM-AMINE — a hand-written, encrypted pocket OS" width="100%">
</p>

<p align="center">
  <a href="../../actions/workflows/build.yml"><img src="../../actions/workflows/build.yml/badge.svg" alt="build"></a>
  <img src="https://img.shields.io/badge/device-GT--S7262-409cff" alt="device: GT-S7262">
  <img src="https://img.shields.io/badge/language-C-707aff" alt="C">
  <img src="https://img.shields.io/badge/license-MIT-38cce8" alt="MIT">
</p>

**AL-AM-AMINE** turns an old Samsung Galaxy Star Pro (GT-S7262, 2013, single-core 1 GHz, 430 MB RAM)
into a small, private pocket computer: an encrypted password vault that types into your PC over
Bluetooth, an encrypted SD card, a Bluetooth/Wi-Fi audio receiver for your speakers, a real terminal,
and a 60 fps interface. It is **not an Android app or a ROM**: the user interface, the
graphics, the crypto plumbing, the audio engine, the daemons and PID 1 itself are about 15,000 lines of hand-written C for
this phone, started by its own `init` (alm-init) directly from the boot image. No Java, no framework, no apps you didn't write.

<p align="center"><img src="docs/screenshots/showcase.png" alt="Lock screen, home, Audio, equalizer and Symbols" width="100%"></p>

## What it does

| | |
|---|---|
| **Vault** | Passwords, e-mail logins, keys, notes and cards in one file sealed with **Argon2i (16 MiB) + XChaCha20-Poly1305**. Lives in locked memory, never in swap. Brute-force back-off survives reboots. |
| **Keyboard** | The phone is a **Bluetooth keyboard**: send a password from the vault, or type with the phone. Non-ASCII characters go through each OS's Unicode input (Windows, Linux, macOS). |
| **Lock** | PIN, password, pattern (anti-aliased, magnetic dots) or **knock** (taps + rhythm). The secret only ever exists as an Argon2 hash. Optional **intruder trap**: after N wrong codes it shows a decoy home screen and logs the attempt. **Factory reset** in Settings asks for the current code before it erases anything. |
| **SD card** | The whole card is **dm-crypt AES** with a key sealed by your lock *and* a secret on the phone. On its own the card reveals nothing. Holds files, music, encrypted swap and automatic vault backups. |
| **Audio** | **Bluetooth A2DP receiver** (own SBC decoder) and **lossless Wi-Fi receiver** (Scream, up to 24-bit/96 kHz) to the headphone jack or speaker. Double-precision DSP: 10-band EQ, presets, bass/treble, balance, crossfeed, limiter, TPDF dither. |
| **Kali** | Kali Linux as a native root chroot, with a tool centre: 58 tools in 10 categories, one tap to run or install, size-checked packs, and a live view of what the hardware allows. See [docs/KALI.md](docs/KALI.md). |
| **Terminal** | Own VT100 emulator on a pty, with quick commands for long tool lines. |
| **Network** | Wi-Fi client with DHCP/DNS/NTP, a Wi-Fi hotspot with NAT, ping and tools. |
| **Symbols** | Search 4,577 symbols and emoji by name. Arabic shaping and right-to-left text in the UI. |
| **System** | CPU, memory and power at a glance, and a full **self-test** of every layer. Power menu, screenshots, quick panel. |
| **Power** | Real sleep: with the screen off the panel, touch, sensor and memory clock power down and the phone suspends unless sound plays, the hotspot serves or a command runs. Nothing polls by starting processes. |

The phone has **no SIM and no camera in this build, by design**. It is a security device, not a phone.

## How it is built

```
 boot image (KERNEL partition)        /data/alm (userland, updatable without flashing)
 ┌───────────────────────────┐        ┌──────────────────────────────────────────────┐
 │ stock Samsung kernel 3.0  │        │ alm-shell   UI, apps, lock, vault, SD crypto │
 │ alm-init (PID 1) + adbd   │──────▶ │ alm-audio   A2DP sink · Wi-Fi PCM · DSP      │
 │ our init.rc + alm-splash  │  boot  │ pocket-hidd Bluetooth HID keyboard (BlueZ 4) │
 └───────────────────────────┘        │ alm-wifi · alm-hci · alm-run · busybox       │
                                      └──────────────────────────────────────────────┘
 /system keeps only what the daemons need: 23 MB of the original 509 MB.
```

Everything is static armv7 C with no runtime dependencies. Drawing is a software rasteriser on the framebuffer with
a page-flip thread for a steady 60 fps on one 1 GHz core. Details are in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Get started

> **You need:** a GT-S7262 that you own, **already rooted** (this project does not ship a root exploit), a PC
> with `adb` and the Android NDK, and some patience. This replaces the phone's operating system. Read
> [docs/INSTALL.md](docs/INSTALL.md) completely before you start, and **back up every partition first**.

```sh
git clone https://github.com/al-am-amine/al-am-amine-os && cd al-am-amine-os
bash tools/build.sh          # or: make — builds everything into out/
bash tools/build.sh check    # unit tests: vault crypto + audio DSP
bash tools/fetch-deps.sh     # busybox (and optional Alpine) from the official Alpine mirror
bash tools/install.sh        # push the userland to the phone and start it
```

Prebuilt binaries for every release are on the [Releases](../../releases) page.

| Guide | |
|---|---|
| [INSTALL](docs/INSTALL.md) | backup, userland install, boot image, removing stock Android, rescue |
| [BUILD](docs/BUILD.md) | toolchain, programs, tests, dev loop |
| [ARCHITECTURE](docs/ARCHITECTURE.md) | boot, UI engine, frame pacing, each daemon |
| [SECURITY](docs/SECURITY.md) | threat model, crypto, what it does **not** protect against |
| [AUDIO](docs/AUDIO.md) | Bluetooth and Wi-Fi receivers, the DSP chain, PC setup |
| [KALI](docs/KALI.md) | Kali commands, tool packs, what the hardware allows, self-test |

## Status

This is a personal project published so others can use and learn from it. It runs daily on one phone.

- **Tested on the device:** boot by our own init (alm-init), UI and transitions, all lock types, vault, Bluetooth keyboard to a PC, Wi-Fi and
  hotspot, terminal with Kali, encrypted SD card (on a loop-device test card), audio engine with Wi-Fi PCM, DSP, Audio app,
  removing stock Android.
- **Written, not yet tested end-to-end:** Bluetooth audio streamed from a phone, a physical SD card, motion lock,
  the code prompt before a factory reset (built, analyzer-clean and unit-tested, not yet run on the phone).
- **Only the GT-S7262 is supported.** Other phones need their own kernel interfaces (display, touch, audio,
  Bluetooth chip), but the UI and crypto code are portable C.

## العربية

**AL-AM-AMINE** نظام تشغيل مكتوب بالكامل بلغة C لهاتف Samsung Galaxy Star Pro (GT-S7262). يحوّله إلى جهاز جيب آمن: خزنة كلمات مرور مشفّرة تكتب في الكمبيوتر عبر البلوتوث، وبطاقة SD مشفّرة بالكامل، ومستقبل صوت بلوتوث ووايفاي بدقة عالية مع معادل كامل، وطرفية حقيقية، وواجهة بسرعة 60 إطاراً. ليس تطبيقاً ولا ROM أندرويد، بل نظام خاص يقلع مباشرة من صورة الإقلاع. اقرأ [دليل التثبيت](docs/INSTALL.md) قبل البدء، واحفظ نسخة من كل أقسام الهاتف أولاً.

## License

[MIT](LICENSE) © AL-AM-AMINE. Third-party code keeps its own license: [Monocypher](third_party/monocypher)
(BSD-2-Clause or CC0) and [stb_truetype](third_party/stb) (MIT or public domain). No Samsung or Android
files are in this repository: the build takes them from your own phone.
