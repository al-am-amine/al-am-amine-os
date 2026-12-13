"""Build an AL-AM-AMINE boot image: stock Samsung kernel + our own ramdisk.

usage: python mkboot.py <ramdisk_dir> <kernel_from.img> <out.img>
The ramdisk directory is packed as newc cpio (all files root:root), gzip'd,
and wrapped in the same Android boot header layout the stock image uses.
"""
import gzip
import hashlib
import os
import stat
import struct
import sys

PAGE = 2048
KERNEL_ADDR, RAMDISK_ADDR, TAGS_ADDR = 0x8000, 0x1000000, 0x100
CMDLINE = b"console=ttyS1,115200n8"

# explicit modes for files that must be executable / private
MODES = {
    "init": 0o750, "init.android": 0o750, "init.rc": 0o750, "sbin": 0o750, "default.prop": 0o644,
}


def cpio_entry(name, mode, data=b"", ino=[300000]):
    ino[0] += 1
    nb = name.encode() + b"\0"
    hdr = b"070701" + b"".join(b"%08x" % v for v in (
        ino[0], mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(nb), 0))
    out = hdr + nb
    out += b"\0" * ((4 - len(out) % 4) % 4)
    out += data
    out += b"\0" * ((4 - len(data) % 4) % 4)
    return out


def pack_ramdisk(root):
    blob = b""
    for dirpath, dirs, files in os.walk(root):
        dirs.sort()
        rel_dir = os.path.relpath(dirpath, root).replace("\\", "/")
        if rel_dir != ".":
            blob += cpio_entry(rel_dir, stat.S_IFDIR | MODES.get(rel_dir, 0o755))
        for f in sorted(files):
            rel = (f if rel_dir == "." else rel_dir + "/" + f)
            p = os.path.join(dirpath, f)
            data = open(p, "rb").read()
            if data.startswith(b"!<symlink>"):  # our marker file for symlinks
                blob += cpio_entry(rel, stat.S_IFLNK | 0o777, data[10:].strip())
                continue
            if rel in MODES:
                mode = MODES[rel]
            elif rel.startswith(("sbin/", "alm/bin/")) or data[:4] == b"\x7fELF":
                mode = 0o755
            else:
                mode = 0o644
            blob += cpio_entry(rel, stat.S_IFREG | mode, data)
    blob += cpio_entry("TRAILER!!!", 0)
    return gzip.compress(blob, 9)


def kernel_of(img):
    d = open(img, "rb").read()
    assert d[:8] == b"ANDROID!"
    ks = struct.unpack("<I", d[8:12])[0]
    return d[PAGE:PAGE + ks]


def pad(b):
    return b + b"\0" * ((PAGE - len(b) % PAGE) % PAGE)


def main():
    root, kimg, out = sys.argv[1:4]
    kernel = kernel_of(kimg)
    ramdisk = pack_ramdisk(root)
    sha = hashlib.sha1()
    for blob in (kernel, ramdisk, b""):
        sha.update(blob)
        sha.update(struct.pack("<I", len(blob)))
    hdr = b"ANDROID!" + struct.pack("<10I", len(kernel), KERNEL_ADDR, len(ramdisk), RAMDISK_ADDR,
                                     0, 0, TAGS_ADDR, PAGE, 0, 0)
    hdr += b"\0" * 16                     # board name
    # extra kernel options from the environment (build-boot --own-init adds panic=5)
    cmd = CMDLINE + ((" " + os.environ["ALM_CMDLINE"]).encode() if os.environ.get("ALM_CMDLINE") else b"")
    hdr += cmd.ljust(512, b"\0")
    hdr += sha.digest().ljust(32, b"\0")
    img = pad(hdr) + pad(kernel) + pad(ramdisk)
    open(out, "wb").write(img)
    print(f"{out}: {len(img)} bytes (kernel {len(kernel)}, ramdisk {len(ramdisk)})")
    if len(img) > 10 * 1024 * 1024:
        sys.exit("image larger than the 10 MiB partition")


if __name__ == "__main__":
    main()
