#!/bin/sh
# spikes/starter/verify.sh: READ-ONLY report on KERN's starter (ADR-0007). Writes nothing, mounts
# nothing, starts and stops nothing; runs only `systemctl show`, reads files and /proc, /sys.
# Does not run blkid (it can write a cache).
#
#   sh verify.sh                        on the Force, from the copy of this folder
#   ssh root@<ip> 'sh -s' < verify.sh   from the PC (then only the manifest's checksums are compared)
#
# Reports: installed / not installed / partial; each file's sha256 against /data/kern/MANIFEST (and
# against stub/ and data-kern/ when this folder is present); whether the stock path (acvs -> MPC) is
# intact; the run flags; eMMC write counters for the R10 check. Exit 0: consistent and stock path
# intact. Exit 1: anything else.
set -u

HERE=$(cd "$(dirname "$0")" 2> /dev/null && pwd)
[ -n "$HERE" ] && [ -d "$HERE/stub" ] || HERE=
UNITDIR=/usr/lib/systemd/system
DROPIN=$UNITDIR/acvs.service.d/50-kern.conf
LINK=$UNITDIR/multi-user.target.wants/kern-boot.service
DATA=/data/kern
MANIFEST=$DATA/MANIFEST
TESTED_BUILDS="20261106132031"   # MPC OS 3.10.1 [V:S12 "Identity"]

sha() { sha256sum "$1" 2> /dev/null | cut -d' ' -f1; }
show() { systemctl show "$1" -p "$2" --value 2> /dev/null; }
exists() { [ -e "$1" ] || [ -L "$1" ]; }
mnt_opts() { awk -v m="$1" '$5 == m { o = $6 } END { print o }' /proc/self/mountinfo; }
BAD=0
bad() { echo "  !! $*"; BAD=1; }

echo "== KERN starter verify (read-only) $(date)"
FW=$(cat /etc/version 2> /dev/null)
case " $TESTED_BUILDS " in *" $FW "*) t=tested ;; *) t=UNTESTED ;; esac
echo "firmware build: ${FW:-unknown} ($t)"
echo "/     : $(mnt_opts /)"
echo "/data : $(mnt_opts /data)"

echo "== starter files"
present=0
total=0
for p in "$UNITDIR/kern-boot.service" "$DROPIN" "$LINK" "$DATA/kern-boot.sh" "$DATA/kern-exit.sh" "$DATA/VERSION" "$MANIFEST"; do
	total=$((total + 1))
	if exists "$p"; then
		present=$((present + 1))
		if [ -L "$p" ]; then echo "  present  $p -> $(ls -l "$p" | sed 's/.* -> //')"
		else echo "  present  $p  $(wc -c < "$p" | tr -d ' ') bytes  sha256 $(sha "$p")"; fi
	else
		echo "  absent   $p"
	fi
done
exists "$UNITDIR/acvs.service.d" && ! exists "$DROPIN" && bad "$UNITDIR/acvs.service.d exists without 50-kern.conf"
if [ -f "$MANIFEST" ]; then
	echo "manifest: $(head -n 1 "$MANIFEST"); $(grep '^date ' "$MANIFEST"); $(tail -n 1 "$MANIFEST" | grep '^complete' || echo 'NOT complete')"
	mfw=$(awk '$1 == "firmware" { print $2 }' "$MANIFEST")
	[ "$mfw" = "$FW" ] || echo "  note: installed on firmware $mfw; an update replaces / and removes the stub [A51]"
	while read -r kind area path a b; do
		case $kind in
		file) if exists "$path"; then [ "$(sha "$path")" = "$a" ] || bad "$path differs from the manifest"; else echo "  note: $path listed, absent"; fi ;;
		link) if exists "$path"; then [ "$(ls -l "$path" | sed 's/.* -> //')" = "$a" ] || bad "$path differs from the manifest"; else echo "  note: $path listed, absent"; fi ;;
		esac
	done < "$MANIFEST"
