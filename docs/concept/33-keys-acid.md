# 33: Keys machines and ACID

Read after [14](14-machines.md). The Force has Electric, Stage Piano / Organ and Solina sounds, a Mellotron-style
set and the Bassline [V:S30] [V:S31] [V:S35]; KERN had nothing between VA POLY's saws and a sample (BACKLOG SN24,
SN25, the [gap list](../reviews/2026-12-14-force-gap-list.md#4-sound-instruments)). On 2026-12-14 the owner asked
for the missing sounds. Four machines came through the registry, all KERN's own code: no sample, nothing of Akai's,
no outside source. Paths without a folder are relative to `kern/`.

## 1. What they are

| Machine | Key | Id | Category | Flags | Code |
|---|---|---|---|---|---|
| E-PIANO | `EPIANO` | 15 | POLY | CHORD, POLY, STEREO | `machines/keys.{hpp,cpp}` (`EPiano`) |
| ORGAN | `ORGAN` | 16 | POLY | CHORD, POLY, STEREO | `machines/keys.{hpp,cpp}` (`Organ`) |
| STRINGS | `STRINGS` | 17 | POLY | CHORD, POLY, STEREO | `machines/keys.{hpp,cpp}` (`Strings`) |
| ACID | `ACID` | 18 | BASS | OWN FILTER | `machines/acid.{hpp,cpp}` (`Acid`) |

The keys machines are polyphonic and share the engine's weighted poly voice budget (`Engine::kPolyCost`, [56 §8](56-poly-bench.md#8-the-weighted-budget-built-2026-12-15); 16 flat voices before 2026-12-15) with VA POLY, WAVE
POLY and FM4, and CHORD (a track's chord stack under one key, from the project key while IN KEY, WM2). The keys all
render stereo through the engine's wide path: the tremolo's pan, the rotary speaker's two microphones and the
ensemble's three taps are what make them keys and not tones. ORGAN and STRINGS sum their voices first and make their
own image, so a track's WID has no effect on them; E-PIANO keeps WID's voice spread. ACID is mono, a line like VA
MONO. ENERGY: the keys are pads, ACID a line (`core/machines.cpp`).

CHORD sits at the first knob page's fourth place on E-PIANO and STRINGS, and at the eighth on ORGAN, whose drawbars
need the first seven; the engine finds it by `kTgtChord`, not by place (`engine/engine.cpp` `trigger_machine`).

The voice of each is the usual: its level (byte 11), and for ORGAN its two top drawbars (1 3/5' and 1 1/3', bytes
42 and 43), which no knob reaches; ORGAN's and ACID's hidden defaults also set the chain's tone mode (bytes 5, 6)
(`core/machines.cpp`, `voice_byte_allowed`). Levels are set so that every
factory preset, played alone on a track, measures about -19 LUFS with the master as the probe has it
(`tools/preset_probe.cpp`, within 1.5 dB of its machine's median: the KERN anchor, as for VA and FM4).

## 2. E-PIANO

A tine and a reed electric piano. A voice is a few modes with their own decays: the **tine** has the cantilever's
partials at 1, 6.27 and 17.55 times the note (that is where a Rhodes' bell comes from) and a second tine mode; the
**reed** has harmonics 1 to 4 and a sharp fifth. A hammer thud, then a pickup that is not linear: `y = x + k x^2`
with a DC block, k from BARK and the velocity, and the bark dies as the note decays, as a real one does. A machine
stage after the pool is the suitcase's auto-pan (L and R gains, depth and rate).

| Page | Knobs |
|---|---|
| SOUND | TYPE (TINE, REED), TONE, BARK, CHORD, DECAY, BELL, HAMMER, RELEASE |
| FILTER | the chain's CUTOFF, RESO, F.MODE, then TREM RATE, TREM DEPTH, VEL>TONE, KEYTRACK, VOLUME |

Bytes: 0 TYP, 1 TON, 2 BRK, 8 DEC (0.25 s to 14 s), 9 BEL, 10 HAM, 11 LVL (voice), 26 REL (10 ms to 3 s, the
damper), 28 TRR (0.3 Hz to 10 Hz), 29 TRD, 31 VTN, 40 KTK. Velocity moves level and brightness (`test_machines_keys`:
brightness and level rise with velocity). 12 factory presets (MELLOW TINE, SUITCASE, DYNO, TINE BELLS, WURLY, WURLY
BARK, REED STAB, LOFI TINE, TINE PAD, SOFT KEYS, BASS EP, SOUL STAB).

## 3. ORGAN

Nine drawbars on one base phase, as a tonewheel organ has them: 16', 5 1/3', 8', 4', 2 2/3', 2', 1 3/5', 1 1/3',
1'. Nine bytes (0, 1, 2, 3, 40, 41, 42, 43, 30), 3 dB a step (`org_bar_gain`), the level normalised by the RMS of
the drawbar sum so that 888000000 and 800000000 are the same loudness. Percussion (2nd or 3rd, fast or slow) only on
the first key of a held group, as the real thing; a key click (high-passed noise); a cubic soft clip as the tube
drive; then the **rotary speaker**: a crossover at about 800 Hz, the horn a Doppler delay line and an amplitude
modulation, the drum an amplitude modulation, speeds STOP, SLOW and FAST with ramps (`horn_hz()`, `drum_hz()`),
two microphones for the stereo.

| Page | Knobs |
|---|---|
| SOUND | 16', 5 1/3', 8', 4', 2 2/3', 2', 1', CHORD |
| FILTER | PERC, CLICK, DRIVE, LESLIE, LES DEPTH, ATTACK, RELEASE, VOLUME |

PERC bytes: 12 off, 38 2nd fast, 64 2nd slow, 89 3rd fast, 115 3rd slow. LESLIE: 21 stop, 64 slow, 106 fast. 10
factory presets (JIMMY, FULL ORGAN, ROCK ORGAN, GOSPEL, BUBBLE, FLUTES, PERC LEAD, ORGAN STAB, SLOW CHORD, ORGAN
BASS). The drawbar knobs show their position 0 to 8 (`Fmt::Drawbar`).

## 4. STRINGS

A divide-down string machine: two detuned PolyBLEP saws and a saw an octave down, through three **registrations**:
VIOLIN (the saw minus its low-pass: the bright part), VIOLA (a low-pass at about 2.3 kHz), CELLO (the sub saw through
a low-pass at about 650 Hz). Each is a level knob and they mix. ADSR through `EnvelopeShape`, then the **ensemble**:
three taps of a 1024-sample line, each on its own slow LFO, a 5.4 Hz vibrato in the line; the same movement a Solina
has. Stereo from the taps.

| Page | Knobs |
|---|---|
| SOUND | VIOLIN, VIOLA, CELLO, CHORD, BRIGHT, DETUNE, ATTACK, RELEASE |
| FILTER | the chain's CUTOFF, RESO, F.MODE, then ENSEMBLE, ENS RATE, ENS DEPTH, VIBRATO, VOLUME |

10 factory presets (SOLINA, VIOLINS, CELLOS, SLOW PAD, STACCATO, ARP STRINGS, VINTAGE, STRING BED, DARK ENSEMBLE,
MINOR NINTH).

## 5. ACID

A 303-style bass. One oscillator, a saw that the WAVE knob takes to a square (PolyBLEP, both at twice the rate), an
optional SUB an octave down, a **four-pole transistor-ladder** in tanh stages (the output is the average of the third
and the fourth pole, resonance `k = 4.2 r^2 (2 - r)`, a makeup that keeps the level as RES rises), a decay-only
filter envelope (ENV MOD up to 4.5 octaves) and an amplifier envelope with a fast attack.

- **ACCENT**: an accented step has a shorter filter decay, a deeper sweep, a louder amplifier, and charges the
  **accent-sweep capacitor** (`accent_charge()`, 0 to 1), which raises the filter further on the next accents and
  leaks away over about a second: repeated accents build, as on the original. ACC SWEEP sets how much.
- **SLIDE**: a step with SLIDE clears the previous note's gate (`gate_left_ = -1`: the slid note carries on as
  one tied note), glides the pitch exponentially over SLIDE time (20 ms to 250 ms, the knob's travel) and does not
  retrigger either envelope. Without it the envelope restarts. A one-shot (a trigger with no gate and no key-up to
  come) lets go by itself after 0.2 s.
- DRIVE is a stage before the filter, KEYTRACK moves the cutoff with the note, TUNE is +-12 semitones.

| Page | Knobs |
|---|---|
| SOUND | WAVE, CUTOFF, RESO, ENV MOD, DECAY, ACCENT, SLIDE, SUB |
| FILTER | DRIVE, TUNE, ACC SWEEP, ATTACK, RELEASE, KEYTRACK, (none), VOLUME |

Bytes: 0 WAV, 1 CUT (40 Hz to 7.2 kHz, exponential), 2 RES, 3 ENV, 8 DEC (0.2 s to 2.2 s), 9 ACC, 10 SLD, 11 LVL,
24 ATK, 25 KTK, 26 REL, 28 DRV, 29 TUN, 30 SUB, 31 ASW. ACID owns its filter (`kMachOwnFilter`: the insert chain's
filter is in tone mode). 10 factory presets (ACID CLASSIC, SQUELCH, SQUARE ACID, DEEP ACID, RESO LEAD, ROLLER,
SCREAM, FAT SLIDE, DRIVEN ACID, MINIMAL).

## 6. CPU and memory

Not measured on the Force. By counting: a keys voice is 3 to 9 sine or saw terms and a few one-pole filters, below
FM4's four operators; the organ's post stage (rotary) is one per track; STRINGS' ensemble is one line of 1024 floats
per track. ACID runs the ladder at twice the rate with `tanh` stages, a little over VA MONO's filter. Open item KY1
below is the bench.

## 7. Work and open items

| # | Item | State |
|---|---|---|
| KY1 | Bench on the Force: p99 per block of 4 organ chords + 4 string voices, and of ACID, at the heaviest settings | **Open** (card build through the coordinator; no device runs here) |
| KY2 | Listening pass by the owner: tine bark against velocity, the rotary's ramp, the ladder's squelch against a 303 | **Open**; levels are set to the -19 LUFS anchor, voicing is not |
| KY3 | TAPE KEYS (Mellotron-style, from KERN's own samples: SN24's fourth machine) | **Open**: needs a sample set KERN may ship (no Akai content); a recording of the owner's own, or synthesis, is the owner's call |
| KY4 | ACID: a 303's pattern memory has no tie across a pattern end beyond what SLIDE gives; the sequencer's gate length is the only length | **Idea**, only if a slid note across a loop point is heard as a click |
| KY5 | E-PIANO: sympathetic resonance of undamped tines, the real pedal's long tail | **Idea** |

The machines' knob pages need no UI code: the registry and the parameter tables carry them (`ui/app/machines.hpp`
holds only the fallback names for the browser).
