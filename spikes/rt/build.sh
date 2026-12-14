#!/bin/sh
# SPIKE (M2): builds kern-rt for the Force (armhf, static) with Ubuntu's cross GCC, and runs the host self-test
# of its statistics and parsers with the native GCC. In WSL or on Linux:
#   wsl -e sh -c 'cd <repo> && sh spikes/rt/build.sh'
# Outputs: build/kern-rt (device), build/rt-selftest and build/kern-rt-host (host; the latter only for a smoke
# test of the join logic with KERN_RT_NOPRIO=1, its numbers mean nothing). Any compiler warning fails the build.
set -e
cd "$(dirname "$0")"
mkdir -p build
CROSS=${CROSS:-arm-linux-gnueabihf-}
WARN="-Wall -Wextra -Wshadow -Wformat=2 -Werror"
"${CROSS}gcc" -std=c11 -O2 $WARN -static -pthread \
	-march=armv7-a -mtune=cortex-a17 -mfpu=neon-vfpv4 -mfloat-abi=hard \
	-o build/kern-rt rt.c
"${STRIP:-${CROSS}strip}" build/kern-rt
ls -l build/kern-rt
file build/kern-rt 2>/dev/null || true
"${HOSTCC:-gcc}" -std=c11 -O2 $WARN -o build/rt-selftest selftest.c
"${HOSTCC:-gcc}" -std=c11 -O2 $WARN -pthread -o build/kern-rt-host rt.c
./build/rt-selftest
