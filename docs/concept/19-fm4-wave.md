# 19: The FM4 and WAVE synths

Read after [14](14-machines.md). STRATA had three synth machines KERN did not: FM4, WAVE MONO and WAVE POLY
(BACKLOG SN12). On 2026-12-13 the owner asked for all of STRATA's remaining features to be started; these
three came through the registry ([14](14-machines.md) MR7) the same day. Paths without a folder are relative
to `kern/`.

Where they come from:

- **WAVE MONO and WAVE POLY** are STRATA's: their DSP was harvested with the VA in 2026-12 and lay dormant in
  `machines/va.cpp` (`VaSettings::make_wave`, `VaVoice::render_wave`), `machines/vapoly.cpp` and
  `machines/wavetable.{hpp,cpp}` (16 tables after the owner's PolyWerk). KERN adds the registry entries, the
  knob tables, the table build at start and the presets. No DSP changed.
- **FM4** is KERN's own code, written while STRATA's source sat on the owner's PC, offline. It came out close
  to STRATA's `dsp/fm.cpp` (the same eight algorithms, square-law index to 2 turns, an index envelope). When
  the PC was back the same day, §6 compared the two and FM4 took STRATA's whole-chain index cap and its
  keytrack (FW4).

## 1. What they are

| Machine | Key | Id | Category | Flags | Code |
|---|---|---|---|---|---|
| WAVE MONO | `WAVE` | 12 | SYNTH | VA, OWN FILTER | `machines/va.cpp` (`VaMono` with `set_wave(true)`) |
| WAVE POLY | `WAVE POLY` | 13 | POLY | VA, OWN FILTER, CHORD, POLY | `machines/vapoly.cpp` (`VaPoly` with `set_wave(true)`) |
| FM4 | `FM4` | 14 | SYNTH | CHORD, POLY | `machines/fm4.{hpp,cpp}` |

The screen says WAVE MONO, as it says VA MONO for the key `VA`. ENERGY: WAVE MONO is a line (as VA MONO), WAVE
POLY and FM4 are pads, as `core/energy.hpp` named them before they came. Each track has its own instance of all
three (`engine/machine_bank.hpp`, pool 0).

**Chords and voices.** VA POLY, WAVE POLY and FM4 share one engine path: CHORD is param 3 on each (the registry
test checks it for every `kMachChord` machine), one key plays the chord's notes, and its NoteOff lets the whole
chord go (`PolyMachine::set_key`, now in `PolyPool` as well). The three draw on one budget of voices (`Engine::kPolyCost`, weighted by machine since the poly bench, [56 §8](56-poly-bench.md#8-the-weighted-budget-built-2026-12-15); it was 16 flat) across
all tracks (`Engine::kPolyCost`): a note past it steals the quietest voice of any of them
(`MachineBank::budget_poly`, `Engine::poly_make_room`). GRAIN, SAMPLER and POLYWERK are outside that budget.
WAVE POLY and FM4 fan their voices across the field as VA POLY does (width 40, `wide_of`).

## 2. WAVE MONO and WAVE POLY

VA MONO and VA POLY's voice, the same envelopes, LP24 filter, sub, drive and glide, with one oscillator
reading a wavetable where the two VA oscillators were. A table is 16 frames that morph into each other;
POSITION picks the frame. The 16 tables: CLASSIC, PWM, SYNC, FORMANT, RESO SAW, HARMONICS, FOLD, PHASE DIST,
FM RATIO, FM TINE, DIGITAL, VOWELS, GROWL, E-PIANO, PLUCK, MALLET (`machines/wavetable.hpp` has how each is
made and why the set is 16 frames by 1,024 samples).

**SCAN** moves each note's position from POSITION towards SCAN END by itself, in time with the tempo: FORWARD,
REVERSE, LOOP, LOOP REV, PING-PONG, RETURN, SINE, RANDOM, DRIFT, or OFF (the position stays where POSITION and
MOTION put it). SCAN RATE is one cycle, from 8 bars to a 1/32, dotted and triplets included. The voice keeps
its own phase, restarted by every note but a slid one, so a chord's voices scan together. The free-running
half of STRATA's SPD byte (16 s to 31 ms, not tied to the tempo) is left off the knob on purpose (FW6).

| Bank | WAVE MONO | WAVE POLY | Byte |
|---|---|---|---|
| SOUND | TABLE | TABLE | 0 |
| | POSITION | POSITION | 1 |
| | SCAN | SCAN | 40 |
| | SUB | CHORD | 30 / - |
| | CUTOFF, RESO, ENV AMT | CUTOFF, RESO, ENV AMT | 2, 3, 9 |
| | GLIDE | RELEASE | 31 / 26 |
| FILTER | SCAN RATE, SCAN END | SCAN RATE, SCAN END | 41, 42 |
| | WARP, DETUNE | WARP, DETUNE | 28, 29 |
| | ATTACK, DECAY, SUSTAIN | ATTACK, DECAY, SUSTAIN | 24, 8, 25 |
| | VOLUME | VOLUME | |

WARP bends each cycle's phase (a knee from the middle to 2 % of the cycle), brighter and more nasal. DETUNE
adds a second reader of the same frames, the pair split around the pitch. What no knob reaches is the
preset's voice (13 §1): MOTION (byte 10, the filter envelope moving POSITION, 64 none), the filter's own decay
(4, 0 ties it to DECAY), the chain's TON (5), the level (11), SCAN's curve (43, 64 straight); WAVE MONO's
RELEASE (26), WAVE POLY's SUB and DRIVE (30, 31). The bank was chosen for playing: the table and its movement
on SOUND under the hand, the envelope on FILTER; MOTION, the least used, went to the voice.

**The tables are built at start**, on the thread that then builds POLYWERK's (`engine/main.cpp`): 16 tables,
2.5 MiB, a piece at a time (`WaveLibrary::step`). 18 ms on the cloud host; the Force is [A82]. A WAVE note
before its table is in plays its sub alone (`VaVoice::render_wave`), and nothing waits. A table is published
to the audio thread only when all of it is written.

**Presets**: STRATA's (`core/sounds.cpp`, tuned in its sound reviews of 2026-11-27 and 11-29 against sample
libraries), byte for byte, since the DSP is the same: 14 for WAVE MONO, 14 for WAVE POLY. Then KERN's own
that show SCAN at work: WAVE MONO TALK BASS, PWM LEAD, DIGI ARP, PLUCK SWEEP, SYNC LEAD; WAVE POLY SWEEP PAD,
FM KEYS, GROWL STAB, DIGI STAB. 20 and 19 with INIT. KERN changes three things: LVL, levelled to -19 LUFS on
`tools/preset_probe`'s phrases as VA's are ([13](13-presets.md)); chords on WAVE POLY's pads and stabs (STRATA
set them per pattern); and two free-running SCAN rates moved to the nearest synced one the knob offers
(DRIFT 2 BARS, SWIRL 1 BAR; FW6). FORMANT's CUT went from 80 to 110 to reach the machine's level. FSU is not
kept: KERN derives it from SUSTAIN, as on VA.

## 3. FM4

Four sine operators in phase modulation. Operator 1 sounds at the note; 2, 3 and 4 at RATIO A, B and C times
it. Operator 4 feeds back on itself. ALGO wires them:

| ALGO | Wiring | Carriers | Good for |
|---|---|---|---|
| 4>3>2>1 | one stack | 1 | the most sidebands: brass, leads, harsh basses |
| 3+4>2>1 | 3 and 4 together into 2 | 1 | the same, rounder |
| 3>2+4>1 | the stack 3>2 and 4 alone into 1 | 1 | basses (4 at x0.5 adds weight) |
| 4>3+2>1 | the stack 4>3 and 2 alone into 1 | 1 | bells |
| 4>3, 2>1 | two pairs | 2 | electric piano (a body and a tine) |
| 4>1,2,3 | one modulator under three carriers | 3 | pads, organs with bite |
| 4>3, 1, 2 | one pair beside two plain carriers | 3 | bright chords |
| 1+2+3+4 | four carriers | 4 | drawbars; FEEDBACK makes 4 a saw |

The modulators share one **index envelope**: INDEX is its peak, MOD DECAY its fall, and the voice's MOD SUS
its sustain. That envelope is the FM sound: a bright strike that mellows to a sine is the electric piano, a
long one the bell. Operators 3 and 4 run at TILT times operator 2's depth (a voice byte; under 1 keeps a
stack's top from going harsh). Velocity moves the index as well as the level (VEL>INDEX, a voice byte):
struck harder, brighter.

**No aliasing past the top**: one cap for the whole chain (`fm4_index_cap`, STRATA's `fm_index_cap` with
TILT): Carson's rule taken through the algorithm, where an operator's band reaches its own frequency plus
(I + 1) times the band of each operator modulating it, so in a stack the bands multiply. The peak index is
held where the highest carrier's band reaches the sample rate (STRATA's measured limit, `kFm4BandLimit`);
every link scales together, so the algorithm keeps its balance and only its brightness falls. A modulator
past 0.45 of the rate gets no index. The cap is recomputed only when the note or a knob moves. FEEDBACK stays
under 0.3 turns, where the loop turns chaotic, and under a quarter of operator 4's own ceiling.

