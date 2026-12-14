#!/bin/sh
# kern-update: the card updater (docs/concept/54-online-update.md). POSIX sh; runs under BusyBox ash
# on the Force (no bash, no curl, no python, no jq, no pkill). Installed as KERN/bin/kern-update.
#
# It changes only this card's own folders: KERN/ (by renaming), KERN.new/, KERN.old-*/, KERN.failed/
# and KERN-DATA/update/. Never the eMMC, never anything of Akai's.
#
#   kern-update check              fetch manifest.json + signature, check the signature, compare releases
#   kern-update stage              check, download the archive, verify size and SHA-512, unpack, validate,
#                                  and name the folder KERN.new (changes nothing until `apply`)
#   kern-update scan               the same from a USB stick or the card's KERN-DATA/Update/, no network
#   kern-update stage-local DIR    the same from DIR (manifest.json, manifest.json.sig, the archive)
#   kern-update apply              ask the next start of kern-launch to swap KERN.new in
#   kern-update rollback           ask the next start to put the previous build back
#   kern-update discard            remove KERN.new and any request
#   kern-update status             print KERN-DATA/update/state
#   kern-update boot               (kern-launch, at start) carry out a request or undo a build that did not
#                                  show it works; exit 10 = the card changed, start kern-launch again
#   kern-update confirm            (kern-launch, 30 s after start) the new build runs: the trial is over
#
# Channels: the server holds one folder per channel under the address in install/update-url (STABLE: releases
# that were tested and promoted; DEV: every build). The channel is KERN_UPD_CHANNEL (the engine passes the
# UPDATES setting), else KERN-DATA/update/channel, else stable. A manifest that names another channel is refused.
#
# Environment (tests and the desktop): KERN_UPD_KDIR (the running build's KERN folder, default: this
# script's ../), KERN_DATA (default <card>/KERN-DATA), KERN_FETCH (default <bin>/kern-fetch),
# KERN_UPD_URL (overrides the server address), KERN_FW (the firmware build, set by the starter).
#
# State (KERN-DATA/update/state, key=value): state=NONE|CHECKING|UP_TO_DATE|AVAILABLE|DOWNLOADING|
# STAGED|FAILED|APPLIED|ROLLED_BACK, seq, version (of the release the state is about), msg (a short
# reason for FAILED and ROLLED_BACK), notes (one line), t (epoch seconds).
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
KDIR=${KERN_UPD_KDIR:-$(cd "$HERE/.." && pwd)}
CARD=$(cd "$KDIR/.." && pwd)
DATA=${KERN_DATA:-$CARD/KERN-DATA}
UPD=$DATA/update
FETCH=${KERN_FETCH:-$HERE/kern-fetch}
PUB=$KDIR/share/update/release.pub
MAX_BYTES=${KERN_UPD_MAX_BYTES:-209715200}   # 200 MB: a card build is 5 MB
LOG=$DATA/logs/update.log
JUDGED=

log() { mkdir -p "$DATA/logs" 2>/dev/null; echo "$(date -u +%Y-%m-%dT%H:%M:%SZ) $*" >> "$LOG" 2>/dev/null; echo "kern-update: $*"; }

now() { date +%s; }

set_state() {   # state seq version msg notes
	mkdir -p "$UPD" || return 1
	{
		echo "state=$1"
		echo "seq=${2:-}"
		echo "version=${3:-}"
		echo "msg=${4:-}"
		echo "notes=${5:-}"
		echo "t=$(now)"
	} > "$UPD/state.tmp" && mv -f "$UPD/state.tmp" "$UPD/state"
}

fail() {   # CODE, then a sentence for the log
	log "failed: $2"
	set_state FAILED "${SEQ:-}" "${VER:-}" "$1" ""
	exit 1
}

field() { "$FETCH" field "$1" "$2" 2>/dev/null; }

num() { case $1 in '' | *[!0-9]*) return 1 ;; *) return 0 ;; esac; }

