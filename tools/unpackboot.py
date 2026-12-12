"""Unpack an Android boot image (the phone's own stock KERNEL partition).

usage: python unpackboot.py <boot.img> <out_dir>
Writes <out_dir>/kernel and the ramdisk tree in <out_dir>/ramdisk/.
Nothing from the stock image ships with AL-AM-AMINE: tools/build-boot.sh
takes init, adbd and ueventd from here, on your machine, for your phone.
"""
import gzip
import os
import struct
import sys

PAGE = 2048


def pages(n, page):
    return (n + page - 1) // page


def extract_cpio(data, root):
    pos = 0
    while pos + 110 <= len(data):
        hdr = data[pos:pos + 110]
        if hdr[:6] not in (b"070701", b"070702"):
            raise ValueError("not a newc cpio archive at %d" % pos)
        f = [int(hdr[6 + i * 8:14 + i * 8], 16) for i in range(13)]
        mode, size, namesize = f[1], f[6], f[11]
        name_end = pos + 110 + namesize
        name = data[pos + 110:name_end - 1].decode()
        pos = (name_end + 3) & ~3
        body = data[pos:pos + size]
        pos = (pos + size + 3) & ~3
        if name == "TRAILER!!!":
            break
        path = os.path.join(root, name)
        kind = mode & 0o170000
        if kind == 0o040000:
            os.makedirs(path, exist_ok=True)
        elif kind == 0o120000:  # symlink: the same marker file mkboot.py packs back into a link
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as fh:
                fh.write(b"!<symlink>" + body)
        elif kind == 0o100000:
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as fh:
                fh.write(body)
            try:
                os.chmod(path, mode & 0o7777)
            except OSError:
                pass


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(2)
    img = open(sys.argv[1], "rb").read()
    if img[:8] != b"ANDROID!":
        sys.exit("not an Android boot image (no ANDROID! magic)")
    ksize, _kaddr, rsize, _raddr, _s2size, _s2addr, _tags, page = struct.unpack_from("<8I", img, 8)
    page = page or PAGE
    out = sys.argv[2]
    os.makedirs(out, exist_ok=True)
    koff = page
    roff = koff + pages(ksize, page) * page
    with open(os.path.join(out, "kernel"), "wb") as fh:
        fh.write(img[koff:koff + ksize])
    rd = img[roff:roff + rsize]
    extract_cpio(gzip.decompress(rd), os.path.join(out, "ramdisk"))
    print("kernel %d bytes, ramdisk %d bytes -> %s" % (ksize, rsize, out))


if __name__ == "__main__":
    main()
