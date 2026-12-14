"""Compares each build's raw float render with the baseline's (gcc13-O2).
For each config and workload: bit-identical or not; null-test residual (RMS of the difference,
dB against the baseline's RMS); level change (dB); worst 1/3-octave band change (dB, bands from
40 Hz to 16 kHz, over the whole render); NaN/inf and denormal counts.
usage: python3 compare.py OUTDIR BASECFG CFG..."""
import sys, numpy as np
out, base, cfgs = sys.argv[1], sys.argv[2], sys.argv[3:]
RATE = 44100.0

def bands(x):
    m = x.reshape(-1, 2).mean(axis=1)
    n = 1 << 15
    segs = len(m) // n
    spec = np.zeros(n // 2 + 1)
    w = np.hanning(n)
    for s in range(segs):
        spec += np.abs(np.fft.rfft(m[s * n:(s + 1) * n] * w)) ** 2
    f = np.fft.rfftfreq(n, 1 / RATE)
    centres = 1000 * 2 ** (np.arange(-14, 13) / 3)
    e = []
    for c in centres:
        sel = (f >= c / 2 ** (1 / 6)) & (f < c * 2 ** (1 / 6))
        e.append(spec[sel].sum() + 1e-30)
    return np.array(e)

for work in ["engine", "depth", "polywerk", "subwerk"]:
    b = np.fromfile(f"{out}/{base}.{work}.f32", dtype=np.float32)
    rb = np.sqrt(np.mean(b.astype(np.float64) ** 2))
    bb = bands(b)
    print(f"-- {work}: baseline RMS {20*np.log10(rb):.2f} dBFS")
    for c in cfgs:
        try:
            x = np.fromfile(f"{out}/{c}.{work}.f32", dtype=np.float32)
        except FileNotFoundError:
            continue
        if len(x) != len(b):
            print(f"   {c:20s} length differs"); continue
        bad = int((~np.isfinite(x)).sum())
        den = int(((x != 0) & (np.abs(x) < 1.1754944e-38)).sum())
        if np.array_equal(x.view(np.uint32), b.view(np.uint32)):
            print(f"   {c:20s} bit-identical"); continue
        d = x.astype(np.float64) - b
        res = 20 * np.log10(np.sqrt(np.mean(d ** 2)) / rb + 1e-30)
        rx = np.sqrt(np.mean(x.astype(np.float64) ** 2))
        lvl = 20 * np.log10(rx / rb)
        bx = bands(x)
        band = np.max(np.abs(10 * np.log10(bx / bb)))
        first = int(np.argmax(d != 0)) // 2
        print(f"   {c:20s} null {res:7.1f} dB  level {lvl:+.3f} dB  worst band {band:.2f} dB  "
              f"first diff at {first / RATE:6.2f} s  max|d| {np.max(np.abs(d)):.2e}  nonfinite {bad} denormal {den}")
