#!/usr/bin/env bash
# Write a boot image to the KERNEL partition and verify it by reading it back.
#   tools/flash-boot.sh out/alm-boot.img
# If the md5 of what was written differs, the script says so and does NOT reboot:
# write your backup/KERNEL.img back the same way before rebooting.
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
need_adb
IMG=${1:?usage: tools/flash-boot.sh boot.img}
pcmd5() { if command -v md5sum >/dev/null; then md5sum "$1" | cut -d' ' -f1; else md5 -q "$1"; fi; }
size=$(wc -c < "$IMG")
want=$(pcmd5 "$IMG")
B=/data/alm/bin/busybox
"$A" shell "su -c 'test -x $B'" || B=/data/local/tmp/alm-busybox
[ "$B" = /data/alm/bin/busybox ] || { "$A" push out/busybox $B >/dev/null; "$A" shell "su -c 'chmod 755 $B'"; }
dev=$("$A" shell "su -c '$B readlink -f /dev/block/platform/*/by-name/KERNEL'" | tr -d '\r')
[ -n "$dev" ] || { echo "KERNEL partition not found"; exit 1; }
part=$("$A" shell "su -c '$B blockdev --getsize64 $dev'" | tr -d '\r')
case "$part" in ''|*[!0-9]*) echo "cannot read the size of $dev"; exit 1 ;; esac
[ "$size" -le "$part" ] || { echo "image ($size bytes) is larger than $dev ($part bytes): not written"; exit 1; }
"$A" push "$IMG" /data/local/tmp/boot.img >/dev/null
"$A" shell "su -c '$B dd if=/data/local/tmp/boot.img of=$dev bs=4096 2>/dev/null; $B sync'"
got=$("$A" shell "su -c '$B dd if=$dev bs=$size count=1 2>/dev/null | $B md5sum'" | tr -d '\r' | cut -d' ' -f1)
"$A" shell "su -c '$B rm /data/local/tmp/boot.img'"
if [ "$got" = "$want" ]; then echo "KERNEL ($dev) written and verified: $got"
else echo "VERIFY FAILED (wrote $want, read $got). Do not reboot; flash backup/KERNEL.img again."; exit 1; fi
