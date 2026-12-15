# kern/machines: sound quality, measured

Two passes of 2026-12-12: the quality pass (aliasing, zipper, master) and, after it, the
**character pass** (its own section first, below). Everything here is reproducible on the host:

```sh
make -j2 build/desktop-gcc/tests/test_machines_quality       # (absolute path with make)
KERN_QUALITY_DUMP=/tmp/q build/desktop-gcc/tests/test_machines_quality   # checks + raw renders
python3 kern/machines/tools/quality.py alias /tmp/q          # the aliasing table
KERN_QUALITY_BENCH=1 build/desktop-gcc/tests/test_machines_quality       # CPU
KERN_QUALITY_TOUR=/tmp/t.f32 build/desktop-gcc/tests/test_machines_quality
python3 kern/machines/tools/quality.py tour /tmp/t.f32 kern-tour.wav     # per-track table
python3 kern/machines/tools/quality.py wav file.wav          # peak, true peak, RMS, LUFS, bands
```

```sh
KERN_QUALITY_MTOUR=/tmp/m build/desktop-gcc/tests/test_machines_quality   # the machine tour
python3 kern/machines/tools/quality.py mtour /tmp/m kern/build/sound     # knob tables + tour-*.wav
python3 kern/machines/tools/quality.py hits /tmp/m                       # drums: attack / body per knob
```

`test_machines_quality` is part of `make test`; its bounds are what a regression would break.
Nobody has listened to any of this: it is measurement against the STRATA notes and club-mix
norms. Roland's ears overrule every number below.

## Sound pass 2 (2026-12-13): reverb and drift

Two changes, both measured in `test_machines_quality` (`reverb`, `drift`); renders for the owner's
ears in `/mnt/project-files/kern/audio/sound-pass-2/` (before / after, equal loudness). Nobody has
listened yet.

### Reverb (BACKLOG SN20)

Send B was Enaga's classic reverb: eight fixed lines of 23-63 ms, never modulated. Its tail kept
the same spectral peaks as it decayed: the fine spectrum (2 Hz bins, 300 Hz-1.5 kHz, trend taken
off) of 0.25-0.75 s against 0.85-1.35 s correlates **0.88**, the metallic ring a held chord or a
snare tail carries. Send B now runs the modulated reverb STRATA already had (`HallReverb`, unused
in KERN until now), set from the same two knobs (engine.cpp `master_prepare`):

| | classic (before) | modulated (after) |
|---|---|---|
| ringing, fine-spectrum correlation early vs late tail | 0.88 | 0.19 |
| same at REV SIZE 0 / 0.3 / 0.62 / 0.8 / 1 (lab) | 0.70 / 0.74 / 0.82 / 0.83 / 0.84 | 0.50 / 0.28 / 0.16 / 0.10 / 0.07 |
| left / right correlation of the tail | 0.35 | -0.02 |
| energy, factory REV SIZE / TONE | 0 dB | +0.8 dB |
| host us / block (4 s tail, lab) | 14.7 | 13.6 |

- SIZE sets the decay as before (0.3-6.3 s) and the line lengths with it (`reverb_size` 0.4-0.7):
  short rooms keep dense early echoes, long ones spread out. MOD fixed at 0.45. TONE keeps the
  classic's damping corner (14 kHz bright to 1.5 kHz dark; the hall's own curve is 18 kHz x
  2^-6d, so the engine converts). Level 0.79, which matches the classic's energy within 1 dB at
  every SIZE.
- The hall's right output now takes its odd lines with alternating signs (`ambientloops.ti.c`):
  the input enters the odd lines inverted, so the plain sum made right the negative of left in
  the first reflections (L/R correlation -0.17 to -0.33, a hole in a mono club PA). Now about 0.
- The factory demo: -11.1 -> -11.5 LUFS (the tail sits a little lower in the low mids),
  everything else within 0.5 dB.

### Drift (BACKLOG SN21)

VA MONO and VA POLY oscillators sat exactly on their notes; a held chord or a detuned bass had
nothing moving inside it. Each voice now drifts (va.cpp, "Drift"): OSC 1 and the sub head for a
random offset, OSC 2 for its own, held 0.25-1 s and reached through a 0.4 s one-pole, at most
`kDriftSemis` = 0.04 semitones. Measured on a held 220 Hz note over 8 s: **rms 1.4 cents, never
more than 3.1 cents off, wandering 5.7 cents peak to peak**; a second voice's wander correlates
-0.09 with the first. Stepped every 64 frames, so the oscillators' semitones() and reciprocals run
once a block rather than once a control step: VA MONO 1.54 -> 1.60 us/block, VA POLY x8 9.2 ->
9.5 us/block (host, +3 %).

