# KERN: handover, state on 2026-12-16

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
grown into the whole instrument (23 machines, effects, sampling, song and clip features, expansions, an online update).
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

**Assumptions**: 108 open, 32 settled, 7 withdrawn ([ASSUMPTIONS.md](ASSUMPTIONS.md)); most open ones are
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
  mode needs a key on the card (A55); where root SSH comes from (A60: the owner says Developer mode, with MockbaMod's
  leftovers still on his Force; [INSTALL.md step 2](../../INSTALL.md#2-turn-on-developer-mode)). SD autorun through
  Developer mode (A58) is settled [V:S42].
- Every Akai update removes the stub; reinstalling needs root once per firmware version (R3 in
  [06](06-risks-and-nongoals.md)).
- The first install now has two routes: the starter's `install.sh` over SSH, and Developer mode's `autorun.sh` from the
  card, where MPC's YES replaces the typed confirmation ([INSTALL.md](../../INSTALL.md), A58 settled, [V:S42] [V:S44]).
  Both have run once, on the owner's Force; `uninstall.sh` has run once too. A fresh PC with only the two zips (A149) and
  a firmware other than build `20261106132031` are untried.
- DEV releases v0.01 to v0.10 are published at kern.einblick.dev ([54](54-online-update.md); what each one changed and
  what has not run on a Force: [CHANGELOG](../../CHANGELOG.md)). The owner's Force took v0.01 to v0.03 over the air on
  2026-12-14 (CHECK, DOWNLOAD, INSTALL and PREVIOUS ran; a deliberately bad build has not). Card updates stay the
  owner's decision: stage the card, then ask before restarting KERN. There is no STABLE release yet. Only MPC OS 3.10.1
  has been tested.


## 4. What is built, and what is next

The whole feature list with status, and the order now / next / later: [BACKLOG](../BACKLOG.md); what waits on the
owner: [BACKLOG §3](../BACKLOG.md#3-waiting-on-the-owner). Every item below is host-tested; the BACKLOG row says whether
it has run on the Force. The first scope was a performance-first device MVP of KERN STEP ([ADR-0011](adr/0011-device-mvp.md),
[09](09-mvp-plan.md)); it grew into the whole instrument.

**Built, by theme** (document numbers in brackets):

- *Sequencing*: 64 tracks, 128 patterns, locks, trig conditions, EUCLID, MOD slots ([41](41-sequencer-extras.md)); chords on
  a step ([43](43-chords-on-steps.md)); QUANTIZE / HUMANIZE ([44](44-quantize-humanize.md)); the note grid
  ([29](29-note-grid.md)); 16 LEVELS, PROGRESSION and TONNETZ pads ([42](42-pad-play-modes.md)); one project meter
  ([48](48-time-signatures.md)); MUTATE and GEN ([20](20-mutate-gen.md)); GEN SONG ([50](50-gen-song.md)); recording of
  knob moves and song automation ([27](27-song-automation.md)).
- *Live*: the set flow's decisions D1-D8 ([11](11-live-set-flow.md)) and the live review's LD1-LD6; kits per bank and song
  sections ([21](21-kits-and-sections.md)); song chain editing on the pads; clips and follow actions
  ([30](30-clip-launch.md), [47](47-clip-personality.md)); the crossfader and cue mix ([37](37-crossfader-cue.md)); panic on
  STOP twice and the set list ([11](11-live-set-flow.md)); the clip indicator ([51](51-clip-indicator.md)); the pad map,
  status chips, idle saver and visualizer ([45](45-touch-screens.md), [46](46-idle-saver.md), [26](26-visualizer.md)).
- *Sound*: 23 machines through the registry ([14](14-machines.md), [ADR-0012](adr/0012-machine-registry.md)), a machine
  SDK ([52](52-machine-sdk.md)): the six built-ins, the Werk synths ([12](12-werk-synths.md)), SAMPLER ([15](15-sampler.md)),
  MIDI ([16](16-midi-machine.md)), LOOP ([17](17-loop.md)), GRAIN ([18](18-grain.md)), FM4 and WAVE
  ([19](19-fm4-wave.md)), keys and ACID ([33](33-keys-acid.md)), PLUCK, SUPERSAW and NOISE
  ([53](53-pluck-super-noise.md)), RACK ([55](55-drum-rack.md)). Over 500 factory presets, with the track's two inserts
  ([13](13-presets.md)). Poly voices are budgeted by measured cost ([56](56-poly-bench.md)).
- *Effects*: 56 types and 198 factory presets on inserts, returns, groups and master, locks, scenes, macros and motion
  on the inserts, user `.kfx` presets, click-free switching, a CPU budget from measured Force cost
  ([25](25-effects.md), [34](34-sounds-effects.md), [40](40-effects-backlog.md), [58](58-fx-budget.md)). The 15 types of
  v0.10 (the long reverbs HUGE, SHIMMER and NIGHT, MOSAIC, studio and dynamics types, TAPE STOP) reserve their cost
  and have not been measured on a Force [A128].
- *Sampling and files*: RESAMPLE and the input looper ([22](22-resample.md), [31](31-input-looper.md)), SAMPLE EDIT
  ([32](32-sample-edit.md)), EXPORT ([35](35-export.md)), USB and MIDI to a computer
  ([38](38-usb-and-connections.md)), MIDI learn and timing ([36](36-midi-learn.md), [39](39-midi-timing.md)). Read-only
  expansions (SM32, [sm32](sm32-expansions.md)): browse, audition and assign the sounds of plain expansion files the
  owner already has; only the file listing has run on a Force.
- *Safety and recovery*: earlier saves and stage copies ([57](57-earlier-saves.md)); set list endings (CUT, FADE, RING) and
  custom XY layouts; quantized live changes that wait only for the latest immutable checkpoint, with a failed write warning instead of stopping playback; guarded copy, paste, kit recall and live gestures in v0.10
  ([refinement](../reviews/refinement/README.md), [runtime repair](../reviews/2026-12-16-runtime-repair.md)).
- *Engine*: render workers on one to three cores, bit-identical ([49](49-render-workers.md)).
- *Updates and install*: signed releases, STABLE and DEV channels, a site and first-install zips
  ([54](54-online-update.md)); [INSTALL.md](../../INSTALL.md), [INSTALL-SHELL.md](../../INSTALL-SHELL.md) and the guides in
  [docs/guides/](../guides/BUILD.md).

**Next on the device**, each with the owner at the Force: a card from the current `main`; the rehearsal script with the
render-time log on (LV25), which gives the render time that decides the ALSA period (AU3); the listening pass (SN19); a
Force CPU measurement of the v0.10 effects [A128]; browsing and playing expansions; pad velocities (AU14, [A75]); MIDI
clock and the MIDI machine with real gear (ST7, SM9; [A74], [A76], [A77]). Then the M2 hour-long soak (AU4), which stops
MPC for an hour and needs its own go-ahead. Left in the install path: STABLE promotion, a bad-build update test, and the
first install from a fresh PC (A149).

**Repository.** Work goes to the private `Devko/KERN-dev` (§5); the public `Devko/KERN` receives filtered syncs the owner
approves one by one. A review or build agent merges PRs and builds the update cards; the owner decides card swaps and
restarts.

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
the rehearsal and listening pass; the ALSA period after it; Q1 who installs KERN; Q2 target firmware and when M1u may run; Q10 sample import from MPC folders (SM32 reads expansions in place instead); Q11 which jack is which.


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
| `docs/concept/` | The concept: [README](README.md) (index, conventions, sources, decisions), 00-58, [ASSUMPTIONS](ASSUMPTIONS.md), this file |
| `docs/concept/adr/` | Decision records 0001-0013 |
| `docs/concept/probe/` | Stored device output, redacted (S12, S13, S18-S26) |
| `docs/reviews/` | Dated reviews and audits (code, live performance, bindings, workflows, MPFree, runtime repair) and `refinement/`, the v0.10 refinement round |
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
