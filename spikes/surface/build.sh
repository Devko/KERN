#!/bin/sh
# SPIKE (M1): builds kern-surf for the Force (armhf, static, no libasound) with Ubuntu's cross GCC, in WSL or
# on Linux: sh spikes/surface/build.sh
set -e
cd "$(dirname "$0")"
mkdir -p build
"${CC:-arm-linux-gnueabihf-gcc}" -std=c11 -O2 -Wall -Wextra -static -o build/kern-surf surf.c
"${STRIP:-arm-linux-gnueabihf-strip}" build/kern-surf
ls -l build/kern-surf
