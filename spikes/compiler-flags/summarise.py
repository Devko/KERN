"""Summarises run.sh's output: per build and workload, the best (lowest) mean over the rounds and the
median p99, as us per 64-frame block and as change against gcc13-O2. Also flags a hash that is not
the same in every round (it must be: the render is deterministic).
usage: python3 summarise.py result.txt"""
import sys, re, statistics, collections
mean = collections.defaultdict(list); p99 = collections.defaultdict(list); hashes = collections.defaultdict(set)
for l in open(sys.argv[1]):
    m = re.match(r"round \d+ (\S+) (\S+)\s+blocks \d+ reps \d+\s+mean\s+([\d.]+) us .*p99\s+([\d.]+) us .*hash (\w+)", l)
    if not m: continue
    b, w = m.group(1), m.group(2)
    mean[(b, w)].append(float(m.group(3))); p99[(b, w)].append(float(m.group(4))); hashes[(b, w)].add(m.group(5))
works = ["engine", "depth", "polywerk", "subwerk"]
builds = sorted({b for b, _ in mean})
print(f"{'build':26s}" + "".join(f"{w + ' mean / p99 us':>34s}" for w in works))
for b in builds:
    row = f"{b:26s}"
    for w in works:
        if (b, w) not in mean: row += f"{'-':>34s}"; continue
        m, p = min(mean[(b, w)]), statistics.median(p99[(b, w)])
        base = min(mean.get(("gcc13-O2", w), [m]))
        row += f"{m:9.1f} {100*(m/base-1):+6.1f}% / {p:8.1f}{'!' if len(hashes[(b, w)]) > 1 else ' '}  "
    print(row)
print("block = 1451 us at 44.1 kHz (64 frames); '!' = hash differed between rounds")
