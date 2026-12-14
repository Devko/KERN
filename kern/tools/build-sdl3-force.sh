#!/bin/sh
# Builds SDL3 for the Force (armhf) against the glibc 2.31 sysroot: KMSDRM video with GLES 2 through
# the device's libdrm/libgbm/libEGL/libGLESv2, evdev input; no audio (the engine owns ADA2 through
# its own ALSA backend), no X11, Wayland, Vulkan, joystick or udev. libdrm and libgbm are loaded at
# run time (SDL_KMSDRM_SHARED): the sysroot's libdrm 2.4.10x lacks optional symbols that the
# device's newer one has, and SDL uses them when present. Output: build/force/sdl3
# (include/, lib/libSDL3.so.0), which `make TARGET=force` links against and `make dist` copies to
# the card under its soname.
#
#   sh tools/make-sysroot.sh            first (build/force/sysroot)
#   sh tools/build-sdl3-force.sh        downloads SDL3 3.4.22 (checksum pinned) unless SDL3_SRC is set
#   SDL3_SRC=~/ws/deps/SDL3-src sh tools/build-sdl3-force.sh
#
# Needs: cmake, ninja or make, arm-linux-gnueabihf-gcc, pkg-config, curl.
set -eu

VERSION=3.4.22
# SHA256 of SDL3-3.4.22.tar.gz from the GitHub release, recorded 2026-12-12 (its contents matched
# an independent checkout of the release tag file for file).
SHA256=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
URL=https://github.com/libsdl-org/SDL/releases/download/release-$VERSION/SDL3-$VERSION.tar.gz

HERE=$(cd "$(dirname "$0")" && pwd)
KERN=$(cd "$HERE/.." && pwd)
SYSROOT=${SYSROOT:-$KERN/build/force/sysroot}
PREFIX=${PREFIX:-$KERN/build/force/sdl3}
WORK=${WORK:-$KERN/build/force/sdl3-build}
CROSS=${CROSS:-arm-linux-gnueabihf-}
TRIPLE=arm-linux-gnueabihf

[ -f "$SYSROOT/usr/include/stdio.h" ] || { echo "no sysroot at $SYSROOT: run tools/make-sysroot.sh" >&2; exit 1; }
command -v cmake > /dev/null || { echo "cmake missing (apt install cmake)" >&2; exit 1; }
command -v "${CROSS}gcc" > /dev/null || { echo "${CROSS}gcc missing (apt install g++-arm-linux-gnueabihf)" >&2; exit 1; }

mkdir -p "$WORK"
if [ -z "${SDL3_SRC:-}" ]; then
	tgz=$WORK/SDL3-$VERSION.tar.gz
	if [ ! -f "$tgz" ] || [ "$(sha256sum "$tgz" | cut -d' ' -f1)" != "$SHA256" ]; then
		echo "== downloading $URL"
		curl -fsSL --retry 3 -o "$tgz" "$URL"
	fi
	[ "$(sha256sum "$tgz" | cut -d' ' -f1)" = "$SHA256" ] || { echo "SDL3 tarball checksum mismatch" >&2; exit 1; }
	[ -d "$WORK/SDL3-$VERSION" ] || tar -xzf "$tgz" -C "$WORK"
	SDL3_SRC=$WORK/SDL3-$VERSION
fi
grep -q "SDL_MICRO_VERSION *22" "$SDL3_SRC/include/SDL3/SDL_version.h" || echo "WARNING: $SDL3_SRC is not SDL $VERSION"

