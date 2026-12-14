#!/bin/sh
# spikes/starter/uninstall.sh: removes exactly what /data/kern/MANIFEST lists (ADR-0007, point 10).
#
#   sh uninstall.sh            DRY RUN (default): checks read-only, prints every command and removal
#   sh uninstall.sh --apply    INVASIVE: deletes the stub from the root filesystem and /data/kern
#                              (eMMC). Only with the owner's explicit go-ahead; asks for a typed "yes".
#
# Runs ON THE FORCE as root (BusyBox ash), in MPC mode (refuses while KERN is active). Every entry is
# checked before anything is removed: a file whose sha256 differs from the manifest, a symlink with
# another target or an unknown file in a directory makes it refuse, because then it is not ours.
# Order: /data/kern/kern-boot.sh first (the stub is inert from then on: its ConditionPathExists
# fails), then the root-filesystem entries through a bind mount of / with one read-write remount,
# then the rest of /data/kern. A failure part-way leaves the Force booting stock, and MANIFEST in place
# for a second run. Ends with the same read-only checks verify.sh makes.
set -u

APPLY=0
case ${1:-} in
--apply) APPLY=1 ;;
'') ;;
*) sed -n '2,6p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac

DATA=/data/kern
MANIFEST=$DATA/MANIFEST
WORK=/run/kern-uninstall
BIND=$WORK/root
COPY=/tmp/kern-starter-manifest.$$

PROBLEMS=0
refuse() { echo "REFUSE: $*"; PROBLEMS=$((PROBLEMS + 1)); }
ok() { echo "ok:     $*"; }
sha() { sha256sum "$1" 2>/dev/null | cut -d' ' -f1; }
mnt_opts() { awk -v m="$1" '$5 == m { o = $6 } END { print o }' /proc/self/mountinfo; }
show() { systemctl show "$1" -p "$2" --value 2>/dev/null; }
exists() { [ -e "$1" ] || [ -L "$1" ]; }
linkto() { ls -l "$1" 2>/dev/null | sed 's/.* -> //'; }

echo "== KERN starter uninstall ($([ $APPLY = 1 ] && echo APPLY || echo 'DRY RUN: nothing is removed'))"
echo "== checks (read-only)"
[ "$(id -u 2>/dev/null)" = 0 ] && ok "root" || refuse "not root"
[ -e /run/kern-active ] && refuse "KERN is active: switch to MPC first (or boot without the card)"
if [ ! -f "$MANIFEST" ]; then
	found=
	for p in /usr/lib/systemd/system/kern-boot.service /usr/lib/systemd/system/acvs.service.d \
		/usr/lib/systemd/system/multi-user.target.wants/kern-boot.service "$DATA"; do
		exists "$p" && found="$found $p"
	done
	if [ -z "$found" ]; then echo "== not installed: nothing to remove"; exit 0; fi
	echo "REFUSE: no $MANIFEST, but present:$found"
	echo "        Not written by this script, or the manifest is lost: see README.md, 'Undo it'."
	exit 1
fi
head -n 1 "$MANIFEST" | grep -qx 'kern-starter-manifest 1' && ok "manifest $MANIFEST" || refuse "unknown manifest format"
[ "$(tail -n 1 "$MANIFEST" | cut -d' ' -f1)" = complete ] && ok "install was complete" ||
	echo "note:   install did not complete; removing whatever of it is there"
FW=$(cat /etc/version 2>/dev/null)
MFW=$(awk '$1 == "firmware" { print $2 }' "$MANIFEST")
[ "$FW" = "$MFW" ] && ok "firmware build $FW as at install" ||
	echo "note:   firmware build $FW, installed on $MFW: an update probably replaced / and the stub with it [A51]"

