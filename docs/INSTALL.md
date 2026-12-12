# Installing AL-AM-AMINE

> **This replaces the operating system of your phone.** Read the whole page first. Everything here was done
> on a real GT-S7262, but you are responsible for your device. Never skip the backup.

## What you need

- A **Samsung Galaxy Star Pro GT-S7262** that you own. Other models are not supported.
- **Root** on that phone (`adb shell su -c id` prints `uid=0`). This project does not ship a root
  method. Use one you trust.
- A PC (Linux, macOS, or Windows with Git Bash) with **adb**, the **Android NDK r25 or newer**, Python 3 and curl.
- USB debugging enabled on the phone.
- Optional: a microSD card that will stay in the phone. It will be erased and encrypted.

## 1. Back up every partition

```sh
bash tools/fetch-deps.sh --no-alpine   # static busybox for the phone
bash tools/backup.sh                    # every partition -> backup/<NAME>.img, md5-verified
```

`userdata` (your Android apps and data) is skipped unless you add `--with-userdata`. Copy `backup/` somewhere safe,
**off the phone**. It is the only way back to stock: `backup/KERNEL.img` is your stock boot image, and the rest
can be restored in Download mode (Odin or Heimdall).

## 2. Build

```sh
bash tools/build.sh          # every program into out/ (or: make)
bash tools/build.sh check    # unit tests
```

See [BUILD.md](BUILD.md) if the NDK is not found.

## 3. Install the userland

```sh
bash tools/fetch-deps.sh     # busybox + optional Alpine rootfs (terminal add-on)
bash tools/install.sh        # pushes everything to /data/alm and starts the UI
```

The interface starts on top of Android at once. Set your lock first (**Settings → Screen lock**). Everything
encrypted (vault, SD card) is bound to it.

## 4. Boot straight into AL-AM-AMINE

The boot image is your phone's **own** stock kernel plus a small ramdisk: Android's `init`/`adbd` taken from your
image, plus our `init.rc`, splash and fonts. Nothing from Samsung is downloaded or shipped.

```sh
bash tools/build-boot.sh backup/KERNEL.img     # -> out/alm-boot.img
bash tools/flash-boot.sh out/alm-boot.img      # writes KERNEL, reads it back, compares md5
adb shell su -c 'busybox reboot -f'
```

`flash-boot.sh` refuses to report success unless the md5 read back from the partition matches. If it ever
fails, **do not reboot**: run `tools/flash-boot.sh backup/KERNEL.img` to put the stock image back.

At boot, `init` mounts `/system` and `/data`, starts `adbd` and the splash, then runs `/data/alm/bin/boot.sh`.
That script starts the UI, storage, zram swap, Bluetooth and Wi-Fi. Because it lives on `/data`, you update the
system with `tools/install.sh` without flashing again.

## 5. Remove stock Android (optional, recommended)

With the boot image installed, Android's framework never runs, but it is still on `/system` (≈ 509 MB). This step
keeps only what AL-AM-AMINE uses and deletes the rest:

```sh
adb push tools/system-keep.txt tools/system-strip.sh /data/local/tmp/
adb shell su -c 'sh /data/local/tmp/system-strip.sh /data/local/tmp/system-keep.txt'        # dry run
adb shell su -c 'sh /data/local/tmp/system-strip.sh /data/local/tmp/system-keep.txt --do'   # for real
```

What stays is listed in [`tools/system-keep.txt`](../tools/system-keep.txt): the Bluetooth stack (BlueZ 4, dbus,
the chip firmware loader), Wi-Fi (wpa_supplicant, dhcpcd, hostapd, dnsmasq, iptables, driver module and
firmware), `make_ext4fs`/`e2fsck` for the SD card, their 26 shared libraries, the fallback fonts and time zones.
`/system` drops to about 23 MB. After this, Android's toolbox commands (`ls`, `cp`...) are gone from
`/system/bin`, so use `/data/alm/bin` (busybox) in your adb shell:

```sh
adb shell su -c 'export PATH=/data/alm/bin:$PATH; ls /data/alm'
```

## 6. The SD card

Insert the card, then go to **Settings → SD card → Erase and encrypt card**. Tap twice within 4 s to confirm, then
unlock. The card gets a header, a dm-crypt AES volume and an ext4 file system, and it is mounted at `/sdcard`
on every unlock. It holds `home/`, `music/`, encrypted swap (cards ≥ 2 GB) and automatic vault backups.

## Rescue

- **adb always works** while USB debugging is enabled in Settings: `adbd` lives in the boot image.
- **Bad boot image:** if the phone does not boot, enter Download mode (Volume Down + Home + Power) and write
  `backup/KERNEL.img` back with Odin or Heimdall.
- **Back to stock entirely:** restore the `backup/` images in Download mode. If you removed stock Android, that
  includes `system.img`.
