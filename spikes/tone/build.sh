#!/bin/sh
# SPIKE (M0b): builds kern-tone for the Force (armhf, static, no libasound) with Ubuntu's cross GCC, in WSL or
# on Linux: sh spikes/tone/build.sh
set -e
cd "$(dirname "$0")"
mkdir -p build
"${CC:-arm-linux-gnueabihf-gcc}" -std=c11 -O2 -Wall -Wextra -static -o build/kern-tone tone.c -lm
"${STRIP:-arm-linux-gnueabihf-strip}" build/kern-tone
ls -l build/kern-tone