# A string of digits compared as a number of any length (firmware builds are 14 digits).
gt() { [ ${#1} -gt ${#2} ] && return 0; [ ${#1} -lt ${#2} ] && return 1; [ "$1" \> "$2" ]; }

local_seq() {
	s=$(sed -n 's/^seq=//p' "$KDIR/install/RELEASE" 2> /dev/null | head -n 1)
	num "$s" && echo "$s" || echo 0
}

# One run at a time (the engine may ask twice): a lock directory holding our pid.
lock() {
	mkdir -p "$UPD" || return 1
	if mkdir "$UPD/lock" 2> /dev/null; then echo $$ > "$UPD/lock/pid"; return 0; fi
	p=$(cat "$UPD/lock/pid" 2> /dev/null)
	if [ -n "$p" ] && kill -0 "$p" 2> /dev/null; then return 1; fi
	rm -rf "$UPD/lock"
	mkdir "$UPD/lock" 2> /dev/null && echo $$ > "$UPD/lock/pid"
}
unlock() { rm -rf "$UPD/lock"; }

CHANNEL=${KERN_UPD_CHANNEL:-}
[ -n "$CHANNEL" ] || CHANNEL=$(head -n 1 "$UPD/channel" 2> /dev/null)
case $CHANNEL in '' | *[!a-z0-9-]*) CHANNEL=stable ;; esac

server_url() {
	u=${KERN_UPD_URL:-}
	[ -n "$u" ] || u=$(head -n 1 "$UPD/url" 2> /dev/null)
	[ -n "$u" ] || u=$(head -n 1 "$KDIR/install/update-url" 2> /dev/null)
	u=${u%/}
	case $u in http://* | https://*) echo "$u/$CHANNEL" ;; *) return 1 ;; esac
}

ca_args() {
	CA=
	for f in "$KDIR/share/update/roots.pem" "$UPD/roots.pem"; do
		[ -f "$f" ] && CA="$CA --ca $f"
	done
}

# ---------------------------------------------------------------- the manifest

# Reads and checks a manifest (file $1, signature $2) into M_* variables. Needs the public key on the card.
# $3 = channel: the manifest must be of it (the server's folder and the manifest agree); empty for a release
# the player put there by hand (a stick), which may be of any channel.
read_manifest() {
	[ -f "$PUB" ] || fail "NO KEY" "this card has no release key (share/update/release.pub): updates are off"
	"$FETCH" verify "$PUB" "$1" "$2" 2> "$UPD/err" || fail SIGNATURE "$(cat "$UPD/err")"
	M_FORMAT=$(field "$1" format); M_PRODUCT=$(field "$1" product); M_SEQ=$(field "$1" seq)
	M_VER=$(field "$1" version); M_ARCHIVE=$(field "$1" archive); M_SIZE=$(field "$1" size)
	M_SHA=$(field "$1" sha512); M_ABI=$(field "$1" starter_abi); M_MINFW=$(field "$1" min_fw)
	M_NOTES=$(field "$1" notes | head -n 1 | cut -c1-80)
	SEQ=$M_SEQ; VER=$M_VER
	[ "$M_FORMAT" = 1 ] || fail "NEW FORMAT" "the manifest has format '$M_FORMAT'; this KERN reads format 1"
	[ "$M_PRODUCT" = kern ] || fail MANIFEST "product is '$M_PRODUCT'"
	[ -z "${3:-}" ] || [ "$(field "$1" channel)" = "$3" ] || fail "WRONG CHANNEL" "the manifest is of channel '$(field "$1" channel)', not $3"
	num "$M_SEQ" && num "$M_SIZE" && num "$M_ABI" || fail MANIFEST "seq, size or starter_abi is not a number"
	case $M_ARCHIVE in '' | *[!A-Za-z0-9._-]* | .*) fail MANIFEST "unusable archive name" ;; esac
	[ "${#M_SHA}" = 128 ] || fail MANIFEST "sha512 is not 128 hex digits"
	case $M_SHA in *[!0-9a-fA-F]*) fail MANIFEST "sha512 is not hex" ;; esac
	[ "$M_SIZE" -le "$MAX_BYTES" ] || fail MANIFEST "the release is larger than allowed"
	case $M_VER in *[!A-Za-z0-9._+-]*) M_VER=; VER= ;; esac
	[ "$M_ABI" = "$(head -n 1 "$KDIR/install/STARTER_ABI" 2> /dev/null)" ] ||
		fail "NEW STARTER" "the release wants starter ABI $M_ABI; the installed one is $(head -n 1 "$KDIR/install/STARTER_ABI" 2> /dev/null)"
	if [ -n "$M_MINFW" ] && [ -n "${KERN_FW:-}" ] && num "$M_MINFW" && num "$KERN_FW" && gt "$M_MINFW" "$KERN_FW"; then
		fail "OLD FIRMWARE" "the release needs firmware build $M_MINFW; this Force has $KERN_FW"
	fi
}

