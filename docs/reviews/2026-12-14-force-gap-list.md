# Force gap list 2026-12-14: what the stock Force does that KERN does not yet

The owner, 2026-12-14: "If we compare features to the Force itself, what is missing?" This note lists the
gaps, grouped by area and weighted for live performance first, then sound. Every gap has a row in
[BACKLOG.md](../BACKLOG.md) (connections are also in its §2.7a): an existing row where one covers it, otherwise a new **Idea** row added with this note.

**Method.** The Force side comes from Akai's v1.0 guide and the launch reviews already read for
[10](../concept/10-force-workflow-study.md) [V:S14] [V:S15] [V:S16], the 3.0.5 news [V:S17], the release notes
and news of firmware 3.1, 3.2, 3.3, 3.5, 3.6 and MPC OS 3.10 [V:S29] [V:S30] [V:S31] [V:S32] [V:S33] [V:S34], and
a retailer's spec page [V:S35]. These are Akai's and the press's claims, not checked on the owner's unit. The
3.6 news does not say which of its features reach the Force [V:S33]; rows citing it say so. The KERN side is
`main` at `5fe5941` and the backlog of that commit.

**Weight.** **L** = matters for playing live (the owner's first priority), **S** = sound, **P** = production and
editing at home, **-** = low. Within a group the rows run from the heaviest down.

## 1. Clips, song and launching

| Gap | Force | KERN today | Weight | Row |
|---|---|---|---|---|
| Launch one track's clip alone; per-clip launch mode (toggle, trigger) and quantize | The 8 x 8 clip matrix [V:S14 p.105] | A pattern launches all tracks; mutes do the rest | L | WM17, PS2 (CLIP) |
| Follow actions: after N bars play next, previous, random, another, or stop | Per launch row since 3.5 [V:S29] | Chain END: LOOP, LAST, STOP (SQ12) | L | **LV37** new |
| Tempo change carried by a launch; tempo automation | Row launch with a tempo, tempo automation in the arrangement [V:S29] | Sections carry a tempo (SQ7); TEMPO GLIDE between projects (LV29) | L | LV24 |
| Time signature other than 4/4 | Per project since 3.6 [V:S33] | One meter per project (SQ13 done, [48](../concept/48-time-signatures.md)); per pattern is SQ13b | P | **SQ13** done |
| Automation over the song (a filter sweep across a section) | Arranger with automation lanes since 3.0.5 [V:S17] [V:S29] | Locks and motion lanes live in patterns (LV34); sections set scene, morph, energy; **song lines on the macros and MASTER knobs since 2026-12-14** ([27](../concept/27-song-automation.md)); effect and track parameters have none | P | **SQ14** Done (engine) |

## 2. Performance controls

| Gap | Force | KERN today | Weight | Row |
|---|---|---|---|---|
| Input looper: record the inputs, overdub a layer each cycle, start on a threshold, export the loop | Looper [V:S14 p.199], export to audio tracks since 3.5 [V:S29] | The master looper (ST2) repeats the output; nothing records the inputs in a loop | L | **SM19**: **Done** 2026-12-14 ([31](../concept/31-input-looper.md)); KERN LOOP (PS4) later |
| Crossfader between tracks: ASSIGN A / B put tracks on a side | Assign A / B + track button [V:S14 p.9, p.16] | The fader morphs scene A to B (LV5); ASSIGN A / B recall scenes (UI18) | L | **LV38**: **Done** 2026-12-14 ([37](../concept/37-crossfader-cue.md)) |
| Crossfader curve | Linear, exponential, logarithmic [V:S14 p.211] | XF CURVE: LINEAR, EXPO, LOG [A107] | L | UI9 item 10: **Done** 2026-12-14 ([37](../concept/37-crossfader-cue.md)) |
| Solo as cue to the headphones, cue mix | SHIFT + MUTE / SOLO [V:S14 p.9, p.32] | SHIFT + SOLO sets SOLO CUE; the cue pair carries the cue mix [A68] [A108] | L | LV22, AU9: **Done** 2026-12-14 ([37](../concept/37-crossfader-cue.md)) |
| External controllers mapped to KERN parameters (MIDI learn) | Since 3.1 [V:S30] | Only the MIDI machine sends; nothing incoming maps to parameters | L | **SM20** Done (knobs and faders; buttons are ML3) |
| 16 LEVELS: one sound across the pads by velocity, tune, filter or decay | 16-level scale for the Force in 3.10 [V:S34] | The drum layout has 8 velocity rows a track (LV31) | L | **LV39** new |

## 3. Sync, MIDI and I/O

| Gap | Force | KERN today | Weight | Row |
|---|---|---|---|---|
| MIDI in: notes and CC from a keyboard play and record a track; one channel per track (MIDI Multi); MIDI Thru | MIDI Multi since 3.0.5 [V:S17]; per-track input channel filters in 3.6 [V:S33] | MIDI out per track (SM8); notes and CC in open | L | SM14 (notes and CC in), **SM22** new (Multi, Thru) |
| CV / Gate out to modular gear | Configurable CV / Gate outputs [V:S35] | None; how the jacks are driven is unknown | - | **SM23** new; the panel listing SM18 |
| USB audio interfaces, multichannel | Up to 32 audio tracks over USB since 3.1 [V:S30] | ADA2 only, 4 out, 2 in [V:S12] | - | SM15 |

Ableton Link is skipped (owner, 2026-12-14). SM23 and SM15 hold only if what Akai's kernel already exposes
reaches the jacks from userspace: no driver work (CLAUDE.md).
| Outputs 3/4 for a track or a cue | Four outputs, solo cue on 3/4 [V:S14 p.32] [V:S35] | Cue mix on the cue pair (CUE OUT 3/4 or 1/2) while a track is cued; the other pair, and both with no cue, carry the main mix; a track to its own output is not built | L | AU9: cue **Done** 2026-12-14 |
| Input as a mixer channel with effects | Audio tracks with monitoring off, on, auto [V:S14 p.50-58] | INPUT takes only (SM2) | L | SM3 |

## 4. Sound: instruments

| Gap | Force | KERN today | Weight | Row |
|---|---|---|---|---|
| Keys: electric piano, organ, string machine, tape-replay keys | Electric, Stage Piano / Organ, Solina, Mellotron [V:S30] [V:S31] | VA POLY, FM4, WAVE, PolyWerk; STRING planned (SN12) | S | **SN24** new, SN12 |
| Acid bass: accent and slide in the 303 manner | Bassline [V:S35] | SubWerk has slide (SN6); no accent | S | **SN25** new |
| Sampler depth: round robin, layer crossfade, two filters, unison, a modulation matrix | Keygroup XL: two filters, LFOs, unison, 32-cell matrix, 8 layers [V:S29]; layer crossfade in 3.6 [V:S33] | SAMPLER: velocity layers by file name (SM6); LFO shapes and two MOD slots planned (SQ6) | S | **SM24** new, SQ6 |
| Paid AIR / NI plugins, expansions, factory sounds | Plugin support in 3.5 [V:S29] | Not possible: Akai binaries and content (CLAUDE.md); KERN's own machines are the answer | - | **SN26** new (No) |

## 5. Sound: effects and mixing

| Gap | Force | KERN today | Weight | Row |
|---|---|---|---|---|
| Group buses: several tracks into one fader with its own inserts (drums, music) | Submix tracks; automation on buses since 3.1 [V:S30] | A fixed drum bus in the master (SN10); returns A-D | L, S | **FX11** new |
| Vocal effects: pitch correction to the key, doubler, harmonizer | Vocal Tuner, AIR Doubler, AIR Harmonizer since 3.1 [V:S30] | None; the project key exists (WM1) | S | **FX12** new |
| More effect types: amp and cabinet, multitap delay, half speed, vinyl wear | AIR Amp Sim, Flavor [V:S31]; Multitap [V:S32]; Half Speed, Diffuser Delay [V:S30] | FX1-FX3 types; FX9's phase 2 list | S | **FX13** new, FX9 |
| Tuner for guitar or bass on the input | Instrument tuner since 3.2 [V:S31] | None | - | **UI25** new |

## 6. Samples and export

| Gap | Force | KERN today | Weight | Row |
|---|---|---|---|---|
| Sample editing on the unit: chop by transient, threshold or beats, BPM detection, normalize, trim and fades to a new file | Sample edit, BPM detection [V:S35] | Non-destructive START, LENGTH, equal SLICES (SM6) | P | **SM25** new |
| Export: the song or a pattern to WAV faster than real time, per-track stems; MIDI files in and out | Expanded export, pad stems [V:S29]; MIDI file load and export since 3.1 [V:S30] | JAM REC in real time (ST6), RESAMPLE takes (SM2) | P | **SM26** new |
| Stem separation (vocals, bass, drums, other) | Since 3.5, paid licence, about 200 MB RAM [V:S29] | None | - | **SM27** new |
| Linear audio tracks on a timeline | Audio tracks, disk streaming [V:S30] | Not a goal: "being a DAW" is a non-goal ([06](../concept/06-risks-and-nongoals.md)) | - | **SM28** new (No) |

## 7. Editing on the screen

| Gap | Force | KERN today | Weight | Row |
|---|---|---|---|---|
| Note grid (piano roll) and event list on the touchscreen | Grid and List Edit [V:S29] | Step editing on pads and Q-Links | P | **SQ15** new |
| Chords on a step | Piano-roll editing [V:S16]; melodic step mode itself is monophonic [V:S15] | One note a step (03 §3); chord machines play stacks (WM2) | S | **SQ16** new |
| Quantize and humanize after recording, with strength | Quantize of recorded notes (not in the guide pages read for S14) | Record quantize while recording (LV19) | P | **SQ17** new |
| Progressions and Tonnetz pad layouts | NOTE layouts [V:S14 p.44-47] | KEYS, DRUMS, CHORDS layouts (LV31, WM2) | L | **LV40** new |
| Reading MPC or Ableton Live projects; Live control mode | Live import [V:S17], MPC2 import [V:S29], Live control [V:S35] | Not a goal ([06](../concept/06-risks-and-nongoals.md)) | - | **SN26**, **SM28** cover the No rows |

## 8. Where KERN is already past the stock Force

So the list reads in proportion: parameter locks with conditions and retrigs on every track (SQ1), scenes with a
morph and eight stored scenes (LV5, ST4), perf FX on pads with DEPTH and TIME (ST2, LV35), ENERGY and global
TRANSPOSE (ST3), MUTATE and GEN (ST8, ST9), CAPTURE of what was played before REC (LV36), panic, set list with
preload and tails across project changes (LV33, LV23, LV29), and Q-Link pickup and saved-value recall (LV6, LV15).

## 9. Recommended order

Live first: follow actions (LV37), MIDI in with Multi (SM14, SM22), the input looper (SM19), group buses (FX11),
crossfader between tracks (LV38), MIDI learn (SM20). Sound
next: keys machines (SN24), sampler depth (SM24), vocal effects (FX12). The rest waits for the owner's order.
