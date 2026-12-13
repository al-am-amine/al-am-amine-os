# Kali Linux on AL-AM-AMINE

Kali (kali-rolling, armhf) runs as a **native root chroot** on the stock 3.0 kernel. Open it from the **Kali** app
(status, hardware, tool catalogue) or type `kali` in the Terminal.

| Command | |
|---|---|
| `kali` | Kali root shell (zsh) |
| `kali CMD …` | run one command in Kali |
| `kali setup [PACK\|PKG …]` | install tools; checks the size first and always keeps 200 MB free |
| `kali setup packs` | list the packs: core net bt web pass vpn re sniff mitm dev wifi full |
| `kali remove PKG …` | uninstall and give the space back |
| `kali upgrade [all]` | bring every package up to date (see below) |
| `kali slim` | free manuals, docs, translations, caches and old logs (new packages never install them) |
| `kali tools` | installed tools by category |
| `kali hw` | the phone's hardware as Kali sees it |
| `kali status` / `kali stop` | where Kali lives / unmount everything |

Inside Kali, the same helpers are `alm-setup`, `alm-tools` and `alm-hw`.

## What the hardware allows (tested on the phone)

| | |
|---|---|
| Raw sockets | nmap SYN scans, tcpdump, arp-scan, masscan, hping3 all work |
| Wi-Fi (BCM4330, bcmdhd) | managed + AP only. **No monitor mode and no injection**: aircrack-ng works on capture files, not live |
| USB | device-only port (no USB host): external Wi-Fi adapters cannot be used |
| Bluetooth | hci0 with L2CAP/RFCOMM/BNEP/HIDP. `bluez` tools (hciconfig, hcitool, l2ping, sdptool, rfcomm) work next to the system's BlueZ 4; `sdptool browse local` sees its services |
| TUN | `/dev/net/tun` is created at start: openvpn, wireguard-go, tor |
| Go tools | gobuster, ffuf, bettercap run although Go asks for kernel 3.2+ |
| Services | no systemd here: `systemctl start/stop/status/enable NAME` runs the package's `/etc/init.d` script (ssh, postgresql for metasploit, tor, apache2…); enabled ones start the first time Kali opens after a boot |
| Linux layout | `/run` (tmpfs), `/dev/shm`, `/dev/fd`, `/dev/stdin…`, `/etc/mtab` are set up, so `<(…)`, `df` and daemons' pid files work |
| `getrandom()` | not in kernel 3.0 (it came in 3.17). `libgetrandom.so`, preloaded in Kali, answers it from `/dev/urandom`, so git and other programs that call it with no fallback work |

## Keeping Kali current

`kali upgrade` updates the package lists and brings every installed package to its newest version, after checking
that the result fits (it keeps 200 MB free for the system, like `kali setup`). It keeps the C library (`libc6`) that
this 3.0 kernel is known to run: a glibc that needed a newer system call with no fallback would stop every program in
Kali, apt included, with no way back. Packages that need the newer glibc are kept back (the count is shown); `kali upgrade all`
takes them too, at that risk.

## How it is kept small and safe

- On the system side, `alm-clean` lists what the removed Android still holds in `/data` (compiled apps, app data,
  its settings, crash dumps) and `alm-clean --do` frees it. The system's own folders and `/data/media` are never
  touched.

- apt stores package lists compressed, keeps no source cache, translations or downloaded `.deb`s (saves ~110 MB).
- `policy-rc.d` stops packages from starting their own daemons, which would collide with the system's bluetoothd/dbus.
- The `ip` command of this iproute2 cannot look an interface up by name on kernel 3.0 (`ip link show wlan0`
  fails); listing (`ip -br addr`, `ip route`) works.
- `libgetrandom.so` (`src/compat/getrandom.c`) is built with the Android NDK but for Kali's glibc: armhf,
  hard-float, no C library of its own (raw system calls). `kali` copies it to `/usr/local/lib/alm/` and adds it to
  `/etc/ld.so.preload` only after a test run shows glibc loads it. Without it, `git clone` stops with
  "unable to get random bytes for temporary file: Function not implemented".

## System self-test

`alm-selftest` (or **System → Self-test**) checks services, file permissions, open ports, Bluetooth, Wi-Fi,
the audio engine, Kali and the battery. Its exit status is the number of failures.
