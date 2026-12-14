#!/bin/sh
# SPIKE (M1): builds kern-drm for the Force (armhf) with Ubuntu's cross GCC, in WSL or on Linux:
#   sh spikes/drm/build.sh
# Dynamic, against the glibc 2.31 sysroot of kern/ (kern/tools/make-sysroot.sh), so it runs on the
# Force's glibc 2.39 and can dlopen the device's own glibc-linked Mesa; a static binary cannot.
# Links libc and libdl only: libgbm, libEGL and libGLESv2 are dlopen'ed, DRM goes through ioctls with
# libdrm's copy of the kernel headers from the sysroot (headers only, no libdrm). The include and
# library directories are spelled out as in kern/Makefile's force block, because Ubuntu's cross GCC
# searches its own glibc 2.39 before --sysroot.
set -e
cd "$(dirname "$0")"
SYSROOT=${SYSROOT:-$(cd ../../kern/build/force/sysroot 2>/dev/null && pwd)}
[ -f "$SYSROOT/usr/include/stdio.h" ] || { echo "no sysroot at '$SYSROOT': run kern/tools/make-sysroot.sh"; exit 1; }
CROSS=${CROSS:-arm-linux-gnueabihf-}
T=arm-linux-gnueabihf
GCC_LIBDIR=$(dirname "$(${CROSS}gcc -print-libgcc-file-name)")
mkdir -p build
${CROSS}gcc -std=c11 -O2 -g -Wall -Wextra -D_FILE_OFFSET_BITS=64 \
	--sysroot="$SYSROOT" -nostdinc -isystem "$GCC_LIBDIR/include" \
	-isystem "$SYSROOT/usr/include/$T" -isystem "$SYSROOT/usr/include" -isystem "$SYSROOT/usr/include/libdrm" \
	-march=armv7-a -mtune=cortex-a17 -mfpu=neon-vfpv4 -mfloat-abi=hard -mthumb \
	-B"$SYSROOT/usr/lib/$T/" -L"$SYSROOT/lib/$T" -L"$SYSROOT/usr/lib/$T" \
	-Wl,-rpath-link,"$SYSROOT/lib/$T:$SYSROOT/usr/lib/$T" -Wl,--as-needed -static-libgcc \
	-o build/kern-drm drm.c -ldl
${STRIP:-${CROSS}strip} -o build/kern-drm.stripped build/kern-drm
mv build/kern-drm.stripped build/kern-drm
ls -l build/kern-drm
echo "NEEDED:"; ${CROSS}readelf -d build/kern-drm | grep NEEDED
max=$(${CROSS}objdump -T build/kern-drm | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' | sort -t. -k1,1n -k2,2n -u | tail -n 1)
echo "newest GLIBC symbol version: $max"
newest=$(printf '%s\n2.31\n' "$max" | sort -t. -k1,1n -k2,2n | tail -n 1)
[ "$newest" = "2.31" ] || { echo "FAIL: needs GLIBC_$max > 2.31"; exit 1; }
if ${CROSS}readelf -d build/kern-drm | grep NEEDED | grep -v -E '\[(libc\.so\.6|libdl\.so\.2|ld-linux-armhf\.so\.3)\]'; then
	echo "FAIL: unexpected NEEDED"; exit 1
fi
echo "OK"