# After read_manifest: sets JUDGED to available when the release is newer than the running one,
# current when it is not.
judge() {
	mine=$(local_seq)
	if [ "$M_SEQ" -gt "$mine" ]; then
		JUDGED=available
		set_state AVAILABLE "$M_SEQ" "$M_VER" "" "$M_NOTES"
		log "release $M_VER ($M_SEQ) is available; this build is release $mine"
	else
		JUDGED=current
		set_state UP_TO_DATE "$mine" "$M_VER" "" ""
		log "up to date (release $mine)"
	fi
}

# ---------------------------------------------------------------- unpack and validate

space_ok() {   # $1 = bytes the archive takes; wants three times that free on the card
	kb=$(df -Pk "$CARD" 2> /dev/null | awk 'NR==2 {print $4}')
	[ -z "$kb" ] || [ "$kb" -ge $(($1 / 1024 * 3 + 20000)) ]
}

# $1 = archive. Lists it first: only plain files and folders, no absolute or .. names.
check_archive_list() {
	tar -tf "$1" > "$UPD/list.names" 2> /dev/null || return 1
	[ -s "$UPD/list.names" ] || return 1
	while IFS= read -r n; do
		case $n in /* | .. | ../* | */.. | */../*) return 1 ;; esac
	done < "$UPD/list.names"
	tar -tvf "$1" 2> /dev/null | cut -c1 | sort -u | tr -d '\n' > "$UPD/list.types"
	case $(cat "$UPD/list.types") in '' | *[!d-]*) return 1 ;; esac
	rm -f "$UPD/list.names" "$UPD/list.types"
	return 0
}

# $1 = a folder holding the unpacked build, $2 = the release number it must carry. 0 when it looks
# like a KERN card folder we can run; otherwise says why on stdout.
validate_tree() {
	d=$1
	for f in bin/kern-launch bin/kern-engine bin/kern-ui bin/kern-update bin/kern-fetch kern.id install/STARTER_ABI install/RELEASE; do
		[ -f "$d/$f" ] || { echo "missing $f"; return 1; }
	done
	[ "$(head -n 1 "$d/install/STARTER_ABI")" = "$(head -n 1 "$KDIR/install/STARTER_ABI" 2> /dev/null)" ] || { echo "starter ABI differs"; return 1; }
	[ "$(sed -n 's/^seq=//p' "$d/install/RELEASE" | head -n 1)" = "$2" ] || { echo "install/RELEASE does not match the manifest"; return 1; }
	sh -n "$d/bin/kern-launch" 2> /dev/null || { echo "bin/kern-launch has a syntax error"; return 1; }
	sh -n "$d/bin/kern-update" 2> /dev/null || { echo "bin/kern-update has a syntax error"; return 1; }
	[ -z "$(find "$d" ! -type f ! -type d 2> /dev/null | head -n 1)" ] || { echo "the tree holds something that is not a file or a folder"; return 1; }
	return 0
}

# $1 = a verified archive file, $2 = its name for the log. Unpacks it beside the running build.
unpack_and_name() {
	[ ! -e "$CARD/KERN.new" ] || rm -rf "$CARD/KERN.new"
	rm -rf "$CARD/KERN.new.up"
	check_archive_list "$1" || fail CORRUPT "the archive holds a path or a file type that is not allowed"
	mkdir "$CARD/KERN.new.up" || fail "CARD" "cannot create KERN.new.up on the card"
	(cd "$CARD/KERN.new.up" && tar -xof "$1") 2> "$UPD/err" || { rm -rf "$CARD/KERN.new.up"; fail CORRUPT "unpack failed: $(head -n 1 "$UPD/err")"; }
	why=$(validate_tree "$CARD/KERN.new.up" "$M_SEQ") || { rm -rf "$CARD/KERN.new.up"; fail INVALID "$why"; }
	sync
	mv "$CARD/KERN.new.up" "$CARD/KERN.new" || fail CARD "cannot name KERN.new"
	sync
	rm -f "$1"
	set_state STAGED "$M_SEQ" "$M_VER" "" "$M_NOTES"
	log "staged release $M_VER ($M_SEQ) as KERN.new from $2; it changes nothing until INSTALL"
}

# ---------------------------------------------------------------- commands

do_check() {
	url=$(server_url) || fail "NO SERVER" "no server address (install/update-url, or KERN-DATA/update/url)"
	rm -rf "$UPD/dl"; mkdir -p "$UPD/dl"
	set_state CHECKING "" "" "" ""
	ca_args
	# shellcheck disable=SC2086
	"$FETCH" get "$url/manifest.json" "$UPD/dl/manifest.json" --max-bytes 65536 --timeout 15 $CA 2> "$UPD/err" ||
		fail NETWORK "manifest: $(head -n 1 "$UPD/err")"
	# shellcheck disable=SC2086
	"$FETCH" get "$url/manifest.json.sig" "$UPD/dl/manifest.json.sig" --max-bytes 1024 --timeout 15 $CA 2> "$UPD/err" ||
		fail NETWORK "signature: $(head -n 1 "$UPD/err")"
	read_manifest "$UPD/dl/manifest.json" "$UPD/dl/manifest.json.sig" "$CHANNEL"
	cp "$UPD/dl/manifest.json" "$UPD/manifest.json" && cp "$UPD/dl/manifest.json.sig" "$UPD/manifest.json.sig"
	judge
}

do_stage() {
	do_check
	[ "$JUDGED" = available ] || { echo "up to date"; return 0; }
	url=$(server_url) || fail "NO SERVER" "no server address"
	read_manifest "$UPD/manifest.json" "$UPD/manifest.json.sig" "$CHANNEL"
	space_ok "$M_SIZE" || fail SPACE "not enough free space on the card for a $M_SIZE byte release"
	set_state DOWNLOADING "$M_SEQ" "$M_VER" "" "$M_NOTES"
	ca_args
	rm -f "$UPD/pct"
	# shellcheck disable=SC2086
	"$FETCH" get "$url/$M_ARCHIVE" "$UPD/dl/$M_ARCHIVE" --size "$M_SIZE" --sha512 "$M_SHA" --max-bytes "$M_SIZE" \
		--progress "$UPD/pct" --timeout 30 $CA 2> "$UPD/err"
	rc=$?
	[ $rc = 0 ] || { [ $rc = 4 ] && fail CORRUPT "$(head -n 1 "$UPD/err")"; fail DOWNLOAD "archive: $(head -n 1 "$UPD/err")"; }
	unpack_and_name "$UPD/dl/$M_ARCHIVE" "$url"
}

do_stage_local() {   # $1 = a folder with manifest.json, manifest.json.sig and the archive
	d=$1
	[ -f "$d/manifest.json" ] && [ -f "$d/manifest.json.sig" ] || fail "NO RELEASE" "no manifest.json and manifest.json.sig in $d"
	set_state CHECKING "" "" "" ""
	read_manifest "$d/manifest.json" "$d/manifest.json.sig"
	judge
	[ "$JUDGED" = available ] || { echo "up to date"; return 0; }
	[ -f "$d/$M_ARCHIVE" ] || fail "NO ARCHIVE" "$M_ARCHIVE is not in $d"
	space_ok "$M_SIZE" || fail SPACE "not enough free space on the card"
	mkdir -p "$UPD/dl"
	rm -f "$UPD/dl/$M_ARCHIVE"
	cp "$d/$M_ARCHIVE" "$UPD/dl/$M_ARCHIVE" || fail CARD "cannot copy the archive"
	set -- $("$FETCH" sha512 "$UPD/dl/$M_ARCHIVE")
	[ "${1:-}" = "$(echo "$M_SHA" | tr 'A-F' 'a-f')" ] && [ "${2:-}" = "$M_SIZE" ] || { rm -f "$UPD/dl/$M_ARCHIVE"; fail CORRUPT "the archive's size or SHA-512 is not the manifest's"; }
	cp "$d/manifest.json" "$UPD/manifest.json"; cp "$d/manifest.json.sig" "$UPD/manifest.json.sig"
	unpack_and_name "$UPD/dl/$M_ARCHIVE" "$d"
}

do_scan() {
	for d in "$DATA/Update" "$DATA"/Samples/USB/*/KERN-UPDATE "$DATA"/Samples/USB/*/KERN-UPDATE/*; do
		[ -f "$d/manifest.json" ] || continue
		do_stage_local "$d"
		return $?
	done
	fail "NO RELEASE" "no release on the card (KERN-DATA/Update) or on a USB stick (KERN-UPDATE)"
}

do_apply() {
	[ -d "$CARD/KERN.new" ] || { log "nothing is staged"; set_state FAILED "" "" "NOTHING STAGED" ""; exit 1; }
	why=$(validate_tree "$CARD/KERN.new" "$(sed -n 's/^seq=//p' "$CARD/KERN.new/install/RELEASE" | head -n 1)") ||
		fail INVALID "KERN.new is not usable: $why"
	: > "$UPD/apply" && sync
	log "swap requested: KERN.new goes in at the next start of kern-launch"
}

do_discard() {
	rm -rf "$CARD/KERN.new" "$CARD/KERN.new.up" "$UPD/apply" "$UPD/dl"
	set_state NONE "" "" "" ""
	log "discarded KERN.new"
}

# The build that ran just before: the folder kern-update boot recorded when it swapped (KERN-DATA/update/prev),
# else the newest KERN.old-* by modification time (the ids are hashes: their name order says nothing).
old_dir() {   # empty if none
	p=$(head -n 1 "$UPD/prev" 2> /dev/null)
	case $p in */* | '') ;; KERN.old-*) [ -d "$CARD/$p" ] && { echo "$CARD/$p"; return; } ;; esac
	ls -dt "$CARD"/KERN.old-* 2> /dev/null | head -n 1
}

