#!/system/bin/sh
# AL-AM-AMINE: switch Bluetooth fully off (saves power, closes the radio).
export PATH=/data/alm/bin:/system/bin
/data/alm/bin/alm-hci scan 0 >/dev/null 2>&1
/data/alm/bin/alm-hci down >/dev/null 2>&1
# first the supervisor that would restart the keyboard service (alm-run -r ... pocket-hidd)
for p in $(busybox pidof alm-run); do
  busybox tr '\0' ' ' < /proc/$p/cmdline 2>/dev/null | busybox grep -q ' -r .*pocket-hidd' && kill $p
done
# by process name (pidof), never pkill -f: that also matches any shell whose command line mentions them
for n in pocket-hidd bluetoothd dbus-daemon brcm_patchram_plus; do p=$(busybox pidof $n); [ -n "$p" ] && kill $p; done
rm -f /dev/socket/bluetooth /dev/socket/dbus /dev/socket/dbus_bluetooth
for r in /sys/class/rfkill/rfkill*; do [ "$(cat $r/type 2>/dev/null)" = bluetooth ] && echo 0 > $r/state; done
echo 0 > /proc/bluetooth/sleep/proto 2>/dev/null
echo "bt down" >> /tmp/alm/bt.log
