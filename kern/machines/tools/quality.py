#!/usr/bin/env python3
"""Spectral measures for kern/machines/QUALITY.md, over test_machines_quality's dumps.

    KERN_QUALITY_DUMP=/tmp/q build/desktop-gcc/tests/test_machines_quality
    python3 kern/machines/tools/quality.py alias /tmp/q
    python3 kern/machines/tools/quality.py wav file.wav [more.wav]   # peak, true peak, RMS, LUFS-ish, crest
    KERN_QUALITY_MTOUR=/tmp/m build/desktop-gcc/tests/test_machines_quality
    python3 kern/machines/tools/quality.py mtour /tmp/m [wav-dir]    # every SOUND knob swept, per machine
    python3 kern/machines/tools/quality.py hits /tmp/m               # the drums: attack and body per knob

Alias: a held VA note, 0.2-1.0 s, Blackman-Harris window. Energy within +-3 bins of k*f0 is the
signal; everything else above 20 Hz is fold-back (and the noise trace, which is ~-70 dB). Two
figures: all of it, and the part under 6 kHz where fold-back is most audible (it lands between
the low harmonics, where nothing masks it).
"""
import sys, os, glob
import numpy as np

FS = 44100.0

def bh(n):
    a = [0.35875, 0.48829, 0.14128, 0.01168]
    k = np.arange(n) / (n - 1)
    return a[0] - a[1]*np.cos(2*np.pi*k) + a[2]*np.cos(4*np.pi*k) - a[3]*np.cos(6*np.pi*k)

def alias_ratio(x, note):
    x = x[int(0.2*FS):int(1.0*FS)]
    x = x - x.mean()
    n = len(x)
    X = np.abs(np.fft.rfft(x * bh(n)))**2
    f = np.fft.rfftfreq(n, 1/FS)
    df = FS / n
    # f0 from the data: the strongest bin near the note, refined on the 10th harmonic's peak.
    f0 = 440.0 * 2**((note - 69) / 12)
    for k in (1, 3, 9):
        if k * f0 > FS / 2 - 200: break
        sel = np.abs(f - k * f0) < max(3 * df, 0.02 * k * f0 / k)
        i = np.argmax(np.where(sel, X, 0))
        a, b, c = np.log(X[i-1] + 1e-30), np.log(X[i] + 1e-30), np.log(X[i+1] + 1e-30)
        f0 = (f[i] + 0.5 * (a - c) / (a - 2*b + c) * df) / k
    harm = np.zeros_like(X, dtype=bool)
    k = 1
    while k * f0 < FS/2:
        harm |= np.abs(f - k*f0) <= 4*df
        k += 1
    valid = f > 20
    sig = X[harm & valid].sum()
    # The voice carries a noise trace (va.cpp kLevelNoise, ~-31 dB): a flat floor, not fold-back.
    # Fold-back is discrete tones, so only bins 10 dB over the local median floor count, less it.
    from scipy.ndimage import median_filter
    floor = median_filter(np.where(harm, np.nan, X), size=401, mode="nearest")
    floor = np.where(np.isnan(floor), np.nanmedian(X[~harm]), floor)
    tone = (~harm) & valid & (X > 10 * floor)
    ali = np.where(tone, X - floor, 0)
    worst = ali.max() / X[harm].max()
    return (10*np.log10(ali.sum()/sig + 1e-30), 10*np.log10(ali[f < 6000].sum()/sig + 1e-30),
            10*np.log10(worst + 1e-30))

def cmd_alias(d):
    rows = {}
    for p in sorted(glob.glob(os.path.join(d, "alias-*.f32"))):
        base = os.path.basename(p)[6:-4]
        wave, note = base.rsplit("-", 1)
        x = np.fromfile(p, dtype=np.float32).astype(np.float64)
        rows.setdefault(wave, {})[int(note)] = alias_ratio(x, int(note))
    notes = sorted({n for r in rows.values() for n in r})
    print("| wave | " + " | ".join("note %d (%.0f Hz)" % (n, 440*2**((n-69)/12)) for n in notes) + " |")
    print("|---|" + "---|" * len(notes))
    for w, r in rows.items():
        print("| %s | " % w + " | ".join("%.1f / %.1f / %.1f" % r[n] for n in notes) + " |")

