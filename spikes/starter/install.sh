#!/bin/sh
# spikes/starter/install.sh: writes KERN's starter (ADR-0007) onto the owner's Force.
#
#   sh install.sh            DRY RUN (default). Checks the device read-only and prints every command it
#                            would run and every file it would write, with size and sha256. Writes nothing.
#   sh install.sh --apply    INVASIVE: writes the stub into the root filesystem and /data/kern (eMMC).
#                            Only with the owner's explicit go-ahead; asks for a typed "yes" (ssh -t).
#   sh install.sh --autorun  The same install for Akai's Developer-mode autorun (../autorun.sh on the card): no
#                            terminal, so there is no typed "yes"; the owner's YES on MPC's screen is the
#                            confirmation. Same checks, same refusals, same writes as --apply.
#
# Runs ON THE FORCE as root under BusyBox ash, from a copy of this folder in /tmp (see README.md).
# Refuses on anything unexpected: untested firmware, acvs not as on 3.10.1, a target that exists,
# too little space. With --apply it writes /data/kern/MANIFEST first (every path, sha256, the state
# before), remounts / read-write only for the three root-filesystem entries, writes them through a
# non-recursive bind mount of / (the root filesystem itself, not an overlay), and remounts /
# read-only again, also on failure (EXIT trap). uninstall.sh removes exactly what MANIFEST lists.
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
APPLY=0
AUTORUN=0
case ${1:-} in
--apply) APPLY=1 ;;
--autorun) APPLY=1; AUTORUN=1 ;;
'') ;;
*) sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac

TESTED_BUILDS="20261106132031"   # /etc/version of MPC OS 3.10.1 on the owner's Force [V:S12 "Identity"]
ROOT_DEV=179:6                   # mmcblk0p6, plain ext4, no device-mapper [V:S12 "Starter hook points"]
UNITDIR=/usr/lib/systemd/system
DROPDIR=$UNITDIR/acvs.service.d
WANTS=$UNITDIR/multi-user.target.wants
DATA=/data/kern
MANIFEST=$DATA/MANIFEST
WORK=/run/kern-install
BIND=$WORK/root
MIN_ROOT_KB=256                  # the stub is about 1 KiB; / had 17 MB free [V:S12 "Storage"]
MIN_DATA_KB=1024

# Source in this folder : area : target. rootfs targets are written under $BIND.
FILES="stub/kern-boot.service:rootfs:$UNITDIR/kern-boot.service
stub/50-kern.conf:rootfs:$DROPDIR/50-kern.conf
data-kern/kern-boot.sh:data:$DATA/kern-boot.sh
data-kern/kern-exit.sh:data:$DATA/kern-exit.sh
data-kern/VERSION:data:$DATA/VERSION"
LINK=$WANTS/kern-boot.service
LINK_TARGET=../kern-boot.service  # relative, like Akai's links in that directory [V:S12]

PROBLEMS=0
refuse() { echo "REFUSE: $*"; PROBLEMS=$((PROBLEMS + 1)); }
ok() { echo "ok:     $*"; }
sha() { sha256sum "$1" 2>/dev/null | cut -d' ' -f1; }
size() { wc -c < "$1" | tr -d ' '; }
mnt_opts() { awk -v m="$1" '$5 == m { o = $6 } END { print o }' /proc/self/mountinfo; }
mnt_dev() { awk -v m="$1" '$5 == m { o = $3 } END { print o }' /proc/self/mountinfo; }
mnt_type() {   # the field after the "-" separator of /proc/self/mountinfo
	awk -v m="$1" '$5 == m { for (i = 7; i < NF; i++) if ($i == "-") { o = $(i + 1); break } } END { print o }' /proc/self/mountinfo
}
show() { systemctl show "$1" -p "$2" --value 2>/dev/null; }
exists() { [ -e "$1" ] || [ -L "$1" ]; }

# --- 1. Read-only checks (dry run and --apply) ------------------------------------------------
echo "== KERN starter install ($([ $APPLY = 1 ] && echo APPLY || echo 'DRY RUN: nothing is written'))"
echo "== checks (read-only)"
[ "$(id -u 2>/dev/null)" = 0 ] && ok "root" || refuse "not root"
for t in sha256sum awk mount umount sync systemctl systemd-run; do
	command -v "$t" > /dev/null 2>&1 || refuse "tool missing: $t"
done
FW=$(cat /etc/version 2>/dev/null)
case " $TESTED_BUILDS " in
*" $FW "*) ok "firmware build $FW is tested (MPC OS 3.10.1)" ;;
*) refuse "firmware build '$FW' is not in the tested list ($TESTED_BUILDS)" ;;
esac
SDV=$(systemctl --version 2>/dev/null | awk 'NR == 1 { print $2 }')
[ "${SDV:-0}" -ge 243 ] 2>/dev/null && ok "systemd $SDV (ExecCondition needs 243)" || refuse "systemd '$SDV' (need 243 or newer)"
[ "$(show acvs LoadState)" = loaded ] && [ "$(show acvs FragmentPath)" = "$UNITDIR/acvs.service" ] &&
	ok "acvs.service loaded from $UNITDIR" || refuse "acvs.service not loaded from $UNITDIR/acvs.service"