Goldens: `vamono*` and `vapoly*` re-pinned in `engine_golden_kern44.inc` and skipped against
STRATA (`kKernChanged`). Factory presets are unchanged: drift moves pitch by cents, not level.

### Filter character (BACKLOG SN22, round 2, 2026-12-13)

The VA voice filter was a linear state-variable filter with a control-rate limiter on its
resonance: a loud resonant peak only compressed once a control step, and nothing inside the loop
was nonlinear. The resonant stage now saturates: after each step its band integrator's state u
becomes u - sat x u^3 (held to the cubic's turning point), the way an analogue filter's peak
compresses and grows odd harmonics with level (valoops.h `kmach_va_filter`, `va_svf_step_sat`).

- sat = `kSatMax` x r^2 x g, where r rises from 0 at k = 0.5 (RES about 45 %) to 1 at
  self-oscillation, and g is the filter's tan(pi fc / fs): the state is squashed once a sample,
  so without g a low cutoff (more samples a cycle) would be damped far more than a high one.
  Below RES ~45 % sat is 0 and the filter is Enaga's to the bit (goldens `vamono/1`,
  `vamono-slide/1`, `vapoly/1`, `vamono-drv/1` unchanged).
- The fused loop, the DRV path and the plain passes a mode crossfade runs all take the same
  step, so they stay bit-exact with each other. LP24's first stage stays linear.
- **The owner chose "subtle"** (a decision card, 2026-12-13, of off / subtle / strong): `kSatMax` 0.12,
  "subtle". The acid render (`kern/audio/sound-pass-3/acid-res-sweep-*.wav`: VA MONO, RES 112
  then 127, CUT swept) at off / 0.12 / 0.5: -20.3 / -21.8 / -23.2 LUFS, energy above 6 kHz
  -11.8 / -15.1 / -17.5 dB of the total: the screaming peak tamed, more so at 0.5.
- Held saw at 55 Hz, LP24 ~700 Hz (`filter_character` in the test), RES 64 / 96 / 112 / 127,
  rms dBFS before -> after (0.12): -17.8 -> -17.8, -16.8 -> -17.0, -15.0 -> -15.6, -12.1 ->
  -13.2; crest at 127 3.6 -> 4.6 dB.
- Factory presets (tools/preset_probe.cpp): every VA MONO and VA POLY preset within 0.1 dB of
  before; no preset bytes moved.
- WAVE MONO and WAVE POLY (SN23) run the same voice, so they drift and saturate too: their
  factory presets within 0.2 dB of before (TABLE ACID -0.2 dB).
- CPU: the clamp and cubic run on every sample of the resonant stage, sat or not: VA MONO about
  +5-8 %, VA POLY x8 about +5 % (host, noisy). A sqrt a control step while sat is on.

## Character pass (2026-12-12, after the quality pass)

Method: the **machine tour** (`KERN_QUALITY_MTOUR`): each factory sound solo on a plain pattern,
every SOUND knob and DRIVE swept 0 -> 1 over two bars in turn, through the whole engine. Per knob:
K-weighted loudness and brightness (share above 1 kHz) at four points of the sweep (a dead zone
is a run of equal cells), the share above 16 kHz (fizz, fold-back). Single hits are probed on the
machine alone (energy in the band a knob names). Nobody has listened yet: these are the numbers
the owner's ears should overrule.

### What was wrong, measured

- **KICK had three dead knobs on its SOUND page.** CLICK 0 -> 127 moved the 2-12 kHz energy of
  the first 10 ms by 3 dB (and not at all below 63: the hidden TCK tick at 40 drowned it). DIRT
  moved nothing: -0.2 dB on the body's harmonics end to end (Plaits' rational soft sine is within
  1 dB of a sine). TONE did 9 of its 9.6 dB in the bottom half (its range ran 0.64-330 x f0, so
  the bottom cut the fundamental by 7 dB and the top half filtered nothing the body has). The
  punch layer (KNK) was a hidden byte; LEVEL duplicated VOLUME.
- **Drums' DRIVE (the insert chain) was a fader and a fizz box.** 0 -> 127 made the kick 7 dB,
  the clap 10, the hat 12 and the perc 7 dB louder (K-weighted), and took the clap's share above
  16 kHz from -37 to -25 dB: a naive clip at +24 dB with no anti-aliasing. The drum bus's own DRV
  (factory: on) uses the same loop: the factory hats' energy above 16 kHz was -18 dB of their
  total, mostly the bus clip's fold-back.
