#!/bin/sh
# kern-launch: starts and supervises the KERN processes (ADR-0003, 09 §2). POSIX sh; runs under
# BusyBox ash on the Force (no bash, no timeout, no wait -n).
#
#   kern-launch.sh             force on armv7 (the Force), desktop elsewhere
#   kern-launch.sh desktop     kern-engine + kern-vsurface + kern-ui (make run)
#   kern-launch.sh force       kern-engine + kern-ui on the device
#   kern-launch.sh stop        stops a running kern-launch (its pid file)
#
# Rules:
#   - kern-ui is restarted whenever it dies (audio never depends on it). It exiting with status 0
#     is the user quitting: on the desktop that ends the session; on the Force it is restarted too.
#     More than 5 UI starts within 60 s: the UI is left down and the engine keeps playing.
#   - kern-engine: on the desktop its exit ends the session. On the Force it is restarted with
#     --restarted: the newest autosave reopens without asking and the tempo, pattern and launch
#     quantization carry over from the crashed engine's last view (D7, 11 §5); PLAY resumes. If it
#     fails again within 120 s the autosave itself may be what crashes it: it is started once more
#     without --restarted, so the project's saved file opens and the autosave is only offered
#     (review IO-5). A third failure within 120 s of the last ends the session with status 3 (the
#     crash-loop guard of 02 §9).
#   - Card updates (force, docs/concept/54-online-update.md): at every start `kern-update boot` carries out a swap
#     the player asked for (SETTINGS > CARD > INSTALL), puts the previous build back, or undoes a build that
#     was swapped in and never ran 30 s; exit 10 from it makes this script start again from the new KERN/.
#     The engine exiting with status 11 is INSTALL: stop everything and start again (that swaps).
#   - Ctrl-C / SIGTERM / SIGHUP: UI first, then the engine (SIGTERM, 5 s, then SIGKILL).
#
# Environment:
#   KERN_BIN       directory with the binaries (default: this script's directory)
#   KERN_LIB       bundled libraries for LD_LIBRARY_PATH (force default: $KERN_BIN/../lib)
#   SDL3_LIB       desktop: SDL3's lib directory, if not found by rpath
#   KERN_LOG_DIR   force: log directory (default: <card>/KERN-DATA/logs if writable, else /tmp/kern-logs)
#   KERN_DATA      kern-engine --data (force default: <card>/KERN-DATA if writable, else
#                  /tmp/kern-data; desktop: unset, the engine's own default)
#   KERN_RUN_DIR   pid file directory (default /tmp)
#   KERN_UPDATE_CONFIRM_S   force: seconds a freshly swapped build must run before kern-update confirm (default 30)
#   KERN_ENGINE_ARGS, KERN_UI_ARGS, KERN_VSURFACE_ARGS   extra arguments
#   KERN_DESKTOP   desktop: "one" (default) shows the touchscreen inside the virtual surface's
#                  window (kern-ui --embed, kern-vsurface --screen); "windows" gives kern-ui a
#                  window of its own, as before
set -u

# No argument: force on the device (the starter runs KERN/bin/kern-launch bare), desktop elsewhere.
case $(uname -m 2>/dev/null) in armv7*) DEFAULT_MODE=force ;; *) DEFAULT_MODE=desktop ;; esac
MODE=${1:-$DEFAULT_MODE}
HERE=$(cd "$(dirname "$0")" && pwd)
BIN=${KERN_BIN:-$HERE}
RUN_DIR=${KERN_RUN_DIR:-/tmp}
PIDFILE=$RUN_DIR/kern-launch.pid

now() { cut -d. -f1 /proc/uptime 2>/dev/null || date +%s; }
log() { echo "[launch $(now)] $*"; }

if [ "$MODE" = stop ]; then
	if [ -f "$PIDFILE" ] && kill -0 "$(cat "$PIDFILE")" 2>/dev/null; then
		kill -TERM "$(cat "$PIDFILE")"
		i=0
		while [ $i -lt 10 ] && kill -0 "$(cat "$PIDFILE" 2>/dev/null)" 2>/dev/null; do sleep 1; i=$((i + 1)); done
		echo "kern-launch stopped"
	else
		echo "kern-launch is not running"
	fi
	exit 0
