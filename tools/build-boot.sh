#!/usr/bin/env bash
# Build the AL-AM-AMINE boot image from YOUR phone's stock boot image.
#   tools/build-boot.sh stock-boot.img        -> out/alm-boot.img
# Get stock-boot.img once, before changing anything (GT-S7262: KERNEL = mmcblk0p5):
#   adb shell su -c 'dd if=/dev/block/mmcblk0p5 of=/data/local/tmp/stock-boot.img'
#   adb pull /data/local/tmp/stock-boot.img
# The image = stock kernel + a small ramdisk: Android's own init/adbd/ueventd
# (taken from your image, never shipped by us) + our init.rc, splash and fonts.
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
STOCK=${1:?usage: tools/build-boot.sh stock-boot.img}
PY=$(command -v python3 || command -v python)

bash tools/build.sh alm-splash
rm -rf out/stock out/rd
"$PY" tools/unpackboot.py "$STOCK" out/stock
S=out/stock/ramdisk
mkdir -p out/rd/sbin out/rd/res/fonts
cp "$S/init" out/rd/init
cp "$S/sbin/adbd" out/rd/sbin/adbd
cp "$S/sbin/ueventd" out/rd/sbin/ueventd          # a link to ../init (marker file)
cp "$S"/ueventd.rc out/rd/; for r in "$S"/ueventd.*.rc; do case "$r" in *goldfish*) ;; *) cp "$r" out/rd/;; esac; done
cp boot/init.rc boot/default.prop out/rd/
cp out/alm-splash out/rd/sbin/alm-splash

# UI fonts (Apache-2.0): fonts/ if you provide them, else from the phone itself
for f in Roboto-Regular.ttf Roboto-Light.ttf DroidSansMono.ttf; do
  if [ -f "fonts/$f" ]; then cp "fonts/$f" out/rd/res/fonts/
  elif [ -n "$ADB" ] && "$ADB" pull "/system/fonts/$f" out/rd/res/fonts/ >/dev/null 2>&1; then :
  elif [ -n "$ADB" ] && "$ADB" pull "/res/fonts/$f" out/rd/res/fonts/ >/dev/null 2>&1; then :
  else echo "font $f not found: put it in fonts/ or connect the phone"; exit 1; fi
done

"$PY" tools/mkboot.py out/rd "$STOCK" out/alm-boot.img
echo "out/alm-boot.img ready — flash it with the steps in docs/INSTALL.md"
