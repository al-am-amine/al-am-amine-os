#!/usr/bin/env bash
# AL-AM-AMINE: build and install the whole userland on a connected phone.
#   tools/install.sh          build, push everything, restart the UI
#   tools/install.sh --boot   also reboot afterwards to test the full boot path
#   tools/install.sh --kali   also push the Kali armhf rootfs (118 MB; unpacked on first 'kali')
# The boot image (KERNEL partition) is not touched here; see tools/mkboot.py.
set -e
cd "$(dirname "$0")/.."
source tools/env.sh
need_adb

echo "[1/5] build"
need_ndk
bash tools/build.sh

[ -f out/busybox ] || { echo "out/busybox missing: run tools/fetch-deps.sh first"; exit 1; }
echo "[2/5] check phone"
"$A" get-state >/dev/null 2>&1 || { echo "phone not connected (adb)"; exit 1; }
"$A" shell "su -c 'id 2>/dev/null || /data/alm/bin/busybox id'" | grep -q "uid=0" || { echo "no root shell"; exit 1; }

echo "[3/5] push"
T=/data/local/tmp/alm-inst
# the stripped /system has no rm/mkdir: busybox, as root, then hand the folder to adb's user
"$A" shell "su -c '/data/alm/bin/busybox rm -rf $T; /data/alm/bin/busybox mkdir -p $T/kali.d; /data/alm/bin/busybox chown -R 2000:2000 $T'"
for f in out/alm-shell out/alm-audio out/alm-run out/alm-hci out/alm-wifi out/busybox out/alpine-minirootfs.tar.gz out/alpine-extra.tar.gz \
         out/proot-arm-static boot/boot.sh boot/bt-up.sh boot/bt-down.sh boot/alpine boot/kali boot/alm-selftest boot/alm-clean \
         out/pocket-hidd out/hidctl out/libgetrandom.so out/alm-init; do
  [ -f "$f" ] && "$A" push "$f" $T/ >/dev/null && echo "  $(basename $f)"
done

# helpers that 'kali' installs inside Kali (alm-setup, alm-tools, alm-hw, kali)
"$A" push boot/kali.d/. $T/kali.d/ >/dev/null && echo "  kali.d ($(ls boot/kali.d | wc -l) helpers)"

case " $* " in *" --kali "*)
  echo "  kali rootfs (118 MB)..."
  "$A" push out/kali-rootfs-minimal-armhf.tar.xz /data/local/tmp/kali-rootfs.tar.xz >/dev/null
  "$A" shell "su -c 'cat /data/local/tmp/kali-rootfs.tar.xz > /data/alm/kali-rootfs.tar.xz && rm /data/local/tmp/kali-rootfs.tar.xz'";;
esac