[ -z "$(show acvs DropInPaths)" ] && ok "acvs.service has no drop-ins" || refuse "acvs.service already has drop-ins: $(show acvs DropInPaths)"
[ "$(show kern-boot.service LoadState)" = not-found ] && ok "no kern-boot.service known to systemd" ||
	refuse "systemd already knows kern-boot.service ($(show kern-boot.service FragmentPath))"
ROOT_OPTS=$(mnt_opts /)
case $ROOT_OPTS in
ro,* | ro) ROOT_RO=yes; ok "/ is read-only ($ROOT_OPTS)" ;;
*) ROOT_RO=no; refuse "/ is not read-only ($ROOT_OPTS): something else changed it" ;;
esac
[ "$(mnt_dev /)" = "$ROOT_DEV" ] && [ "$(mnt_type /)" = ext4 ] && ok "/ is ext4 on $ROOT_DEV" ||
	refuse "/ is $(mnt_type /) on $(mnt_dev /), expected ext4 on $ROOT_DEV"
case $(mnt_opts /data) in
rw,* | rw) ok "/data is mounted read-write" ;;
*) refuse "/data is not mounted read-write" ;;
esac
[ -x /bin/sh ] && ok "/bin/sh exists (the stub runs it)" || refuse "/bin/sh missing: the stub's ExecStart and ExecCondition need it"
AVR=$(df -Pk / 2>/dev/null | awk 'NR == 2 { print $4 }')
AVD=$(df -Pk /data 2>/dev/null | awk 'NR == 2 { print $4 }')
[ "${AVR:-0}" -ge $MIN_ROOT_KB ] 2>/dev/null && ok "/ has ${AVR} KiB free" || refuse "/ has '${AVR}' KiB free (need $MIN_ROOT_KB)"
[ "${AVD:-0}" -ge $MIN_DATA_KB ] 2>/dev/null && ok "/data has ${AVD} KiB free" || refuse "/data has '${AVD}' KiB free (need $MIN_DATA_KB)"
for p in $(echo "$FILES" | cut -d: -f3) "$LINK" "$DROPDIR" "$DATA" "$WORK"; do
	if exists "$p"; then
		if [ -f "$MANIFEST" ]; then refuse "$p exists: already installed? Run verify.sh, then uninstall.sh"
		else refuse "$p exists and was not written by this script"; fi
	fi
done
[ -e /run/kern-active ] && refuse "KERN is active (/run/kern-active)"
while IFS=: read -r src area dst; do
	[ -f "$HERE/$src" ] || refuse "source missing: $HERE/$src"
done << EOF
$FILES
EOF
AKAI_UNIT_SHA=$(sha "$UNITDIR/acvs.service")
AKAI_LAUNCH_SHA=$(sha /usr/bin/az01-launch-MPC)

# --- 2. The manifest, built in memory ------------------------------------------------------------
NOW=$(date +%Y-%m-%dT%H:%M:%S)
M="kern-starter-manifest 1
date $NOW
firmware ${FW:-unknown}
root-ro-before ${ROOT_RO:-unknown}
root-dev $ROOT_DEV
akai $UNITDIR/acvs.service ${AKAI_UNIT_SHA:--}
akai /usr/bin/az01-launch-MPC ${AKAI_LAUNCH_SHA:--}
dir data $DATA
dir rootfs $DROPDIR"
while IFS=: read -r src area dst; do
	[ -f "$HERE/$src" ] && M="$M
file $area $dst $(sha "$HERE/$src") $(size "$HERE/$src")"
done << EOF
$FILES
EOF
M="$M
link rootfs $LINK $LINK_TARGET"

# --- 3. The plan -----------------------------------------------------------------------------------
echo "== plan"
echo "files (sizes in bytes):"
while IFS=: read -r src area dst; do
	[ -f "$HERE/$src" ] && printf '  %-6s %-58s %5s  sha256 %s\n' "$area" "$dst" "$(size "$HERE/$src")" "$(sha "$HERE/$src")"
