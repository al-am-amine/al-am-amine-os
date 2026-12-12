#!/usr/bin/env bash
# Back up every partition of the phone to backup/<NAME>.img, each verified by md5.
# Run this BEFORE anything else. userdata (your apps/data, ~1.3 GB) is skipped
# unless you pass --with-userdata. Needs root and out/busybox (tools/fetch-deps.sh).
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
need_adb
[ -f out/busybox ] || { echo "out/busybox missing: run tools/fetch-deps.sh first"; exit 1; }
mkdir -p backup
T=/data/local/tmp/alm-backup
B=$T/busybox
"$A" shell "su -c 'mkdir -p $T'" >/dev/null
"$A" push out/busybox $T/busybox >/dev/null
"$A" shell "su -c 'chmod 755 $B'" >/dev/null
names=$("$A" shell "su -c '$B ls /dev/block/platform/*/by-name/'" | tr -d '\r')
pcmd5() { if command -v md5sum >/dev/null; then md5sum "$1" | cut -d' ' -f1; else md5 -q "$1"; fi; }
for n in $names; do
  [ "$n" = userdata ] && [[ " $* " != *" --with-userdata "* ]] && { echo "skip  userdata"; continue; }
  [ -f "backup/$n.img" ] && { echo "have  $n"; continue; }
  dev=$("$A" shell "su -c '$B readlink -f /dev/block/platform/*/by-name/$n'" | tr -d '\r')
  "$A" shell "su -c '$B dd if=$dev of=$T/$n.img bs=1M 2>/dev/null; chmod 644 $T/$n.img'" >/dev/null
  want=$("$A" shell "su -c '$B md5sum $T/$n.img'" | tr -d '\r' | cut -d' ' -f1)
  "$A" pull "$T/$n.img" "backup/$n.img" >/dev/null
  "$A" shell "su -c '$B rm $T/$n.img'" >/dev/null
  got=$(pcmd5 "backup/$n.img")
  [ "$want" = "$got" ] || { echo "FAIL  $n: md5 mismatch"; rm -f "backup/$n.img"; exit 1; }
  echo "$got  $n.img" >> backup/md5.txt
  printf 'ok    %-11s %s\n' "$n" "$got"
done
"$A" shell "su -c '$B rm -r $T'" >/dev/null
echo "backup/ complete — keep it safe, off the phone"
