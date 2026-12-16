# KERN: handover, state on 2026-12-14

The entry point for whoever continues: a person or a Claude Code session. It says where
things stand and where the details are. Facts about the device carry their source tags here as in every other
document ([README](README.md#conventions)); the linked documents hold the full statements.

## 1. The project

KERN is a standalone groovebox for the Akai Force. With the KERN card inserted, the Force boots straight into
KERN; Akai's MPC application never starts, and KERN is not a plugin or VST inside it. KERN is one
instrument: the plan for several personalities (STEP, CLIP, GEN, DRUM, LOOP, DRONE) was dropped by the owner on
2026-12-14 (ADR-0008 superseded). CLIP's launch matrix and GEN's song generator stay as ordinary features;
DRUM, LOOP and DRONE as modes are not planned. Without the card the Force boots Akai's firmware as normal.

The project began as a **concept phase**: documents, decision records and throwaway spikes. On 2026-12-12 the
owner decided to build a device MVP as real code in `kern/` ([ADR-0011](adr/0011-device-mvp.md)); that code has
grown into the whole instrument (22 machines, effects, sampling, song and clip features, an online update).
The rules in §2 still hold, and the concept documents record what was decided and built. Its old
working name was STRATA; it is called KERN ([ADR-0002](adr/0002-name.md)). STRATA is the earlier project whose
code KERN harvests ([00](00-current-state.md)).

## 2. The owner's rules

**Hard constraints from the brief**, still in force:

- Userspace only. Akai's bootloader, kernel, kernel command line and drivers stay untouched. Changing the bootloader or kernel, or
  getting around Akai's firmware or update signing, is out of scope: not researched, not proposed. This
  includes Akai's autorun checks, signed packages, the authentication between Linux and the surface MCU, and
  MPC's "Load Untrusted OS" option ([06 Non-goals](06-risks-and-nongoals.md#non-goals)).
- The stock Force stays intact: without the SD card it boots Akai's firmware as normal. KERN runs from the SD
  card and does not write to the internal eMMC. **Amended 2026-12-12 by the owner**: the starter install is the
  one permitted eMMC write: a stub of about 1 KiB in the root filesystem plus `/data/kern`, written once per
  firmware version ([ADR-0007](adr/0007-boot-integration.md)).
- Never redistribute Akai binaries or factory content.
- MockbaMod was to be the integration path. **Amended 2026-12-12**: MockbaMod is not maintained for the newest
  firmware, so KERN does not depend on it; it serves at most for one-time root access. An own firmware patcher
  was considered and set aside.

**Way of working:**

- Every statement about the world is tagged: verified with its source (`[V:S#]`), or an assumption (`[A##]`)
  kept in the single list [ASSUMPTIONS.md](ASSUMPTIONS.md) with the check that settles it.
- **Ask the owner before any decision that is expensive to reverse**, and before anything invasive on the device
  (stopping MPC, writing to the eMMC, installing the starter).
- Docs live in `docs/concept/`, decisions in `docs/concept/adr/`, spikes in `spikes/<name>/` with a README
  (question, answer, date). Production code lives in `kern/` (ADR-0011); a spike answers one question.
- Tight technical prose, no marketing language.
- **Usability matters most to the owner**: KERN must use the Force's many buttons, pads and knobs well
  ([08](08-interaction-model.md), [ADR-0010](adr/0010-control-grammar.md)).
- In Claude Code the owner uses the Learning output style: short insight notes. Since 2026-12-12 the owner
  wants changes written straight into the repository rather than handed over as patches, and the 5-10 line
  design choices written by Claude rather than offered.
- No GitHub Actions or other hosted CI runners on the repository (the owner, 2026-12-12; §5).
- After editing the docs, run `python docs/tools/check_docs.py` (links, anchors, assumption ids, sources).

## 3. Where things stand

**Milestones** ([07](07-roadmap.md)): M0 and M1 are done, M2 is measured but not closed, the MVP runs on the
Force and grew far past its first scope on 2026-12-12. The ordered list of everything: [BACKLOG](../BACKLOG.md).

- **M0a**, the read-only probe, ran on the owner's Force on MPC OS 3.10.1 (S12): 13 assumptions settled,
  15 narrowed, A59 added ([spikes/probe](../../spikes/probe/README.md)).
- **M0b**, the first invasive test, ran with the owner's go-ahead (S13): with MPC stopped, ADA2 played in real
  time and the owner heard the test sequence at the outputs; the device runs at 44.1 kHz only; 1.86 GB of RAM
  is free without MPC ([spikes/tone](../../spikes/tone/README.md)).
- **M1** ran on 2026-12-12: `spikes/surface` (S18: the surface sends all input with nothing from MPC; pad
  repaint, LEDs, Q-Link values and the OLED encoding measured; A07-A13, A44, A47 settled; R2 retired),
  `spikes/drm` (S19: GLES 3.1 on panfrost, 60 Hz scanout, touch without swap or mirror; A16, A31, A59
  settled), the starter installed (S20), the first boot from the KERN card with MPC never running (S21,
  A53 settled) and two boots from power off with sound (S22, A01 settled, R1 retired).
- **M2** measured the round trip and the fork-join cost (S23-S26); the hour-long soak, drift and the period
  decision are left (§4).

**Assumptions**: 105 open, 32 settled, 7 withdrawn ([ASSUMPTIONS.md](ASSUMPTIONS.md)); most open ones are
about features that are built and host-tested but not yet played on the Force.

**Decisions** ([README](README.md#decisions)): ADR-0001 to 0007 accepted by the owner on 2026-12-12 (new engine
harvesting STRATA, Enaga's DSP, SPINE and the Werk DSP; the name; two processes `kern-engine` and `kern-ui` on
shared memory; SDL3 + GLES + NanoVG + own UI kit; 64-frame engine block; GNU Make with GCC and Clang; the
starter). ADR-0008 (one binary pair per personality; accepted that day and superseded on 2026-12-14: no personality switch), 0010 (control grammar), 0011 (device MVP) and 0012
(machine registry: machines in-tree, a source SDK later, no binary plugins; the SDK is [52](52-machine-sdk.md)) were accepted
later the same day; 0009 (Mesa source) is proposed. 0013 (2026-12-14) is the online update: releases signed with
KERN's own key, a STABLE and a DEV channel, [54](54-online-update.md). The live set flow's D1-D8 ([11 §5](11-live-set-flow.md#5-decisions-for-the-owner))
and the live performance review's LD1-LD6 ([review §6](../reviews/2026-12-12-live-performance-review.md#6-decisions-for-the-owner))
are decided.

**The device in brief** (details and sources in [01](01-target-platform.md)):

- RK3288, four Cortex-A17 cores at 1.8 GHz, governor already `performance`; Akai's kernel isolates cores 2 and
  3 (`isolcpus=2-3`) and is PREEMPT_RT with HZ 1000 [V:S12 "CPU", "Kernel config"].
- 2 GB RAM; 1.86 GB available with MPC stopped [V:S13].
- Audio card ADA2: I2S codec on the SoC, 4 outputs and 2 inputs, S32_LE, **44.1 kHz only**, no ALSA mixer
  controls [V:S13]. The outputs play with MPC stopped after it had run and on boots where MPC never ran, from power off
  too [V:S22].
- The surface is a USB MIDI device (an STM32) behind an internal USB hub, which it shares with the SD card
  reader and the drive bay [V:S12 "USB"]. With MPC stopped it sends every control, nearly all on its Public
  port, and takes pad colours, LEDs and OLED bitmaps [V:S18]; the map is in
  [01 §5](01-target-platform.md#5-surface-usb-midi). OLEDs take full-area frames only; a partial-window frame
  latched them dark until a power cycle (R22); the link carries pads at 60 Hz plus up to 16 OLED frames per
  second in all, and KERN sends at most 8 (`kOledFramesPerSec` in `kern/surface/force_map.hpp`) [V:S18].
- Display: DSI panel 800x1280, device-tree rotation 270. MPC draws 1280x800 with the CPU and has the RGA 2D
  unit rotate it [V:S13]. The firmware's Mesa 24.0.7 is unused by MPC, but works for KERN: OpenGL ES 3.1 on panfrost, scanout at 60 Hz
  [V:S19].
- MPC OS 3.10.1: systemd 255, BusyBox, glibc 2.39; root filesystem ext4 read-only with 17 MB free; Developer
  mode switched on; MockbaMod's leftovers in `/data` [V:S12 "Identity", "Storage", "Starter hook points"].

**Consequences to keep in view:**

- The engine runs at 44.1 kHz ([ADR-0005](adr/0005-audio-block.md)): the block is 1.45 ms. M2 measured the
  round trip at 3.83 ms with 64 x 2 periods and 9.64 ms at MPC's 128 x 3, converters 0.93 ms [V:S23]; 64 x 2
  leaves about 0.8 ms per period for work between input and output [V:S26]. KERN runs 128 x 3 until its
  render time on the device decides the period (BACKLOG AU2, AU3) [A04].
- The starter is installed on the owner's Force (2026-12-12, [V:S20]): the root filesystem remounts read-write
  and back (A57 settled); its own `/etc` enables `sshd`, so A50's one counter-example is gone [V:S20]. With the
  card the Force boots KERN, without it MPC, 3.5 s later than stock [V:S20] [V:S21] [V:S22]. Open: SSH in KERN
  mode needs a key on the card (A55); SD autorun through Developer mode (A58); where root SSH comes from (A60: the
  owner says Developer mode, with MockbaMod's leftovers still on his Force; [INSTALL.md step 2](../../INSTALL.md#2-turn-on-developer-mode)).
- Every Akai update removes the stub; reinstalling needs root once per firmware version (R3 in
  [06](06-risks-and-nongoals.md)).
- The Force runs the card of release **v0.01** (DEV channel, 2026-12-14, card id `0ef2a15f`, built from `3a7c826`;
  the card before it is kept as `KERN.old-<id>`). That is every PR up to 94. `main` has moved on only a little:
  PR 100 (MENU as one view) changes what the unit shows and has not run on the Force; PRs 91, 95-99, 101 and 102
  are docs, the first-install zips and the download site. Card updates go over KERN's network (stage the card,
  then restart KERN only); the owner is asked before each restart. Only MPC OS 3.10.1 has been tested.

## 4. What is next

The whole feature list with status, and the order now / next / later: [BACKLOG](../BACKLOG.md). What waits on
the owner: [BACKLOG §3](../BACKLOG.md#3-waiting-on-the-owner).

**Current review target.** The owner designated [Devko/KERN](https://github.com/Devko/KERN) as the current
repository on 2026-12-16. Review the open PRs there. The owner uses a separate agent to merge and build update cards.

**LV43 Earlier Saves.** PROJECTS restores one of the five previous saves under its original project name,
marked unsaved. The primary file stays byte-for-byte unchanged until explicit SAVE. SAVE of unchanged project
data refreshes the recovery revision token without moving an older version out of history. Named saves keep
the emergency `project.kern.bak` and checkpoint earlier revisions in `Projects/<name>/Earlier/`. The immutable
checkpoints avoid an in-place chain of renames over the only history. The loader tries the primary, then the
backup, then the archives. See `test_engine_earlier_saves` and `test_ui_projects` for the host checks.

**LV45 Set List endings, storage groundwork.** The set-list text model reads and writes CUT, FADE 1/2/4 bars
and RING, treating existing plain project names as CUT. The storage helper writes independent stage snapshots
under `autosave/stage/` and retains the latest twenty. Remaining work starts with the transition controller.
FADE ramps the old tracks only, leaves line input and the looper audible and completes at the launch line.
RING releases the old voices and waits up to four seconds, then starts the next song on a bar. SHIFT bypasses
the ending, and cancellation restores the old level. Persist the latest outgoing dirty snapshot on the storage
worker before swapping, with a toast and log when a write fails. Surface stage snapshots beside Earlier Saves
with an unsaved restore and DISCARD. Then wire the ending controls and OLED feedback, run timing and click
regressions, and exercise a two-song set on the Force.

**LV44 custom XY layouts, model and file support.** Each of the three custom layouts has an independent
eight-target array on X and eight-target array on Y. A target reuses the macro address and adds LIN/EXP and
SET/ADD. Position zero gives the live value back, and locks take priority. Slot 0 remains the built-in filter
and delay. Project v16's optional `XYLY` chunk keeps the custom layouts and the selected slot. Older projects
open with the built-in layout. `test_xy_layout` covers both full axes and the file round trip.
Wire XY positions into track and master resolution, then implement the layout picker, learn, target editor,
BACK/STAY and RESET PERFORM behavior. Add the built-in audio golden and try the learn gesture and release on
the Force. The custom layouts are currently available to the project model and file reader only.

**Next on the device**, each with the owner at the Force: a card from the current `main`, the live review's
rehearsal script with the render-time log on (LV25, the MVP's D3 set), which gives the render time that decides
the ALSA period (AU3), the listening pass (SN19), pad velocities (AU14, [A75]), MIDI clock and the MIDI machine
with real gear (ST7, SM9; [A74], [A76], [A77]), and a longer RENDER AUTO check with a heavy project
([49 §7](49-render-workers.md#7-expected-gain-and-the-bench): two Force bench runs measured the workers; AUTO
became the default on 2026-12-14 after a short live session without stutter or clicks). Then the M2 hour-long soak (AU4), which
stops MPC for an hour and needs its own go-ahead.

**MVP** ([ADR-0011](adr/0011-device-mvp.md), accepted; [09](09-mvp-plan.md)): the owner chose on 2026-12-12 to
build a device MVP of KERN STEP now, by a team of agents. Priorities: UI and a live performance workflow, then
sound character, then sound quality. Code is in `kern/`. The list below is the log of 2026-12-12 and 2026-12-13;
the 2026-12-14 additions follow it. The desktop MVP (D0) runs; KERN ran on the Force
from `/tmp` (D1/D2: 0 xruns) and then from its own card, with touch, pads, OLEDs and the power key working
[V:S21] [V:S22]. What was built on 2026-12-12, all host-tested (`make test`) and not yet played on the
Force unless the BACKLOG row says **Device**:

- The live set flow ([11](11-live-set-flow.md)), D1-D8 as the owner decided: project changes at the launch
  line with UNDO back, DELETE asks twice, crossfader pickup, STOP ALL cancel, saved values on SHIFT + touch,
  restart after a crash keeps the set.
- The look "Instrument panel" on every page with the touch pass (`53ba865`), the live-state row and LIVE OLED
  card (UI12), stage reading sizes.
- Presets for every machine ([13](13-presets.md)): 79 factory presets for the six built-in machines, user
  presets on the card, - / +, SHIFT + LOAD and the touch sheet; loads stay instant, while playing the jog
  only moves a cursor (LV27, the owner's LD2).
- The Werk synths ([12](12-werk-synths.md)): POLYWERK with 205 factory presets and SUBWERK with 108, each
  on the PRESET knob, click-scanned.
- The STRATA live features in the owner's order, ST1-ST7 (BACKLOG §2.4): kill EQ, 14 perf FX and the master
  looper, ENERGY and TRANSPOSE, a PERFORM bank of 8 macros and 8 stored scenes, note repeat and the fuller
  beat repeat, JAM REC to the card, MIDI clock in and out. Then, on the owner's "start all the other
  features" (2026-12-13), MUTATE and GEN in STEP ([20](20-mutate-gen.md)): a variation or a new part for a
  track or ALL, heard at once, KEEP on jog push, REVERT on UNDO; STRATA's mutation kinds on Q3; EVOLVE ORBIT / DRIFT; CLIP and MASTER row 3 columns 3 / 4 (WM10) [A83]
  (A84, withdrawn).
- The machine registry ([14](14-machines.md), [ADR-0012](adr/0012-machine-registry.md)): one descriptor per
  machine, machine keys in project files, one machine bank, the catalogue for the UI. Through it: SAMPLER
  ([15](15-sampler.md); slices, multisamples, samples whole in RAM, browse and assign from
  `KERN-DATA/Samples`, undo), the MIDI machine ([16](16-midi-machine.md); external gear on the rear MIDI Out
  and USB MIDI), LOOP ([17](17-loop.md); loops that follow the tempo) and GRAIN ([18](18-grain.md); granular
  playback, 2026-12-13), then FM4, WAVE MONO and WAVE POLY ([19](19-fm4-wave.md); FM and wavetable synths
  with chords, 2026-12-13) and the missing sounds ([33](33-keys-acid.md): E-PIANO, ORGAN, STRINGS, ACID; and [34](34-sounds-effects.md): MULTITAP, DOUBLER, AMP, HALF, VINYL, TUNE, HARMONY; 2026-12-14). SOUND's picker shows 8 machines, so SAMPLER and MIDI wait for a bigger picker (UI13).
- The live review's decisions (LD1-LD6): CLICK OUT on outputs 3/4, CLIP's live layout, RESET PERFORM,
  NOTE's drum layout, project change with send tails and TEMPO GLIDE, swing per pattern, 64 steps and 128
  patterns, per-track SPEED and PLAY.
- Kits per pattern bank and song sections ([21](21-kits-and-sections.md), BACKLOG SQ10, SQ7; 2026-12-13): 16
  kits, each pattern bank A-P plays one, swapped at the pattern's line with the send tails ringing on; each
  chain slot is a section with REPEAT and the scenes, morph, ENERGY, tempo, TRANSPOSE and mutes it sets.
  On screen and the OLEDs since KS3 (header kit chip, CHAIN's sections, the pattern sheet's kit row, the
  held slot's fields on the strip and the OLEDs; kern/ui/DESIGN.md "Kits and song sections").
- Song automation ([27](27-song-automation.md), BACKLOG SQ14; 2026-12-14): knob lines over the chain's slots on the
  macros and MASTER knobs, heard while the chain plays, the hand wins until BACK TO SONG, AUTO REC (CLIP, EDIT +
  LAUNCH 1) writes a move into a line. Host-tested, not on the Force; no screen yet (SA1).
- Panic on STOP twice, and a panic that keeps playing on SHIFT + STOP ALL (LV33); the set list with the next
  song read ahead (LV23); knob, macro and MASTER moves recorded into patterns (LV34).
- RESAMPLE (2026-12-13, [22](22-resample.md), BACKLOG SM2): a take of the master, inputs 1/2 or one track
  to `KERN-DATA/Samples/Resample/`, on the bar grid or free, put on a SAMPLER or LOOP track (SHIFT + MASTER
  opens its page: settings on the Q-Links, pad 23 takes, pad 24 drops). The Force opens capture beside playback, unlinked [A85].
- The crossfader between tracks and the cue mix (2026-12-14, [37](37-crossfader-cue.md), BACKLOG LV38, LV22, AU9): hold ASSIGN A / B + a track button puts the track on a side, the fader that morphs scenes also fades those tracks (XF CURVE); SHIFT + SOLO makes SOLO a cue, and the cue pair (CUE OUT 3/4 or 1/2) carries the cue mix. Host-tested, untried on the Force (A107, A108); the screen is LV41.
- The input looper (2026-12-14, [31](31-input-looper.md), BACKLOG SM19): inputs 1/2 recorded into a loop and
  overdubbed a layer at a time (UNDO / REDO, MUTE, CLEAR), on the bar grid or free, one cycle exported into a
  sample (MASTER pads 27-29; its settings are Q5-Q7 of RESAMPLE's page). Untried on the Force [A85, A97].
- Code review round 1-3 ([review](../reviews/2026-12-12-code-review.md), BACKLOG §2.8a): 55 findings, all fixed
  but AU-8's sub-block p-locks; and the Force-only compiler flags (`6ea3363`: `-O3` with a NEON-safe float
  set, the master clip in two passes; [spikes/compiler-flags](../../spikes/compiler-flags/README.md)).

**Built on 2026-12-13 and 2026-12-14**: each item is host-tested, and its status (Done or Device) is in its
BACKLOG row. The Force has played the card of v0.01 (PRs up to 94); PR 100
waits for the next card.

- *Sequencing*: the note grid / piano roll on STEP ([29](29-note-grid.md)); chords on a step and QUANTIZE /
  HUMANIZE with the QUANT sheet ([43](43-chords-on-steps.md), [44](44-quantize-humanize.md)); 16 LEVELS,
  PROGRESSION and TONNETZ pads ([42](42-pad-play-modes.md)); sequencer extras (lock ranges, MOD slots, EUCLID,
  tempo ramp; [41](41-sequencer-extras.md)); one project time signature ([48](48-time-signatures.md)); GEN SONG,
  SPINE writing a song of up to seven sections into free patterns and the chain ([50](50-gen-song.md)); song
  automation ([27](27-song-automation.md)).
- *Live*: clip launch and follow actions, the clip launcher as STEP features ([30](30-clip-launch.md),
  [47](47-clip-personality.md)); the crossfader between tracks and the cue mix ([37](37-crossfader-cue.md)); the
  clip indicator ([51](51-clip-indicator.md)); the touch screens for the panel features ([45](45-touch-screens.md));
  the pad map overlay with status chips; the idle saver ([46](46-idle-saver.md)); the visualizer
  ([26](26-visualizer.md)); preset audition while stopped ([13 §5](13-presets.md#5-controls)).
- *Sound*: the keys machines and ACID ([33](33-keys-acid.md)); PLUCK, SUPERSAW and NOISE ([53](53-pluck-super-noise.md))
  written against the machine SDK ([52](52-machine-sdk.md)): 22 machines now. Effects: 37 types with 151 factory
  presets, group buses, the CPU budget, MASTERING and SIDECHAIN ([25](25-effects.md), [34](34-sounds-effects.md),
  [40](40-effects-backlog.md)); presets that carry the track's two inserts and SETTINGS > AUDIO > KEEP INSERT
  ([13 §8](13-presets.md#8-inserts)); locks, scenes, macros and motion on the inserts and user `.kfx` effect
  presets ([40](40-effects-backlog.md)); the fix for clicks when switching an effect ([25 §12](25-effects.md#12-switching-without-clicks-fx14)).
- *Sampling and files*: SAMPLE EDIT on the unit ([32](32-sample-edit.md)), the input looper ([31](31-input-looper.md)),
  EXPORT of songs, patterns and stems ([35](35-export.md)), USB storage and audio, MIDI to a computer
  ([38](38-usb-and-connections.md)), MIDI learn ([36](36-midi-learn.md)) and MIDI timing ([39](39-midi-timing.md)).
- *Updates*: signed releases fetched from the unit, STABLE and DEV channels ([54](54-online-update.md)); the release key, the site kern.einblick.dev and the first DEV release (v0.01, 2026-12-14) are done; there is no STABLE release yet. An update through CHECK has not run on a Force: that needs a v0.02 on top of v0.01 (UP3, A143-A148). First installs come from a card zip and a starter zip on the same site ([54 §11](54-online-update.md#11-first-install-zips-up9)); one run on a Windows PC with only the zips is open (A149).
- *Engine*: render workers, one to three cores ([49](49-render-workers.md); measured on the Force; RENDER AUTO is the default since 2026-12-14).
- *Install*: [INSTALL.md](../../INSTALL.md) (copy to the card, run on the Force) and [INSTALL-SHELL.md](../../INSTALL-SHELL.md) (`tar` over ssh); building, updating, dev SSH and the unverified list are in [docs/guides/](../guides/).

**M2: audio passthrough at target latency** ([07 M2](07-roadmap.md#m2-audio-passthrough-at-target-latency)): round
trip 3.83 ms at 64 x 2 and 9.64 ms at MPC's 128 x 3, converters 0.93 ms (A05 settled [V:S23]); two joins per
block 18.4 us at p99.9 (A46 settled [V:S24]); the audio DMA IRQ re-prioritized and restored (A30 narrowed); a
10-minute soak at 64 x 2 under load [V:S25] and a second one [V:S26] found the 2-period queue too short for a
spinning audio thread. Left: the hour-long soak (A04), drift over an hour (A06), the IRQ change with audio
running (A30), and the period decision (ADR-0005).

**M1, the KERN-side starter parts** ([07 M1](07-roadmap.md#m1-the-surface-lights-up-and-reads-input)): the
power key (held 1.5 s: autosave and power off) ran on a cold boot [V:S22]; MENU > AKAI MPC, the crash-loop
guard and the starter's removal are built and not yet run on the device (BACKLOG PL6-PL8). ADR-0009 (Mesa
source) waits for the owner. Each run that stops MPC or writes to the device needs the owner's go-ahead.

**Force workflow study** ([10](10-force-workflow-study.md)): on 2026-12-12 the owner decided its Top-10 item 1:
SHIFT + track select = launch quantization per the printed labels, track settings on hold EDIT + track
select. [ADR-0010](adr/0010-control-grammar.md) rule 2 makes the Force guide the reference for printed
functions; [08 §2-§4](08-interaction-model.md#4-global-assignments) applies it, matched to M1's measured
control map (no XYFX, METRONOME or OVERDUB button [V:S18]) and partly on open assumptions A61-A64, which need
the photo of the panel. The bindings that rest on A61-A63 are switches in
`kern/personalities/step/open_map.hpp`.

**Waiting on the owner** ([07 Open questions](07-roadmap.md#open-questions), [BACKLOG §3](../BACKLOG.md#3-waiting-on-the-owner)):
the rehearsal and listening pass; the ALSA period after it; Q1 who installs KERN; Q2 target firmware and when M1u may run; Q9
licence (MIT, decided) and the name check, and when to publish; Q10 sample import from MPC folders; Q11 which jack is which.

## 5. Repository, sync and builds

- **Home**: development happens in a private GitHub repository, branch `main`; the public repository `Devko/KERN`
  receives filtered, squashed syncs of it ([PUBLIC-REPO](../PUBLIC-REPO.md)). Sessions clone the private one,
  commit on top of `main` (rebase first, small commits) and push; a session that cannot push to `main` pushes a
  branch and hands it to the session that lands work.
- **No CI runners**: the owner decided on 2026-12-12 that the repository gets no GitHub Actions workflows or
  any other hosted runner (no budget). Tests run where the work is done: `make test` on the PC (WSL) or in a
  cloud session, ARM tests under `qemu-arm` ([05 §7](05-dev-workflow.md#7-ci)).
- **Builds**: `build/` is ignored everywhere. The Force card (`kern/build/force/card/KERN`) is built on the PC,
  from a snapshot of one commit (`git archive`), because several sessions commit at once; nothing built is
  committed.
- **Never pushed**: Akai binaries or factory content, device output that is not redacted, keys.

## 6. Working on the device

How to reach the owner's Force (address, host key, SSH client, BusyBox quirks) is in
[05 §4](05-dev-workflow.md#the-owners-force-today); how a spike that stops MPC must run (RAM disk, detached run,
restart from an exit trap, watchdog check) is in [05 §8](05-dev-workflow.md#8-spikes). In KERN mode there is
no root SSH without a key: `kern-devssh` on port 2222 with the key on the card (BACKLOG PL9, [A55]). The way
back to MPC: power off, take the card out, power on; or MENU > AKAI MPC (not yet run on the device, PL6).

## 7. Files and tools

| Path | What |
|---|---|
| `docs/concept/` | The concept: [README](README.md) (index, conventions, sources, decisions), 00-54, [ASSUMPTIONS](ASSUMPTIONS.md), this file |
| `docs/concept/adr/` | Decision records 0001-0013 |
| `docs/concept/probe/` | Stored device output, redacted (S12, S13, S18-S26) |
| `docs/reviews/` | The code review and the live performance review of 2026-12-12, the rehearsal sheet, the binding reviews and the workflow and music review of 2026-12-13 |
| `docs/BACKLOG.md` | Every feature discussed, with status; the roadmap now / next / later |
| `docs/tools/check_docs.py` | The docs' consistency check |
| `kern/` | The MVP (ADR-0011): engine, machines, surface, UI, virtual surface, tests, build and device scripts ([kern/README](../../kern/README.md)) |
| `kern/third_party/` | Vendored code with its licence (the Werk DSP: PolyWerk, SubWerk; Enaga's DSP; NanoVG) |
| `spikes/probe/` | The read-only probe: `force-probe.sh` (BusyBox `sh`, piped over SSH), `run-probe.ps1` (Windows wrapper) |
| `spikes/surface/` | M1, done: `kern-surf` (rawmidi dump, guided control mapping, pad/LED/OLED output tests on both ports) |
| `spikes/drm/`, `spikes/starter/`, `spikes/tone/` | M1 and M0b: GPU and touch, the starter and its rollback, `kern-tone` |
| `spikes/latency/`, `spikes/rt/` | M2: round trip, soaks, fork-join and IRQ priorities |
| `spikes/compiler-flags/` | Compilers and flags for the Force build, qemu instruction counts, NEON hot spots |

Sources S1-S8 are folders on the owner's PC (`<DEV>\STRATA`, `<DEV>\mockba`, the Werk plugins under
`<DEV>\*Force`): prior art and the earlier device survey. They are not in this repository; the documents
summarize what was taken from them, with file and line references ([README Sources](README.md#sources)).

Left aside on purpose: the mpc-forums thread the owner pointed to (behind a browser check, unread); HAKAI
(closed source).

## 8. History

All on 2026-12-12, in Claude Code sessions with the owner:

1. Concept written: documents 00-08, ADRs 0001-0010, the assumption list. The owner accepted ADRs 0001-0006,
   named the project KERN, and made usability a first-class goal.
2. Boot integration: MockbaMod is unmaintained for the newest firmware, so the owner chose an own starter
   (ADR-0007). It was reworked from an `/etc`-based starter to a stub in the root filesystem, because systemd
   reads its units before `/etc`'s overlay is mounted; the owner approved that one eMMC write.
3. M0a: the probe written, run three times (v1-v3), its redaction fixed after a leak was found in v1's output;
   the documents updated from it.
4. M0b: `kern-tone` written and run with MPC stopped (rates, capture, tones, memory); a second, listening run
   on the owner's request, which the owner heard. The documents moved to 44.1 kHz.
5. M1 `spikes/surface`: `kern-surf` built and run three times with MPC stopped, the owner at the Force. The
   named-button step was too fast for unlit buttons, so it was changed to wait for each press; a lights-on
   step was added. The control map, the ports and the output paths were measured (S18).
6. The owner chose a device MVP now (ADR-0011); `spikes/drm` and the starter ran; KERN booted from its card
   and from power off (S19-S22). M2 measured latency and soaks (S23-S26).
7. Parallel threads, from the afternoon: the live set flow (11, D1-D8), the panel look, the Werk synths (12),
   presets (13), the STRATA live features ST1-ST7, compiler flags, a code review, the machine registry (14,
   ADR-0012), the live performance review (LD1-LD6) and its rows, SAMPLER (15), the MIDI machine (16), panic,
   set list and performance capture; the backlog (`docs/BACKLOG.md`) collects them.
8. In the evening the PC went off; the repository moved to a private GitHub repository (§5),
   and work continues there.
