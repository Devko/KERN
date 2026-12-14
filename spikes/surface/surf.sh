#!/bin/sh
# SPIKE (M1, check12 2026-12-13): stops MPC, runs kern-surf against the surface MCU, restarts MPC. Runs on the Force from /tmp (RAM),
# detached from SSH so a dropped connection cannot leave MPC stopped:
#   setsid sh /tmp/surf.sh [run|resume|out|check|check2|check3|check4|check5|check6|check7|check8|check9|check10|check11|check12|load|budget] > /tmp/surf.log 2>&1 < /dev/null &
# run (default): guided input mapping, identity request, output tests; MPC is stopped for about 9 minutes or more.
# resume: run from the named buttons onwards (after a first session mapped pads and button rows), about 5 minutes.
# out: the output tests only, about 2 minutes.
# check: the follow-up (identity request and output, LED values, batch candidates, labels, Q-Links 2-8, OLED
#   shapes), about 4 minutes; yes/no answers on the pads. check2: OLED page layout, Q-Link value set by the
#   host, 60 Hz repaint with the 65 message, about 2 minutes. check3: the OLED shapes on Public, under 1 minute. check4: what the OLEDs need, about 2 minutes. check5: does a Q-Link touch or a button wake them, about 1 minute. check6: once vs refreshed output, about 1.5 minutes. check7: OLEDs at 60 s, after a Q-Link touch, at 180 s and 240 s, about 4.5 minutes. check8: a replay of check, then white OLEDs, about 1.5 minutes. check9: full-area OLEDs after a power cycle, about 1 minute. check10: eight OLED test patterns held 3 minutes for photos. check11: the bit-stream encoder in four variants, held for photos. check12: colour on the two button rows under the pads (CC values, the 65 message with pads 64-79 and with the notes), about 2 minutes, yes/no on the pads. load: does full OLED and pad traffic delay input (A47), six 18 s phases while the owner drums, MPC stopped about 2.5-3 minutes. budget: the same at total OLED frame rates of 1, 4, 8 and 16 per second, seven 20 s phases, MPC stopped about 3-3.5 minutes. Follow the prompts with: tail -f /tmp/surf.log
# Writes nothing outside /tmp. The EXIT trap restarts acvs whatever happens.
set -u
MODE=${1:-run}
T=/tmp/kern-surf
log() { echo "== $(cut -d' ' -f1 /proc/uptime) $*"; }
holders() {
	for p in /proc/[0-9]*; do
		ls -l "$p/fd" 2>/dev/null | grep -q 'midiC' && echo "  pid ${p#/proc/} $(cat "$p/comm" 2>/dev/null)"
	done
}
restart() {
	log "restart acvs"
	systemctl start acvs; echo "systemctl start: exit $?"
	i=0
	while [ $i -lt 30 ] && ! pidof MPC > /dev/null; do sleep 1; i=$((i + 1)); done
	sleep 5
	log "after restart (${i} s + 5 s)"
	systemctl is-active acvs; pidof MPC
	log "rawmidi holders now:"; holders
	log "done"
}

log "start, mode $MODE; MPC pid $(pidof MPC)"
log "rawmidi devices (read-only)"; $T info; echo "exit $?"
log "rawmidi holders while MPC runs:"; holders

trap restart EXIT
trap 'exit 1' INT TERM HUP
log "stop acvs"
systemctl stop acvs; echo "systemctl stop: exit $?"
i=0
while [ $i -lt 20 ] && pidof MPC > /dev/null; do sleep 1; i=$((i + 1)); done
log "MPC gone after ${i} s: pid '$(pidof MPC)'"
log "rawmidi holders with MPC stopped (expected: none):"; holders
sleep 3

log "kern-surf $MODE"; $T "$MODE"; echo "exit $?"
log "kernel messages since the stop"; dmesg | grep -i -E 'usb|midi|snd' | tail -n 15