do_rollback() {
	[ -n "$(old_dir)" ] || { log "no previous build on the card"; set_state FAILED "" "" "NO PREVIOUS" ""; exit 1; }
	: > "$UPD/rollback" && sync
	log "rollback requested: the previous build comes back at the next start of kern-launch"
}

build_id() { cut -d' ' -f1 "$1/kern.id" 2> /dev/null | tr -c 'A-Za-z0-9._\n-' '_' | head -n 1; }

# kern-launch, at every start (Force). Exit 10: the folders changed, kern-launch starts again.
do_boot() {
	mkdir -p "$UPD" 2> /dev/null || exit 0
	# 1. A build that was swapped in and never showed it works.
	if [ -f "$UPD/trial" ]; then
		old=$(old_dir)
		if [ -n "$old" ]; then
			log "the build swapped in last time never confirmed it runs: going back to $(basename "$old")"
			rm -rf "$CARD/KERN.failed"
			mv "$KDIR" "$CARD/KERN.failed" && mv "$old" "$KDIR" || { log "ROLLBACK FAILED, KERN is $KDIR"; exit 0; }
			rm -f "$UPD/trial" "$UPD/apply" "$UPD/prev"
			sync
			set_state ROLLED_BACK "" "" "DID NOT START" ""
			exit 10
		fi
		rm -f "$UPD/trial"
	fi
	# 2. The player asked for the previous build.
	if [ -f "$UPD/rollback" ]; then
		rm -f "$UPD/rollback"
		old=$(old_dir)
		if [ -n "$old" ]; then
			rm -rf "$CARD/KERN.new" "$CARD/KERN.new.up"
			mv "$KDIR" "$CARD/KERN.new" && mv "$old" "$KDIR" || { log "ROLLBACK FAILED"; exit 0; }
			rm -f "$UPD/prev"
			sync
			set_state ROLLED_BACK "" "" "PREVIOUS BUILD" ""
			log "the previous build is back; the build we left is KERN.new"
			exit 10
		fi
	fi
	# 3. The player asked for the staged build.
	if [ -f "$UPD/apply" ]; then
		rm -f "$UPD/apply"
		if [ -d "$CARD/KERN.new" ] && validate_tree "$CARD/KERN.new" "$(sed -n 's/^seq=//p' "$CARD/KERN.new/install/RELEASE" | head -n 1)" > /dev/null; then
			id=$(build_id "$KDIR"); [ -n "$id" ] || id=unknown
			target=$CARD/KERN.old-$id
			[ ! -e "$target" ] || target=$target-$(now)
			for o in "$CARD"/KERN.old-*; do [ -e "$o" ] && rm -rf "$o"; done
			sync
			mv "$KDIR" "$target" && mv "$CARD/KERN.new" "$KDIR" || { mv "$target" "$KDIR" 2> /dev/null; log "SWAP FAILED"; exit 0; }
			basename "$target" > "$UPD/prev"
			printf 'attempts=1\nfrom=%s\n' "$id" > "$UPD/trial"
			sync
			log "swapped: KERN.new is KERN now, the old build is $(basename "$target")"
			exit 10
		fi
		log "the staged build is gone or not usable: nothing swapped"
		set_state FAILED "" "" "NOTHING STAGED" ""
	fi
	exit 0
}

do_confirm() {
	[ -f "$UPD/trial" ] || exit 0
	rm -f "$UPD/trial"
	s=$(local_seq); v=$(sed -n 's/^version=//p' "$KDIR/install/RELEASE" | head -n 1)
	set_state APPLIED "$s" "$v" "" ""
	log "the new build runs: release $v ($s) is kept, the old build stays as the fallback"
}

# ---------------------------------------------------------------- main

cmd=${1:-}
case $cmd in
boot) do_boot ;;
confirm) do_confirm ;;
status) cat "$UPD/state" 2> /dev/null || echo "state=NONE" ;;
check | stage | scan | stage-local | apply | rollback | discard)
	lock || { echo "kern-update: busy"; exit 3; }
	trap unlock EXIT
	case $cmd in
	check) do_check ;;
	stage) do_stage ;;
	scan) do_scan ;;
	stage-local) [ $# = 2 ] || { echo "usage: kern-update stage-local DIR" >&2; exit 2; }; do_stage_local "$2" ;;
	apply) do_apply ;;
	rollback) do_rollback ;;
	discard) do_discard ;;
	esac
	;;
*)
	sed -n '2,24p' "$0" | sed 's/^# \{0,1\}//' >&2
	exit 2
	;;
esac