- **VA DRIVE was a fade:** 0 -> 127 made BASS, LEAD and CHORDS 5 dB quieter (the 0.45 x drv^2
  trim), no brighter.
- **Master COMP did nothing useful:** factory demo at COMP 0 / 0.45 / 1: -12.5 / -12.7 / -12.9
  LUFS, crest 13.1 / 13.3 / 13.5 dB. A block-peak detector on the full band (the kick's sub ran
  it), a fixed -6 dBFS threshold that a mix peaking at -3 barely crosses, and no make-up: more
  COMP was quieter and *less* glued.
- **VA cutoff moved in stairs:** CUT is one byte (0.066 octave a step) and the engine prepares a
  machine only when a byte moves, so the factory LEAD's two-bar LFO on CUTOFF stepped every ~35 ms
  and a slow Q-Link turn on a resonant filter was audibly stepped.
- The break (A2) was as loud as the groove (-12 to -13 LUFS a bar against -13): no arc.

### What changed

| where | change |
|---|---|
| KICK (kick.cpp) | DRT is a real drive: the clean body through the soft clip, 0 to +18 dB, normalised to full scale, before the VCA (the dirt stays through the decay: 147 / 245 Hz, the kick on small speakers). TON runs 1.5 x f0 to 24 x f0 (bottom keeps the fundamental, top half moves the knock and the dirt). CLK sets the 3 kHz tick as well as the 1 ms click, square law (0: no beater at all). KNK on a square law (its effect is logarithmic). |
| KICK page (core/params.cpp) | SOUND: TUNE, SWEEP, SWP TIME, CLICK, DECAY, TONE, DIRT, **PUNCH** (KNK, was hidden). LEVEL moved to FILTER knob 7 (a drum's empty knob). Project files are version 4 (3 was the MST2 chunk); a version-2 or -3 file's kick LEVEL, its locks, scene values and an LFO on it move to param 14 (core/projfile.cpp, tested). Defaults follow the factory kick. |
| insert chain DRIVE (chainloops.ti.c) | antiderivative anti-aliased asymmetric clip (H(x) = F(g x) / g, the polynomial form inside the cubic), then 0.42 x the drive's dB back off (-10 dB at the top), then a one-pole low-pass closing 16 -> 8 kHz over the knob: warm, not fizzy. The drum bus's DRV gets the anti-aliasing only (its make-up and air unchanged). |
| VA (va.cpp) | DRV trim 0.45 -> 0.1 x drv^2. Base cutoff glides once a block, 12 ms to 63 % (va.hpp `CutoffGlide`); a new note (not a slide) and a new chord snap to their step's cutoff, so locks still land on the note. |
| master glue (buses.cpp) | COMP moves threshold (-6 -> -18 dBFS), ratio (1:1 -> 4:1) and make-up (the reduction a -6 dBFS peak gets) together, 6 dB soft knee, detector = block peak of the mono sum high-passed at 90 Hz, attack 15 ms (was 10), release 150 ms. |
| factory (core/factory.cpp) | KICK: TONE 64, CLICK 88, DIRT 40, PUNCH 110, DRIVE 28, VOLUME 0.8. CLAP VOLUME 0.7 -> 0.6, LEAD 0.6 -> 0.5. BREAK: pads 0.34 -> 0.27, lead 0.4 -> 0.34, hats softer. |

### After, measured

Kick knobs on one hit (machine alone, factory bytes, the band each knob names; `kick_knobs` in
the test, a 2nd-order band here), knob 0 / 63 / 127, dB:

| knob | band | before | after |
|---|---|---|---|
| CLICK | 2-12 kHz, first 10 ms | -6.6 / -6.5 / -3.5 (span 3.1) | -10.9 / -6.6 / +1.7 (span 12.6) |
| DIRT | 120 Hz-1 kHz, 50-300 ms | 5.9 / 5.8 / 5.7 (span -0.2) | 5.9 / 13.1 / 16.0 (span 10.1) |
| PUNCH (KNK) | 200 Hz-1.2 kHz, first 20 ms | 12.2 / 15.6 / 16.8 (3.4 + 1.2) | 14.3 / 16.2 / 18.9 (1.9 + 2.7) |
| TONE | 300 Hz-4 kHz, first 100 ms | 4.6 / 13.6 / 14.2 (9.0 + 0.6) | 7.8 / 13.5 / 15.9 (5.7 + 2.4) |

DRIVE 0 -> 127 through the engine (machine tour), K-weighted loudness change / share above 16 kHz
at the top:

| track | before | after |
|---|---|---|
| KICK | +7 dB / -50 dB | +2 dB / -65 dB |
| CLAP | +10 dB / -25 dB | +5 dB / -39 dB |
| HAT | +12 dB / -19 dB | +6 dB / -36 dB |
| PERC | +7 dB / -40 dB | +2 dB / -54 dB |
| BASS (VA DRV) | -5 dB | -3 dB |
| LEAD (VA DRV) | -5 dB | -2 dB |
| CHORDS (VA DRV) | -5 dB | -3 dB |

- Chain drive fold-back, a 2093 Hz sine at -6 dBFS through DRV 127 (`drive_alias`): -35.9 dB of
  the harmonic energy, against -25.1 dB for the naive clip: 10.8 dB less.
- The factory hat's share above 16 kHz (no DRIVE of its own, the drum bus's DRV on): -18 -> -26
  dB. The drum bus clip was the fizz.