fi

case $MODE in
desktop)
	[ -n "${SDL3_LIB:-}" ] && export LD_LIBRARY_PATH="$SDL3_LIB${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
	if [ "${KERN_DESKTOP:-one}" = one ] && [ -x "$BIN/kern-vsurface" ]; then
		KERN_UI_ARGS="--embed${KERN_UI_ARGS:+ $KERN_UI_ARGS}"
		KERN_VSURFACE_ARGS="--screen${KERN_VSURFACE_ARGS:+ $KERN_VSURFACE_ARGS}"
	fi
	;;
force)
	LIB=${KERN_LIB:-$BIN/../lib}
	export LD_LIBRARY_PATH="$LIB${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
	export SDL_VIDEO_DRIVER="${SDL_VIDEO_DRIVER:-kmsdrm}"
	# The card's KERN-DATA (02 §8) when KERN runs from the card and it is writable; RAM otherwise
	# (force-run.sh sets both to /tmp/kern/...). Never anything on the eMMC: $HOME is /root there.
	CARD_DATA=$(cd "$BIN/../.." 2>/dev/null && pwd)/KERN-DATA
	{ [ -d "$CARD_DATA" ] && [ -w "$CARD_DATA" ]; } || CARD_DATA=
	KERN_LOG_DIR=${KERN_LOG_DIR:-${CARD_DATA:+$CARD_DATA/logs}}
	KERN_LOG_DIR=${KERN_LOG_DIR:-/tmp/kern-logs}
	KERN_DATA=${KERN_DATA:-${CARD_DATA:-/tmp/kern-data}}
	mkdir -p "$KERN_LOG_DIR" "$KERN_DATA"
	LOG=$KERN_LOG_DIR/kern.log
	# One log per start, size-capped by rotation: kern.log -> kern.log.1 -> kern.log.2.
	[ -f "$LOG.1" ] && mv -f "$LOG.1" "$LOG.2"
	[ -f "$LOG" ] && mv -f "$LOG" "$LOG.1"
	exec >> "$LOG" 2>&1
	;;
*)
	echo "usage: $0 desktop|force|stop" >&2
	exit 2
	;;
esac

for b in kern-engine kern-ui; do
	[ -x "$BIN/$b" ] || { log "missing $BIN/$b"; exit 1; }
done

echo $$ > "$PIDFILE"
log "mode $MODE, binaries in $BIN, pid $$${KERN_DATA:+, data $KERN_DATA}"

EPID=
VPID=
UPID=
STOPPING=0
ENGINE_READY=$RUN_DIR/kern-engine-ready.$$
UI_READY=$RUN_DIR/kern-ui-ready.$$
UI_CHILD=$RUN_DIR/kern-ui-child.$$

stop_pid() {   # pid name: TERM, up to 5 s, then KILL
	[ -n "$1" ] || return 0
	kill -0 "$1" 2>/dev/null || return 0
	kill -TERM "$1" 2>/dev/null
	i=0
	while [ $i -lt 50 ] && kill -0 "$1" 2>/dev/null; do sleep 0.1 2>/dev/null || sleep 1; i=$((i + 1)); done
	if kill -0 "$1" 2>/dev/null; then
		log "$2 did not stop in 5 s: SIGKILL"
		kill -KILL "$1" 2>/dev/null
	fi
	wait "$1" 2>/dev/null
}

shutdown() {
	[ $STOPPING = 1 ] && return
	STOPPING=1
	log "stopping (${1:-signal})"
	stop_pid "$UPID" "ui supervisor"
	stop_pid "$VPID" kern-vsurface
	stop_pid "$EPID" kern-engine
	rm -f "$PIDFILE"
	rm -f "$ENGINE_READY" "$UI_READY" "$UI_CHILD"
	log "stopped"
}
# Force: SIGTERM is systemd stopping the "kern" unit (menu AKAI MPC, or the starter): a clean stop,
# status 0, so the unit's ExecStopPost (kern-exit.sh) hands over to MPC.
if [ "$MODE" = force ]; then
	trap 'shutdown signal; exit 0' TERM INT HUP
