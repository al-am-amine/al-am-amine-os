#!/usr/bin/env bash
# Build every on-device program into out/ (static armv7, Android NDK r25–r28).
#   tools/build.sh            all programs
#   tools/build.sh NAME...    only these (alm-shell alm-audio alm-splash alm-run alm-hci alm-wifi pocket-hidd hidctl)
#   tools/build.sh check      unit tests for the vault and the audio DSP (native compiler, or the phone)
# `make` does the same thing. The NDK is found by tools/env.sh (override with NDK_BIN=…).
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
mkdir -p out

MONO=third_party/monocypher/monocypher.c
SHELL_SRC="src/shell.c src/ui.c src/apps.c src/gfx.c src/vault.c src/vault_app.c src/hid.c src/lock.c
  src/settings.c src/settings_app.c src/term.c src/kbd_app.c src/wifi.c src/net_app.c src/files_app.c
  src/bt.c src/logo.c src/icons.c src/guard.c src/decoy.c src/sysui.c src/motion.c src/symbols_app.c
  src/unidb.c src/sd.c src/power.c src/audio_app.c src/kali_app.c src/selftest_ui.c src/i18n.c src/lang_ar.c src/haptics.c $MONO"
AUDIO_SRC="src/audio/audiod.c src/audio/a2dp.c src/audio/sbc.c src/audio/net.c src/audio/dsp.c src/audio/out.c src/power.c"

srcs() {
  case "$1" in
    alm-shell)   echo "$SHELL_SRC" ;;
    alm-audio)   echo "-O3 $AUDIO_SRC" ;;
    alm-splash)  echo "src/splash.c src/gfx.c src/logo.c" ;;
    alm-run)     echo "src/alm-run.c" ;;
    alm-hci)     echo "src/alm-hci.c" ;;
    alm-wifi)    echo "src/alm-wifi.c src/wifi.c" ;;
    pocket-hidd) echo "hidd/hidd.c" ;;
    hidctl)      echo "hidd/hidctl.c" ;;
    libgetrandom.so) echo "src/compat/getrandom.c" ;;
    alm-init)    echo "src/init/alm-init.c" ;;
    *) echo "unknown program: $1" >&2; exit 2 ;;
  esac
}

if [ "${1:-}" = check ]; then
  HOSTCC=${HOSTCC:-$(command -v cc || command -v gcc || command -v clang || true)}
  if [ -n "$HOSTCC" ]; then
    "$HOSTCC" -O2 -o out/host_test tests/host_test.c src/vault.c src/audio/dsp.c src/audio/net.c src/power.c $MONO -lm -pthread
    ./out/host_test
  else # no native compiler: build for the phone and run it there
    need_ndk; need_adb
    "$CC" $CFLAGS -o out/host_test tests/host_test.c src/vault.c src/audio/dsp.c src/audio/net.c src/power.c $MONO -lm -pthread
    "$A" push out/host_test /data/local/tmp/ >/dev/null
    "$A" shell "su -c 'export PATH=/data/alm/bin:\$PATH; chmod 755 /data/local/tmp/host_test; /data/local/tmp/host_test'"
  fi
  exit
fi

need_ndk
# the version shown in About: the release tag in CI, else what git can tell
case "${GITHUB_REF_NAME:-}" in v*) VER=$GITHUB_REF_NAME ;; *) VER=$(git describe --tags --always --dirty 2>/dev/null || echo dev) ;; esac
progs=${*:-alm-shell alm-audio alm-splash alm-run alm-hci alm-wifi pocket-hidd hidctl libgetrandom.so alm-init}
# libgetrandom.so is loaded by Kali's glibc, not by Android: armhf, hard-float, freestanding
LIBFLAGS="--target=armv7a-unknown-linux-gnueabihf -marm -mfloat-abi=hard -mfpu=vfpv3-d16 -O2 -fPIC -shared -nostdlib
  -ffreestanding -fno-stack-protector -fomit-frame-pointer -fuse-ld=lld -Wl,-z,defs -Wall"
for p in $progs; do
  case $p in
    *.so) flags="$LIBFLAGS -Wl,-soname,$p"; libs="" ;;
    *) flags="$CFLAGS -DALM_VERSION=\"$VER\""; libs=-lm ;;
  esac
  # shellcheck disable=SC2046,SC2086
  if log=$("$CC" $flags -o "out/$p.new" $(srcs "$p") $libs 2>&1); then rc=0; else rc=$?; fi
  echo "$log" | grep -E "error|warning" >&2 || true
  # a failed build never leaves the previous binary looking fresh
  [ $rc = 0 ] || { rm -f "out/$p.new"; echo "build failed: $p" >&2; exit 1; }
  mv -f "out/$p.new" "out/$p"
  "$STRIP" "out/$p"
  printf '  %-12s %8d bytes\n' "$p" "$(wc -c < "out/$p")"
done
