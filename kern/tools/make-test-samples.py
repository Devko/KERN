#!/usr/bin/env python3
"""Writes a small set of synthesized WAV files for trying the SAMPLER without any sample library.

    python3 tools/make-test-samples.py                 into ~/.kern/Samples (the desktop default)
    python3 tools/make-test-samples.py DIR             into DIR/Samples (kern-engine --data DIR)

Everything is generated here from sine waves and noise (fixed seed, so the files are the same on
every run): no recorded or third-party audio, nothing of Akai's. 44.1 kHz (ADR-0005), 16-bit.

  KERN Test Kit/     eight one-shots (kick, snare, clap, hats, tom, rim, perc)
  KERN Test Keys/    a three-zone multisample: "Keys C2/C3/C4.wav" (the note in the name gives the
                     zone, core/sample_zones.hpp; MIDI 60 = C3)
  KERN Test Loops/   a two-bar beat at 120 BPM, for slices and AUTO onsets

kern-engine writes its own factory set, "KERN Factory/" (engine/factory_samples.cpp; the presets of the
sample machines name it), on its first start; this script's folders are extra material to try.

Standard library only. Existing files of the same name are overwritten; nothing else is touched.
"""
import math
import os
import random
import struct
import sys
import wave

RATE = 44100


def write(path, samples):
    peak = max(1e-9, max(abs(s) for s in samples))
    gain = min(1.0, 0.89 / peak)   # about -1 dBFS at most
    data = b"".join(struct.pack("<h", int(max(-1.0, min(1.0, s * gain)) * 32767)) for s in samples)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(data)


def env(i, attack, decay):
    t = i / RATE
    return min(1.0, t / attack) * math.exp(-t / decay) if attack > 0 else math.exp(-t / decay)


def lowpass(x, a):
    y, out = 0.0, []
    for s in x:
        y += a * (s - y)
        out.append(y)
    return out


def highpass(x, a):
    lp = lowpass(x, a)
    return [s - l for s, l in zip(x, lp)]


def noise(n, rng):
    return [rng.uniform(-1, 1) for _ in range(n)]


def kick(rng):
    n, ph, out = int(0.5 * RATE), 0.0, []
    for i in range(n):
        t = i / RATE
        f = 45 + 110 * math.exp(-t / 0.035)
        ph += 2 * math.pi * f / RATE
        out.append(math.sin(ph) * env(i, 0.001, 0.18) + 0.3 * math.sin(ph * 0.5) * env(i, 0.001, 0.05))
    return out


def snare(rng):
    n = int(0.35 * RATE)
    nz = highpass(noise(n, rng), 0.08)
    return [0.6 * math.sin(2 * math.pi * 185 * i / RATE) * env(i, 0.001, 0.06) + 0.8 * nz[i] * env(i, 0.001, 0.09)
            for i in range(n)]


def clap(rng):
    n = int(0.4 * RATE)
    nz = highpass(lowpass(noise(n, rng), 0.5), 0.1)
    out = []
    for i in range(n):
        t = i / RATE
        bursts = sum(math.exp(-(t - d) / 0.008) for d in (0.0, 0.011, 0.022) if t >= d)
        out.append(nz[i] * (0.5 * bursts + env(i, 0.03, 0.12)))
    return out


def hat(rng, decay):
    n = int((decay * 6 + 0.02) * RATE)
    nz = highpass(noise(n, rng), 0.55)
    return [nz[i] * env(i, 0.0005, decay) for i in range(n)]


def tom(rng):
    n, ph, out = int(0.6 * RATE), 0.0, []
    for i in range(n):
        f = 95 + 60 * math.exp(-i / RATE / 0.08)
        ph += 2 * math.pi * f / RATE
        out.append(math.sin(ph) * env(i, 0.001, 0.22))
    return out


def rim(rng):
    n = int(0.12 * RATE)
    return [(math.sin(2 * math.pi * 820 * i / RATE) + 0.6 * math.sin(2 * math.pi * 1660 * i / RATE)) * env(i, 0.0003, 0.012)
            for i in range(n)]


def perc(rng):
    n, out = int(0.5 * RATE), []
    for i in range(n):
        t = i / RATE
        m = math.sin(2 * math.pi * 540 * t) * 3.0 * env(i, 0.0005, 0.05)
        out.append(math.sin(2 * math.pi * 360 * t + m) * env(i, 0.001, 0.14))
    return out


def keys(note):
    """A soft saw (8 harmonics) with a decay, for the multisample."""
    f = 440.0 * 2 ** ((note - 69) / 12)
    n, out = int(1.6 * RATE), []
    for i in range(n):
        t = i / RATE
        s = sum(math.sin(2 * math.pi * f * k * t) / k * math.exp(-t * k * 0.9) for k in range(1, 9))
        out.append(0.5 * s * env(i, 0.004, 0.7))
    return out


def loop(kit):
    """Two bars at 120 BPM in 4/4: 16th grid of 0.125 s."""
    step = int(RATE * 0.125)
    n = step * 32
    out = [0.0] * n
    pattern = {
        "Kick": [0, 6, 8, 16, 22, 24, 27],
        "Snare": [4, 12, 20, 28, 31],
        "Hat Closed": [s for s in range(32) if s % 2 == 0 and s not in (14, 30)],
        "Hat Open": [14, 30],
        "Clap": [12, 28],
    }
    for name, steps in pattern.items():
        x = kit[name]
        for s in steps:
            for i, v in enumerate(x):
                j = s * step + i
                if j < n:
                    out[j] += v * (0.8 if name.startswith("Hat") else 1.0)
    return out


def main():
    if len(sys.argv) > 2 or (len(sys.argv) == 2 and sys.argv[1] in ("-h", "--help")):
        print(__doc__.strip())
        return 2
    base = os.path.join(sys.argv[1], "Samples") if len(sys.argv) == 2 else os.path.expanduser("~/.kern/Samples")
    rng = random.Random(2026)
    kit = {
        "Kick": kick(rng), "Snare": snare(rng), "Clap": clap(rng), "Hat Closed": hat(rng, 0.03),
        "Hat Open": hat(rng, 0.16), "Tom": tom(rng), "Rim": rim(rng), "Perc": perc(rng),
    }
    files = []
    d = os.path.join(base, "KERN Test Kit")
    os.makedirs(d, exist_ok=True)
    for i, (name, x) in enumerate(kit.items()):
        p = os.path.join(d, f"{i + 1:02d} {name}.wav")
        write(p, x)
        files.append(p)
    d = os.path.join(base, "KERN Test Keys")
    os.makedirs(d, exist_ok=True)
    for name, note in (("C2", 48), ("C3", 60), ("C4", 72)):
        p = os.path.join(d, f"Keys {name}.wav")
        write(p, keys(note))
        files.append(p)
    d = os.path.join(base, "KERN Test Loops")
    os.makedirs(d, exist_ok=True)
    p = os.path.join(d, "Beat 120 BPM.wav")
    write(p, loop(kit))
    files.append(p)
    print(f"wrote {len(files)} files under {base}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
