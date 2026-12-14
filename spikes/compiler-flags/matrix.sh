#!/bin/sh
# Builds kern-bench for each configuration: NAME TOOLCHAIN OPT... (one per line in $1, '#' comments).
# OUT/<NAME>/kern-bench. Env: KERN (kern/ dir), SYSROOT, OUT.
set -u
KERN=${KERN:?}; SYSROOT=${SYSROOT:?}; OUT=${OUT:?}; SPIKE=$(cd "$(dirname "$0")" && pwd)
grep -v '^#' "$1" | grep -v '^[[:space:]]*$' | while read -r name tc opt; do
  b=$OUT/$name; mkdir -p "$b"
  case $tc in
    gcc13) tcargs="TOOLCHAIN=gcc" ;;
    gcc14) tcargs="TOOLCHAIN=gcc CC=arm-linux-gnueabihf-gcc-14 CXX=arm-linux-gnueabihf-g++-14 GCC_VER=14 GCC_LIBDIR=/usr/lib/gcc-cross/arm-linux-gnueabihf/14" ;;
    clang18) tcargs="TOOLCHAIN=clang CC=clang-18 CXX=clang++-18 TC_INC=-isystem$(clang-18 -print-resource-dir)/include WARN=-Wall" ;;
    clang20) tcargs="TOOLCHAIN=clang CC=clang-20 CXX=clang++-20 TC_INC=-isystem$(clang-20 -print-resource-dir)/include WARN=-Wall" ;;
    *) echo "unknown toolchain $tc"; continue ;;
  esac
  ld=""
  case "$opt" in *-flto*|*-fprofile*) ld="$opt" ;; esac
  # shellcheck disable=SC2086
  if make -s -j4 -C "$KERN" -f Makefile -f "$SPIKE/bench.mk" TARGET=force SYSROOT="$SYSROOT" BUILD="$b" \
       $tcargs AR=${AR:-arm-linux-gnueabihf-gcc-ar} "OPT=$opt" "BENCH_LDFLAGS=$ld" bench > "$b.log" 2>&1; then
    echo "OK   $name"
  else
    echo "FAIL $name ($b.log)"; grep -m3 -i "error" "$b.log"
  fi
done
