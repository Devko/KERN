#!/bin/sh
# Builds the showcase song generator against the desktop engine library (make in kern/ first).
#   tools/showcase/build.sh && build/desktop-gcc/nocturne OUTDIR [--excerpt | --stems | --no-render]
set -eu
KERN=$(cd "$(dirname "$0")/../.." && pwd)
BUILD=${BUILD:-$KERN/build/desktop-gcc}
SDL3_PREFIX=${SDL3_PREFIX:-$HOME/ws/deps/sdl3-desktop}
make -C "$KERN" -s "$BUILD/libkern-engine.a"
g++ -std=c++20 -O2 -I"$KERN" $(for d in "$KERN"/third_party/*/include; do printf -- "-I%s " "$d"; done)-DKERN_TARGET_DESKTOP=1 -DKERN_ENGINE=1 "$KERN/tools/showcase/nocturne.cpp" \
    "$BUILD/libkern-engine.a" -L"$SDL3_PREFIX/lib" -Wl,-rpath,"$SDL3_PREFIX/lib" -lSDL3 -pthread -lm -lrt \
    -o "$BUILD/nocturne"
echo "built $BUILD/nocturne"
