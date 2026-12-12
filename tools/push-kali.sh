#!/usr/bin/env bash
# Push the Kali launcher, its in-Kali helpers (boot/kali, boot/kali.d/) and alm-selftest to the phone.
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
need_adb
T=/data/local/tmp/alm-kd
"$A" shell "su -c '/data/alm/bin/busybox mkdir -p $T'" >/dev/null
"$A" push boot/kali.d/. $T/ >/dev/null
"$A" push boot/kali $T/kali.launcher >/dev/null
"$A" push boot/alm-selftest $T/alm-selftest.prog >/dev/null
"$A" shell "su -c 'B=/data/alm/bin/busybox; \$B mkdir -p /data/alm/kali.d; \$B rm -f /data/alm/kali.d/*; \$B mv $T/kali.launcher /data/alm/bin/kali.new; \$B mv -f /data/alm/bin/kali.new /data/alm/bin/kali; \$B mv $T/alm-selftest.prog /data/alm/bin/alm-selftest; \$B cp $T/* /data/alm/kali.d/; \$B chmod 755 /data/alm/bin/kali /data/alm/bin/alm-selftest /data/alm/kali.d/*; \$B rm -r $T'"
echo "kali launcher + $(ls boot/kali.d | wc -l) helpers installed"
