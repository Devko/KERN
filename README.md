<p align="center">
  <img src="docs/media/banner.png" alt="KERN: a standalone groovebox for the Akai Force" width="100%">
</p>

<p align="center">
  <a href="https://kern.einblick.dev/"><img alt="status: beta" src="https://img.shields.io/badge/status-beta-E8A03C?style=flat-square"></a>
  <a href="https://kern.einblick.dev/"><img alt="latest DEV release: v0.10" src="https://img.shields.io/badge/DEV%20release-v0.10-6EC2CF?style=flat-square"></a>
  <a href="LICENSE"><img alt="licence: MIT" src="https://img.shields.io/badge/licence-MIT-CFC86E?style=flat-square"></a>
  <img alt="runs on the Akai Force, from an SD card" src="https://img.shields.io/badge/runs%20on-Akai%20Force%20%C2%B7%20SD%20card-A67AD3?style=flat-square">
</p>

<p align="center">
  <b>Put in the card and the Force boots into KERN. Pull it and the Force is stock again.</b><br>
  One instrument built around the Force's own pads, Q-Link knobs, buttons, OLEDs and touchscreen.
</p>

<p align="center">
  <a href="#get-started">Get started</a> &nbsp;·&nbsp;
  <a href="#what-it-does">What it does</a> &nbsp;·&nbsp;
  <a href="#screens">Screens</a> &nbsp;·&nbsp;
  <a href="#listen">Listen</a> &nbsp;·&nbsp;
  <a href="#how-it-works-and-what-it-touches">How it works</a> &nbsp;·&nbsp;
  <a href="#try-it-without-a-force">No Force?</a>
</p>

<p align="center">
  <img src="docs/media/tour.gif" alt="KERN's touchscreen playing NOCTURNE: PERFORM, MIXER, CLIPS, CHAIN, STEP, SOUND, MASTER effects, SHIFT" width="720">
</p>

