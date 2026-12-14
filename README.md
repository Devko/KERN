# KERN

A standalone groovebox for the Akai Force. With the KERN SD card inserted, the Force boots straight into KERN
instead of the stock MPC software; without the card it boots its own firmware as normal. KERN is not a plugin
inside MPC: it owns the pads, Q-Link knobs, buttons, OLEDs and touchscreen, and is built around them. It is one
instrument, with no modes to switch between at boot.

![KERN's touchscreen playing NOCTURNE: PERFORM, MIXER, CHAIN, STEP, SOUND, SHIFT](docs/media/tour.gif)

**Status: beta.** KERN is in beta and is being published as it goes: expect rough edges, changes between builds, and features that have not been played on a Force yet. KERN runs on a Force and in a desktop simulator, but there is no STABLE release and the card is built from source:
[INSTALL.md](INSTALL.md) says how, and what installing it changes on the Force. Only one Force and one
firmware (MPC OS 3.10.1) have been used. Much of what is listed below is tested on a PC and has not yet been played
on the Force; the status of every feature is in [docs/BACKLOG.md](docs/BACKLOG.md). The design documents and decision
records are in [docs/concept](docs/concept/README.md).

**Listen:** [NOCTURNE, 40 s excerpt](docs/media/nocturne-excerpt.mp3), a melodic techno track at 118 BPM made only
of KERN's own machines and effects, rendered by its engine from the project in
[kern/content](kern/content/KERN-DATA/Projects/NOCTURNE) (generator: [kern/tools/showcase](kern/tools/showcase/README.md)).

## What it does

**Sequencer**
- 64 tracks in 8 banks, 128 patterns (A1 to P8), up to 64 steps a track, chords on a step, a note grid (piano
  roll) on the touchscreen.
- Parameter locks (up to 8 a step), trig conditions (1ST, 1:2, FILL ...), probability, micro-timing, retrigs,
  EUCLID, MOD slots with LFO shapes, tempo ramp, swing per pattern.
- One meter for the project: 4/4, 3/4, 7/8, 6/8, 5/4 and the rest ([48](docs/concept/48-time-signatures.md)).
- QUANTIZE and HUMANIZE after recording, with undo; 16 LEVELS, PROGRESSION and TONNETZ pad layouts.
- Arpeggiator, note repeat, MUTATE and GEN for variations and new parts you keep or revert.
- GEN SONG: a generator writes a whole song of up to seven sections into free patterns and the chain, for you
  to keep or revert ([50](docs/concept/50-gen-song.md)).
- Recording of knob, macro and master-FX moves into the pattern as it plays, and song automation lines over the
  chain.

**Live**
- Patterns queue to the next bar or beat and land in time; the screen counts them in.
- Clips: one track plays another pattern's clip, with follow actions (next, previous, random, first, stop after
  1 to 32 bars) ([30](docs/concept/30-clip-launch.md)).
- Chain and song sections (repeats, scenes, ENERGY, tempo, transpose and mutes per slot), kits per pattern bank,
  a set list that preloads the next project, HOLD, NEXT and BACK TO SONG when you play over the song.
- Two scenes with a morph between them, a crossfader that can also fade two groups of tracks, a cue mix on its
  own output pair, XY performance FX, macros, ENERGY, transpose, kill EQ, a looper.
- A red CLIP chip, red caps on the mixer and a flashing pad when something goes over.
- Panic on STOP twice: notes off, tails cleared, the music keeps playing.

**Sound**
- 22 machines: KICK, SNARE, HAT, PERC; VA MONO, VA POLY, WAVE MONO, WAVE POLY, FM4, PLUCK, SUPERSAW; E-PIANO,
  ORGAN, STRINGS, ACID; POLYWERK, SUBWERK; NOISE; SAMPLER (slices, multisamples, round robin), LOOP
  (tempo-synced), GRAIN; MIDI for external gear over DIN and USB.
- Over 500 factory presets across the machines, user presets on the card; a preset can carry the track's two
  inserts, and loading one while stopped plays a note so you can hear it.
- Effects: 2 inserts a track, 4 return buses, 4 group buses, 2 master slots, with 37 effect types (reverbs, tape
  and digital delays, chorus, ensemble, phaser, flanger, drive, compression with sidechain, pitch shifting,
  multitap and more) and 151 factory effect presets. Insert parameters take locks, scenes, macros and motion.
  A CPU budget refuses an edit that would not fit.
- A machine SDK: a header, a template and a test harness that checks the audio-thread rules for every machine
  ([52](docs/concept/52-machine-sdk.md)).

**Sampling and files**
- RESAMPLE: takes of the master, the input or a track straight into a sample; an input looper with overdub
  layers; sample edit on the unit (trim, normalise, reverse, fades, chop, BPM).
- EXPORT: a song or pattern to WAV faster than real time, a stem for every track, a MIDI file.
- USB storage and audio interfaces, MIDI to a computer, MIDI learn for an external controller, MIDI clock in and
  out with a delay to line it up.

**Controls and screens**
- Every function is on the Force's own buttons, pads and knobs, following their printed labels. The
  touchscreen shows what each control does now, holding SHIFT shows its second function, and a pad map shows
  what each of the 64 pads does on pages where they are a menu.