echo "[4/5] install"
# the last line printed says whether it went through (adb does not pass su's exit status on)
out=$("$A" shell "su -c '
  set -e
  export PATH=/data/local/tmp/alm-inst:/data/alm/bin:\$PATH
  # busybox to work with: the installed one, or (first install) the pushed one
  B=/data/alm/bin/busybox; [ -x \$B ] || { /system/bin/chmod 755 $T/busybox; B=$T/busybox; }
  # nothing is replaced unless everything needed arrived: a half install must never leave the phone without its UI
  for f in alm-shell alm-audio busybox alm-run; do [ -s $T/\$f ] || { echo \"install: \$f did not arrive, nothing changed\"; exit 1; }; done
  \$B chmod 755 $T/* $T/kali.d/*   # adb push from Windows drops the execute bit
  alias mkdir=\"\$B mkdir\" rm=\"\$B rm\" cp=\"\$B cp\" mv=\"\$B mv\" cat=\"\$B cat\" chmod=\"\$B chmod\" sleep=\"\$B sleep\" kill=\"\$B kill\" ln=\"\$B ln\"
  mkdir -p /data/alm/bin /data/alm/home /data/pocket
  for p in /proc/[0-9]*; do case \$(cat \$p/cmdline 2>/dev/null) in /data/alm/alm-shell*) kill \${p#/proc/};; esac; done
  sleep 0.3
  cat $T/alm-shell > /data/alm/alm-shell.new; chmod 755 /data/alm/alm-shell.new; mv /data/alm/alm-shell.new /data/alm/alm-shell
  cat $T/alm-audio > /data/alm/bin/alm-audio.new; chmod 755 /data/alm/bin/alm-audio.new; mv /data/alm/bin/alm-audio.new /data/alm/bin/alm-audio
  # write next to the target then rename: running binaries cannot be overwritten (ETXTBSY)
  [ -f $T/proot-arm-static ] && { cat $T/proot-arm-static > /data/alm/bin/proot.new; chmod 755 /data/alm/bin/proot.new; mv /data/alm/bin/proot.new /data/alm/bin/proot; }
  for f in alm-run alm-hci alm-wifi alm-init busybox boot.sh bt-up.sh bt-down.sh alpine kali alm-selftest alm-clean; do [ -f $T/\$f ] || continue; cat $T/\$f > /data/alm/bin/\$f.new; chmod 755 /data/alm/bin/\$f.new; mv /data/alm/bin/\$f.new /data/alm/bin/\$f; done
  [ -f $T/alpine-minirootfs.tar.gz ] && cat $T/alpine-minirootfs.tar.gz > /data/alm/alpine-minirootfs.tar.gz
  # Alpine rootfs (terminal add-on + hotspot daemon); extra = hostapd + libnl3
  if [ ! -x /data/alm/rootfs/bin/busybox ] && [ -f /data/alm/alpine-minirootfs.tar.gz ]; then mkdir -p /data/alm/rootfs; \$B tar -xzf /data/alm/alpine-minirootfs.tar.gz -C /data/alm/rootfs; fi
  [ -f $T/alpine-extra.tar.gz ] && \$B tar -xzf $T/alpine-extra.tar.gz -C /data/alm/rootfs

  [ -f $T/pocket-hidd ] && cat $T/pocket-hidd > /data/pocket/pocket-hidd.new && chmod 755 /data/pocket/pocket-hidd.new && mv /data/pocket/pocket-hidd.new /data/pocket/pocket-hidd && chmod 755 /data/pocket/pocket-hidd
  [ -f $T/hidctl ] && { cat $T/hidctl > /data/alm/bin/hidctl.new; chmod 755 /data/alm/bin/hidctl.new; mv /data/alm/bin/hidctl.new /data/alm/bin/hidctl; }
  mkdir -p /data/alm/kali.d && rm -f /data/alm/kali.d/* && cp $T/kali.d/* /data/alm/kali.d/ && chmod 755 /data/alm/kali.d/*
  # getrandom() for Kali on this 3.0 kernel: the kali launcher preloads it in the Kali root
  [ -f $T/libgetrandom.so ] && { mkdir -p /data/alm/kali.lib; cat $T/libgetrandom.so > /data/alm/kali.lib/libgetrandom.so; }
  chmod 755 /data/alm/alm-shell /data/alm/bin/*
  cd /data/alm/bin && for a in \$(./busybox --list); do [ -e \$a ] || ln -s busybox \$a; done
  for e in /data/alm/*; do case \$e in /data/alm/rootfs|/data/alm/kali|/data/alm/kali-mnt|/data/alm/kali.tmp) continue;; esac; \$B chown -R 0:0 \$e; \$B chmod -R go-w \$e; done
  chmod 0700 /data/alm /data/alm/home
  for f in vault.alm vault.alm.bak lock.conf lock.fail settings.conf audio.conf sd.key; do [ -f /data/alm/\$f ] && chmod 0600 /data/alm/\$f; done
  rm -r $T
  echo INSTALL-OK
'" 2>&1)
echo "$out" | grep -v INSTALL-OK || true
echo "$out" | grep -q INSTALL-OK || { echo "install did not complete: the UI was not restarted"; exit 1; }

echo "[5/5] start"
# the audio daemon is supervised (alm-run -r): ending it starts the new binary
"$A" shell "su -c 'B=/data/alm/bin/busybox; for p in \$(\$B pidof alm-audio); do \$B kill \$p; done'"
# boot.sh's supervisor (alm-run -r) restarts the shell with the new binary; start one only if none runs
"$A" shell "su -c 'B=/data/alm/bin/busybox; if \$B ps | \$B grep -q \"[a]lm-run.*alm-shell\"; then :; else /data/alm/bin/alm-run -d -r -l /tmp/alm/shell.log -- /data/alm/alm-shell; fi'"
case " $* " in *" --boot "*) "$A" reboot; echo "rebooting";; esac
echo "done"
