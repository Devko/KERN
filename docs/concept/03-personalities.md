# 03: Personalities (the STEP specification and the dropped ideas)

**Status, 2026-12-14.** The owner dropped the personalities: KERN is one instrument, with no personality switch ([ADR-0008](adr/0008-personality-composition.md), superseded). What stays valid here: §3 is the specification of STEP, which is KERN's data model and control map; §4 (CLIP) and §5 (GEN) are concepts whose built parts are ordinary features of that one instrument ([47](47-clip-personality.md), [30](30-clip-launch.md), [20](20-mutate-gen.md), [50](50-gen-song.md)); §6 (DRUM, LOOP, DRONE) is ideas only and nothing is planned from it; §1 and §7-§8 describe the plan that was dropped. The file and section names stay so that links keep working.

Originally: one engine, six focused instruments. This document defines the split between the shared core and a
personality, fully specifies KERN STEP, KERN CLIP and KERN GEN, and sketches KERN DRUM, KERN LOOP and
KERN DRONE. All mappings follow the control grammar and global assignments of
[08](08-interaction-model.md) (ADR-0010); the tables below list only what a personality defines.

CPU figures are **estimates** from [04 §2](04-performance.md#2-cpu-budget), as a share of the render
capacity of three cores (about 3,050 us per 64-frame block) [A27, A39].

## 1. Core and personality modules

| Shared core (`kern-core`, one library) | Personality module (one per personality) |
|---|---|
| Platform layer; audio engine (block loop, parallel render, mixer, two send buses, master); machine library; clock and sync | Engine configuration: track count, machine set, voice pools |
| Sequencer core: steps with parameter locks and conditions, clips, launch quantization, scheduler, arrangement record | Its data sections in the project (ADR-0008) and their commands |
| Sample pool, streaming, audio input capture | Control map tables and handlers ([08 §9](08-interaction-model.md#9-control-maps-as-data)) |
| Project storage (core sections), undo | Q-Link pages and banks; crossfader target |
| Control-map runtime: action registry, dispatcher, LED/pad/OLED shadow, the global assignments | Screen pages specific to it |
| UI kit and shared pages: browser, mixer, menu, project, settings, SHIFT overlay | Its usability task list ([08 §10](08-interaction-model.md#10-testing-usability)) |
| Shared surface components: 32-step grid, scale-locked keys, XY field, 8 x 8 launch matrix | |

`make PERSONALITY=<name>` links the core with one module (ADR-0008, superseded 2026-12-14: KERN has no personality switch and DRUM, LOOP and DRONE are dropped; §6 stays as ideas). The shared components are why the same
gesture looks and works the same everywhere: STEP, CLIP and GEN use one step-grid component, CLIP and GEN one
launch-matrix component.

## 2. Machines available to every personality

Harvested from STRATA ([00 §5](00-current-state.md#5-harvest-plan-and-effort-per-module)) and the Werk plugins:

| Family | Machines |
|---|---|
| Drums | Kick, snare, hat, perc, click |
| Synths | VA (mono), VA POLY, FM (4-op), FM POLY, wavetable, plucked |
| Samples | Sample (one-shot, loop, slices), grain, looper |
| Texture | Ambient, freeze |
| Per-track insert chain | Filter, drive, bit reduction, EQ (STRATA `chain`) |
| Buses and master | Send A reverb, send B delay; master filter, compressor, limiter |
| Modulation | 2 LFOs per track, envelopes, mod slots |
| Perform | Beat repeat, tape stop, mute groups, scenes A/B |
| MIDI | Any track can be a MIDI track (DIN or USB host) |

## 3. KERN STEP

**Purpose.** A step-sequencing groovebox for building and performing patterns: drums, bass and chords on 16
tracks, with parameter locks, conditional trigs, scenes and live mutes. The first personality (M4).

**Data model.**

- Project: tempo, 16 tracks, 128 patterns (A-P x 8), scenes A and B, a chain (song) list.
- Track: machine and sound, insert chain, sends, 2 LFOs, MIDI out option, its share of the pattern's swing
  (0-100 %, SQ11).
- Pattern: per track up to 64 steps, its own length, speed (1/4x, 1/2x, 1x, 2x) and play mode (FWD, REV,
  PING, RND); and per pattern its swing (50-75 %, the MASTER SWING knob edits the playing pattern's) on a
  1/16 or 1/8 grid (SQ11). The steps sit in a shared pool of 4,096 pages of 16 steps (1.7 MB; twice the old
  16 patterns x 64 tracks x 32 steps), taken as steps are written: a full matrix of 128 x 64 x 64 steps would
  be 13.6 MB a copy, and the engine keeps three copies plus undo.
- Step: trig, note, velocity, length, micro-timing (+-23 of 24 sub-steps), condition (probability, fill,
  not fill, 1:2 ... 4:4, first), retrig (rate, count), up to 8 parameter locks.

**Matrix modes** (pads):

| Mode | Rows 1-4 | Rows 5-8 |
|---|---|---|
| STEP SEQ (home) | 32 steps of the selected track; tap = trig on or off; hold = target (G1) | Scale-locked keys for the selected track; hold a step + press a key = note lock |
| MATRIX | Multi-track grid: 8 tracks (rows 1-8) x 8 steps (columns); arrows move the window across steps and track banks | (same grid) |
| NOTE | Full 8 x 8 scale-locked keys for the selected track (fourths or chromatic); or, LAYOUT DRUMS (LV31), a column a track of the bank, rows = 8 velocities soft to 127 ([08 §6](08-interaction-model.md#6-pads)) | |
| CLIP | The live layout (LV28): columns 1-2 pattern select, a letter a column, rows = patterns 1-8, 16 patterns a bank (UP / DOWN: the next bank, A-B .. O-P). Tap = queue (pulses) to the launch quantization (SHIFT + track select, [08 §4](08-interaction-model.md#4-global-assignments)); SHIFT + tap = switch now. Columns 3-8: MASTER's kills, loops and 14 performance effects ([08 §4](08-interaction-model.md#4-global-assignments), the live layout) | |
| XYFX (SHIFT + NAVIGATE [A61]) | 8 x 8 XY field on two master FX parameters (default X = filter, Y = delay send and feedback); held = momentary, tapped = latched | |
| NAVIGATE | Chain: pads = chain slots; tap = jump; screen shows the song | |

**Launch column** in STEP SEQ: LAUNCH 1-2 select step page (1-32, 33-64; hold LAUNCH 1 + press a step =
track length); LAUNCH 3 FILL (momentary); LAUNCH 4 scene A, LAUNCH 5 scene B (tap = recall: the crossfader snaps to
the scene at the launch quantization, SHIFT + tap at once; hold + Q-Link = edit the scene, G1); LAUNCH 6-8
beat repeat 1/8, 1/16, 1/32 (momentary).

**Q-Links** (selected track): bank 1 SOUND (8 main machine parameters), bank 2 FILTER and AMP, bank 3 FX and
SENDS, bank 4 TRIG (note, velocity, length, micro-timing, condition, probability, retrig rate, retrig
count). With a step held, every bank edits that step (parameter lock, G1). Hold a step + jog = micro-timing.

**Track rows.** Track select row: tracks 1-8 or 9-16 (arrows switch the bank). Assign row: MUTE (default),
SOLO, REC ARM (live record target), CLIP STOP (stop the track until the next pattern). SHIFT + track select:
launch quantization; hold EDIT + track select: that track's sound page
([08 §4](08-interaction-model.md#4-global-assignments)).

**Other.** REC with keys records trigs; Q-Link moves while recording become locks on every step passed
(trigless where no trig is), PERFORM macro and MASTER moves go into the pattern's motion lanes
([11 §2.11](11-live-set-flow.md#211-live-recording-and-overdub)). ARP: tap = arp on the
selected track, hold = arp parameters on the Q-Links. EDIT: the selected track's sound page on the screen.
COPY and DELETE work on steps, tracks (via track select) and patterns (in CLIP mode). Crossfader: morph from
scene A to scene B. ASSIGN A / B [A62] act as the scene buttons in the MVP (a crossfader side is a scene;
SHIFT + ASSIGN clears it, as the Force clears a side [V:S14 p.16]); per-track sides stay open
([10 §2.4](10-force-workflow-study.md#24-track-rows-mute-solo-rec-arm-clip-stop)). STOP ALL stops every track
at the launch quantization point.

**Screen pages.** Pattern overview (16 lanes, playhead, mutes, locks marked); track sound page with
envelopes and filter curve; lock lanes (one lane per locked parameter across steps); mixer; chain; browser.

**DSP and budget.**

| Item | Budget |
|---|---|
| Tracks | 16, one machine each |
| Mono machines | 1 voice + 1 releasing voice |
| Poly pool | 32 voices shared by poly tracks (STRATA had 12 [V:S5 app/engine.hpp:129]) |
| Worst case (8 drum tracks, 4 mono synths, 4 poly tracks x 6 voices, chains, both sends, master) | about 610 us a block with NEON-shaped machines, about 1,120 us before reshaping: 20% / 37% of capacity |

**Core tasks** (usability tests, screen covered): an 8-step beat on 3 tracks with one lock in under 90 s;
mute and unmute tracks in time; switch patterns at the bar; record a bass line from the keys; morph scenes
with the crossfader.

## 4. KERN CLIP

**Purpose.** A clip launcher for arranging and performing songs: tracks as columns, scenes as rows, as on the
Force under MPC. Note clips on machines or MIDI, plus sample clips (loops and one-shots, repitched or
sliced). Performances are recorded into an arrangement.

**Data model.**

- Project: tempo, up to 16 tracks, up to 64 scenes, launch quantization (default 1 bar), arrangement.
- Clip: length, loop region, notes (pitch, velocity, length, micro-timing), automation envelopes, launch
  mode (trigger, gate, toggle), follow action (next, previous, random, other, with a chance), colour, name.
- Arrangement: the recorded scene and clip launches over time (STRATA `arrrec`), editable on the screen.

**Matrix modes.**

| Mode | Pads |
|---|---|
| MATRIX / CLIP (home) | 8 tracks (columns) x 8 scenes (rows); arrows move the window. Colour = clip colour: off empty, dim stopped, full playing, pulse queued, red flash recording. Tap = launch; tap an empty slot on an armed track = record a new clip |
| STEP SEQ | The selected clip in the STEP layout: rows 1-4 = 32 steps of the selected note or drum lane, rows 5-8 = keys or lanes (the shared step-grid component) |
| NOTE | Keys for the selected track |
| NAVIGATE | Session overview: each pad is an 8 x 8 block of the session; tap to jump |
| XYFX | As in STEP |

**Launch column**: LAUNCH 1-8 launch scenes; STOP ALL stops every clip at the next quantization point.

**Q-Links**: with a clip selected: bank 1 CLIP (length, loop start, loop length, transpose, velocity scale,
quantize, launch mode, follow action); bank 2 the track's SOUND; bank 3 FX and SENDS. With notes selected in
the editor: note parameters. MIXER: track levels, then pan, send A, send B.

**Track rows.** Assign row: CLIP STOP (default here), MUTE, SOLO, REC ARM. Track select row selects the
track; Q-Links follow.

**Other.** REC records into armed tracks in the selected scene and overdubs playing clips (the Force has no
OVERDUB button [V:S18]); arrangement recording is a record setting (SHIFT + REC,
[08 §4](08-interaction-model.md#4-global-assignments)). EDIT opens the piano roll of the selected clip (the jog
scrolls, pinch zooms). Crossfader: tracks assigned to A, B or both (ASSIGN A / B + track button [A62], or the
mixer page), blended DJ-style.

**Screen pages.** Session grid with clip names and note thumbnails; piano roll and automation editor;
arrangement view; mixer; browser.

**DSP and budget.**

| Item | Budget |
|---|---|
| Tracks | Up to 16; each a machine, a sample track or MIDI |
| Poly pool | 32 voices |
| Sample clips | 16 stereo voices from RAM |
| Worst case (16 tracks, 4 poly x 6 voices, 4 sample loops, chains, sends) | about 590 us / 1,020 us: 19% / 33% |

**Core tasks**: record four 4-bar clips from the keys on four tracks; build four scenes; launch scenes and
stop single clips in time; record a 2-minute arrangement; fix one note in the piano roll.

## 5. KERN GEN

> **2026-12-14:** the owner dropped the personalities as modes. The song generator is built as GEN SONG, a panel of
> KERN STEP on MASTER pad 58 that writes into free patterns and the chain: [50](50-gen-song.md) says what exists.
> The text below is the concept it was built from.

**Purpose.** A generative composer: SPINE ([00 §5](00-current-state.md#5-harvest-plan-and-effort-per-module))
writes a full multi-part arrangement from a handful of macro dials; the player steers it live (re-roll a
part, lock what is good, queue sections, mute, play along) and commits the result to a STEP or CLIP project.

**Data model.**

- Generation parameters: SPINE's `SpineParams` (seed, key, scale, vibe, density, variation, brightness,
  tension, mutation, swing, humanize, space, length, progression, per-part seeds) [V:S8 spine.h:88-121].
- The current `Score`: parts with notes, sections, progression [V:S8 spine.h:75-86].
- Per part: machine and sound, level, lock flag, user overrides (notes edited or recorded by hand).
- History: a list of parameter sets. `generate()` is deterministic [V:S8 spine.h:123-125], so a history
  entry is a few hundred bytes and generation undo is unlimited. Saved projects store the rendered notes as
  well, so a later SPINE version never changes a saved song.

**Parts.** SPINE v1 generates six roles: kick, bass, hat, chord, arp, lead [V:S8 spine.h:80]. Columns 7 and 8
are reserved for two new roles, perc and fx, as an extension of SPINE; until then they are user tracks
edited like STEP tracks.

**Matrix (home): columns = parts, rows = sections**, the same orientation as CLIP:

| Pads | Meaning |
|---|---|
| Rows 1-7 | Sections of the arrangement (arrows scroll if there are more). Pad = part in section: full = playing in it, dim = muted there by the arrangement, off = no notes. Tap = toggle the part in that section |
| Row 8 | Part status: part colour = free, white = locked, dim = muted. Tap = re-roll that part (its own seed only, everything else unchanged); SHIFT + tap = lock or unlock; hold + Q-Link = the part's parameters (G1) |
| LAUNCH 1-7 | Queue the section (switches at the bar or at the section end, by the launch setting) |
| LAUNCH 8 | Generate: new master seed, locked parts kept. SHIFT + LAUNCH 8 = previous generation |

**Other modes.** NOTE: keys for the selected part, locked to the generated key and scale. REC ARM a part +
REC: what is played replaces the part's notes, and the part becomes locked. STEP SEQ: the selected part in the
current section in the shared step grid; any edit locks the part. EDIT: piano roll of the selected part.
CLIP: commit page: choose parts and sections, save as a KERN CLIP project (sections become scenes) or a STEP
project (sections become patterns). NAVIGATE: timeline, one pad per bar; tap to jump.

**Q-Links.** Bank 1 SHAPE: density, variation, brightness, tension, mutation, swing, humanize, space.
Bank 2 HARMONY: key, scale, vibe, progression, section bars, arrangement length, tempo, seed. Bank 3 MIX: the
8 part levels. Bank 4 SOUND: the selected part's machine. Generation parameters apply when the knob is
released (debounced 300 ms); the new score switches in at the next bar.

**Track rows.** Track select row = select part. Assign row: MUTE, SOLO, REC ARM (record over a part),
CLIP STOP (part off until the next section).

**Crossfader: energy.** Down = parts drop out by rank (fx, perc, arp, lead, chord, hat; kick and bass last)
and the master filter closes; up = the full arrangement. No regeneration, so it is immediate.

**SPINE integration.** `generate()` runs on the control thread, since it allocates; it must finish within
100 ms [A28]. A converter turns the `Score` into KERN pattern data (24 to 96 PPQN, factor 4 [V:S8
spine.cpp:37, 48]) and SPINE's CC lanes (filter sweeps, pump, reverb swells) into parameter automation on
internal machines, or MIDI CCs on MIDI parts. The audio thread receives the new render copy with a switch
point.

**DSP and budget.** Parts on machines: kick, VA bass, hat, chord on VA POLY or FM POLY (8 voices), arp and
lead on mono VA, wavetable or plucked, perc, fx on grain. Worst case about 390 us / 650 us: 13% / 21%.

**Core tasks**: generate until the groove is good; lock drums and bass; re-roll the lead three times; queue a
break and the drop at the right bar; play a lead over it with REC ARM; commit to a CLIP project.

## 6. Sketches

### KERN DRUM

**Purpose**: a drum machine and kit designer with deep per-voice synthesis. **Pads**: MATRIX = grid, rows =
8 voices (two banks of 8 for 16 voices), columns = steps, LAUNCH 1-8 = bar 1-8. NOTE = rows 1-2 play the 16
voices, rows 3-8 = the selected voice across 48 pads by pitch (rows) and velocity (columns), like MPC's 16
levels. **Q-Links**: tune, decay, tone, drive, pan, send, level, choke group. **Crossfader**: pattern morph:
each step comes from pattern A or B with a chance set by the fader. **Screen**: kit designer, mixer.
**DSP**: STRATA drum machines and sample voices, 16 voices with up to 3 overlapping hits each, per-voice
insert, sends, master glue compressor; about 480 us (16%). **Engine needs**: STEP's sequencer core; choke
groups; pattern morph.

### KERN LOOP

**Purpose**: a live looper and slicer for the audio inputs. **Pads**: rows = 8 loop tracks, columns = 8 slices
of each loop; tap = play from the slice; LAUNCH n = record / overdub / play for loop n (MPC-style cycle).
**Q-Links**: pitch, start, length, filter, reverse, stretch, send, level. **Screen**: waveforms with touch
slice markers, input levels. **DSP**: input capture, sample and grain machines, time-stretch by granular
resynthesis, about 430 us (14%). **Memory**: a 64 s stereo float loop at 44.1 kHz is 22.6 MB; 8 such loops are
181 MB, inside the sample budget. **Engine needs**: duplex audio [A06], input latency compensation from the
M2 round-trip measurement so loops align to the beat, streaming of long loops from the card [A24].

### KERN DRONE

**Purpose**: an instrument for evolving textures and ambient pieces. **Pads**: columns 1-4 = scale-locked
keys, columns 5-8 = chord sets; LAUNCH 1-4 = layer on or off, LAUNCH 5-8 = snapshots. **Q-Links** per layer:
level, texture, spray, space, drift, tone, pitch, send. **Crossfader**: snapshot morph. **Screen**: four XY
fields, one per layer, played with several fingers at once (five contacts measured [V:S19]). **DSP**: ambient, grain (32 grains per
layer), freeze, wavetable, a long reverb; about 740 us (24%). **Engine needs**: multitouch XY, slow
modulation, a reverb tuned for long tails.

## 7. What each personality needs from the core

| Core feature | STEP | CLIP | GEN | DRUM | LOOP | DRONE |
|---|---|---|---|---|---|---|
| Steps with locks and conditions | x | x (step edit) | x (step edit) | x | | |
| Clip matrix and launch quantization | | x | x (sections) | | x | |
| Arrangement record | | x | | | | |
| SPINE | | | x | | | |
| Audio input capture | (sampling) | (sampling) | | (sampling) | x | (sampling) |
| Streaming from the card | | | | | x | |
| Poly synths | x | x | x | | | x |
| Drum machines | x | x | x | x | | |
| Grain and texture | x | x | x | | x | x |
| Scale-locked keys | x | x | x | x | | x |
| XY field (XYFX or screen) | x | x | x | x | x | x |
| Crossfader morph | scenes | A/B tracks | energy | pattern morph | | snapshots |

## 8. Order

**STEP first** (M4): it exercises most of the core (sequencer, machines, locks, mixer, perform), harvests the
most STRATA code, and its step grid is reused by CLIP and GEN. **CLIP second**: adds the launch matrix and
arrangement record. **GEN third**: adds SPINE on top of CLIP's matrix. DRUM, LOOP and DRONE follow; LOOP is
the one that needs new engine features (duplex capture and streaming). The order is an open question for the
owner ([07](07-roadmap.md#open-questions)).
