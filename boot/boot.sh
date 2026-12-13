#!/system/bin/sh
# AL-AM-AMINE userland start, run once by init (service "almboot").
# Lives on /data so it can evolve without reflashing the boot image.
export PATH=/data/alm/bin:/system/bin:/system/xbin:/sbin LD_LIBRARY_PATH=/system/lib
export HOME=/data/alm/home
mkdir -p /tmp/alm /data/alm/home
chmod 0711 /tmp/alm   # adb (shell uid) may fetch dev screenshots by exact name
chmod 0700 /data/alm
# 1. the user interface takes over from the boot splash (the shell stops the
#    splash itself once its first frame is ready, so the screen never goes dark)
if [ -x /data/alm/alm-shell ]; then
  # -r: if the interface ever stops, it comes straight back (the screen never stays dark)
  /data/alm/bin/alm-run -d -r -l /tmp/alm/shell.log -- /data/alm/alm-shell
fi
# the rest is housekeeping: it yields the single core to the boot animation
busybox renice -n 10 -p $$ >/dev/null 2>&1
# 2. storage: SD card (vfat or ext4) on /sdcard
mkdir -p /sdcard
for dev in /dev/block/mmcblk1p1 /dev/block/mmcblk1; do
  [ -b $dev ] || continue
  busybox mount -t vfat -o noatime,nosuid,nodev,umask=0077 $dev /sdcard 2>/dev/null ||
    busybox mount -t ext4 -o noatime,nosuid,nodev $dev /sdcard 2>/dev/null && break
done
# 3. security: nothing under /data/alm is writable by other users
# (the Linux userlands keep their own ownership: setuid bits and service users)
for e in /data/alm/*; do
  case "$e" in /data/alm/rootfs|/data/alm/kali|/data/alm/kali-mnt|/data/alm/kali.tmp) continue;; esac
  busybox chown -R 0:0 "$e" 2>/dev/null; busybox chmod -R go-w "$e" 2>/dev/null
done
busybox chown 0:0 /data/alm; busybox chmod 0700 /data/alm
busybox chmod 0700 /data/alm/home 2>/dev/null
for f in vault.alm vault.alm.bak lock.conf lock.fail settings.conf; do [ -f /data/alm/$f ] && busybox chmod 0600 /data/alm/$f; done
# 4. security: USB debugging only when enabled in Settings
if busybox grep -q '^adb=0' /data/alm/settings.conf 2>/dev/null; then
  setprop ctl.stop adbd
fi
# DNS for musl tools: /etc is /system/etc, so point its resolv.conf at a file we own
if [ ! -L /system/etc/resolv.conf ]; then
  busybox mount -o remount,rw /system && busybox ln -sf /data/alm/resolv.conf /system/etc/resolv.conf
  busybox mount -o remount,ro /system
fi
[ -s /data/alm/resolv.conf ] || echo "nameserver 1.1.1.1" > /data/alm/resolv.conf
# 4b. performance: compressed RAM swap (zram, ~2.5x) gives the 430 MB phone
# room for Kali tools; the CPU table is fixed at 1 GHz by the kernel
if [ -e /sys/block/zram0 ] && ! busybox grep -q zram0 /proc/swaps; then
  echo $((160*1024*1024)) > /sys/block/zram0/disksize &&
    busybox mkswap /dev/block/zram0 >/dev/null && busybox swapon -p 100 /dev/block/zram0
  echo 80 > /proc/sys/vm/swappiness
  echo 50 > /proc/sys/vm/vfs_cache_pressure
fi
# 5. services (back at normal priority: daemons started here keep it)
busybox renice -n -10 -p $$ >/dev/null 2>&1  # renice -n is relative: back to 0
busybox grep -q '^bt=0' /data/alm/settings.conf 2>/dev/null || sh /data/alm/bin/bt-up.sh
