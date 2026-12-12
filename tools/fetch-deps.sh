#!/usr/bin/env bash
# Download the third-party userland that tools/install.sh puts on the phone.
# Nothing here is ours, so it is not in the repository:
#   out/busybox                  static BusyBox (Alpine's busybox-static, armv7)
#   out/alpine-minirootfs.tar.gz optional: Alpine Linux for the terminal add-on
# Everything comes over HTTPS from the official Alpine mirror; the rootfs is
# checked against the sha256 that Alpine publishes in latest-releases.yaml.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p out out/.fetch
ALPINE=${ALPINE:-v3.20}
MIRROR=${MIRROR:-https://dl-cdn.alpinelinux.org/alpine}
ARCH=armv7
T=out/.fetch

sha() { if command -v sha256sum >/dev/null; then sha256sum "$1" | cut -d' ' -f1; else shasum -a 256 "$1" | cut -d' ' -f1; fi; }

echo "[1/2] busybox-static ($ALPINE/$ARCH)"
curl -fsSL "$MIRROR/$ALPINE/main/$ARCH/APKINDEX.tar.gz" -o $T/APKINDEX.tar.gz
tar -xzf $T/APKINDEX.tar.gz -C $T APKINDEX
ver=$(awk '/^P:busybox-static$/{f=1} f&&/^V:/{print substr($0,3); exit}' $T/APKINDEX)
[ -n "$ver" ] || { echo "busybox-static not found in APKINDEX"; exit 1; }
curl -fsSL "$MIRROR/$ALPINE/main/$ARCH/busybox-static-$ver.apk" -o $T/bb.apk
mkdir -p $T/bb && tar -xzf $T/bb.apk -C $T/bb 2>/dev/null || true
[ -f $T/bb/bin/busybox.static ] || { echo "busybox.static missing from the package"; exit 1; }
cp $T/bb/bin/busybox.static out/busybox
echo "      busybox $ver  sha256 $(sha out/busybox)"

case " ${*:-} " in *" --no-alpine "*) echo "[2/2] Alpine rootfs skipped"; exit 0;; esac
echo "[2/2] Alpine minirootfs ($ALPINE/$ARCH)"
curl -fsSL "$MIRROR/$ALPINE/releases/$ARCH/latest-releases.yaml" -o $T/rel.yaml
file=$(awk '/flavor: alpine-minirootfs/{f=1} f&&/file:/{print $2; exit}' $T/rel.yaml)
want=$(awk '/flavor: alpine-minirootfs/{f=1} f&&/sha256:/{print $2; exit}' $T/rel.yaml)
curl -fsSL "$MIRROR/$ALPINE/releases/$ARCH/$file" -o out/alpine-minirootfs.tar.gz
got=$(sha out/alpine-minirootfs.tar.gz)
[ "$got" = "$want" ] || { echo "checksum mismatch for $file"; rm -f out/alpine-minirootfs.tar.gz; exit 1; }
echo "      $file  sha256 ok"
rm -rf $T
