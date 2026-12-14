#!/bin/sh
# Runs a KERN build on the owner's Force over SSH, from WSL or Git Bash (05 §4, §8).
#
#   sh tools/force-run.sh check  root@<ip>              READ-ONLY: device facts, nothing written
#   sh tools/force-run.sh run    root@<ip> [minutes]    INVASIVE: stops MPC, runs KERN, MPC comes back
#   sh tools/force-run.sh log    root@<ip>              READ-ONLY: follow the session and KERN logs
#   sh tools/force-run.sh stop   root@<ip>              stops KERN early; MPC restarts by itself
#   sh tools/force-run.sh fetch  root@<ip> [dir]        copies /tmp/kern/{session.log,logs,data} here
#   sh tools/force-run.sh clean  root@<ip>              removes /tmp/kern (only when no session runs)
#
# `run` copies build/force/card/KERN (make TARGET=force dist) to /tmp/kern on the Force with tar over
# ssh (the device has no rsync), then starts tools/force-session.sh there detached with setsid: it
# stops acvs, runs kern-launch, and restarts acvs from an EXIT trap whatever happens, after at most
# [minutes] (default 30). A dropped SSH connection cannot leave the Force without MPC. Everything
# goes to /tmp (RAM): nothing touches the eMMC or the card. `run` asks for a typed "yes" every time
# (KERN_FORCE_YES=1 skips the question, for the owner's own scripts).
#
# SSH: key-based root login, a known-hosts file of the project's own (build/force/known_hosts),
# BatchMode so a missing key fails instead of prompting. The first connection records the host key
# and compares it with the fingerprint in 05 §4; a mismatch stops before anything runs.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
KERN=$(cd "$HERE/.." && pwd)
CARD=${CARD:-$KERN/build/force/card/KERN}
KNOWN=${KNOWN_HOSTS:-$KERN/build/force/known_hosts}
EXPECTED_FP=${FORCE_HOSTKEY:-SHA256:mJJSam/Cuszh8DXPcDLCwDP1kgJZbwxBjrTRLDirRA8}

CMD=${1:-}
TARGET=${2:-}
[ -n "$CMD" ] && [ -n "$TARGET" ] || { sed -n '2,10p' "$0" | sed 's/^# \{0,1\}//'; exit 2; }

mkdir -p "$(dirname "$KNOWN")"
SSH_OPTS="-o BatchMode=yes -o UserKnownHostsFile=$KNOWN -o StrictHostKeyChecking=accept-new -o ConnectTimeout=10"
# shellcheck disable=SC2086
fssh() { ssh $SSH_OPTS "$TARGET" "$@"; }
# For calls that send no input: ssh would otherwise read the terminal's stdin (and swallow the
# typed "yes" in Git Bash, where stdin is a pipe).
fssh0() { fssh "$@" < /dev/null; }

verify_host() {
	fssh0 true || { echo "ssh to $TARGET failed (key login? address?)" >&2; exit 1; }
	host=${TARGET#*@}
	fp=$(ssh-keygen -l -F "$host" -f "$KNOWN" 2>/dev/null | grep -o 'SHA256:[^ ]*' | head -n 1)
	if [ "$fp" != "$EXPECTED_FP" ]; then
		echo "host key of $host is '$fp', expected $EXPECTED_FP (05 §4). Not continuing." >&2
		echo "If the Force was reset on purpose, check the key and set FORCE_HOSTKEY." >&2
		exit 1
	fi
}

case $CMD in
check)
	verify_host
	fssh 'sh -s' << 'EOF'
echo "== read-only check $(date)"
echo "firmware: $(cat /etc/version 2>/dev/null || grep -h -m1 VERSION /etc/os-release)"
echo "kernel:   $(uname -r)"
echo "glibc:    $(ls /lib/libc-*.so /lib/*/libc-*.so /usr/lib/libc.so.6 2>/dev/null | head -n 1) $(/lib/libc.so.6 2>/dev/null | head -n 1)"
echo "acvs:     $(systemctl is-active acvs)   MPC pid: '$(pidof MPC)'"
echo "ADA2:     $(ls -d /proc/asound/ADA2 2>/dev/null || echo missing)  playback: $(head -n 1 /proc/asound/ADA2/pcm0p/sub0/status 2>/dev/null)"
echo "DRM:      $(ls /dev/dri 2>/dev/null | tr '\n' ' ')"
for l in libasound.so.2 libdrm.so.2 libgbm.so.1 libEGL.so.1 libGLESv2.so.2; do
	f=$(ls /usr/lib/$l /usr/lib/*/$l /lib/$l /lib/*/$l 2>/dev/null | head -n 1)
	echo "lib:      $l ${f:-MISSING}"
