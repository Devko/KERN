#!/bin/sh
# One config: runs each workload once under qemu-arm, writes OUT/<cfg>.<work>.f32 and a line per workload.
cfg=$1; M=${M:-/root/perf/m}; OUTD=${OUTD:-/root/perf/out}; SYSROOT=${SYSROOT:-/root/perf/sysroot}
for w in "engine 30" "depth 30" "polywerk 3000" "subwerk 6000"; do
  set -- $w
  r=$(qemu-arm -L "$SYSROOT" "$M/$cfg/kern-bench" $1 $2 1 --dump "$OUTD/$cfg.$1.f32" 2>&1 | tail -1)
  echo "$cfg $1 $(echo "$r" | grep -o 'hash [0-9a-f]*')"
done
