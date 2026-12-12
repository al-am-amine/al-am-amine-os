#!/system/bin/sh
# AL-AM-AMINE Bluetooth bring-up without the Android framework.
# chip (BCM4330 over ttyS0) -> dbus -> bluetoothd -> pocket-hidd (HID keyboard)
export LD_LIBRARY_PATH=/system/lib PATH=/data/alm/bin:/system/bin:/system/xbin:/sbin
R=/data/alm/bin/alm-run
L=/tmp/alm/bt.log
BTGRP=1002,3001,3002,3003,9998   # bluetooth net_bt_admin net_bt inet misc
mkdir -p /tmp/alm /dev/socket /data/misc/bluetoothd /data/misc/bluetooth
chown 1002:1002 /data/misc/bluetoothd /data/misc/bluetooth
# the factory MAC lives on the efs partition; without it the chip says 43:30:B1:00:00:00
BDADDR=
mkdir -p /tmp/efs
if mount -t ext4 -o ro /dev/block/mmcblk0p3 /tmp/efs; then
  BDADDR=$(cat /tmp/efs/bluetooth/bt_addr)
  umount /tmp/efs
fi
echo "bdaddr ${BDADDR:-default}" >> $L
echo 1 > /sys/class/rfkill/rfkill0/state
$R -d -l $L -- /system/bin/brcm_patchram_plus --enable_hci --enable_lpm --no2bytes \
   --i2s=1,0,0,0 --tosleep 200000 --baudrate 3000000 ${BDADDR:+--bd_addr $BDADDR} \
   --patchram /system/bin/bcm4330.hcd /dev/ttyS0
i=0; while [ ! -e /sys/class/bluetooth/hci0 ] && [ $i -lt 30 ]; do sleep 1; i=$((i+1)); done
echo "hci0 after ${i}s" >> $L
# bluesleep: kernel asserts BT_WAKE before each command (chip runs with --enable_lpm)
echo 1 > /proc/bluetooth/sleep/proto
$R -d -g $BTGRP -l $L -s dbus:0666 -- /system/bin/dbus-daemon --system --nofork
sleep 1
# the device is called AL-AM-AMINE everywhere (bluetoothd re-applies the stored name)
for c in /data/misc/bluetoothd/*/config; do
  [ -f "$c" ] && busybox sed -i 's/^name .*/name AL-AM-AMINE/' "$c"
done
$R -d -g $BTGRP -l $L -s bluetooth:0666 -s dbus_bluetooth:0666 -- /system/bin/bluetoothd -n
sleep 3
$R -d -l /data/pocket/hidd.log -- /data/pocket/pocket-hidd
sleep 1
/data/alm/bin/alm-hci name AL-AM-AMINE >> $L
# visibility from Settings: 3 = visible + connectable, 2 = connectable only (paired PCs)
if busybox grep -q '^bt_visible=1' /data/alm/settings.conf 2>/dev/null; then /data/alm/bin/alm-hci scan 3 >> $L
else /data/alm/bin/alm-hci scan 2 >> $L; fi
echo "bt up" >> $L