- Status chips for what is running (tempo ramp, vari-speed, exports ...), a visualizer of the master out, and an
  idle saver on the pads, OLEDs and screen.
- Printable cheat sheet: [docs/cheatsheet/kern-cheatsheet.pdf](docs/cheatsheet/kern-cheatsheet.pdf).

## Screens

`kern-ui` attached to the real engine playing NOCTURNE, as on the Force, 1280 × 800
([kern/ui/tools/readme-media.py](kern/ui/tools/readme-media.py)). These stills date from 2026-12-13; later pages
(the note grid, the clip matrix, the effect and group pages, the status chips) are described in
[docs/concept/45-touch-screens.md](docs/concept/45-touch-screens.md) and [kern/ui/DESIGN.md](kern/ui/DESIGN.md).

| | |
|---|---|
| ![PERFORM: tracks, the playing pattern, scenes A and B](docs/media/01-perform.png) | ![STEP: an arpeggio with a cutoff lock on every step](docs/media/02-step.png) |
| **PERFORM**: tracks, the song position, patterns, scenes | **STEP**: an arpeggio, a cutoff lock on every step |
| ![SOUND: a VA POLY pad, its filter and envelope](docs/media/03-sound.png) | ![MIXER: levels, pans, sends, master bus](docs/media/04-mixer.png) |
| **SOUND**: the track's machine, filter and envelope | **MIXER**: levels, sends, the master bus |
| ![CHAIN: song slots and sections](docs/media/05-chain.png) | ![SHIFT held: every button's second function](docs/media/06-shift.png) |
| **CHAIN**: the song, slot by slot | **SHIFT** held: what every button does |

## Install on a Force

[INSTALL.md](INSTALL.md): prerequisites, Developer mode and root access (SSH, by key), building the card on a PC
(WSL2), the starter install (the one write to the Force's internal storage), first boot, the way back to MPC,
updates and troubleshooting.

## Updates

A new build reaches the card in two ways. On a PC, `INSTALL.md` §8 stages a card over KERN's network and restarts
KERN only. From the unit, SETTINGS > CARD has CHECK, DOWNLOAD, INSTALL, PREVIOUS and FROM STICK for releases signed with
KERN's own key (nothing of Akai's is involved). SETTINGS > SYSTEM > UPDATES picks the STABLE channel (the default,
only releases that were tested and promoted) or the DEV channel; the server is `kern.einblick.dev`
([docs/concept/54-online-update.md](docs/concept/54-online-update.md), [ADR-0013](docs/concept/adr/0013-online-update.md)).
KERN contacts the server only when you push CHECK, never by itself, and the old build stays on the card for
PREVIOUS. DEV builds (beta) are published at `kern.einblick.dev` (the first one, v0.01, on 2026-12-14); there is no STABLE release
yet. The updater has been tested on a PC only, not on a Force. An update that needs a new starter is refused; that
stays a manual step.

Updates and downloads: <https://kern.einblick.dev/>.

## Try it without a Force

The desktop simulator runs the engine, the touchscreen and a virtual panel in one window on a Linux or Windows
(WSL2) PC: [kern/DESKTOP.md](kern/DESKTOP.md).

## How it is built

- C++20. `kern-engine` runs audio, sequencing and the panel; `kern-ui` draws the touchscreen at 60 frames a
  second (SDL3, OpenGL ES, NanoVG) and can crash without stopping the audio. They talk over shared memory.
- The audio thread does not allocate, lock or block. Samples are 44.1 kHz. Rendering can use one to three
  cores (SETTINGS > AUDIO > RENDER; AUTO by default, which uses the other cores only when a project needs them); the output is bit-identical whatever the setting, and
  the Force's own numbers are in [49 §7](docs/concept/49-render-workers.md#7-expected-gain-and-the-bench).
- DSP harvested from the author's earlier projects STRATA and the Werk plugins, plus the Enaga DSP library (MIT).
- Code layout and build: [kern/README.md](kern/README.md).
- Where to read: [docs/concept/HANDOVER.md](docs/concept/HANDOVER.md) for the state of the project and its rules,
  [docs/concept/README.md](docs/concept/README.md) for the index of the design documents,
  [docs/BACKLOG.md](docs/BACKLOG.md) for every feature with its status, and
  [docs/concept/08-interaction-model.md](docs/concept/08-interaction-model.md) for how the controls are used.
- In Claude Code, [CLAUDE.md](CLAUDE.md) is read automatically. Contributing: [CONTRIBUTING.md](CONTRIBUTING.md).

## Licence and disclaimer

KERN is MIT-licensed ([LICENSE](LICENSE)); the parts it builds on and their licences are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

KERN is an independent project, not affiliated with or endorsed by Akai Professional or inMusic Brands, Inc.
Akai Professional, MPC and Force are trademarks of inMusic Brands, Inc., used here only to name the hardware
KERN runs on. KERN contains no Akai software, firmware or content.

KERN runs from the SD card and leaves Akai's firmware as it is, with one exception: the starter
([ADR-0007](docs/concept/adr/0007-boot-integration.md), [spikes/starter](spikes/starter/README.md)) adds about
1.4 KiB to the Force's root filesystem so that the Force can boot from a KERN card. You install it on your own
device at your own risk, and `uninstall.sh` removes it. The software comes without warranty (see LICENSE).