- COMP 0 -> 1 on the factory drop (`glue`): crest 11.8 -> 8.5 dB, RMS +3.3 dB (was quieter and
  wider). The factory demo at COMP 0 / 0.45 / 0.7 / 1: -12.5 / -10.9 / -9.7 / -8.7 LUFS, crest
  13.1 / 11.5 / 10.4 / 9.3 dB, true peak under -1.3 dBTP throughout.
- VA cutoff, a block-to-block step 300 Hz <-> 3 kHz: splatter +2.6 -> 0.0 dB.
- Note-off, REL at its shortest (60 ms), SUS up, released mid-block (`noteoff`): VA MONO -7.4 dB,
  VA POLY -3.3 dB (under the note's own top: no click).

The factory drop per track (kern-tour.wav, LUFS; the gaps to the kick are the targets: bass 3-5,
clap 4-5, chords / lead 5-7, hats 8-10, rim ~9):

| track | before | after | gap to KICK, after |
|---|---|---|---|
| KICK | -14.9 | -13.2 | 0 |
| CLAP | -17.8 | -17.4 | 4.2 |
| HAT / OPEN HAT | -24.6 / -24.6 | -22.1 / -22.1 | 8.9 |
| BASS | -19.8 | -17.2 | 4.0 |
| CHORDS | -21.0 | -18.2 | 5.0 |
| LEAD | -20.0 | -19.6 | 6.4 |
| RIM | -24.4 | -21.9 | 8.7 |
| FULL MIX | -12.1 (crest 12.4) | -10.8 (crest 10.8) | |

The demo set, K-weighted loudness a bar (GROOVE bars 0-7, BREAK 8-11, BUILD 12-15, DROP 16-23):
before -13 ... | -15 -13 -13 -12 | -10 -13 -11 -15 | -12 ...; after -11 ... | -15 -13 -13 -10 |
-9 -11 -10 -14 | -11 .... factory-demo.wav: -12.4 -> -11.1 LUFS, crest 12.7 -> 11.1 dB, true
peak -1.49 -> -1.43 dBTP, 0 denormals, finite.

### CPU of this pass

Same host and method as below (the host is shared; three runs, the middle one): KICK 1.9 -> 2.2
us/block (DRT's clip), factory drop through the engine 16.6 -> 17.8-18.2 us/block (the glue's
side-chain filter, the anti-aliased clips), 64 tracks 76-80 -> 78-79 us/block. Force estimate
[A27] (x5.1-7.7): the drop 91-140 us of the 1,451 us block (6-10 %), 64 tracks 400-610 us
(28-42 %). Nothing over budget; the device figure still needs `kern-engine --headless-render`
on the Force.

### Left alone, and why

- HAT's six squares are naive (Plaits' design): their fold-back is inharmonic metal under a
  band-pass, indistinguishable from the source it imitates; with the drum bus clip fixed the hat's
  top is where a hat's is.
- VA DRV still loses 2-3 dB at the top: the clip compresses before the filter. Making it up
  would push a single voice over the calibrated ceiling (va.cpp kHeadroom).
- Snare, hat and perc SOUND pages measured live end to end (SNAPPY -16 -> -1 dB attack brightness,
  hat TONE, perc INDEX / DECAY / SWEEP); unchanged.
- The engine's hidden bytes (engine.cpp `hidden_bytes`) are other agents' file: KICK's TCK 40
  there is now only the tick's ceiling under CLICK.

## Aliasing (VA oscillators, 44.1 kHz)

A held VA MONO note, LP12 open (12 kHz), RES 0, 0.2-1.0 s, Blackman-Harris. The voice has a
noise trace (va.cpp `kLevelNoise`, ~-31 dB) that is not fold-back, so only bins 10 dB over the
local floor count. Each cell: fold-back energy over harmonic energy, all of it / under 6 kHz /
the worst single tone, dB.