| Bank | Knob | Range | Byte |
|---|---|---|---|
| SOUND | ALGO | the 8 above | 0 |
| | RATIO A, RATIO B | x0.25 .. x16 (24 steps: harmonic, plus x1.41, x2.76, x5.41) | 1, 2 |
| | CHORD | VA POLY's 10 | - |
| | INDEX | 0-2 turns (12.6 rad), square law | 3 |
| | MOD DECAY | 5 ms-5 s | 9 |
| | FEEDBACK | 0-0.3 turns | 10 |
| | RATIO C | as A and B | 29 |
| FILTER | CUTOFF, RESO, F.MODE | the insert chain's filter (default LP12, open) | 5, 6, 7 |
| | ATTACK, DECAY, SUSTAIN, RELEASE | 1 ms-5 s, 10 ms-8 s, 0-100 %, 5 ms-8 s | 24, 8, 25, 26 |
| | VOLUME | | |

The voice (13 §1): LEVEL (11), MOD ATTACK (27, 1 ms-2 s: a slow bloom), DETUNE (28, operators 2-4 up to 20
cents off 1), MOD SUS (30), VEL>INDEX (31), TILT (40), KEYTRACK (41, STRATA's BRT: the index falls with the
key above middle C, up to half per octave, so high notes do not turn to glass; 0 by default). FM4 has no filter of its own; the insert chain's is on
the FILTER bank, as on the drums.

