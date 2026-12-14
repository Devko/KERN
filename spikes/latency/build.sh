#!/bin/sh
# SPIKE (M2): builds kern-lat for the Force (armhf, static, no libasound) with Ubuntu's cross GCC, then builds and
# runs the host self-test of the delay estimator with the native gcc. In WSL or on Linux:
#   sh spikes/latency/build.sh
set -e
cd "$(dirname "$0")"
mkdir -p build
"${CC:-arm-linux-gnueabihf-gcc}" -std=c11 -O2 -Wall -Wextra -static -pthread -o build/kern-lat lat.c -lm
"${STRIP:-arm-linux-gnueabihf-strip}" build/kern-lat
ls -l build/kern-lat
"${HOSTCC:-gcc}" -std=c11 -O2 -Wall -Wextra -DLAT_TEST -o build/kern-lat-test lat.c -lm
./build/kern-lat-test