| wave | 523 Hz | 1047 Hz | 2093 Hz | 3136 Hz |
|---|---|---|---|---|
| saw | -43.0 / -51.9 / -58.7 | -45.1 / -55.4 / -53.7 | -42.5 / -56.4 / -47.6 | -40.5 / -57.8 / -44.5 |
| pulse 50 % | -50.0 / -60.0 / -59.3 | -47.7 / -61.4 / -53.9 | -44.3 / -61.3 / -47.8 | -42.5 / -58.5 / -44.3 |
| saw, DRV 96, before | -32.8 / -35.6 / -46.7 | -30.0 / -33.3 / -40.9 | -27.1 / -30.8 / -35.2 | -25.4 / -29.5 / -32.2 |
| saw, DRV 96, after | -44.0 / -45.5 / -54.3 | -40.6 / -41.8 / -50.3 | -37.3 / -39.0 / -43.8 | -35.5 / -37.2 / -41.2 |
| pulse, DRV 96, before | -31.7 / -34.5 / -42.5 | -28.6 / -31.4 / -36.9 | -25.2 / -28.0 / -30.5 | -23.1 / -25.9 / -27.3 |
| pulse, DRV 96, after | -42.8 / -43.9 / -52.6 | -39.7 / -40.8 / -47.2 | -36.2 / -37.2 / -41.1 | -34.2 / -35.1 / -37.6 |

- The PolyBLEP oscillators are fine at 44.1 kHz: the worst fold-back lands near Nyquist, where
  the voice's own filter (top 12 kHz) takes most of it. Under 6 kHz it is 52-61 dB down.
- The post-filter clip (`enaga_soft_clip`, a cubic on every voice) adds some of the saw's figure;
  a numpy model puts the oscillator alone at -65 dB under 6 kHz and with the clip at -53 to -58.
  Left alone: ADAA there is a two-point mean on every voice's output (-2.5 dB at 10 kHz, -4.9 at
  15 kHz), which would dull every open lead for a few dB of fold-back already under the masking.
- **Fixed: DRV's input clip** (valoops.ti.c `va_drive_ad`) is first-order antiderivative
  anti-aliased: 10-12 dB less fold-back at every note. Inside the cubic the ADAA quotient is a
  polynomial, so there is no division and no ill-conditioning; only a segment reaching the flat
  part takes `enaga_reciprocal`. Its droop is on the filter's input. DRV 0 is untouched.

## Filters at full resonance

- VA, every mode, RES 127, DRV 127, cutoff swept end to end over 4 s: peak -12.2 dBFS, DC under
  2e-4, finite. The control-rate resonance limiter (va.cpp `kResLimitSq`) holds it.
- Chain filter (drums' FLTR), every mode at RES 127 on noise bursts (-6 dBFS): finite, peaks
  +4 to +8 dBFS (the resonant gain, ~+14 dB), rings out to 2.6-3.6e-2 within 55 ms of the burst:
  stable, not self-oscillating. Loud by design at the top of RESO; the master limiter catches it.

## Denormals and DC

- No subnormal sample in any machine's output over 4 s with tails (kick, snare, hat, perc, VA,
  VA pulse, VA POLY). The engine sets FTZ/DAZ (x86) and FPSCR.FZ (armhf) on the audio thread.
