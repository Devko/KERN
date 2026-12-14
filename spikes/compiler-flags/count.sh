#!/bin/sh
# One config: instruction count and issue-cost proxy per 64-frame block (qemu plugin cost.so),
# from the difference of a short and a long run, so set-up (project, tables) drops out.
cfg=$1; M=${M:-/root/perf/m}; SYSROOT=${SYSROOT:-/root/perf/sysroot}
Q=${QEMU:-/root/perf/qemu/qemu-src/build/qemu-arm}; P=${PLUGIN:-/root/perf/libcost.so}
run() { "$Q" -L "$SYSROOT" -plugin "$P" -d plugin "$M/$cfg/kern-bench" "$@" 1 2>&1 | tail -1; }
for w in "engine 10 30 6891 20672" "depth 10 30 6891 20672" "polywerk 500 3000 500 3000" "subwerk 1000 6000 1000 6000"; do
  set -- $w
  a=$(run $1 $2); b=$(run $1 $3)
  echo "$cfg $1 $a | $b" | awk -v n1=$4 -v n2=$5 '{split($0,p,"|"); split(p[1],x," "); split(p[2],y," ");
     printf "%s %s insn/blk %.0f cost/blk %.0f div/blk %.1f\n", $1, $2, (y[2]-x[4])/(n2-n1), (y[4]-x[6])/(n2-n1), (y[6]-x[8])/(n2-n1)}'
done
