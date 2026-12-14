# 12: The Werk synths as KERN machines

Read after [09](09-mvp-plan.md) and [04](04-performance.md). The owner's two synth plugins for the Force,
PolyWerk and SubWerk [V:S7], become KERN machines: PolyWerk first, SubWerk next (the owner's decision,
2026-12-12). This document says what carries over unchanged, what the seam to KERN's engine needs, what it
costs, and the work in order. Paths without a folder are relative to `kern/`.

## 1. The two synths

| | PolyWerk (`<DEV>\PolyForce`, 0.0.7, `17acd01`) | SubWerk (`<DEV>\SubForce`, 0.0.11, `f51869f`) |
|---|---|---|
| What | 8 voices; 2 wavetable oscillators with up to 8x unison, subs, noise; 2 filters (LP, BP, HP, notch, peak, comb, vowel) serial or parallel; 2 ADSRs, 2 LFOs, a 12-slot mod matrix, 4 XY axes | Analog-style monosynth (Mono and Duo): 2 oscillators with a variable wave, sync, sub, noise; mixer feedback; 4-pole ladder with Multidrive; 2 DAHDSR envelopes; 2 mod busses up to audio rate; an Analog knob for drift and jitter |
| DSP | `dsp/synth.*`, `wavetable.*`, `simd.h`, `mod.h`, `tuning.*`: 3,800 lines | `dsp/synth.*` and 8 headers: 2,200 lines, 2x oversampled |
| Presets | 205 factory presets in 14 categories, text `key=value` (`.pfp`) | About 100 factory presets in 7 categories |
| Parameters | 528 (`surface/params.lock`) | 156 |
| Cost on the Force | p99 of a 2902 us block, inside MPC: 8 voices 4.3%, 8 x 4 unison 6.4%, 8 x 8 9.2% [V:S7 PolyForce/docs/PERFORMANCE.md] | 2.8-3.6% average, 3.3-4.2% p99 for one note [V:S7 SubForce/docs/PERFORMANCE.md] |
| Licence | MIT, Copyright (c) 2026 Devko: the owner's code and content; nothing of Akai's | the same |

The GitHub copies (`Devko/PolyWerk`, `Devko/SubWerk`) are older than the folders on the owner's PC; the PC
folders are the source.

## 2. What carries over unchanged

- **The engine directory.** Each plugin keeps its DSP in `dsp/`: "no VST, no files, no threads", rendering a
  `Patch` for a set of notes [V:S7 PolyForce/docs/ARCHITECTURE.md]. Nothing on the audio thread allocates,
  locks or throws after construction.
- **The interface.** `Synth(sampleRate)`, `setPatch`, `noteOn(note, vel)`, `noteOff`, `pitchBend`,
  `polyAftertouch`, `allNotesOff`, `reset`, `setTransport`, `render(outL, outR, n)` for any `n`. That is
  close to KERN's `Machine` (`machines/track.hpp`): `trigger`, `release`, `release_all`, `kill_all`,
  `render_add`.
- **44.1 kHz.** Both default to 44,100 Hz, KERN's only rate [V:S13]. The comb filter's 4096-sample line
  reaches down to 10.8 Hz at that rate.
- **The block.** PolyWerk's control chunk is 32 frames and SubWerk's control step 8; both divide KERN's 64
  (ADR-0005).
- **The compiler flags.** Checked 2026-12-12 on x86 (GCC 11.4): every file of both `dsp/` folders compiles
  under KERN's engine flags, `-std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra`. One warning,
  `-Wmaybe-uninitialized` at `PolyForce/dsp/synth.cpp:386-387`. A first render: 8 notes x 4 unison of
  PolyWerk's default patch and one SubWerk note, 4 s each in 64-frame blocks, gave finite samples with
  peaks 1.04 and 0.46.
- **NEON.** `dsp/simd.h` is the vector layer ADR-0001 already names for the harvest.

## 3. The seam to KERN's engine

**3.1 One adapter per synth.** `machines/werk/polywerk.{hpp,cpp}`, a `PolyMachine` that owns a `pf::Synth`.
The vendored `dsp/` goes to `third_party/polywerk/` unchanged, with its LICENSE, like enaga-dsp. Changes to
the vendored code are marked in place, as `third_party/enaga-dsp` does.

**3.2 Stereo.** KERN machines are mono, except a POLY track with WID up, which renders through
`render_add_stereo` into a stereo insert chain (`machines/track.hpp`, `engine.cpp`'s `VaPoly && stereo()`
branch). PolyWerk is stereo by design (unison width, oscillator pan). The engine's branch becomes "the
machine renders stereo" (a virtual `Machine::stereo()`), so PolyWerk always takes the pair path and KERN's WID
is not used on it.

**3.3 Sample-accurate notes.** KERN triggers on the frame inside the block (`Trig`, a gate length in frames).
The adapter renders up to the trigger's frame, calls `noteOn`, renders on; a gate counts down in frames and
calls `noteOff` on its frame. `Trig.slide` becomes Legato glide on a mono patch.

