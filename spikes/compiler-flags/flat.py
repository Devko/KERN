"""Flat profile from prof.c's dump: instructions per function (nm symbols), top N.
usage: python3 flat.py BINARY PROF.txt [N]"""
import sys, subprocess, bisect, collections
binary, prof = sys.argv[1], sys.argv[2]
n = int(sys.argv[3]) if len(sys.argv) > 3 else 25
syms = []
for l in subprocess.run(["arm-linux-gnueabihf-nm", "-C", "--defined-only", binary], capture_output=True, text=True).stdout.splitlines():
    p = l.split(" ", 2)
    if len(p) == 3 and p[1] in "tTwW":
        syms.append((int(p[0], 16) & ~1, p[2]))
syms.sort()
addrs = [a for a, _ in syms]
acc = collections.Counter()
total = 0
for l in open(prof):
    pc, k, e = l.split()
    pc = int(pc, 16) & ~1
    c = int(k) * int(e)
    total += c
    i = bisect.bisect_right(addrs, pc) - 1
    name = syms[i][1] if i >= 0 and pc - addrs[i] < 0x100000 and pc < 0x3f000000 else "(shared lib: libm/libc)"
    acc[name] += c
for name, c in acc.most_common(n):
    print(f"{100*c/total:6.2f}%  {name[:110]}")