- One-shot means over 0.5 s: kick +5e-4, hat 0, perc 1e-5, VA saw -6e-4, snare -6.6e-3, VA 8 %
  pulse -8.1e-3 (12-13 dB under the note's RMS; partly a decaying hit's asymmetry, partly the
  narrow pulse's offset through the low-pass). The factory mix had energy under 10 Hz at -33 dB
  of the total.
- **Fixed:** the master has an 18 Hz 12 dB high-pass before the compressor's detector, always on
  (`kSubsonicHz`): the kick's pitch-drop tail and the pulse offsets no longer eat limiter headroom.

## Zipper, steals and mutes

The detector is the peak above 5 kHz (4th-order high-pass) in the 12 ms after the step, against
the larger of the steady stretches either side, floored at -60 dB under the signal: a click is
broadband, a held low-passed note has almost nothing up there. Lower is better; 0 dB means
nothing stands out of the signal's own top.

| step | before | after |
|---|---|---|
| VA cutoff 300 Hz <-> 3 kHz, block to block | +2.6 dB | +2.6 dB (already smoothed: 16-frame control slices, TPT SVF) |
| fader 0 <-> -20 dB on a held bass (LP24 300 Hz) | +13.2 dB | +6.2 dB |
| mute, read on send A (what the delay echoes) | +50.2 dB | +7.1 dB |
| engine mute of the factory bass, mid-note | -16.7 dB | -21.6 dB |
| VA MONO retrigger C1 -> G1 under a held sub | -4.8 dB | -4.8 dB |
| VA POLY ninth note stealing | -1.8 dB | -1.8 dB |

- **Fixed: the chain's gains** (chain.hpp `glide`). STRATA ramped the dry gains over one block
  (1.45 ms, a kink at each end that a held bass passes) and *stepped* the send gains ("a step
  inside a delay or reverb tail is inaudible": it is not when the step is a mute on a sounding
  chord, the delay repeats it once per echo). Dry, width and the three sends now glide by 0.45 of
  the gap a block, linearly inside each block: tau 1.7 blocks, a mute is -20 dB in 4 ms and
  -40 dB in 8 ms. `idle()` snaps them, so a track unmuted between notes starts its next hit at
  full level with the transient intact. The engine's mutes are instant on its side and need no
  change: a mute sets the chain's level to 0 and the chain fades it.
- Drum steals fade the old voice over 24 frames (0.54 ms) before the new hit; that fade sits under
  the new hit's own click, so it is left alone.

### Through the engine (2026-12-12, "clicks from time to time")

tests/test_engine_clicks.cpp runs the detector above on the whole engine's output: a dark held
note (bass, chords; CUTOFF ~150 Hz, sends at 0.4) or a long kick, one move at a block boundary.
Every move there is held under +10 dB; 32 of its checks failed before.

| move | before | after | fix |
|---|---|---|---|
| master DJ filter out of bypass (LP / HP / LP to HP / XY) | +49 / +33 / +55 / +49 dB | -1 / -7 / -13 / -2 dB | `dj_wet_`: 4-block crossfade, a new mode from rest once the old is out |
| STOP twice, a machine change (kill_all) | +27 (bass) / +32 (chords) | +0.3 / -3 | Engine::cut: 128-frame fade, then the kill |
| WRM off / to the top | +22 / +26 | -20 / -5 | `warm_wet_` crossfade, the curve glided |
| VA DRV 40 -> 50 %, RES 40 -> 50 % | +29 / +20 | +6 / -2 | per voice glide of k, the clip's and DRV's gains, LVL |
| VA MOD LP24 -> BP12 | +21 (-22 dBFS) | -0.5 | 128-frame crossfade from the old mode on a copy of the state |
| kick DRV move / DRV on / F.MODE on | +32 / +39 / +41 | +5 / -5 / -5 | InsertChain::stage: drive glided, drive and filter fade in and out |
| kick LVL under the tail | +38 | -5 | LevelGlide (all four drums); a trigger snaps, so a hit or a p-lock starts at LVL |
| master volume, comp | +6.5 / +5.6 | -1 / -1 | the static gain glides |
| beat repeat over a held note, HF during the hold | -30 dBFS (+48 over before) | -66 dBFS (+12) | 128-frame press, release and seam crossfades |

Also: a chain whose filter or DC blocker still rings when the machine stops runs on silence until
it is under -100 dB (InsertChain::ringing) instead of being skipped mid-swing. Left as they are: the
master delay's time (a tape-style pitch glide, +29 dB on chords by this measure, by design), the
reverb's size (+14), DRV 0 -> 100 % in one block (+11 / +14: the input stage switching in at its
lowest gain), and the 24-frame drum steal fade (above). CPU: the fades run only while something
moves; the steady state is the old code path (bench within noise).

## Master: WRM, limiter, inter-sample peaks, 64 tracks

