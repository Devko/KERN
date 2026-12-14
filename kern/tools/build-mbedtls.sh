#!/bin/sh
# Builds Mbed TLS 3.6 LTS (Apache-2.0 OR GPL-2.0-or-later; KERN takes it under Apache-2.0) as one static
# library for kern-fetch, the card updater's download helper (docs/concept/54-online-update.md).
# TLS 1.2 and 1.3 client, X.509 chain and host-name checks, no file system, no sockets, no server.
# Output: build/<target>/mbedtls/{include,lib/libmbedtls.a}.
#
#   sh tools/build-mbedtls.sh desktop       gcc, the host (for the tests and the release tools)
#   sh tools/build-mbedtls.sh force         armhf against the glibc 2.31 sysroot (tools/make-sysroot.sh)
#   MBEDTLS_SRC=~/dl/mbedtls-3.6.8 sh tools/build-mbedtls.sh desktop    use an unpacked source tree
#
# The source is the upstream release tarball from github.com/Mbed-TLS/mbedtls with its SHA-256 pinned
# (recorded 2026-12-14 from the tarball itself: the release has no checksum file). To move to another
# 3.6.x release, change VERSION and SHA256 together after reading the release notes.
# Mbed TLS's own CMake builds programs and tests we do not need, so library/*.c is compiled directly, -Os,
# with a configuration made from the default one (scripts/config.py): client only, nothing that touches a
# file, a socket, a thread or the time of day beyond what kern-fetch asks for.
set -eu

TARGET=${1:-desktop}
VERSION=3.6.8
TARBALL=mbedtls-$VERSION.tar.bz2
SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
URL=https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$VERSION/$TARBALL

HERE=$(cd "$(dirname "$0")" && pwd)
KERN=$(cd "$HERE/.." && pwd)
PREFIX=${PREFIX:-$KERN/build/$TARGET/mbedtls}
WORK=${WORK:-$KERN/build/$TARGET/mbedtls-build}

case $TARGET in
desktop)
	CC=${CC:-cc}
	AR=${AR:-ar}
	CFLAGS="-Os -fPIC"
	;;
force)
	SYSROOT=${SYSROOT:-$KERN/build/force/sysroot}
	CROSS=${CROSS:-arm-linux-gnueabihf-}
	TRIPLE=arm-linux-gnueabihf
	[ -f "$SYSROOT/usr/include/stdio.h" ] || { echo "no sysroot at $SYSROOT: run tools/make-sysroot.sh" >&2; exit 1; }
	command -v "${CROSS}gcc" > /dev/null || { echo "${CROSS}gcc missing (apt install gcc-arm-linux-gnueabihf)" >&2; exit 1; }
	CC=${CROSS}gcc
	AR=${CROSS}ar
	# The same include rule as the Makefile and build-sdl3-force.sh.
	GCC_INC=$("${CROSS}gcc" -print-file-name=include)
	CFLAGS="-nostdinc -isystem $GCC_INC -isystem $SYSROOT/usr/include/$TRIPLE -isystem $SYSROOT/usr/include"
	CFLAGS="$CFLAGS -march=armv7-a -mtune=cortex-a17 -mfpu=neon-vfpv4 -mfloat-abi=hard -mthumb -Os"
	;;
*)
	echo "usage: $0 desktop|force" >&2
	exit 2
	;;
esac

mkdir -p "$WORK"
if [ -z "${MBEDTLS_SRC:-}" ]; then
	tar_path=$WORK/$TARBALL
	if [ ! -f "$tar_path" ] || [ "$(sha256sum "$tar_path" | cut -d' ' -f1)" != "$SHA256" ]; then
		echo "== downloading $URL"
		curl -fsSL --retry 3 -o "$tar_path" "$URL"
	fi
	[ "$(sha256sum "$tar_path" | cut -d' ' -f1)" = "$SHA256" ] || { echo "Mbed TLS tarball checksum mismatch" >&2; exit 1; }
	[ -d "$WORK/src-$VERSION" ] || { mkdir -p "$WORK/src-$VERSION" && tar -xjf "$tar_path" -C "$WORK/src-$VERSION" --strip-components=1; }
	MBEDTLS_SRC=$WORK/src-$VERSION
fi
[ -f "$MBEDTLS_SRC/include/mbedtls/ssl.h" ] || { echo "$MBEDTLS_SRC is not an Mbed TLS tree" >&2; exit 1; }

# The configuration: the default one, trimmed. Client only; no file system (the CA file is read by kern-fetch),
# no sockets (kern-fetch has its own), no threads, no timing module, no session tickets or cache (one
# download, one connection), no self test.
INC=$PREFIX/include
mkdir -p "$INC" "$PREFIX/lib"
CFG=$INC/kern_mbedtls_config.h
cp "$MBEDTLS_SRC/include/mbedtls/mbedtls_config.h" "$CFG"
for opt in MBEDTLS_FS_IO MBEDTLS_NET_C MBEDTLS_TIMING_C MBEDTLS_THREADING_C MBEDTLS_THREADING_PTHREAD \
	MBEDTLS_SSL_SRV_C MBEDTLS_SSL_CACHE_C MBEDTLS_SSL_TICKET_C MBEDTLS_SSL_SESSION_TICKETS \
	MBEDTLS_SELF_TEST MBEDTLS_PSA_ITS_FILE_C MBEDTLS_PSA_CRYPTO_STORAGE_C MBEDTLS_DEBUG_C; do
	python3 "$MBEDTLS_SRC/scripts/config.py" -f "$CFG" unset $opt 2> /dev/null || true
done

OBJ=$WORK/obj
rm -rf "$OBJ"
mkdir -p "$OBJ"
n=0
for f in $(find "$MBEDTLS_SRC/library" -maxdepth 1 -name '*.c' | sort); do
	# shellcheck disable=SC2086
	$CC $CFLAGS -W -Wall -Wno-unused-parameter -std=gnu99 -DMBEDTLS_CONFIG_FILE="\"kern_mbedtls_config.h\"" \
		-I"$INC" -I"$MBEDTLS_SRC/include" -I"$MBEDTLS_SRC/library" -c "$f" -o "$OBJ/$(basename "$f" .c).o"
	n=$((n + 1))
done
rm -f "$PREFIX/lib/libmbedtls.a"
$AR rcs "$PREFIX/lib/libmbedtls.a" "$OBJ"/*.o
cp -r "$MBEDTLS_SRC/include/mbedtls" "$MBEDTLS_SRC/include/psa" "$INC/"
cp "$MBEDTLS_SRC/LICENSE" "$PREFIX/LICENSE"
echo "Mbed TLS $VERSION: $n files into $PREFIX/lib/libmbedtls.a"
