#!/bin/sh
# Builds the armhf sysroot for `make TARGET=force` (05 §2): glibc 2.31-era headers and libraries, so
# the binaries run on any Force firmware with glibc >= 2.31 (MPC OS 3.10.1 has 2.39).
#
#   sh tools/make-sysroot.sh                  Debian bullseye (the documented choice, glibc 2.31)
#   sh tools/make-sysroot.sh focal            Ubuntu 20.04 ports (also glibc 2.31; used where
#                                             deb.debian.org is unreachable)
#   OUT=/path sh tools/make-sysroot.sh        default: kern/build/force/sysroot
#
# No root, no debootstrap, no qemu: it downloads the package index, checks it against the signed
# Release file (gpgv, when the distribution's keyring is installed), downloads each .deb, checks its
# SHA256 from the index, and unpacks it with dpkg-deb -x. Absolute symlinks are made relative so the
# tree works wherever it lies. Only libraries KERN links against (and what their NEEDED entries pull
# in at link time) are included: the list below.
set -eu

DIST=${1:-bullseye}
HERE=$(cd "$(dirname "$0")" && pwd)
KERN=$(cd "$HERE/.." && pwd)
OUT=${OUT:-$KERN/build/force/sysroot}
CACHE=${CACHE:-$KERN/build/force/debs-$DIST}

case $DIST in
bullseye)
	MIRROR=${MIRROR:-https://deb.debian.org/debian}
	SUITE=bullseye; COMPONENT=main
	KEYRING=/usr/share/keyrings/debian-archive-keyring.gpg
	PKGS="libc6 libc6-dev linux-libc-dev libgcc-s1 libasound2 libasound2-dev libdrm2 libdrm-dev
	      libgbm1 libgbm-dev libegl1 libegl-dev libgles2 libgles-dev libgl-dev libglvnd0 libwayland-server0
	      libexpat1 libffi7"
	;;
focal)
	MIRROR=${MIRROR:-https://ports.ubuntu.com/ubuntu-ports}
	SUITE=focal; COMPONENT=main
	KEYRING=/usr/share/keyrings/ubuntu-archive-keyring.gpg
	PKGS="libc6 libc6-dev linux-libc-dev libgcc-s1 libcrypt1 libcrypt-dev libasound2 libasound2-dev
	      libdrm2 libdrm-dev libgbm1 libgbm-dev libegl1 libegl-dev libgles2 libgles-dev libgl-dev libglvnd0
	      libwayland-server0 libexpat1 libffi7"
	;;
*) echo "usage: $0 [bullseye|focal]" >&2; exit 2 ;;
esac

need() { command -v "$1" > /dev/null || { echo "missing tool: $1 ($2)" >&2; exit 1; }; }
need curl "apt install curl"
need dpkg-deb "apt install dpkg"
need xz "apt install xz-utils"
need sha256sum coreutils

mkdir -p "$CACHE"
fetch() { curl -fsSL --retry 3 -o "$2" "$1"; }

echo "== $DIST from $MIRROR"
fetch "$MIRROR/dists/$SUITE/InRelease" "$CACHE/InRelease"
if command -v gpgv > /dev/null && [ -f "$KEYRING" ]; then
	gpgv --keyring "$KEYRING" "$CACHE/InRelease" 2> "$CACHE/gpgv.log" || { cat "$CACHE/gpgv.log"; echo "InRelease signature check failed" >&2; exit 1; }
	echo "   InRelease signature ok ($KEYRING)"
else
	echo "   WARNING: $KEYRING or gpgv not installed: Release signature not checked (package hashes still are)"
fi
IDX=$COMPONENT/binary-armhf/Packages.xz
fetch "$MIRROR/dists/$SUITE/$IDX" "$CACHE/Packages.xz"
want=$(awk -v f="$IDX" '/^SHA256:/{s=1;next} /^[A-Za-z]/{s=0} s && $3==f {print $1}' "$CACHE/InRelease")
got=$(sha256sum "$CACHE/Packages.xz" | cut -d' ' -f1)
[ -n "$want" ] && [ "$want" = "$got" ] || { echo "Packages.xz hash mismatch ($got vs '$want')" >&2; exit 1; }
xz -dc "$CACHE/Packages.xz" > "$CACHE/Packages"

rm -rf "$OUT"
mkdir -p "$OUT"
for p in $PKGS; do
	line=$(awk -v p="$p" '
		/^Package: /{ok=($2==p)} ok && /^Version: /{v=$2} ok && /^Filename: /{f=$2} ok && /^SHA256: /{s=$2}
		/^$/{ if (ok && f) { print f, s, v; exit } ok=0 }' "$CACHE/Packages")
	[ -n "$line" ] || { echo "package $p not in $DIST armhf" >&2; exit 1; }
	set -- $line
	deb=$CACHE/$(basename "$1")
	if [ ! -f "$deb" ] || [ "$(sha256sum "$deb" | cut -d' ' -f1)" != "$2" ]; then
		fetch "$MIRROR/$1" "$deb"
		[ "$(sha256sum "$deb" | cut -d' ' -f1)" = "$2" ] || { echo "$p: SHA256 mismatch" >&2; exit 1; }
	fi
	dpkg-deb -x "$deb" "$OUT" 2> /dev/null || dpkg-deb -x "$deb" "$OUT"
	# Absolute symlinks (libm.so -> /lib/arm-linux-gnueabihf/libm.so.6) would point into the host,
	# and some tar setups refuse to create them. Recreate each from the package listing as a
	# relative link inside the sysroot.
	dpkg-deb -c "$deb" | awk '$1 ~ /^l/ && $8 ~ /^\// {print $6, $8}' | while read -r path target; do
		path=${path#.}
		rel=$(realpath -m --relative-to="$(dirname "$OUT$path")" "$OUT$target")
		rm -f "$OUT$path"; ln -s "$rel" "$OUT$path"
	done
	printf '   %-22s %s\n' "$p" "$3"
done

# Merged /usr (focal) keeps libraries in /usr/lib only; bullseye has both /lib and /usr/lib.
# glibc's linker scripts (libc.so, libm.so) name /lib/... and /usr/lib/... paths that ld resolves
# inside the sysroot, so both must exist.
if [ ! -e "$OUT/lib/arm-linux-gnueabihf" ] && [ -d "$OUT/usr/lib/arm-linux-gnueabihf" ]; then
	mkdir -p "$OUT/lib"; ln -s ../usr/lib/arm-linux-gnueabihf "$OUT/lib/arm-linux-gnueabihf"
fi

glibc=$(ls "$OUT"/lib/arm-linux-gnueabihf/libc-*.so 2>/dev/null | sed 's/.*libc-\(.*\)\.so/\1/' | head -n 1)
echo "$DIST $(date -u +%Y-%m-%d) glibc ${glibc:-?}" > "$OUT/SYSROOT-INFO"
echo "== sysroot ready: $OUT (glibc ${glibc:-?})"
