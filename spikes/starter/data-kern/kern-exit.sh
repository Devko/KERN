#!/bin/sh
# /data/kern/kern-exit.sh: the way back to MPC (ADR-0007, points 6 and 7). Lives in /data/kern because
# it unmounts the card KERN runs from. Called
#   - by kern-launch on MENU > Switch to Akai MPC, after it stopped the engine and UI;
#   - by kern-launch's crash-loop guard, after it wrote /run/kern-failed;
#   - as ExecStopPost of the transient unit `kern` (kern-boot.sh), however KERN ended.
# Safe to run twice. Writes only to /run (tmpfs).
set -u
CARD=/run/kern/card
log() { echo "kern-exit: $*"; }

# As ExecStopPost systemd sets SERVICE_RESULT; anything but a clean exit counts as a failure, so
# kern-boot.sh skips KERN until the next reboot.
if [ -n "${SERVICE_RESULT:-}" ] && [ "$SERVICE_RESULT" != success ]; then
	: > /run/kern-failed
	log "KERN ended with '$SERVICE_RESULT': KERN off until the next reboot"
fi
# At shutdown a start job for acvs would only be refused.
[ "$(systemctl is-system-running 2>/dev/null)" = stopping ] && { log "system is stopping"; exit 0; }

if grep -q " $CARD " /proc/mounts; then
	umount "$CARD" 2>/dev/null || umount -l "$CARD"   # lazy if kern-launch still holds a file
fi
rm -f /run/kern-active
# --no-block: this may run inside a unit's stop; waiting for the job there could stall.
systemctl --no-block start acvs
log "acvs start queued"
