#!/bin/sh
# Builds SDL3 3.4.22 for the desktop (Linux x86-64, WSL2 with WSLg) into ~/ws/deps/sdl3-desktop, the
# Makefile's default SDL3_PREFIX. Video: X11 and Wayland (WSLg offers both); audio: PulseAudio and
# PipeWire (WSLg's audio server is PulseAudio), ALSA as a fallback.
#
#   sh tools/build-sdl3-desktop.sh
#   PREFIX=/opt/sdl3 sh tools/build-sdl3-desktop.sh       then: make SDL3_PREFIX=/opt/sdl3
#
# Needs the packages listed in tools/README.md ("Desktop in WSL2").
set -eu

VERSION=3.4.22
SHA256=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427   # see build-sdl3-force.sh
URL=https://github.com/libsdl-org/SDL/releases/download/release-$VERSION/SDL3-$VERSION.tar.gz

HERE=$(cd "$(dirname "$0")" && pwd)
KERN=$(cd "$HERE/.." && pwd)
PREFIX=${PREFIX:-$HOME/ws/deps/sdl3-desktop}
WORK=${WORK:-$KERN/build/desktop-sdl3}

command -v cmake > /dev/null || { echo "cmake missing (sudo apt install cmake)" >&2; exit 1; }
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

GEN=
command -v ninja > /dev/null && GEN="-G Ninja"
# shellcheck disable=SC2086
cmake -S "$SDL3_SRC" -B "$WORK/build" $GEN -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
	-DCMAKE_INSTALL_LIBDIR=lib -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
	> "$WORK/cmake.log" 2>&1 || { tail -n 40 "$WORK/cmake.log"; exit 1; }
grep -E "Video drivers|Audio drivers" "$WORK/cmake.log" || true
cmake --build "$WORK/build" -j "${JOBS:-4}" > "$WORK/build.log" 2>&1 || { tail -n 40 "$WORK/build.log"; exit 1; }
cmake --install "$WORK/build" > /dev/null
echo "== SDL3 $VERSION installed in $PREFIX"