**Presets**: STRATA's 12 mapped onto FM4's knobs (§6): E-PIANO, BELL, CHIME, MALLET, GLASS, FM BASS, ORGAN,
BRASS, PAD, DRONE, BLIP, DUB STAB; then KERN's own TINE EP, GLASS BASS, METAL STAB, DIGI CHORD. 17 with INIT,
levelled to -19 LUFS; BRASS, PAD and DUB STAB on a chord.

**Cost** per sounding voice and sample: four `sin_turns`, four phase adds, the routing's multiply-adds; per
16-frame slice one `semitones` and one envelope step, plus the cap's 16-step bisection when the note or a
knob moved (every slice under vibrato). 04's line budgets 12 us a voice a
block NEON-shaped, 30 scalar; the Force is [A81].

## 4. Tests and levels

- `tests/test_machines_fm4.cpp`: the registry entry, every knob's bytes against the machine's decoding, pitch
  (A4 within 1 Hz), INDEX and FEEDBACK brightening, the index envelope falling to a pure sine, every algorithm
  at the ratio extremes and full index on four notes finite and bounded, one-shot, gate, release, a
  retrigger and a choke with no step larger than the waveform's own, a chord under one key let go by its
  NoteOff, the shared budget with a VA POLY track (never past 16), 0 allocations over 600 blocks.
- `tests/test_machines_wave.cpp`: both registry entries, TABLE, SCAN and SCAN RATE bytes, the build while a
  voice plays (sub alone first), pitch, TABLE and POSITION changing the sound, SCAN's travel at 120 BPM, every
  preset finite and bounded, a chord, 0 allocations.
- `tests/test_machines_registry.cpp` and `test_presets` cover them with every machine; the engine's click and
  quality tests run over every machine id.
- `tools/preset_probe --only FM4` (or `"WAVE MONO"`, `"WAVE POLY"`): every FM4 preset within 1.5 dB of -19
  LUFS on 2026-12-13. Six WAVE presets stay under it with LVL at the top, as STRATA noted for its own: WAVE
  MONO RESO (-4.7 dB), DIGI and HARM BASS (-1.8), WAVE POLY MALLET (-2.5) and PLUCK (-6.0, short notes). The
  listening tours are in the project's files (`kern/audio/presets/`).

## 5. Work