- **New: WRM** (`MasterSettings::warmth`, `MasterField::warmth`, default 0.3): after PSH, before
  CLP and the limiter. Full scale lands at u = 0.5 x drive on the cubic soft curve with a small
  bias (second harmonic as well as third), unity small-signal gain, then a 5 Hz DC blocker. Not
  anti-aliased (a two-point mean on the whole mix costs the hats 2.5 dB at 10 kHz; at these levels
  the cubic's fold-back is ~60 dB down). THD of a 1 kHz sine, H2 / H3 / all, %:

  | WRM | -18 dBFS | -12 dBFS | -6 dBFS | -3 dBFS |
  |---|---|---|---|---|
  | 0 | 0 (bypassed, bit-exact) | 0 | 0 | 0 |
  | 0.3 (default) | 0.10 / 0.03 / 0.10 | 0.20 / 0.10 / 0.23 | 0.40 / 0.41 / 0.58 | 0.58 / 0.84 / 1.02 |
  | 0.6 | 0.27 / 0.05 / 0.27 | 0.53 / 0.18 / 0.56 | 1.08 / 0.73 / 1.31 | 1.56 / 1.50 / 2.17 |
  | 1.0 | 0.65 / 0.10 / 0.66 | 1.31 / 0.39 / 1.37 | 2.72 / 1.61 / 3.16 | 4.03 / 3.37 / 5.25 |

  It reaches KERN through the struct's default; **no Q-Link drives it yet** (the engine's master
  params are core's: see "Needs the engine" below).
- Limiter: a per-sample soft limiter (threshold 0.79 in KERN, ceiling 1) after CLP's ADAA soft
  clip. Factory demo: peak -1.52 dBFS, true peak -1.47 dBTP (4x oversampled). 64 tracks (the
  factory bank copied eight times, so every sound x8 coherently, the worst case): peak -1.52 dBFS,
  **true peak -0.70 dBTP**, no sample at full scale, -4.9 LUFS, crest 5.9 dB: squashed, clean of
  hard clips and under 0 dBTP. Headroom with realistic 16-24 different tracks is the limiter's job
  and it holds; the engine's final clamp at +-1 never fires in these renders.
- Gain reduction readout (workflow review WM15, 2026-12-13): `Mixer::gain_reduction_db` is what CLP
  and the limiter took off a block's peak (the peak into CLP over the peak out of the limiter; one
  more peak pass only while a stage ran). `engine/gr_meter.hpp` makes it a meter (instant up, 12 dB/s
  down) and a warning (above 6 dB through 8 bars of play). Shown on MASTER's VOLUME OLED (a chip from
  1 dB, filled once the warning is up) and beside the MIXER master meter. Measured: the factory set
  at its own levels peaks at 5.0 dB, every fader and VOLUME up at 5.8 dB
  (tests/test_engine_gainreduction.cpp): the PSH/CLP chain is built to lean on it.

## Character: the factory kit (core/factory.cpp)

