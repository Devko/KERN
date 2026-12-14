#!/bin/sh
# KERN spike usb: read-only look at the Force's USB, storage, audio-card and CV/gate surroundings
# (docs/concept/38-usb-and-connections.md; assumptions A113-A120). POSIX sh for the Force's BusyBox.
#
# It writes nothing (not even in /tmp), mounts and unmounts nothing, opens no PCM or rawmidi device,
# changes no setting, sends nothing to any device. Reads /proc, /sys and /dev listings, the first
# bytes of a USB stick's partitions (not the KERN card, not the drive bay), and the names of the device
# files running programs hold open. Run it in both modes, with MPC running and in KERN mode, with a
# USB stick, a USB audio interface and a USB MIDI keyboard on the host ports and, if you can, the cable
# to a computer on the USB-B port. Run:
#   ssh root@<force> sh -s < spikes/usb/usb-probe.sh > usb-<date>-<mpc|kern>.txt
# (KERN mode: port 2222 and the key on the card, docs/concept/05-dev-workflow.md §4.)
# Redact serial numbers, MAC and IP addresses and the hostname before the output is stored.

sec() { printf '\n==== %s ====\n' "$1"; }
run() { printf '\n$ %s\n' "$*"; "$@" 2>&1 | head -n 80; }
sh_() { printf '\n$ %s\n' "$1"; sh -c "$1" 2>&1 | head -n 80; }

sec "Who and when (A113)"
sh_ 'id; date -u +%FT%TZ'
sh_ 'grep -E "^(Cap(Eff|Prm|Bnd)|NoNewPrivs|Seccomp)" /proc/self/status'