def kweight(x):
    # ITU-R BS.1770 K-weighting at 44.1 kHz via the analogue prototypes (bilinear).
    from scipy.signal import bilinear, lfilter
    import math
    # stage 1: high shelf +4 dB at ~1.68 kHz; stage 2: 2nd-order HP at 38 Hz. Coefficients from
    # pyloudnorm's design, recomputed for 44.1 kHz.
    def shelf(G=3.999843853973347, Q=0.7071752369554196, fc=1681.974450955533):
        A = 10**(G/40); w0 = 2*math.pi*fc/FS; alpha = math.sin(w0)/(2*Q)
        b0 = A*((A+1)+(A-1)*math.cos(w0)+2*math.sqrt(A)*alpha)
        b1 = -2*A*((A-1)+(A+1)*math.cos(w0))
        b2 = A*((A+1)+(A-1)*math.cos(w0)-2*math.sqrt(A)*alpha)
        a0 = (A+1)-(A-1)*math.cos(w0)+2*math.sqrt(A)*alpha
        a1 = 2*((A-1)-(A+1)*math.cos(w0))
        a2 = (A+1)-(A-1)*math.cos(w0)-2*math.sqrt(A)*alpha
        return [b0/a0, b1/a0, b2/a0], [1, a1/a0, a2/a0]
    def hp(Q=0.5003270373238773, fc=38.13547087602444):
        w0 = 2*math.pi*fc/FS; alpha = math.sin(w0)/(2*Q)
        b = [(1+math.cos(w0))/2, -(1+math.cos(w0)), (1+math.cos(w0))/2]
        a0 = 1+alpha
        return [v/a0 for v in b], [1, -2*math.cos(w0)/a0, (1-alpha)/a0]
    b, a = shelf(); y = lfilter(b, a, x, axis=0)
    b, a = hp(); return lfilter(b, a, y, axis=0)

def lufs(x):
    """Integrated loudness, BS.1770-4 gating (400 ms blocks, 75 % overlap, -70 / -10 LU)."""
    y = kweight(x)
    blk, hop = int(0.4*FS), int(0.1*FS)
    ms = []
    for s in range(0, len(y) - blk + 1, hop):
        ms.append(np.mean(y[s:s+blk]**2, axis=0).sum())
    ms = np.array(ms)
    l = -0.691 + 10*np.log10(ms + 1e-30)
    g = ms[l > -70]
    rel = -0.691 + 10*np.log10(g.mean()) - 10
    g2 = g[(-0.691 + 10*np.log10(g + 1e-30)) > rel]
    return -0.691 + 10*np.log10(g2.mean())

def true_peak(x):
    from scipy.signal import resample_poly
    return max(np.abs(resample_poly(x[:, c], 4, 1)).max() for c in range(x.shape[1]))

def read_wav(p):
    import wave
    w = wave.open(p)
    n = w.getnframes(); ch = w.getnchannels()
    x = np.frombuffer(w.readframes(n), dtype=np.int16).astype(np.float64) / 32768.0
    return x.reshape(-1, ch)

def stats(x):
    pk = np.abs(x).max()
    rms = np.sqrt(np.mean(x**2))
    return dict(peak=20*np.log10(pk), tp=20*np.log10(true_peak(x)), rms=20*np.log10(rms),
                lufs=lufs(x), crest=20*np.log10(pk/rms))

def bands(x):
    """Share of energy per band, dB relative to the total: sub <60, low 60-250, lowmid 250-2k,
    himid 2k-6k, high >6k."""
    m = x.mean(axis=1) if x.ndim == 2 else x
    X = np.abs(np.fft.rfft(m))**2
    f = np.fft.rfftfreq(len(m), 1/FS)
    tot = X[f > 20].sum()
    edges = [(20, 60), (60, 250), (250, 2000), (2000, 6000), (6000, 22050)]
    return [10*np.log10(X[(f >= a) & (f < b)].sum()/tot + 1e-30) for a, b in edges]

def write_wav(p, x):
    """16-bit stereo, TPDF dither, as kern-engine's headless writer does."""
    import wave
    rng = np.random.default_rng(1)
    d = (rng.random(x.shape) - rng.random(x.shape))
    y = np.clip(np.rint(x * 32767.0 + d), -32768, 32767).astype("<i2")
    w = wave.open(p, "wb")
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100)
    w.writeframes(y.tobytes()); w.close()

NAMES = ["KICK", "CLAP", "HAT", "OPEN HAT", "BASS", "CHORDS", "LEAD", "RIM", "FULL MIX"]