> **Beta.** KERN is published as it is built: expect rough edges, changes between builds, and features that have
> been tried on a PC but not yet played on a Force (the [changelog](CHANGELOG.md) says which). It has run on one Force
> and one firmware (MPC OS 3.10.1). There is a DEV release line ([v0.10](https://kern.einblick.dev/), 2026-12-16) and
> no STABLE release yet. The status of every feature is in [docs/BACKLOG.md](docs/BACKLOG.md).

> **No warranty, use at your own risk.** KERN is beta software from one author, tried on one Force. It comes with no
> warranty or guarantee of any kind. Things can go wrong: KERN can crash, lose or corrupt projects and samples, damage
> the SD card's files, or fail to start. The starter install and the updates write to the Force's internal storage or
> to the card, and in the worst case a mistake, a power cut or an unexpected firmware can leave the unit unable to
> start, which may need repair at your cost. Back up what you care about first. Changing a device can affect any
> warranty Akai or the seller gives you. KERN is not affiliated with Akai Professional or inMusic Brands, Inc.

## Get started

1. **Download** the card zip and the starter zip from [kern.einblick.dev](https://kern.einblick.dev/) (the DEV
   line, *First install*). Both are signed with KERN's own key; the page lists their hashes.
2. **Prepare the card.** An exFAT SD card labelled `KERN` (16 GB is plenty). Unpack the card zip onto it.
3. **Install the starter once.** With Developer mode on, put the card into the running Force and answer YES when MPC
   offers the card's `autorun.sh`. It adds a stub of about 1.4 KiB to the Force's root filesystem (and a few KiB under
   `/data/kern`) so that the Force can boot from the card, and writes `KERN-INSTALL-LOG.txt` to the card. It is the
   only thing KERN writes to the Force's internal storage, and `uninstall.sh` removes it. The same installer runs
   over SSH if you prefer.
4. **Switch Developer mode off, insert the card and power on.** To go back to MPC: power off, pull the card, power on.

Every step, including the Developer mode warning and what to do when something fails, is in
[INSTALL.md](INSTALL.md). The autorun route has installed the starter once, on the author's Force. Later updates need
no zip: from the unit, SETTINGS > CARD > CHECK.
On Linux, macOS or WSL, [INSTALL-SHELL.md](INSTALL-SHELL.md) installs over the network instead. Prefer to build the card
yourself? [docs/guides/BUILD.md](docs/guides/BUILD.md) builds it from this repository.

## What it does

<table>
<tr>
<td width="33%" valign="top">

**Sequencer**<br>
64 tracks, 128 patterns, 64 steps a track. Parameter locks, trig conditions, probability, retrigs, EUCLID,
chords on a step, a note grid, arpeggiator, MUTATE, a GEN SONG generator, one meter for the project (7/8, 5/4 ...).
Knob moves are recorded into the pattern as it plays.

</td>
<td width="33%" valign="top">

**Live**<br>
Patterns queue to the bar and land in time. Clips with follow actions, a chain of song sections, two scenes with
a morph, a crossfader, a cue mix on its own output pair, XY performance FX, a set list that preloads the next
project. Panic on STOP twice.

</td>
<td width="33%" valign="top">

**Sound**<br>
23 machines: drums, VA, wavetable, FM, plucks, keys, ACID, sampler, loops, granular, and MIDI out for external
gear. Over 500 factory presets. 56 effect types on inserts, returns, groups and master, with a CPU budget that
refuses an edit that would not fit.

</td>
</tr>
<tr>
<td valign="top">

**Sampling and files**<br>
RESAMPLE the master, the input or a track straight into a sample. Input looper with overdub layers, sample edit
on the unit, EXPORT a song or pattern to WAV faster than real time, stems, MIDI file. Browse the sounds of expansion
packs you already own, read in place.

</td>
<td valign="top">

**Connections**<br>
USB storage and audio interfaces, MIDI to a computer and over DIN, MIDI clock in and out with a delay to line it
up, MIDI learn for an outboard controller.

</td>
<td valign="top">

**Controls**<br>
Every function is on the Force's buttons, pads and knobs, following their printed labels. The screen shows what
each control does now; SHIFT shows its second function. A printable
[cheat sheet](docs/cheatsheet/kern-cheatsheet.pdf) is in the repository.

</td>
</tr>
</table>

<details>
<summary><b>The full feature list</b></summary>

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
- 23 machines: KICK, SNARE, HAT, PERC; VA MONO, VA POLY, WAVE MONO, WAVE POLY, FM4, PLUCK, SUPERSAW; E-PIANO,
  ORGAN, STRINGS, ACID; POLYWERK, SUBWERK; NOISE; SAMPLER (slices, multisamples, keygroups, round robin), RACK (a
  drum rack with a sample on every pad), LOOP (tempo-synced), GRAIN; MIDI for external gear over DIN and USB.
- Over 500 factory presets across the machines, user presets on the card; a preset can carry the track's two
  inserts, and loading one while stopped plays a note so you can hear it.
- Effects: 2 inserts a track, 4 return buses, 4 group buses, 2 master slots, with 56 effect types (reverbs, tape
  and digital delays, chorus, ensemble, phaser, flanger, drive, compression with sidechain, pitch shifting,
  multitap, the long ambient reverbs HUGE, SHIMMER and NIGHT with a freeze, MOSAIC, and more) and 198 factory
  effect presets. TAPE STOP on the MASTER pads brakes the master and spins it back up. Insert parameters take
  locks, scenes, macros and motion. A CPU budget refuses an edit that would not fit.
- A machine SDK: a header, a template and a test harness that checks the audio-thread rules for every machine
  ([52](docs/concept/52-machine-sdk.md)).

**Sampling and files**
- RESAMPLE: takes of the master, the input or a track straight into a sample; an input looper with overdub
  layers; sample edit on the unit (trim, normalise, reverse, fades, chop, BPM).
- Expansions: SHIFT + LOAD > EXPANSIONS on a SAMPLER or RACK track browses the drum, keygroup and WAV sounds of
  plain expansion files you already own. KERN reads them in place, copies nothing, skips locked or encrypted
  programs, and ships none ([sm32](docs/concept/sm32-expansions.md)). Only the file listing has run on a Force.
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

</details>

## Screens

`kern-ui` attached to the real engine playing NOCTURNE, as on the Force, 1280 × 800
([kern/ui/tools/readme-media.py](kern/ui/tools/readme-media.py)), shot 2026-12-16 from the v0.10 code. More pages
(the note grid, the effect and group pages, the sample editor) are described in
[docs/concept/45-touch-screens.md](docs/concept/45-touch-screens.md) and [kern/ui/DESIGN.md](kern/ui/DESIGN.md).

<table>
<tr>
<td width="50%"><img src="docs/media/01-perform.png" alt="PERFORM: tracks, the playing pattern, scenes A and B"><br><b>PERFORM</b>: tracks, song position, patterns, scenes</td>
<td width="50%"><img src="docs/media/02-step.png" alt="STEP: an arpeggio with a cutoff lock on every step"><br><b>STEP</b>: an arpeggio, a cutoff lock on every step</td>
</tr>
<tr>
<td><img src="docs/media/03-sound.png" alt="SOUND: a VA POLY pad, its filter and envelope"><br><b>SOUND</b>: the track's machine, filter and envelope</td>
<td><img src="docs/media/04-mixer.png" alt="MIXER: levels, pans, sends, master bus"><br><b>MIXER</b>: levels, sends, the master bus</td>
</tr>
<tr>
<td><img src="docs/media/05-chain.png" alt="CHAIN: song slots and sections"><br><b>CHAIN</b>: the song, slot by slot</td>
<td><img src="docs/media/06-shift.png" alt="SHIFT held: every button's second function"><br><b>SHIFT</b> held: what every button does</td>
</tr>
<tr>
<td><img src="docs/media/07-clips.png" alt="CLIP matrix: every track's patterns as launchable clips"><br><b>CLIPS</b>: every track's patterns, launched on their own</td>
<td><img src="docs/media/08-master.png" alt="MASTER: the live pad map of kills, loops, risers and generators"><br><b>MASTER</b>: kills, loops, risers, TAPE STOP, GEN SONG under the pads</td>
</tr>
<tr>
<td><img src="docs/media/09-effects.png" alt="RETURN D's effect type sheet: delays, reverbs, modulation, filters and special effects"><br><b>EFFECTS</b>: the type sheet of a return, 56 types in all</td>
<td><img src="docs/media/10-spectrum.png" alt="SPECTRUM: the master out as bars"><br><b>SPECTRUM</b>: the master out, also on the pads and OLEDs</td>
</tr>
</table>

## Listen

[**NOCTURNE, 40 s excerpt**](docs/media/nocturne-excerpt.mp3): a melodic techno track at 118 BPM made only of
KERN's own machines and effects, rendered by its engine from the project in
[kern/content](kern/content/KERN-DATA/Projects/NOCTURNE) (generator:
[kern/tools/showcase](kern/tools/showcase/README.md)). It ships on the card as the demo project.

## How it works and what it touches

- **Userspace only.** KERN does not touch Akai's bootloader, kernel, drivers, firmware or update signing. It
  contains no Akai software or content.
- **The card is the switch.** With the card in, the starter launches KERN from it and MPC never starts. Without
  the card the Force boots its own firmware as normal. Nothing else is written to the Force's internal storage: projects,
  samples and settings live on the card.
- **The one write** is the starter, about 1.4 KiB in the root filesystem plus a few KiB under `/data/kern`
  ([ADR-0007](docs/concept/adr/0007-boot-integration.md), [spikes/starter](spikes/starter/README.md)), once per
  firmware version. You do it on your own device at your own risk.
- **Updates** are signed releases from `kern.einblick.dev`, fetched only when you push CHECK, never by itself. The
  old build stays on the card for PREVIOUS. SETTINGS > SYSTEM > UPDATES picks the STABLE or the DEV channel
  ([docs/concept/54-online-update.md](docs/concept/54-online-update.md),
  [ADR-0013](docs/concept/adr/0013-online-update.md)). It has updated the author's Force over the air several times.
  An update that needs a new starter is refused; that stays a manual step.
- **Built in C++20.** `kern-engine` runs audio, sequencing and the panel; `kern-ui` draws the touchscreen at 60
  frames a second (SDL3, OpenGL ES, NanoVG) and can crash without stopping the audio. They talk over shared memory.
  The audio thread does not allocate, lock or block. Rendering can use one to three cores (SETTINGS > AUDIO >
  RENDER); the output is bit-identical whatever the setting
  ([49 §7](docs/concept/49-render-workers.md#7-expected-gain-and-the-bench)).
- DSP harvested from the author's earlier projects STRATA and the Werk plugins, plus the Enaga DSP library (MIT).

## Try it without a Force

The desktop simulator runs the engine, the touchscreen and a virtual panel in one window on a Linux or Windows
(WSL2) PC: [kern/DESKTOP.md](kern/DESKTOP.md).

## Read on

[docs/concept/HANDOVER.md](docs/concept/HANDOVER.md) (state of the project and its rules) ·
[docs/concept/README.md](docs/concept/README.md) (index of the design documents) ·
[docs/BACKLOG.md](docs/BACKLOG.md) (every feature and its status) ·
[08 interaction model](docs/concept/08-interaction-model.md) (how the controls are used) ·
[kern/README.md](kern/README.md) (code layout and build) · [CONTRIBUTING.md](CONTRIBUTING.md). In Claude Code,
[CLAUDE.md](CLAUDE.md) is read automatically.

## Licence and disclaimer

**No warranty, use at your own risk.** See the notice near the top of this page: KERN is beta, things can go wrong,
and a Force that does not start after an install or an update may need repair at your cost.

KERN is MIT-licensed ([LICENSE](LICENSE)); the parts it builds on and their licences are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

KERN is an independent project, not affiliated with or endorsed by Akai Professional or inMusic Brands, Inc.
Akai Professional, MPC and Force are trademarks of inMusic Brands, Inc., used here only to name the hardware
KERN runs on. KERN contains no Akai software, firmware or content.

KERN runs from the SD card and leaves Akai's firmware as it is, with one exception: the starter
([ADR-0007](docs/concept/adr/0007-boot-integration.md), [spikes/starter](spikes/starter/README.md)) adds about
1.4 KiB to the Force's root filesystem so that the Force can boot from a KERN card. You install it on your own
device at your own risk, and `uninstall.sh` removes it. The software comes without warranty (see LICENSE).
