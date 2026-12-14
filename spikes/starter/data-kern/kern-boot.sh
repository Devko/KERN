#!/bin/sh
# /data/kern/kern-boot.sh: KERN or MPC, decided once per boot (ADR-0007, point 3). Run as root by
# kern-boot.service, before acvs.service. Writes only to /run (tmpfs) and mounts the card: nothing on
# the eMMC. Output goes to the journal, which is in RAM [V:S12 "Journald"].
# Every failed check ends in skip(): the card is unmounted, /run/kern-active is not written, and acvs
# starts MPC untouched. Never exits non-zero: acvs is only ordered after this unit, so even a crash
# here starts MPC, but a clean exit keeps the unit from showing as failed.
set -u
STARTER_ABI=1                    # equal in the stub (KERN_STUB_ABI), /data/kern/VERSION and the card
LABEL=KERN
CARD=/run/kern/card
DROPIN=/usr/lib/systemd/system/acvs.service.d/50-kern.conf

log() { echo "kern-boot: $*"; }
skip() {
	log "starting MPC: $*"
	grep -q " $CARD " /proc/mounts && umount "$CARD"
	exit 0
}
ds() { awk '{ printf "%d", $1 * 10 }' /proc/uptime; }   # uptime in tenths of a second

[ -e /run/kern-failed ] && skip "crash-loop guard set during this boot (/run/kern-failed)"
[ -e /run/kern-active ] && { log "KERN already active; nothing to do"; exit 0; }
[ "${KERN_STUB_ABI:-}" = "$STARTER_ABI" ] || skip "stub version '${KERN_STUB_ABI:-}', expected $STARTER_ABI"
[ "$(cat /data/kern/VERSION 2>/dev/null)" = "$STARTER_ABI" ] || skip "/data/kern/VERSION is not $STARTER_ABI"

# R20: without acvs and its drop-in, MPC and KERN would both start.
[ "$(systemctl show acvs -p LoadState --value)" = loaded ] || skip "acvs.service not loaded"
case " $(systemctl show acvs -p DropInPaths --value) " in
*" $DROPIN "*) ;;
*) skip "acvs.service does not list $DROPIN" ;;
esac

# 1. The card: at most 3 s [V:S12 "Starter hook points": the partition appears 1.5 s before /data].
dev=
end=$(($(ds) + 30))
while :; do
	[ -e "/dev/disk/by-label/$LABEL" ] && { dev=/dev/disk/by-label/$LABEL; break; }
	[ "$(ds)" -ge "$end" ] && break
	sleep 0.1 2>/dev/null || sleep 1
done
# Fallback; -c /dev/null keeps blkid from writing its cache file.
[ -n "$dev" ] || dev=$(blkid -c /dev/null -L "$LABEL" 2>/dev/null)
[ -n "$dev" ] || skip "no partition labelled $LABEL"

# 2. Mount it ourselves, executable [A53]. edisksd does not run in KERN mode.
mkdir -p "$CARD" || skip "cannot create $CARD"
mount -t exfat -o exec,nodev,nosuid "$dev" "$CARD" || skip "mounting $dev failed"

# 3. The card's checks; an untested firmware starts KERN with a warning (KERN offers MPC).
[ -f "$CARD/KERN/kern.id" ] || skip "no KERN/kern.id on the card"
[ -f "$CARD/KERN/bin/kern-launch" ] || skip "no KERN/bin/kern-launch on the card"
[ "$(cat "$CARD/KERN/install/STARTER_ABI" 2>/dev/null)" = "$STARTER_ABI" ] || skip "card needs another starter version"
fw=$(cat /etc/version 2>/dev/null)
untested=1
grep -qx "$fw" "$CARD/KERN/install/tested-firmware" 2>/dev/null && untested=0

# 4. Flag, then KERN as a transient unit. ExecStopPost is a safety net beyond ADR-0007: however
# KERN ends, kern-exit.sh unmounts the card, clears the flag and starts acvs.
: > /run/kern-active || skip "cannot write /run/kern-active"
if systemd-run --no-block --unit=kern --description=KERN \
	--setenv=KERN_RUN_DIR=/run/kern --setenv=KERN_FW="$fw" --setenv=KERN_FW_UNTESTED="$untested" \
	-p "ExecStopPost=/bin/sh /data/kern/kern-exit.sh" \
	/bin/sh "$CARD/KERN/bin/kern-launch" force; then
	log "KERN started from $dev (firmware $fw, untested=$untested); acvs will be skipped"
else
	rm -f /run/kern-active
	skip "systemd-run failed"
fi
exit 0
