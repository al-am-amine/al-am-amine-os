#!/system/bin/sh
# Remove stock Android from /system, keeping only tools/system-keep.txt.
# usage: system-strip.sh keep.txt [--do]   (without --do: dry run, prints what would go)
# Full image backup of the original partition is kept off the phone.
B=/data/alm/bin/busybox
KEEP=$1; DO=$2
[ -f "$KEEP" ] || { echo "no keep list"; exit 1; }
$B grep -v '^#' "$KEEP" | $B grep -v '^$' > /tmp/alm/keep.lst
# every file/link under /system, relative
( cd /system && $B find . \( -type f -o -type l \) | $B sed 's|^\./||' ) > /tmp/alm/all.lst
: > /tmp/alm/del.lst
while read f; do
  keep=0
  while read k; do
    case "$k" in */) case "$f" in "$k"*) keep=1; break;; esac;; *) [ "$f" = "$k" ] && { keep=1; break; };; esac
  done < /tmp/alm/keep.lst
  [ $keep = 0 ] && echo "$f" >> /tmp/alm/del.lst
done < /tmp/alm/all.lst
echo "files: $($B wc -l < /tmp/alm/all.lst) total, $($B wc -l < /tmp/alm/del.lst) to remove"
# every kept entry must exist, or the keep list is wrong
miss=0; while read k; do [ -e "/system/$k" ] || { echo "MISSING /system/$k"; miss=1; }; done < /tmp/alm/keep.lst
[ $miss = 0 ] || exit 1
[ "$DO" = "--do" ] || exit 0
$B mount -o remount,rw /system || exit 1
while read f; do $B rm -f "/system/$f"; done < /tmp/alm/del.lst
$B find /system -depth -type d -empty -delete
sync
$B mount -o remount,ro /system
$B df -h /system
