#!/bin/sh
# KERN compiler-flag bench on the Force (spikes/compiler-flags). Read-only for the device: it writes
# only to the directory it runs from (put it in /tmp), stops nothing, and leaves MPC (or KERN)
# running. Each build renders the same DSP; rounds interleave the builds so drift (MPC's own load,
# temperature) hits all of them alike. Pinned to CPU 3. Takes about 10 minutes.
#   cd /tmp/kern-flagbench && sh run.sh > result.txt 2>&1
cd "$(dirname "$0")" || exit 1
ROUNDS=${ROUNDS:-5}
echo "# kern-flagbench $(date -u +%FT%TZ) $(uname -r) $(nproc) cpus"
grep -m1 -i "hardware\|model name" /proc/cpuinfo
for f in /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq \
         /sys/devices/system/cpu/cpu3/cpufreq/scaling_cur_freq; do [ -r $f ] && echo "# $f: $(cat $f)"; done
echo "# load: $(cat /proc/loadavg)"
PIN=""; command -v taskset > /dev/null && PIN="taskset -c 3"
r=1
while [ $r -le $ROUNDS ]; do
  for b in bin/*; do
    for w in "engine 20" "depth 20" "polywerk 2000" "subwerk 4000"; do
      echo "round $r $(basename $b) $($PIN ./$b $w 1 2>&1 | tail -1)"
    done
  done
  r=$((r + 1))
done
echo "# load: $(cat /proc/loadavg)"
echo "# done"
