# Locate the Android NDK toolchain and adb; sourced by the other tools.
# Override any of these from the environment:
#   NDK_BIN   directory holding clang / llvm-strip (…/toolchains/llvm/prebuilt/<host>/bin)
#   ADB       path to adb
#   ANDROID_SERIAL  which phone to talk to (default: the first real device)

case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) HOST=windows-x86_64; EXE=.exe; export MSYS_NO_PATHCONV=1 ;;
  Darwin*)              HOST=darwin-x86_64;  EXE= ;;
  *)                    HOST=linux-x86_64;   EXE= ;;
esac

if [ -z "${NDK_BIN:-}" ]; then
  for root in "${ANDROID_NDK_HOME:-}" "${ANDROID_NDK_ROOT:-}" "${ANDROID_NDK:-}"; do
    [ -n "$root" ] && [ -d "$root/toolchains/llvm/prebuilt/$HOST/bin" ] && { NDK_BIN="$root/toolchains/llvm/prebuilt/$HOST/bin"; break; }
  done
fi
if [ -z "${NDK_BIN:-}" ]; then
  for sdk in "${ANDROID_HOME:-}" "${ANDROID_SDK_ROOT:-}" "${HOME:-}/Android/Sdk" "${HOME:-}/Library/Android/sdk" "${LOCALAPPDATA:-}/Android/Sdk"; do
    [ -n "$sdk" ] && [ -d "$sdk/ndk" ] || continue
    # newest NDK up to r28: newer bionic aborts on this 3.0 kernel (MADV_WIPEONFORK)
    ndk=$(ls -d "$sdk"/ndk/*/ 2>/dev/null | sort -V | awk -F/ '{v=$(NF-1); split(v,a,"."); if (a[1]+0 <= 28) print}' | tail -1)
    [ -n "$ndk" ] && [ -d "${ndk}toolchains/llvm/prebuilt/$HOST/bin" ] && { NDK_BIN="${ndk}toolchains/llvm/prebuilt/$HOST/bin"; break; }
  done
fi
CC="${NDK_BIN:-}/clang$EXE"
STRIP="${NDK_BIN:-}/llvm-strip$EXE"

if [ -z "${ADB:-}" ]; then
  ADB=$(command -v adb 2>/dev/null || true)
  for sdk in "${ANDROID_HOME:-}" "${ANDROID_SDK_ROOT:-}" "${HOME:-}/Android/Sdk" "${HOME:-}/Library/Android/sdk" "${LOCALAPPDATA:-}/Android/Sdk"; do
    [ -z "${ADB:-}" ] && [ -n "$sdk" ] && [ -x "$sdk/platform-tools/adb$EXE" ] && ADB="$sdk/platform-tools/adb$EXE"
  done
fi
A="${ADB:-}"

# talk to the phone, never to an emulator that happens to be running
if [ -n "${ADB:-}" ] && [ -z "${ANDROID_SERIAL:-}" ]; then
  ANDROID_SERIAL=$("$ADB" devices 2>/dev/null | awk 'NR>1 && $2=="device" && $1 !~ /emulator|localhost|:/ {print $1; exit}' || true)
fi
# no phone: a serial that matches nothing, so every adb call fails instead of reaching an emulator
export ANDROID_SERIAL=${ANDROID_SERIAL:-no-phone-attached}

# armv7 + NEON, static bionic: runs on the stock 3.0 kernel without /system/lib
CFLAGS="--target=armv7a-linux-androideabi21 -O2 -mfpu=neon -mfloat-abi=softfp -static -Wall -Wno-unused-function"

# screenshots and scratch output
HERE=$PWD
[ -n "$EXE" ] && HERE=$(pwd -W 2>/dev/null || echo "$PWD") # Windows programs (adb.exe) need C:/… paths
SCR=${SCRATCH:-$HERE/out/scratch}
mkdir -p "$SCR" 2>/dev/null || true

# major version from …/ndk/28.2.x/… or …/android-ndk-r28c/…
ndk_major() { echo "${NDK_BIN:-}" | tr '\\' / | sed -n -e 's|.*/ndk/\([0-9][0-9]*\)\..*|\1|p' -e 's|.*android-ndk-r\([0-9][0-9]*\).*|\1|p' | head -1; }
need_ndk() {
  case "$(ndk_major)" in 29|3[0-9]) echo "warning: NDK $(ndk_major) builds binaries that abort on the phone's 3.0 kernel; use NDK r28 or older" >&2 ;; esac
  [ -x "$CC" ] || { echo "Android NDK not found: set NDK_BIN or ANDROID_NDK_HOME (see docs/BUILD.md)" >&2; exit 1; }; }
need_adb() {
  [ -n "${ADB:-}" ] || { echo "adb not found: set ADB or install platform-tools" >&2; exit 1; }
  # with no phone attached adb would pick an emulator: refuse instead
  [ "$ANDROID_SERIAL" != no-phone-attached ] || { echo "no phone on USB (emulators are never used): connect it, or set ANDROID_SERIAL" >&2; exit 1; }
}