# Same rule as the Makefile: Ubuntu's cross GCC would search its own glibc 2.39 first, so the include
# and library dirs are spelled out.
GCC_INC=$("${CROSS}gcc" -print-file-name=include)
CFLAGS="-nostdinc -isystem $GCC_INC -isystem $SYSROOT/usr/include/$TRIPLE -isystem $SYSROOT/usr/include"
CFLAGS="$CFLAGS -march=armv7-a -mtune=cortex-a17 -mfpu=neon-vfpv4 -mfloat-abi=hard -mthumb -O2"
LDFLAGS="-B$SYSROOT/usr/lib/$TRIPLE/ -L$SYSROOT/lib/$TRIPLE -L$SYSROOT/usr/lib/$TRIPLE"
LDFLAGS="$LDFLAGS -Wl,-rpath-link,$SYSROOT/lib/$TRIPLE:$SYSROOT/usr/lib/$TRIPLE -static-libgcc"

TC=$WORK/toolchain.cmake
cat > "$TC" << EOF
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_SYSROOT $SYSROOT)
set(CMAKE_C_COMPILER ${CROSS}gcc)
set(CMAKE_CXX_COMPILER ${CROSS}g++)
set(CMAKE_C_FLAGS_INIT "$CFLAGS")
set(CMAKE_EXE_LINKER_FLAGS_INIT "$LDFLAGS")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "$LDFLAGS")
set(CMAKE_FIND_ROOT_PATH $SYSROOT)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
EOF

export PKG_CONFIG_SYSROOT_DIR="$SYSROOT"
export PKG_CONFIG_LIBDIR="$SYSROOT/usr/lib/$TRIPLE/pkgconfig:$SYSROOT/usr/share/pkgconfig"
export PKG_CONFIG_PATH=

GEN=
command -v ninja > /dev/null && GEN="-G Ninja"
rm -rf "$WORK/build"
# shellcheck disable=SC2086
cmake -S "$SDL3_SRC" -B "$WORK/build" $GEN -DCMAKE_TOOLCHAIN_FILE="$TC" -DCMAKE_BUILD_TYPE=Release \
	-DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_INSTALL_LIBDIR=lib \
	-DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
	-DSDL_AUDIO=OFF -DSDL_CAMERA=OFF -DSDL_JOYSTICK=OFF -DSDL_HAPTIC=OFF -DSDL_HIDAPI=OFF -DSDL_SENSOR=OFF \
	-DSDL_POWER=OFF -DSDL_DIALOG=OFF -DSDL_TRAY=OFF -DSDL_GPU=OFF \
	-DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_VULKAN=OFF -DSDL_RENDER_VULKAN=OFF -DSDL_OPENGL=OFF \
	-DSDL_OPENGLES=ON -DSDL_KMSDRM=ON -DSDL_KMSDRM_SHARED=ON -DSDL_OFFSCREEN=ON -DSDL_DUMMYVIDEO=ON \
	-DSDL_LIBUDEV=OFF -DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_FCITX=OFF -DSDL_LIBURING=OFF \
	-DSDL_PIPEWIRE=OFF -DSDL_PULSEAUDIO=OFF -DSDL_ALSA=OFF -DSDL_JACK=OFF -DSDL_SNDIO=OFF \
	-DSDL_DEPS_SHARED=ON -DSDL_UNIX_CONSOLE_BUILD=ON > "$WORK/cmake.log" 2>&1 || { tail -n 40 "$WORK/cmake.log"; exit 1; }
grep -E "KMSDRM|OPENGLES|Video drivers|Input drivers|AUDIO" "$WORK/cmake.log" | head -n 12 || true
cmake --build "$WORK/build" -j "${JOBS:-2}" > "$WORK/build.log" 2>&1 || { tail -n 40 "$WORK/build.log"; exit 1; }
rm -rf "$PREFIX"
cmake --install "$WORK/build" > /dev/null

lib=$PREFIX/lib/libSDL3.so.0
"${CROSS}readelf" -d "$lib" | sed -n 's/.*Shared library: \[\(.*\)\]/   NEEDED \1/p'
newest=$("${CROSS}readelf" -V "$lib" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -n 1)
echo "== SDL3 $VERSION for the Force in $PREFIX (newest glibc symbol: $newest)"