**3.4 What KERN keeps for itself.** PolyWerk's arpeggiator, step sequencer and shape sequencers (`notegen.*`)
are not taken: KERN's sequencer, arp and track LFO stay the only ones. The preset's own LFOs, mod matrix and
envelopes stay inside the machine. KERN's LFO on TUNE reaches the synth as `pitchBend` with a fixed range
(or a pitch offset added to `Synth`, a marked change). Pad pressure ([V:S18]) goes to `polyAftertouch`, which
the presets' matrix already routes.

**3.5 The insert chain.** PolyWerk has its own two filters, so its tracks prepare the chain in tone mode, as
the VAs do (`InsertChain::prepare(..., tone)`, `machines/chain.hpp`): the chain's drive is off and its
filter is the TON tone control. Pan and sends stay.

**3.6 Memory and how many.** A `pf::Synth` takes its comb lines once: 8 voices x 2 filters x 2 channels x
4096 floats, 512 KiB. `TrackRt` holds one of every machine inline for each of 64 tracks; inline, PolyWerk
would cost 32 MiB. So PolyWerk instances live in a pool of 4, taken when a track picks the machine and given
back when it changes machine. A fifth refuses with a toast. 4 instances at 8 x 4 unison cost about 26% of one
core by [A39], beside the engine's 6-9% [A27], under the 70% guard (`Engine::kCpuGuard`).