| Id | What | Status |
|---|---|---|
| FW1 | The three machines in the registry, the table build, presets, tests | **Done** 2026-12-13 |
| FW2 | Screens: SOUND's knob labels, the browser's SYNTH and POLY rows, OLED 1; SOUND's right column (the FM4 page, the WAVE pages) | Knob labels, browser rows and OLED 1 generic from the catalogue and the param tables. SOUND's right column **Done** 2026-12-13 (*design*, branch ui-sound-pages, desktop demo; `kern/ui/DESIGN.md` "GRAIN, FM4 and WAVE columns"): FM4 draws ALGO's wiring as a diagram (carriers on the OUT rule, each operator's ratio, operator 4's feedback loop), the shared index envelope and the amp envelope; WAVE MONO and WAVE POLY the table, SCAN as the position over two cycles of SCAN RATE between POSITION and SCAN END, WARP's phase bend with DETUNE, the amp envelope (`ui/app/machine_views.hpp`, `test_ui_machine_views`). Not in the view yet: the frames' shapes, each voice's scan phase, FM4's voice bytes (MOD ATTACK, MOD SUS, TILT) |
| FW3 | Force bench: FM4 with 8 voices, WAVE POLY with 8, the table build's time | **Next** on the device [A81] [A82] |
| FW4 | Compare FM4 and the WAVE presets with STRATA's once the owner's PC is back | **Done** 2026-12-13 (§6): STRATA's chain cap and keytrack in FM4, STRATA's presets ported |
| FW5 | The owner's listen: the three tours, then on the Force | **Owner** |
| FW6 | SCAN RATE free-running (STRATA's SPD bytes 0-63) | **Idea** |
| FW7 | FM4 per-operator levels and envelopes (a page of its own) | **Idea**, if the shared index envelope proves too narrow |

## 6. FM4 against STRATA's FM (FW4)

STRATA `db936ae`, `dsp/fm.{hpp,cpp}`, `dsp/fmloops.ti.c`, `core/sounds.cpp`, read 2026-12-13 from the owner's
PC (read only). Its voice was built beside FM4 in the cloud (both at 44.1 kHz, velocity 127, no insert chain)
and each of STRATA's 12 presets rendered on both, its bytes mapped onto FM4's knobs:

| STRATA | FM4 |
|---|---|
| ALG, IDX, VEL | ALGO, INDEX, VEL>INDEX: the same algorithms and laws |
| RAT (0.5 1 2 3 3.5 4 7 14) + FIN, CAR (1 0.5 2 3 4) | RATIO A = RATIO C = RAT, RATIO B = CAR; operator 1 stays at x1 |
| DET (pair detune, 0-25 cents) | DETUNE, 0-20 cents, spread over operators 2-4 |
| FBK (0-0.22 turns) | FEEDBACK x 0.22 / 0.3 |
| IEN (the share of the index the envelope moves), ISU | MOD SUS = 1 - IEN + IEN x ISU |
| the index envelope: the amplitude's attack, 0.35 of its decay and release | MOD ATTACK = ATTACK, MOD DECAY = 0.35 DECAY |
| DEC, ATK, SUS, REL (VA's curves) | DECAY, ATTACK, SUSTAIN, RELEASE at the same seconds |
| BRT | KEYTRACK (new, byte 41) |

Octave bands 250 Hz-8 kHz of the first 370 ms and of the next 370 ms agree within 1-2 dB for every preset
down to -50 dB; under that FM4 has a floor near -85 dB (inaudible) where STRATA's reaches -120. Two
differences mattered, and FM4 took STRATA's answer for both:

- **Aliasing.** FM4 held each modulator under its own ceiling, which misses that bands multiply along a
  stack. On algorithms 4>3>2>1, 3+4>2>1, 3>2+4>1 and 4>3+2>1 at INDEX 90-127 the strongest folded component
  under 5 kHz sat 9-17 dB under the strongest harmonic from C5 up (louder than the harmonics at C7); STRATA's
  sat 32-55 dB under. With STRATA's whole-chain cap FM4 matches or beats STRATA at every point measured (5
  algorithms x 3 indices x C3-C7).
- **Keytrack.** 10 of STRATA's 12 presets use BRT (30-60), so their high notes stay round. FM4 had no
  equivalent; KEYTRACK is now a voice byte, 0 unless a preset sets it.

What FM4 has that STRATA's FM has not: 24 ratios for three modulators (inharmonic x1.41, x2.76, x5.41), a
separate index decay, attack and sustain, TILT, velocity on the level as well as the index, chords. What
STRATA's has that FM4 has not: CAR, operator 1 below or above the note (x0.5-x4), and a 1024-point table sine
with an integer phase (cheaper on TI's DSP; on the Force FW3 measures whether FM4's polynomial needs it).

The WAVE pair needed no DSP comparison: KERN's is STRATA's code. Its presets came over byte for byte (§2).