sec "USB devices on the host ports (A113 A115)"
for d in /sys/bus/usb/devices/*; do
  [ -f "$d/idVendor" ] || continue
  printf '%s %s:%s speed=%s class=%s mfr="%s" product="%s"\n' "$(basename "$d")" "$(cat "$d/idVendor")" \
    "$(cat "$d/idProduct")" "$(cat "$d/speed" 2>/dev/null)" "$(cat "$d/bDeviceClass" 2>/dev/null)" \
    "$(cat "$d/manufacturer" 2>/dev/null)" "$(cat "$d/product" 2>/dev/null)"
done
sh_ 'for i in /sys/bus/usb/devices/*:*; do [ -e "$i" ] || continue; printf "%s class=%s sub=%s \n" "$(basename $i)" "$(cat $i/bInterfaceClass 2>/dev/null)" "$(cat $i/bInterfaceSubClass 2>/dev/null)"; done'
sh_ 'ls /sys/bus/usb/devices/ | tr "\n" " "; echo'
# the Force Hub's ports: which numbers are free, which are used (rear host ports are the free ones when nothing is plugged)
sh_ 'for h in /sys/bus/usb/devices/2-1; do [ -d $h ] && ls $h | grep -E "^2-1[.:]" | tr "\n" " "; done; echo'

sec "Block devices on USB (A113, A114)"
sh_ 'ls -l /sys/block/ | grep -v -E "loop|ram|zram"'
for b in /sys/block/sd*; do
  [ -d "$b" ] || continue
  n=$(basename "$b")
  real=$(readlink -f "$b")
  printf '\n-- %s -> %s\n' "$n" "$real"
  printf 'size=%s removable=%s ro=%s vendor="%s" model="%s"\n' "$(cat "$b/size")" "$(cat "$b/removable")" "$(cat "$b/ro")" \
    "$(cat "$b/device/vendor" 2>/dev/null)" "$(cat "$b/device/model" 2>/dev/null)"
  # the usb ids above this disk
  p="$real"; ids=""
  while [ "$p" != "/" ] && [ -z "$ids" ]; do
    [ -f "$p/idVendor" ] && ids="$(cat "$p/idVendor"):$(cat "$p/idProduct")"
    p=$(dirname "$p")
  done
  echo "usb ids: ${ids:-none}"
  [ "$ids" = "09e8:703b" ] && { echo "(the KERN card's reader: boot sector not read)"; continue; }
  case "$real" in *usb*) ;; *) echo "(not on USB: boot sector not read)"; continue ;; esac
  for part in "$b"/"$n"* ; do
    [ -d "$part" ] || continue
    pn=$(basename "$part")
    [ -b "/dev/$pn" ] || continue
    # the bytes the file system sniffing reads: 3..10 (exFAT, NTFS), 54..61 (FAT12/16), 82..89 (FAT32), ext magic at 1080
    s3=$(dd if="/dev/$pn" bs=1 skip=3 count=8 2>/dev/null | tr -c '[:print:]' '.')
    s54=$(dd if="/dev/$pn" bs=1 skip=54 count=8 2>/dev/null | tr -c '[:print:]' '.')
    s82=$(dd if="/dev/$pn" bs=1 skip=82 count=8 2>/dev/null | tr -c '[:print:]' '.')
    e=$(dd if="/dev/$pn" bs=1 skip=1080 count=2 2>/dev/null | od -An -tx1 2>/dev/null | tr -d ' \n')
    echo "/dev/$pn: [3]=$s3 [54]=$s54 [82]=$s82 ext-magic(1080)=$e size=$(cat "$part/size")"
  done
  if [ ! -d "$b/$n"1 ]; then
    [ -b "/dev/$n" ] && echo "(no partitions: whole disk) [3]=$(dd if=/dev/$n bs=1 skip=3 count=8 2>/dev/null | tr -c '[:print:]' '.')"
  fi
done
sh_ 'grep -E "^[0-9]+ [0-9]+ [0-9:]+ [^ ]+ [^ ]+ " /proc/self/mountinfo | grep -E " /dev/(sd|mmcblk)" | cut -d" " -f1-10'
sh_ 'ls -ld /media /media/* /run/media /mnt /mnt/* 2>&1 | head -n 20'
sh_ 'ps 2>/dev/null | grep -i -E "edisks|udisk|automount|usbmount" | grep -v grep'

sec "Sound cards (A115 A116 A117)"
sh_ 'cat /proc/asound/cards'
sh_ 'cat /proc/asound/devices'
for c in /proc/asound/card[0-9]*; do
  [ -d "$c" ] || continue
  n=${c#/proc/asound/card}
  echo
  echo "-- card$n id=$(cat $c/id 2>/dev/null) usbid=$(cat $c/usbid 2>/dev/null)"
  sh_ "readlink -f /sys/class/sound/card$n/device"
  for s in $c/stream*; do [ -f "$s" ] && { echo "[$s]"; head -n 40 "$s"; }; done
done
sh_ 'ls -l /dev/snd/ 2>&1'
sh_ 'amidi -l 2>&1'
sh_ 'cat /proc/asound/seq/clients 2>&1 | head -n 40'

sec "Who holds sound and MIDI open (A116)"
sh_ 'for p in /proc/[0-9]*; do pid=${p#/proc/}; for f in $p/fd/*; do t=$(readlink "$f" 2>/dev/null); case "$t" in /dev/snd/*) echo "$pid $(cat $p/comm 2>/dev/null) $t";; esac; done; done | sort -u'

sec "CV / gate: which device nodes exist and who holds them (A118)"
sh_ 'ls -l /dev/spidev* /dev/i2c-* /dev/gpiochip* /dev/ttyS* /dev/ttyUSB* /dev/hidraw* /dev/iio* /dev/uio* 2>&1 | grep -v "No such"'
sh_ 'for p in /proc/[0-9]*; do pid=${p#/proc/}; for f in $p/fd/*; do t=$(readlink "$f" 2>/dev/null); case "$t" in /dev/spidev*|/dev/i2c-*|/dev/gpiochip*|/dev/tty*|/dev/hidraw*|/dev/iio*|/dev/uio*|/dev/mem) echo "$pid $(cat $p/comm 2>/dev/null) $t";; esac; done; done | sort -u'
echo
echo "==== end ===="
