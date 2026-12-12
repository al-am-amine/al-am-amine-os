#!/usr/bin/env bash
# AL-AM-AMINE dev loop helpers (Linux, macOS, or Git Bash on Windows).
#   tools/dev.sh build            compile everything (same as make)
#   tools/dev.sh run              push + (re)start alm-shell on the phone
#   tools/dev.sh shot NAME        screenshot -> out/scratch/NAME.png
#   tools/dev.sh tap X Y          inject a finger tap
#   tools/dev.sh swipe X1 Y1 X2 Y2
#   tools/dev.sh key back|home|power
set -e
cd "$(dirname "$0")/.."
source tools/env.sh

ev() { echo "sendevent /dev/input/event2 $1 $2 $3;"; }

case "$1" in
  build)
    bash tools/build.sh ;;
  run)
    "$A" push out/alm-shell /data/local/tmp/alm-shell >/dev/null
    "$A" shell "su -c 'export PATH=/data/alm/bin:\$PATH; mkdir -p /tmp/alm /data/alm; for p in /proc/[0-9]*; do case \$(cat \$p/cmdline 2>/dev/null) in alm-run*alm-shell*|/data/alm/bin/alm-run*alm-shell*) kill \${p#/proc/};; esac; done; for p in /proc/[0-9]*; do case \$(cat \$p/cmdline 2>/dev/null) in /sbin/alm-splash*|/data/alm/alm-shell*|/sbin/alm-shell*) kill \${p#/proc/};; esac; done; sleep 0.3; cat /data/local/tmp/alm-shell > /data/alm/alm-shell; chmod 755 /data/alm/alm-shell; ${ALM_TRACE:+ALM_TRACE=1 }/data/alm/bin/alm-run -d -r -l /tmp/alm/shell.log -- /data/alm/alm-shell'"
    sleep 2; "$A" shell "su -c 'export PATH=/data/alm/bin:\$PATH; cat /tmp/alm/shell.log'" ;;
  shot)
    "$A" shell "su -c 'export PATH=/data/alm/bin:\$PATH; rm /tmp/alm/fb.raw 2>/dev/null; touch /tmp/alm/shot'"
    sleep 1.5
    "$A" shell "su -c 'export PATH=/data/alm/bin:\$PATH; chmod 644 /tmp/alm/fb.raw'"
    "$A" pull /tmp/alm/fb.raw "$SCR/fb.raw" >/dev/null
    python tools/raw2png.py "$SCR/fb.raw" "$SCR/${2:-shot}.png"
    echo "$SCR/${2:-shot}.png" ;;
  tap)
    "$A" shell "su -c 'export PATH=/data/alm/bin:\$PATH; $(ev 3 47 0) $(ev 3 57 7) $(ev 3 53 $2) $(ev 3 54 $3) $(ev 3 48 10) $(ev 0 0 0) sleep 0.08; $(ev 3 57 -1) $(ev 0 0 0)'" ;;
  swipe)
    steps=8; cmd="$(ev 3 47 0) $(ev 3 57 8) $(ev 3 53 $2) $(ev 3 54 $3) $(ev 3 48 10) $(ev 0 0 0)"
    for i in $(seq 1 $steps); do
      x=$(( $2 + ($4 - $2) * i / steps )); y=$(( $3 + ($5 - $3) * i / steps ))
      cmd="$cmd $(ev 3 53 $x) $(ev 3 54 $y) $(ev 0 0 0) sleep 0.02;"
    done
    cmd="$cmd $(ev 3 57 -1) $(ev 0 0 0)"
    "$A" shell "su -c 'export PATH=/data/alm/bin:\$PATH; $cmd'" ;;
  key)
    case "$2" in back) dev=event2; code=158;; home) dev=event1; code=102;; power) dev=event1; code=116;; esac
    "$A" shell "su -c 'export PATH=/data/alm/bin:\$PATH; sendevent /dev/input/$dev 1 $code 1; sendevent /dev/input/$dev 0 0 0; sendevent /dev/input/$dev 1 $code 0; sendevent /dev/input/$dev 0 0 0'" ;;
esac