else
	trap 'shutdown signal; exit 130' INT
	trap 'shutdown signal; exit 143' TERM HUP
fi

# The power key (kern-engine exit status 10, Force only): the engine has autosaved; sync the card
# and ask systemd to power off. systemd stops the units and unmounts the card itself.
power_off() {
	shutdown "power key"
	log "power off: sync, then systemctl poweroff"
	sync
	exec > /dev/null 2>&1   # let go of the log on the card before it is unmounted
	sync
	systemctl --no-block poweroff 2>/dev/null || poweroff
	exit 0
}

# The engine's INSTALL (SETTINGS > CARD, exit status 11): it has autosaved and the transport was stopped. Stop
# everything and start this script again: its kern-update boot swaps the staged build in.
update_restart() {
	shutdown "card update"
	log "restarting for a card update"
	rm -f "$PIDFILE"
	exec sh "$BIN/kern-launch" force
}

start_engine() {   # [--restarted]
	rm -f "$ENGINE_READY"
	# shellcheck disable=SC2086
	KERN_READY_FILE="$ENGINE_READY" "$BIN/kern-engine" ${KERN_DATA:+--data "$KERN_DATA"} ${KERN_ENGINE_ARGS:-} "$@" &
	EPID=$!
	log "kern-engine pid $EPID"
}

# The UI supervisor: a subshell that restarts kern-ui at once, so a crash costs one frame of
# restart time, not a polling interval. It forwards TERM to the UI.
start_ui_supervisor() {
	(
		child=
		trap '[ -n "$child" ] && kill -TERM "$child" 2>/dev/null; wait "$child" 2>/dev/null; exit 0' TERM INT HUP
		starts=0
		window=$(now)
		while :; do
			t=$(now)
			if [ $((t - window)) -gt 60 ]; then window=$t; starts=0; fi
			starts=$((starts + 1))
			if [ $starts -gt 5 ]; then
				log "kern-ui failed more than 5 times in 60 s; leaving it down (audio keeps running)"
				exit 4
			fi
			# shellcheck disable=SC2086
			rm -f "$UI_READY" "$UI_CHILD"
			KERN_READY_FILE="$UI_READY" KERN_ENGINE_READY_FILE="$ENGINE_READY" "$BIN/kern-ui" ${KERN_UI_ARGS:-} &
			child=$!
			echo "$child" > "$UI_CHILD"
			log "kern-ui pid $child"
			wait "$child"
			rc=$?
			rm -f "$UI_READY" "$UI_CHILD"
			child=
			if [ $rc = 0 ] && [ "$MODE" = desktop ]; then
				log "kern-ui quit"
				exit 0
			fi
			log "kern-ui exited with status $rc; restarting"
			sleep 0.2 2>/dev/null || sleep 1
		done
	) &
	UPID=$!
}

if [ "$MODE" = desktop ]; then
	# Rings from a previous session would hand stale MIDI bytes to the new engine.
	pidof kern-engine > /dev/null 2>&1 || rm -f /dev/shm/kern-vmidi-* /dev/shm/kern-screen-* 2>/dev/null
fi

# A card update the player asked for (docs/concept/54-online-update.md): swap the staged KERN.new in, put the
# previous build back, or undo a build that never showed it works. kern-update boot exits 10 when the card's
# folders changed: this script (the old one) starts the build that is now KERN/. KERN_UPDATE_EXECED stops a
# loop; kern-update confirm (below, 30 s into a healthy run) ends the trial of a freshly swapped build.
if [ "$MODE" = force ] && [ -z "${KERN_UPDATE_EXECED:-}" ] && [ -f "$BIN/kern-update" ]; then
	sh "$BIN/kern-update" boot
	if [ $? = 10 ]; then
		log "the card changed: starting $(cut -d' ' -f1 "$BIN/../kern.id" 2>/dev/null)"
		rm -f "$PIDFILE"
		KERN_UPDATE_EXECED=1 exec sh "$BIN/kern-launch" force
	fi