fi
if [ -n "$HERE" ]; then
	for pair in "stub/kern-boot.service $UNITDIR/kern-boot.service" "stub/50-kern.conf $DROPIN" \
		"data-kern/kern-boot.sh $DATA/kern-boot.sh" "data-kern/kern-exit.sh $DATA/kern-exit.sh" "data-kern/VERSION $DATA/VERSION"; do
		set -- $pair
		exists "$2" && { [ "$(sha "$2")" = "$(sha "$HERE/$1")" ] || bad "$2 differs from $1 in this folder"; }
	done
fi

echo "== systemd"
echo "kern-boot.service: load=$(show kern-boot.service LoadState) active=$(show kern-boot.service ActiveState) result=$(show kern-boot.service Result) file=$(show kern-boot.service FragmentPath)"
echo "acvs.service     : load=$(show acvs LoadState) active=$(show acvs ActiveState) file=$(show acvs FragmentPath) dropins='$(show acvs DropInPaths)'"
echo "kern (transient) : load=$(show kern.service LoadState) active=$(show kern.service ActiveState)"
WANTS=" $(show multi-user.target Wants) "
case $WANTS in *" kern-boot.service "*) kb=yes ;; *) kb=no ;; esac
echo "multi-user.target wants kern-boot.service: $kb"

echo "== stock path (acvs -> az01-launch-MPC -> MPC)"
[ "$(show acvs LoadState)" = loaded ] || bad "acvs.service not loaded"
[ "$(show acvs FragmentPath)" = "$UNITDIR/acvs.service" ] || bad "acvs.service not from $UNITDIR"
case $WANTS in *" acvs.service "*) echo "  multi-user.target wants acvs.service" ;; *) bad "multi-user.target does not want acvs.service" ;; esac
for d in $(show acvs DropInPaths); do [ "$d" = "$DROPIN" ] || bad "foreign drop-in on acvs: $d"; done
echo "  sha256 $UNITDIR/acvs.service $(sha "$UNITDIR/acvs.service")"
echo "  sha256 /usr/bin/az01-launch-MPC $(sha /usr/bin/az01-launch-MPC)"
if [ -f "$MANIFEST" ]; then
	while read -r kind path want; do
		[ "$kind" = akai ] || continue
		[ "$(sha "$path")" = "$want" ] && echo "  $path unchanged since install" || bad "$path changed since install"
	done < "$MANIFEST"
fi
echo "  MPC pid: '$(pidof MPC)'"

echo "== this boot"
for f in /run/kern-active /run/kern-failed; do exists "$f" && echo "  $f present" || echo "  $f absent"; done
grep " /run/kern/card " /proc/mounts | sed 's/^/  card: /'
echo "  journal: journalctl -b -u kern-boot -u kern -u acvs (in RAM) shows the decision"
# R10: field 7 of the block stat is sectors written since boot; compare before and after a session.
echo "  mmcblk0 sectors written since boot: $(awk '{ print $7 }' /sys/block/mmcblk0/stat 2> /dev/null)"

echo "== verdict"
if [ $present = 0 ]; then
	echo "NOT INSTALLED"
	[ -z "$(show acvs DropInPaths)" ] || bad "acvs has drop-ins although nothing is installed"
elif [ $present = $total ] && [ "$kb" = yes ] && [ "$(show kern-boot.service LoadState)" = loaded ] &&
	tail -n 1 "$MANIFEST" | grep -q '^complete'; then
	echo "INSTALLED ($present of $total entries; checksums above)"
elif ! exists "$UNITDIR/kern-boot.service" && ! exists "$DROPIN" && ! exists "$LINK" && [ "${mfw:-}" != "$FW" ]; then
	echo "INERT: /data/kern present, the stub gone with a firmware update [A51]; the Force boots stock"
else
	bad "PARTIAL: $present of $total entries present (README.md, 'If something goes wrong')"
fi
if [ $BAD = 0 ]; then echo "stock path intact; state consistent"; else echo "NOT consistent: see '!!' lines"; fi
exit $BAD