The drop (A4) solo per track, 4 bars each (kern-tour.wav), K-weighted loudness and the share of
energy per band (dB of the track's total). Before -> after where a sound changed.

| track | LUFS | crest dB | sub <60 | low 60-250 | lowmid -2k | himid -6k | high >6k |
|---|---|---|---|---|---|---|---|
| KICK | -18.7 -> -14.9 | 14.7 -> 13.0 | -7.9 -> -4.1 | -1.4 -> -2.6 | -9.5 -> -12.1 | -27.9 -> -29.1 | -34.8 -> -36.2 |
| CLAP | -19.0 -> -17.8 | 22.0 | -32.8 | -25.7 | -7.4 | -0.9 | -21.1 |
| HAT | -24.0 -> -24.6 | 17.4 -> 16.2 | -33.7 | -35.4 | -15.1 -> -27.6 | -0.8 -> -4.8 | -8.7 -> -1.8 |
| OPEN HAT | -24.7 -> -24.6 | 17.1 -> 14.8 | -38.9 | -38.2 | -15.6 -> -32.9 | -0.7 -> -1.7 | -8.9 -> -4.9 |
| BASS | -20.7 -> -19.8 | 20.4 -> 19.7 | -9.2 -> -10.6 | -1.7 -> -1.5 | -7.1 | -19.6 -> -20.9 | -31.9 |
| CHORDS | -21.5 -> -21.0 | 22.5 -> 22.3 | | -8.5 | -1.0 | -12.1 | -27.1 |
| LEAD | -21.3 -> -20.0 | 20.4 -> 20.2 | | -23.1 | -0.4 | -11.6 -> -11.2 | -22.2 -> -21.3 |
| RIM | -25.8 -> -24.4 | 25.3 | | | -0.6 | -9.3 | -25.4 |
| FULL MIX | -14.0 -> -12.1 | 15.1 -> 12.4 | -11.4 -> -5.9 | -3.2 -> -3.3 | -5.1 -> -6.9 | -8.8 -> -12.2 | -20.3 -> -19.4 |

What changed and why (targets: the kick owns the peaks and the sub, bass 4-6 LU under it, hats
~10 LU under it with their energy above 6 kHz, the mix near -12 LUFS with ~12 dB crest, true
peak under -1 dBTP, which is a groovebox's output into a DJ mixer, not a master):

- KICK: FM AMT 90 -> 80 and FM DECAY 56 -> 48 (the drop lands sooner, the 49 Hz fundamental
  carries the weight: sub share -7.9 -> -4.1 dB), DECAY 72 -> 82, TONE 60 -> 52, CLICK 72 -> 96
  (the beater through the mix; CLICK stays the knob for it), VOLUME 0.64 -> 0.76.
- HATS: TONE 86 -> 114 (closed, band ~6.2 kHz) and 110 (open, ~5.5 kHz). Their energy was 2-6 kHz,
  where a hat turns harsh and fights the clap; it is now above 6 kHz.
- BASS: DRIVE 30 -> 52 (warmth, a little dirt), DECAY 46 -> 54, VOLUME 0.9 -> 0.86.
- CHORDS: DETUNE 28 -> 40, CHORUS 0.35 -> 0.45 (wider), VOLUME 0.64 -> 0.6.
- LEAD: CUTOFF 58 -> 66 (presence).
- Master: VOLUME 1.0 and COMP 0.45 in the factory project (empty projects keep 0.85 / 0.35).

Final renders of the quality pass (/mnt/project-files/kern/audio/): factory-demo-3.wav, 60 s with the demo
performance: peak -1.52 dBFS, true peak -1.47 dBTP, RMS -14.3 dBFS, **-12.4 LUFS integrated**,
crest 12.8 dB (factory-demo-2: -14.1 LUFS, crest 15.4). kern-tour.wav, 77 s: each track solo for
4 bars of the drop, then 4 bars of the full mix.

## Goldens

`tests/engine_golden_kern44.inc` regenerated for the renders that changed on purpose: every
`chain-*` (the gain glide) and `mixer/*` (the glide, WRM, the subsonic filter); added
`vamono-drv/1` (DRV 96 through the anti-aliased clip). Drums, VA MONO, VA POLY, repeat and click
are unchanged to the bit. The 48 kHz STRATA comparison skips `chain-` and `mixer/`
(`kKernChanged` in test_engine_golden.cpp) and still checks the other 17 renders against STRATA.

2026-12-12, F.MODE crossfade (machines/chain.hpp, mode_xf_): `mixer/1` and `mixer/2` re-pinned.
The golden reuses one Mixer across its three variants, so each chain's F.MODE changes under a
running chain at the start of variants 1 and 2 (BP12 to LP24 on track 0). That change used to dip
through the dry input and start the new mode from rest; it now crossfades from the old mode to the
new over the same 5.8 ms. The mean square falls 0.57 and 0.36 dB, the dry burst's energy carried
on by the 3 s reverb and the delay's feedback; `mixer/0` and every `chain-*` render, which never
change mode mid-render, are unchanged to the bit.

2026-12-13, stock delay and chorus upgraded (FX4, `machines/stockfx.hpp`, docs/concept/25-effects.md §8):
`mixer/0`, `mixer/1` and `mixer/2` re-pinned, the renders that feed send A and send C. Every other
render is unchanged to the bit. The NOCTURNE excerpt keeps -13.3 LUFS and its -2.4 dBFS peak; the
difference from main's render sits 16 dB under the mix (the delay and chorus wet only).

## CPU

Host: Xeon @ 2.3 GHz, desktop gcc -O2, one 64-frame block (1,451 us of audio), shared with three
other agents (worst cases are noise). Force estimate **[A27]**: an A17 at 1.8 GHz is assumed 4-6x
slower per clock for scalar float, so host us x (2.3 / 1.8) x 4..6 = **x5.1 to x7.7**.

| what | host us/block | Force estimate [A27] |
|---|---|---|
| KICK, one hit sounding | 1.9 | 10-15 |
| SNARE | 3.1 | 16-24 |
| HAT | 1.7 | 9-13 |
| PERC | 1.7 | 9-13 |
| VA MONO | 1.3 | 7-10 |
| VA POLY, 4 voices | 4.2-5.2 | 21-40 |
| VA POLY, 8 voices | 7.7-10.5 | 39-81 |
| factory drop, whole engine (8 tracks, sends, master) | 17 | 87-131 (6-9 %) |
| 64 tracks of the factory kit, whole engine | 76 | 390-585 (27-40 %) |

Nothing endangers 16-24 tracks on one audio core: 24 busy tracks with the poly budget (16 flat voices then; weighted since 2026-12-15, 56 §8)
spent come to roughly 100 us on the host, 0.5-0.8 ms on the Force by this estimate, under the
1,450 us block. The estimate needs a device run: `kern-engine --headless-render` prints cpu mean
and max; run it on the Force for the real figure.

## Needs the engine (DETAIL's code; not changed here)

- WRM's Q-Link: done (PERF pass) as a second master bank rather than a ninth master param:
  `Project::master2[kM2Warmth]` (core/params.hpp, default 0.3, project file chunk `MST2`), set in
  `Engine::master_prepare`; KNOBS on the master page reaches it.
- Mutes: nothing; the chain fades them (above).
- core/params.cpp defaults, so new tracks start where the factory now is: HAT TONE b(86) -> b(110)
  (2.5 kHz -> 5.5 kHz band), KICK CLICK b(72) -> b(90).