# Check every entry; collect what is present.
ROOT_PRESENT=0
while read -r kind area path a b; do
	case $kind in file | link | dir) ;; *) continue ;; esac
	if ! exists "$path"; then echo "gone:   $path"; continue; fi
	case $kind in
	file) [ "$(sha "$path")" = "$a" ] && ok "$path matches the manifest" || refuse "$path differs from the manifest (sha256 $(sha "$path"))" ;;
	link) [ -L "$path" ] && [ "$(linkto "$path")" = "$a" ] && ok "$path -> $a" || refuse "$path is not the symlink -> $a" ;;
	dir)
		for f in "$path"/* "$path"/.[!.]*; do
			exists "$f" || continue
			grep -q " $f " "$MANIFEST" || [ "$f" = "$MANIFEST" ] || refuse "$f in $path is not in the manifest"
		done
		ok "$path holds only listed files" ;;
	esac
	[ "$area" = rootfs ] && ROOT_PRESENT=1
done < "$MANIFEST"
case $(mnt_opts /) in ro,* | ro) ok "/ is read-only" ;; *) refuse "/ is read-write ($(mnt_opts /)): reboot first" ;; esac
exists "$WORK" && refuse "$WORK exists (another run?)"

echo "== plan"
cat << EOF
  cp $MANIFEST $COPY                    (a copy in RAM, printed below)
  rm $DATA/kern-boot.sh                 (the stub is inert from here)
EOF
if [ $ROOT_PRESENT = 1 ]; then
	cat << EOF
  mount -o remount,rw /; mkdir -p $BIND; mount --bind / $BIND
  rm the root-filesystem symlink and files below through $BIND; rmdir the directory; sync
  umount $BIND; rmdir $BIND $WORK; mount -o remount,ro /   (also from the EXIT trap on failure)
  systemctl daemon-reload; check kern-boot.service not-found, acvs without 50-kern.conf
EOF
else
	echo "  (no root-filesystem entry present: no remount)"
fi
cat << EOF
  rm the remaining $DATA files below, then $MANIFEST; rmdir $DATA; sync
  checks: nothing listed remains; / read-only; acvs.service and az01-launch-MPC as at install
entries:
EOF
grep -E '^(file|link|dir) ' "$MANIFEST" | sed 's/^/  | /'

if [ $PROBLEMS -gt 0 ]; then echo "== REFUSED: $PROBLEMS problem(s) above. Nothing removed."; exit 1; fi
if [ $APPLY = 0 ]; then echo "== dry run complete. Nothing removed. --apply removes the above."; exit 0; fi

[ -t 0 ] || { echo "--apply needs a terminal for the confirmation (ssh -t). Nothing removed."; exit 1; }
echo "This deletes the KERN starter from the Force's eMMC (root filesystem and /data/kern)."
printf 'Type yes to go ahead: '
answer=
read -r answer || true
[ "$answer" = yes ] || { echo "nothing removed"; exit 1; }

REMOUNTED=0
BOUND=0
cleanup() {
	rc=$?
	if [ $BOUND = 1 ]; then umount "$BIND" && BOUND=0; fi
	[ $BOUND = 0 ] && rmdir "$BIND" "$WORK" 2> /dev/null
	if [ $REMOUNTED = 1 ]; then
		sync
		if mount -o remount,ro /; then echo "/ is read-only again"
		else echo "WARNING: / is still read-write ($(mnt_opts /)). A reboot mounts it read-only (README.md, 'If something goes wrong')."; fi
	fi
	[ $rc = 0 ] || echo "== FAILED (exit $rc). Manifest copy: $COPY. Run verify.sh; README.md, 'Undo it'."
}
trap cleanup EXIT
trap 'exit 1' INT TERM HUP
run() { echo "+ $*"; "$@" || { echo "failed: $*"; exit 1; }; }
# rm_entries area prefix: links and files of that area, then its directories
rm_entries() {
	grep -E "^(link|file) $1 " "$COPY" | while read -r kind area path rest; do
		[ "$path" = "$MANIFEST" ] && continue
		if exists "$2$path"; then run rm "$2$path"; fi
	done || exit 1
	grep -E "^dir $1 " "$COPY" | while read -r kind area path; do
		if [ -d "$2$path" ]; then
			if [ "$path" = "$DATA" ] && exists "$MANIFEST"; then continue; fi
			run rmdir "$2$path"
		fi
	done || exit 1
}

run cp "$MANIFEST" "$COPY"
sed 's/^/  | /' "$COPY"
exists "$DATA/kern-boot.sh" && run rm "$DATA/kern-boot.sh"
run sync

if [ $ROOT_PRESENT = 1 ]; then
	run mount -o remount,rw /
	REMOUNTED=1
	run mkdir -p "$BIND"
	run mount --bind / "$BIND"
	BOUND=1
	case $(mnt_opts "$BIND") in rw,* | rw) ;; *) echo "bind mount of / is not writable"; exit 1 ;; esac
	rm_entries rootfs "$BIND"
	run sync
	run umount "$BIND"
	BOUND=0
	run rmdir "$BIND" "$WORK"
	run mount -o remount,ro /
	REMOUNTED=0
	run systemctl daemon-reload
fi

rm_entries data ""
run rm "$MANIFEST"
if [ -d "$DATA" ]; then rmdir "$DATA" 2> /dev/null && echo "+ rmdir $DATA" || echo "note: $DATA not empty; left: $(ls -A "$DATA" | tr '\n' ' ')"; fi
run sync

echo "== result"
fail=0
while read -r kind area path rest; do
	case $kind in file | link | dir) exists "$path" && { echo "still present: $path"; fail=1; } ;; esac
done < "$COPY"
[ "$(show kern-boot.service LoadState)" = not-found ] && ok "systemd knows no kern-boot.service" || { echo "kern-boot.service still loaded"; fail=1; }
case " $(show acvs DropInPaths) " in *50-kern.conf*) echo "acvs still lists 50-kern.conf"; fail=1 ;; *) ok "acvs without KERN's drop-in" ;; esac
case $(mnt_opts /) in ro,* | ro) ok "/ is read-only" ;; *) echo "/ is read-write"; fail=1 ;; esac
while read -r kind path want; do
	[ "$kind" = akai ] || continue
	[ "$(sha "$path")" = "$want" ] && ok "$path unchanged since install" || { echo "$path differs from install time"; fail=1; }
done < "$COPY"
[ $fail = 0 ] || exit 1
rm -f "$COPY"
echo "== removed. The Force boots stock; the KERN card is ignored."
