# Security model

AL-AM-AMINE is meant to carry secrets (passwords, keys, notes) on a phone that can be lost or stolen. This page
says what protects them, and just as clearly what does **not**.

## What is protected, and how

| Asset | Protection |
|---|---|
| **Vault** (`/data/alm/vault.alm`) | Key = **Argon2i** (16 MiB, 3 passes, random 16-byte salt) of the master password. Contents sealed with **XChaCha20-Poly1305**, with the header as associated data, so any change to the file is detected. Writes are atomic (write, fsync, rename). Entries live in `mlock`ed memory, never in swap, and are wiped on lock. After 3 wrong passwords there is a back-off (5 s, doubling, up to ~85 min) that is stored on disk and survives reboots. |
| **Lock code** | Only an Argon2i hash is stored (`lock.conf`), with a persistent back-off. The code itself is never written to disk. It is passed in memory to the SD card unlock and then wiped. |
| **SD card** | Whole-card **dm-crypt** (`aes-cbc-essiv:sha256`) with a random 256-bit master key. The master key is sealed with XChaCha20-Poly1305 under `BLAKE2b(device key in /data, Argon2i(lock code, salt))`. Opening the card needs **both** the phone and your lock code. The card alone reveals nothing: its header is random-filled and has no plaintext. |
| **Factory reset** | Settings → Reset asks for the **current lock code** first (the same Argon2i check and persistent back-off as the lock; Back cancels and nothing is erased). Then it deletes the lock hash and the vault, overwrites the SD device key with random bytes and fsyncs before deleting it, unmaps an open card (swapoff, umount, dm remove, master key wiped), and the lock comes straight back asking for a new code. The phone is never left unlocked. Flash wear-levelling means an overwrite is not a guaranteed physical erase; the card stays unreadable because its sealed key needs the device key that is gone. |
| **Bluetooth keyboard** | Typed secrets are wiped from buffers after sending. |
| **Audio** | The control socket is root-only (0600). The Wi-Fi receiver is **off by default**, accepts only private addresses, and can be pinned to one sender IP. A2DP requires a paired, encrypted link. |
| **Physical access** | Optional **intruder trap**: after N wrong codes it shows a convincing decoy home screen and logs the attempt (with an optional alert to an ntfy/webhook URL you set). Optional **no USB while locked** stops `adbd` while the phone is locked. Optional **motion lock** locks on a fall or a snatch. |

Crypto comes from [Monocypher](https://monocypher.org) (audited). Randomness comes from `/dev/urandom`.

## What it does **not** protect against

Be honest with yourself about these before you trust the device:

- **Old kernel (3.0.8) and old userland daemons.** The kernel has many public local privilege-escalation bugs. If
  an attacker can run code on the phone, assume they can get root and read whatever is unlocked in memory at
  that moment. BlueZ 4.93 and the kernel's Bluetooth/L2CAP code predate fixes such as BlueBorne
  (CVE-2017-1000251). **Turn Bluetooth off, or keep the phone non-discoverable, when you are not using it.** The Wi-Fi
  supplicant is also old (KRACK-era).
- **No verified boot.** The bootloader accepts unsigned images. Someone who has the phone alone for a while could
  flash a modified boot image (an "evil maid" attack) and capture your code the next time you unlock. If the
  phone has been out of your hands, treat it as suspect.
- **`/data` is not fully encrypted.** The vault, the lock hash and the SD card key are protected as described above.
  Settings, logs, Wi-Fi configuration and the device half of the SD key are plaintext on the internal flash.
- **USB debugging is root.** The boot image runs `adbd` with `ro.secure=0`. Anyone with a cable and an unlocked or
  debuggable phone has root. **Disable USB debugging in Settings** when you are not developing, or at least enable
  *No USB while locked*.
- **A weak master password is weak.** Argon2i slows guessing down, but it cannot save a short or common password.
- **No SIM, no camera, no cloud** is part of the model: fewer radios and fewer services mean fewer ways in.

## Reporting a vulnerability

Please use **GitHub's private vulnerability reporting** (the *Security* tab of this repository → *Report a
vulnerability*), not a public issue. Include the version or commit, the steps to reproduce, and the impact.