**3.7 The wavetables.** PolyWerk computes its 30 built-in tables: Classic at load, the rest on first use, on a
loader thread [V:S7 PolyForce/docs/ARCHITECTURE.md]. All 30 take 13.7 MiB and 224 ms on an x86 desktop
(measured 2026-12-12); on the Force several times that. KERN builds them on a non-real-time thread at engine
start, Classic first, and publishes each by an atomic pointer, as the plugin does; a track whose table is not
built yet plays Classic until it is. User wavetables (Serum WAVs) are left for later. KERN's own 16 WAVE
tables (`machines/wavetable.cpp`, already harvested from PolyWerk's recipes) stay with VA.

**3.8 The voice budget and CPU guard.** The engine's `kPolyVoiceBudget` and `shed_poly_voices` cover VA
POLY. PolyWerk has its own guard, `Synth::shedTails` (release tails, quietest first). The adapter answers the
budget calls from `voiceInfo`, and the engine's shed calls `shedTails`.

**3.9 DC.** PolyWerk's Dirty engine leaves a steady DC offset: its saturation inside the filter loop is
asymmetric. Measured 2026-12-12 on x86 (`tests/test_machines_polywerk.cpp`): up to 12% of the RMS on an
8-note chord (LP12, RES 0.8), 2-4% on one note; Clean and Normal stay under 0.01 absolute. The adapter runs a
one-pole DC blocker on its output (about 5 Hz), so a Dirty pad does not eat headroom or thump on a mute. The
plugin has the same offset inside MPC.

## 4. The player's view: a preset and 15 knobs around it

PolyWerk's 528 parameters do not fit KERN's control grammar (ADR-0010: 4 Q-Link banks of 8, SOUND, FILTER,
FX, TRIG, `core/params.hpp`). A PolyWerk track is **a preset plus knobs that move it**. SOUND knob 1, PRESET,
steps through PolyWerk's 205 factory presets; the preset is the whole `Patch`. The other 14 sound knobs are
offsets: at their centre the preset plays exactly as PolyWerk plays it, and turning one moves that value of
the preset (CUTOFF by up to 4 octaves either way, the times by up to x16 or /16, the rest by up to their full
range, clamped). So browsing presets always lands on the preset's own sound, and a knob turned on one
preset means the same move on the next. WAVE and UNISON start with PRESET (the preset's own), then fixed
choices. Every knob, PRESET included, locks per step and lives in scenes like any other parameter; a scene
crossfade switches PRESET at 50% as it does every stepped parameter (`core/project.cpp`). FX and TRIG are
KERN's as on every machine. Changed on 2026-12-12 from absolute knobs that a preset pick would have had to
move: offsets need no project format change and no knob jumps.

| Bank | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| SOUND | PRESET (205) | TUNE (+-24 st) | WAVE (preset, 6 shapes, 30 tables) | POSITION | DETUNE | UNISON (preset, 1-4) | OSC 2 | DRIVE |
| FILTER | CUTOFF (+-48 st) | RESO | ENV AMT | ATTACK | DECAY | SUSTAIN | RELEASE | VOLUME |

PRESET is no TrackParams byte (205 > 128): the engine reads its index (`kTgtPreset`, as VA POLY's CHORD) and
hands the machine the preset. VOLUME is KERN's own (bank 1 knob 8 on every machine). The other 14 are in
TrackParams bytes 0-3, 8, 9, 11 and 24-30, which the insert chain does not read in tone mode
(`machines/werk/polywerk.hpp`, `kKnobByte`). UNISON stops at 4: 8 x 4 is 6.4% of a block, 8 x 8 is 9.2%
[V:S7]; a preset with more plays 4. Pad pressure moves CUTOFF, as on every machine with one.

The presets are converted at build time by `tools/polywerk_presets.cpp`, which runs PolyWerk's own preset
rules (`plugin/patch_map.cpp`: defaults, then the preset's values) against a PolyWerk checkout and writes
`machines/werk/polywerk_presets.inc` (the patches) and `core/polywerk_presets.inc` (names and categories).
The engine reads no preset files. Presets in PolyWerk's Arp & Seq category keep their sound; their
arpeggiator and sequencer settings are dropped (KERN's arp plays them). All 205 sound through the machine
with no silent, clipping or offset one (`tests/test_machines_polywerk.cpp`, 2026-12-12).

SubWerk has the same shape (W6, 2026-12-12):

| Bank | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| SOUND | PRESET (108, default INIT BASS) | TUNE (+-24 st) | WAVE 1 | WAVE 2 | OSC 2 | SUB | NOISE | FEEDBACK |
| FILTER | CUTOFF (+-48 st) | RESO | ENV AMT | DRIVE | ATTACK | DECAY | RELEASE | VOLUME |

All offsets around the preset, in the bytes POLYWERK uses (`machines/werk/subwerk.hpp`, `kKnobByte`).
ATTACK, DECAY and RELEASE move both envelopes by the same factor, so a preset's filter-to-amp shape stays.
Against the first plan, OSC 2 (its level) replaces OSC 2 BEAT, because Init and many presets have oscillator
2 at 0, where WAVE 2 and BEAT do nothing; ANALOG stays the preset's, because PRESET took a slot. SubWerk is
mono: the mono path, the chain in tone mode (TON 64). Each track is its own analog unit (`Patch::unit` =
track + 1), so two SubWerk tracks never sound identical. A slid step plays legato: SubWerk glides at least
55 ms into it without a new attack, as VA does; a new unslid step replaces the sounding one. TUNE and the
LFO on TUNE reach it as `Patch::tune`, the one marked change in `third_party/subwerk`. A pool of 8 synths
is the CPU cap (one note about 3% of a block on the Force [V:S7]); a ninth track gets a toast. The presets
are converted by `tools/subwerk_presets.cpp` with SubWerk's own preset rules; one name is shortened to fit
17 characters (OCT FIFTH DRIVE). All 108 sound through the machine with none silent, clipping or offset
(`tests/test_machines_subwerk.cpp`, 2026-12-12).

## 5. Personalities

- **STEP** and **CLIP**: a machine on a track like any other; nothing personality-specific.
- **DRONE**: SubWerk's droning oscillator 2 and PolyWerk's pads with held notes are natural sources.
- **GEN**: sends notes only; it plays whichever machine the track has.
- **DRUM** and **LOOP**: not affected.

## 6. Work, in order

| # | Step | Touches | Owner | Size |
|---|---|---|---|---|
| W1 | Vendor PolyWerk's `dsp/` into `third_party/polywerk/`; `tests/test_machines_polywerk.cpp` renders every filter type in each engine mode at 44.1 kHz in 64-frame blocks (finite, peak in range, DC), checks release, determinism and no allocation after construction. **Done 2026-12-12** | `third_party/`, `tests/`, Makefile | this thread | 0.5 day |
| W2 | `machines/werk/polywerk.*`: the adapter (3.1-3.5, 3.8), the pool of 4 (3.6), the table builder thread (3.7) | `machines/`, `engine/` | engine owner, or this thread after an OK | 1-1.5 days. The machine, tables and pool exist (`machines/werk/polywerk.*`, tested); the engine wiring waits |
| W3 | Preset conversion tool and tables; PRESET knob; knobs as offsets around the preset (section 4). **Done 2026-12-12** | `tools/`, `core/params*`, `machines/werk/`, `engine/` | this thread | 0.5 day |
| W4 | `MachineId::PolyWerk` and its 32-parameter table are done (673b577 and W3); left: the SOUND page shows the preset's name and category big and browses by category (`polywerk_preset_name`, `polywerk_preset_category` in `core/params.hpp`) | `ui/app/sound.cpp` | design thread | 0.5 day |
| W5 | Device bench: 1-4 PolyWerk tracks at 8 x 1 and 8 x 4, p99 of KERN's 64-frame block; settles [A39] for PolyWerk. **2026-12-13, card 5e55e2b: the owner's listen passed (no clicks after e9ba80b, 2bbd8d7, 883677c); one Werk track about 10 % CPU by his reading** [V:owner]. Not yet a p99 per track count, so [A39] stays open | Force run, read-only | this thread, run by the owner | 0.5 day |
| W6 | SubWerk: W1-W5 again for `sf::Synth` (mono, no pool needed beyond a cap). **Machine, presets and engine wiring done 2026-12-12** (aedc3c5 and the wiring commit after it); the device bench waits for W5's run | the same | the same | 1-1.5 days |

## 7. Open points

- **The adapter's engine changes** (the stereo flag, the pool, `MachineId`) are in the MVP thread's files
  ([11 §1](11-live-set-flow.md#1-scope-and-conventions)); W2 waits for its click fixes to land.
- **Pool size**: 4 is a guess from [A39]; W5 measures it.
- **Pitch modulation**: bend with a fixed range, or a pitch offset added to the vendored `Synth`: decided in
  W2, whichever leaves the vendored code least changed.