def cmd_tour(src, dst):
    x = np.fromfile(src, dtype=np.float32).astype(np.float64).reshape(-1, 2)
    write_wav(dst, x)
    seg = len(x) // 9
    print("| track | peak dBFS | RMS dBFS | crest dB | LUFS | sub <60 | low 60-250 | lowmid -2k | himid -6k | high >6k |")
    print("|---|---|---|---|---|---|---|---|---|---|")
    for k in range(9):
        y = x[k*seg:(k+1)*seg]
        pk = np.abs(y).max(); rms = np.sqrt(np.mean(y**2))
        b = bands(y)
        print("| %s | %.1f | %.1f | %.1f | %.1f | %s |" % (NAMES[k], 20*np.log10(pk), 20*np.log10(rms),
              20*np.log10(pk/rms), lufs(y), " | ".join("%.1f" % v for v in b)))

KNOBS = {
    "kick":   ["TUNE", "SWEEP", "SWP TIME", "CLICK", "DECAY", "TONE", "DIRT", "PUNCH", "DRIVE"],   # 8 was LEVEL before 2026-12-12
    "clap":   ["TUNE", "SNAPPY", "TONE", "CLAP", "DECAY", "SPREAD", "BODY", "LEVEL", "DRIVE"],
    "hat":    ["TUNE", "TONE", "NOISE", "DETUNE", "DECAY", "CHOKE", "GROUP", "LEVEL", "DRIVE"],
    "perc":   ["TUNE", "RATIO", "INDEX", "IDX DECAY", "DECAY", "SWEEP", "SWP TIME", "LEVEL", "DRIVE"],
    "bass":   ["TUNE", "WAVE", "OSC 2", "SUB", "CUTOFF", "RESO", "ENV AMT", "GLIDE", "DRIVE"],
    "lead":   ["TUNE", "WAVE", "OSC 2", "SUB", "CUTOFF", "RESO", "ENV AMT", "GLIDE", "DRIVE"],
    "chords": ["TUNE", "WAVE", "OSC 2", "CHORD", "CUTOFF", "RESO", "ENV AMT", "DETUNE", "DRIVE"],
}

def seg_measures(y):
    """K-weighted level (dB, ~LUFS of the stretch), the share of energy above 1 kHz (brightness)
    and above 16 kHz (fizz, fold-back), both dB of the total."""
    m = y.mean(axis=1)
    X = np.abs(np.fft.rfft(m * np.hanning(len(m))))**2
    f = np.fft.rfftfreq(len(m), 1/FS)
    tot = X[f > 20].sum() + 1e-30
    hf = X[f > 16000].sum() / tot
    br = X[f > 1000].sum() / tot
    k = kweight(y)
    return -0.691 + 10*np.log10(np.mean(k**2, axis=0).sum() + 1e-30), 10*np.log10(br + 1e-30), 10*np.log10(hf + 1e-30)

def cmd_mtour(d, out_dir=None):
    """Each mtour-*.f32: segment 0 as voiced, then each knob swept 0 -> 1 over two bars. Per knob:
    loudness and brightness at 4 points across the sweep (a dead zone is a run of equal cells),
    the share of energy above 16 kHz (fold-back / fizz) and the peak."""
    for p in sorted(glob.glob(os.path.join(d, "mtour-*.f32"))):
        name = os.path.basename(p)[6:-4]
        x = np.fromfile(p, dtype=np.float32).astype(np.float64).reshape(-1, 2)
        if out_dir:
            write_wav(os.path.join(out_dir, "tour-%s.wav" % name), x)
        seg = len(x) // 10
        print("\n### %s  (voiced: %.1f LUFS, peak %.1f dBFS, DC %.4f)" % (name.upper(), lufs(x[:seg]),
              20*np.log10(np.abs(x[:seg]).max() + 1e-12), x[:seg].mean()))
        print("| knob | loudness dB, 4 points across the sweep | brightness (>1 kHz) dB | >16k dB | peak dBFS |")
        print("|---|---|---|---|---|")
        for k in range(1, 10):
            y = x[k*seg:(k+1)*seg]
            q = len(y) // 4
            r, c, h = zip(*[seg_measures(y[i*q:(i+1)*q]) for i in range(4)])
            print("| %s | %s | %s | %.0f | %.1f |" % (KNOBS.get(name, [str(i) for i in range(9)])[k-1],
                  " ".join("%.0f" % v for v in r), " ".join("%.0f" % v for v in c), max(h),
                  20*np.log10(np.abs(y).max() + 1e-12)))