fi
# Only the one restart is skipped: a later INSTALL (update_restart) must run kern-update boot again.
unset KERN_UPDATE_EXECED
UPDATE_CHECKED=0

# KERN-mode SSH (starter, key auth only, port 2222): before the engine, so a hang is reachable.
if [ "$MODE" = force ] && [ -f "$BIN/kern-devssh" ]; then
	sh "$BIN/kern-devssh" start || log "kern-devssh start failed (status $?)"
fi

start_engine
if [ "$MODE" = desktop ] && [ -x "$BIN/kern-vsurface" ]; then
	# shellcheck disable=SC2086
	"$BIN/kern-vsurface" ${KERN_VSURFACE_ARGS:-} &
	VPID=$!
	log "kern-vsurface pid $VPID"
fi
start_ui_supervisor

engine_fail_at=0
engine_fails=0   # failures, each within 120 s of the one before
HEALTH_SINCE=
HEALTH_PAIR=
while :; do
	sleep 1 &
	wait $! 2>/dev/null   # a background sleep lets signals interrupt the wait at once
	# A build that was just swapped in is on trial until it has run 30 s with the engine and the UI up.
	if [ "$UPDATE_CHECKED" = 0 ] && [ "$MODE" = force ] && [ -f "$BIN/kern-update" ]; then
		ui_child=$(cat "$UI_CHILD" 2>/dev/null || true)
		if [ -n "$UPID" ] && [ -n "$ui_child" ] && kill -0 "$EPID" 2>/dev/null && kill -0 "$UPID" 2>/dev/null && kill -0 "$ui_child" 2>/dev/null &&
		   [ "$(cat "$ENGINE_READY" 2>/dev/null)" = "$EPID" ] && [ "$(cat "$UI_READY" 2>/dev/null)" = "$ui_child $EPID" ]; then
			pair=$EPID:$ui_child
			# now() has whole-second resolution: round the start up so confirmation never falls
			# short of the requested uninterrupted interval at a fractional clock boundary.
			if [ "$pair" != "$HEALTH_PAIR" ]; then HEALTH_PAIR=$pair; HEALTH_SINCE=$(($(now) + 1)); fi
			if [ $(($(now) - HEALTH_SINCE)) -ge "${KERN_UPDATE_CONFIRM_S:-30}" ]; then
				if sh "$BIN/kern-update" confirm; then UPDATE_CHECKED=1; fi
			fi
		else
			HEALTH_SINCE=; HEALTH_PAIR=
		fi
	fi
	if ! kill -0 "$EPID" 2>/dev/null; then
		wait "$EPID" 2>/dev/null
		rc=$?
		if [ "$MODE" = desktop ]; then
			shutdown "kern-engine exited with status $rc"
			exit $rc
		fi
		[ $rc = 10 ] && power_off
		[ $rc = 11 ] && [ -f "$BIN/kern-update" ] && update_restart
		t=$(now)
		if [ "$engine_fail_at" -gt 0 ] && [ $((t - engine_fail_at)) -lt 120 ]; then
			engine_fails=$((engine_fails + 1))
		else
			engine_fails=1
		fi
		engine_fail_at=$t
		case $engine_fails in
		1)
			log "kern-engine exited with status $rc; restarting it with the autosave (D7)"
			start_engine --restarted
			;;
		2)
			log "kern-engine failed again within 120 s (status $rc); restarting it from the saved project, autosave offered (IO-5)"
			start_engine
			;;
		*)
			log "kern-engine failed 3 times, each within 120 s (status $rc): giving up"
			shutdown "crash loop"
			exit 3
			;;
		esac
	fi
	if [ -n "$VPID" ] && ! kill -0 "$VPID" 2>/dev/null; then
		shutdown "kern-vsurface closed"
		exit 0
	fi
	if [ -n "$UPID" ] && ! kill -0 "$UPID" 2>/dev/null; then
		wait "$UPID" 2>/dev/null
		rc=$?
		if [ $rc = 0 ]; then
			shutdown "ui quit"
			exit 0
		fi
		UPID=   # gave up on the UI; the engine keeps running
	fi
done