done
echo "/tmp:     $(df -k /tmp | tail -n 1)"
grep -E '^(MemTotal|MemAvailable):' /proc/meminfo
echo "watchdog holders (expected none):"
for p in /proc/[0-9]*; do ls -l "$p/fd" 2>/dev/null | grep -q /dev/watchdog && echo "  pid ${p#/proc/} $(cat $p/comm)"; done
if [ -d /tmp/kern ]; then echo "/tmp/kern: $(cat /tmp/kern/kern.id 2>/dev/null)"; else echo "/tmp/kern: absent"; fi
echo "KERN running: $(pidof kern-engine kern-ui || echo no)"
EOF
	;;
run)
	MIN=${3:-30}
	# -f, not -x: on NTFS (Git Bash) the ELF binaries are not marked executable.
	[ -f "$CARD/bin/kern-engine" ] || { echo "no card folder at $CARD: make TARGET=force dist" >&2; exit 1; }
	verify_host
	if fssh0 'pidof kern-engine kern-ui > /dev/null || ps | grep -v grep | grep -q force-session'; then
		echo "a KERN session already runs on the Force" >&2; exit 1
	fi
	echo "This STOPS MPC on $TARGET, runs KERN ($(cat "$CARD/kern.id")) for at most $MIN min,"
	echo "then restarts MPC. Nothing is written outside /tmp."
	if [ "${KERN_FORCE_YES:-}" != 1 ]; then
		printf 'Type yes to go ahead: '
		answer=
		read -r answer || true
		[ "$answer" = yes ] || { echo "not run"; exit 1; }
	fi
	echo "== copying to /tmp/kern"
	fssh0 'rm -rf /tmp/kern && mkdir -p /tmp/kern'
	(cd "$CARD" && tar -cf - .) | fssh 'tar -xf - -C /tmp/kern'
	fssh 'cat > /tmp/kern/force-session.sh' < "$HERE/force-session.sh"
	# KERN_ENV="KERN_ALSA_PERIOD=64 KERN_ALSA_PERIODS=2": exported to KERN on the device.
	if [ -n "${KERN_ENV:-}" ]; then
		for kv in $KERN_ENV; do echo "export $kv"; done | fssh 'cat > /tmp/kern/env'
	fi
	fssh0 'chmod 755 /tmp/kern/bin/* && du -sh /tmp/kern'
	echo "== starting the session (detached)"
	fssh0 "setsid sh /tmp/kern/force-session.sh $MIN > /tmp/kern/session.log 2>&1 < /dev/null &"
	echo "started. Follow: sh $0 log $TARGET    Stop early: sh $0 stop $TARGET"
	;;
log)
	fssh0 'tail -n 200 -f /tmp/kern/session.log /tmp/kern/logs/kern.log 2>/dev/null'
	;;
stop)
	fssh0 'KERN_RUN_DIR=/tmp/kern sh /tmp/kern/bin/kern-launch stop'
	echo "KERN stopped; the session restarts MPC (about 10 s). Check: sh $0 check $TARGET"
	;;
fetch)
	DEST=${3:-$KERN/build/force/runs/$(date +%Y%m%d-%H%M%S)}
	mkdir -p "$DEST"
	fssh0 'cd /tmp/kern && tar -cf - session.log logs data 2>/dev/null' | (cd "$DEST" && tar -xf -)
	echo "logs in $DEST"
	;;
clean)
	fssh0 'if pidof kern-engine kern-ui > /dev/null || ps | grep -v grep | grep -q force-session; then echo "a session runs; not removing"; exit 1; fi; rm -rf /tmp/kern && echo removed /tmp/kern'
	;;
*)
	echo "unknown command $CMD" >&2
	exit 2
	;;
esac