def onsets(m, refractory=0.05):
    """Hit starts in a mono signal: the 1 ms RMS rising 12 dB over 5 ms, above -45 dBFS."""
    w = int(0.001 * FS)
    e = np.sqrt(np.convolve(m**2, np.ones(w) / w, mode="same")) + 1e-9
    lag = int(0.005 * FS)
    out, last = [], -10**9
    for i in range(lag, len(e)):
        if e[i] > 0.0056 and e[i] > 4 * e[i - lag] and i - last > refractory * FS:
            out.append(max(0, i - w)); last = i
    return out

GRID = {"kick": [0, 4, 8, 12], "clap": [4, 12, 14], "hat": [0, 2, 4, 6, 8, 10, 12, 14],
        "perc": [3, 6, 11, 13]}

def grid_hits(name, start, n, bpm=124.0):
    """The tour's own pattern (test_machines_quality mtour): hit frames inside [start, start+n)."""
    step = FS * 15.0 / bpm
    out = []
    for bar in range(0, 64):
        for s in GRID[name]:
            f = int(round((bar * 16 + s) * step))
            if start <= f < start + n: out.append(f - start)
    return out

def attack_body(y, hits=None):
    """Mean over the hits in y: attack (0-25 ms) peak dBFS, attack brightness (>1 kHz share, dB),
    body (25-250 ms) K-weighted level relative to the attack's, low share (<150 Hz) of the body."""
    m = y.mean(axis=1)
    hits = [h for h in (onsets(m) if hits is None else hits) if h + int(0.25 * FS) < len(m)]
    if not hits: return (float("nan"),) * 4
    a0, a1, b1 = int(0.025 * FS), int(0.025 * FS), int(0.25 * FS)
    pk, br, bd = [], [], []
    for h in hits:
        a = m[h:h + a0]; b = m[h + a1:h + b1]
        pk.append(20*np.log10(np.abs(a).max() + 1e-9))
        A = np.abs(np.fft.rfft(a * np.hanning(len(a)), 4096))**2; fa = np.fft.rfftfreq(4096, 1/FS)
        br.append(10*np.log10(A[fa > 1000].sum() / (A[fa > 20].sum() + 1e-30) + 1e-30))
        bd.append(20*np.log10(np.sqrt(np.mean(b**2)) + 1e-9) - 20*np.log10(np.sqrt(np.mean(a**2)) + 1e-9))
    return np.mean(pk), np.mean(br), np.mean(bd), len(hits)

def cmd_hits(d):
    """Drums: attack peak / attack brightness / body-vs-attack, at 4 points across each sweep."""
    for p in sorted(glob.glob(os.path.join(d, "mtour-*.f32"))):
        name = os.path.basename(p)[6:-4]
        if name not in ("kick", "clap", "hat", "perc"): continue
        x = np.fromfile(p, dtype=np.float32).astype(np.float64).reshape(-1, 2)
        seg = len(x) // 10
        print("\n### %s hits" % name.upper())
        print("| knob | attack peak dBFS | attack >1k dB | body vs attack dB |")
        print("|---|---|---|---|")
        for k in range(1, 10):
            y = x[k*seg:(k+1)*seg]; q = len(y) // 4
            r = [attack_body(y[i*q:(i+1)*q], grid_hits(name, k*seg + i*q, q)) for i in range(4)]
            print("| %s | %s | %s | %s |" % (KNOBS[name][k-1], " ".join("%.0f" % v[0] for v in r),
                  " ".join("%.0f" % v[1] for v in r), " ".join("%.0f" % v[2] for v in r)))

if __name__ == "__main__":
    if sys.argv[1] == "tour":
        cmd_tour(sys.argv[2], sys.argv[3]); sys.exit(0)
    if sys.argv[1] == "hits":
        cmd_hits(sys.argv[2]); sys.exit(0)
    if sys.argv[1] == "mtour":
        cmd_mtour(sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else None); sys.exit(0)
    if sys.argv[1] == "alias":
        cmd_alias(sys.argv[2])
    elif sys.argv[1] == "wav":
        for p in sys.argv[2:]:
            x = read_wav(p)
            s = stats(x)
            b = bands(x)
            print("%s: peak %.2f dBFS, true peak %.2f dBTP, RMS %.2f dBFS, %.1f LUFS, crest %.1f dB; "
                  "bands sub/low/lowmid/himid/high %s dB" % (os.path.basename(p), s["peak"], s["tp"], s["rms"],
                  s["lufs"], s["crest"], "/".join("%.1f" % v for v in b)))