done << EOF
$FILES
EOF
printf '  %-6s %-58s %5s  -> %s\n' rootfs "$LINK" symlink "$LINK_TARGET"
printf '  %-6s %-58s %5s  sha256 %s\n' data "$MANIFEST" "$(printf '%s\n' "$M" | wc -c | tr -d ' ')" "$(printf '%s\n' "$M" | sha256sum | cut -d' ' -f1) (+ 'complete' line)"
cat << EOF
commands, in order:
  mkdir $DATA; write $MANIFEST (above, first); copy the three data files; sync
  mount -o remount,rw /
  mkdir -p $BIND; mount --bind / $BIND        (non-recursive: the root filesystem itself)
  ls -l $BIND/etc/systemd/system/multi-user.target.wants/   (A50: the root filesystem's own /etc)
  mkdir $BIND$DROPDIR; copy kern-boot.service and 50-kern.conf; ln -s $LINK_TARGET $BIND$LINK; sync
  umount $BIND; rmdir $BIND $WORK; mount -o remount,ro /   (also from the EXIT trap on failure)
  systemctl daemon-reload
  check: systemctl show kern-boot -p FragmentPath; systemctl show acvs -p DropInPaths;
         multi-user.target wants kern-boot.service; / read-only; sha256 of every file
  append 'complete <date>' to $MANIFEST; sync
manifest:
EOF
printf '%s\n' "$M" | sed 's/^/  | /'

if [ $PROBLEMS -gt 0 ]; then
	echo "== REFUSED: $PROBLEMS problem(s) above. Nothing written."
	exit 1
fi
if [ $APPLY = 0 ]; then
	echo "== dry run complete: all checks pass. Nothing written. --apply writes the above."
	exit 0
fi

# --- 4. Apply ------------------------------------------------------------------------------------------
echo "This writes the KERN starter to the Force's eMMC: the files above in / and /data/kern."
if [ $AUTORUN = 1 ]; then
	echo "Confirmed by the owner's YES on the autorun prompt (no terminal)."
else
	[ -t 0 ] || { echo "--apply needs a terminal for the confirmation (ssh -t). Nothing written."; exit 1; }
	printf 'Type yes to go ahead: '
	answer=
	read -r answer || true
	[ "$answer" = yes ] || { echo "not installed: nothing written"; exit 1; }
fi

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
	[ $rc = 0 ] || echo "== FAILED (exit $rc). What was written is listed in $MANIFEST; run verify.sh, then uninstall.sh."
}
trap cleanup EXIT
trap 'exit 1' INT TERM HUP
run() { echo "+ $*"; "$@" || { echo "failed: $*"; exit 1; }; }
put() {   # source target: copy, mode 644, verify
	run cp "$HERE/$1" "$2"
	run chmod 644 "$2"
	[ "$(sha "$2")" = "$(sha "$HERE/$1")" ] || { echo "checksum mismatch after writing $2"; exit 1; }
}

run mkdir "$DATA"
echo "+ write $MANIFEST"
printf '%s\n' "$M" > "$MANIFEST" || exit 1
while IFS=: read -r src area dst; do [ "$area" = data ] && put "$src" "$dst"; done << EOF
$FILES
EOF
run sync

run mount -o remount,rw /
REMOUNTED=1
run mkdir -p "$BIND"
run mount --bind / "$BIND"
BOUND=1
case $(mnt_opts "$BIND") in rw,* | rw) ;; *) echo "bind mount of / is not writable"; exit 1 ;; esac
for p in "$BIND$DROPDIR" "$BIND$LINK" "$BIND$UNITDIR/kern-boot.service"; do
	exists "$p" && { echo "$p appeared in the root filesystem; stopping"; exit 1; }
done
[ -x "$BIND/bin/sh" ] || { echo "/bin/sh is not in the root filesystem itself"; exit 1; }
echo "A50: the root filesystem's own /etc/systemd/system/multi-user.target.wants:"
ls -l "$BIND/etc/systemd/system/multi-user.target.wants/" 2>&1 | sed 's/^/  /'
run mkdir "$BIND$DROPDIR"
while IFS=: read -r src area dst; do [ "$area" = rootfs ] && put "$src" "$BIND$dst"; done << EOF
$FILES
EOF
run ln -s "$LINK_TARGET" "$BIND$LINK"
run sync
run umount "$BIND"
BOUND=0
run rmdir "$BIND" "$WORK"
run mount -o remount,ro /
REMOUNTED=0
case $(mnt_opts /) in ro,* | ro) echo "/ is read-only again" ;; *) echo "/ did not return to read-only"; exit 1 ;; esac

run systemctl daemon-reload
fail=0
[ "$(show kern-boot.service FragmentPath)" = "$UNITDIR/kern-boot.service" ] || { echo "kern-boot.service not loaded"; fail=1; }
case " $(show acvs DropInPaths) " in *" $DROPDIR/50-kern.conf "*) ;; *) echo "acvs does not list 50-kern.conf"; fail=1 ;; esac
case " $(show multi-user.target Wants) " in *" kern-boot.service "*) ;; *) echo "multi-user.target does not want kern-boot.service"; fail=1 ;; esac
while IFS=: read -r src area dst; do
	[ "$(sha "$dst")" = "$(sha "$HERE/$src")" ] || { echo "checksum differs: $dst"; fail=1; }
done << EOF
$FILES
EOF
[ "$(ls -l "$LINK" 2>/dev/null | sed 's/.* -> //')" = "$LINK_TARGET" ] || { echo "symlink differs: $LINK"; fail=1; }
[ $fail = 0 ] || exit 1
echo "complete $(date +%Y-%m-%dT%H:%M:%S)" >> "$MANIFEST"
run sync
echo "== installed. Next boot: with the KERN card KERN, without it MPC. Nothing was started now."
