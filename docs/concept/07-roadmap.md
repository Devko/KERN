# 07: Roadmap

Milestones with exit criteria. Durations are **estimates** for one developer. Every feature discussed, with
its status and the order of work now, next and later: [BACKLOG](../BACKLOG.md).

## M0: Probe

**Goal**: replace assumptions about the device with facts, without changing anything on it.

- M0a, read-only: write and run the probe ([01 §9](01-target-platform.md#9-probe-script-spec-read-only)) with
  MPC running. Store the output under `docs/concept/probe/`. **Done 2026-12-12** (S12): 13 assumptions settled,
  15 narrowed.
- M0b, **invasive, needs the owner's go-ahead**: stop MPC (`systemctl stop acvs`) and play a test tone on
  `hw:CARD=ADA2` (R1). The device has no `aplay` [V:S12 "Libraries"], so this needs `spikes/tone`: a small
  static ALSA player, which also asks for 48 kHz and reads back the granted rate (A03). Record `/proc/meminfo`
  and the ALSA devices with MPC stopped (A32); restart MPC with `systemctl start acvs`. **Done 2026-12-12**
  (S13), with the owner's go-ahead: A03 (44.1 kHz only) and A32 settled; with MPC stopped the outputs play (the
  owner heard a second run); the boot without MPC followed in M1 [V:S22]. The player ran from `/tmp`, because `edisksd` mounts the card `noexec`.
  The same test on a boot where MPC never ran follows in M1, once the starter is installed.

**Exit**: probe output stored and A02, A14, A15, A17, A18, A19, A26, A29, A41, A42, A43, A49, A52 settled
(done); A03 and A32 settled by M0b (done); audible with MPC stopped (done; A01 settled in M1 [V:S22]). A50, A55 and A57
need writes or a second `sshd` and move to M1; ADR-0009 waits for M1's GPU spike (A59). **Estimate**: 2-3 days,
of which M0b is about one.

## M1: The surface lights up and reads input

**Goal**: KERN's process owns the panel: pads, buttons, Q-Links, OLEDs, screen, touch, and the boot path.

**State on 2026-12-12**: done; KERN played on two boots from power off [V:S22]. Left are the KERN-side parts of the starter tests: the power key (held 1.5 s: autosave, power off) ran on a
cold boot [V:S22]; Switch to Akai MPC, the crash-loop guard and the removal are built and not yet run on the
device ([BACKLOG](../BACKLOG.md) PL5-PL8). M2 started the same day.

- `spikes/surface` (done 2026-12-12 in three runs, [README](../../spikes/surface/README.md)): input needs nothing
  from MPC, the control map is measured, single-pad colours, LEDs and OLEDs light [V:S18]. A follow-up check the
  same day found the working full pad repaint (a multi-entry `65` message), the LED values, the button labels and
  Q-Links 2-8; a second check found that the host can set Q-Link values, that the `65` repaint runs at 60 Hz with
  input unaffected, and that KERN can send all output on Public. OLEDs sent 1.5 s after the start stayed dark on both ports, so
  the OLED encoding is measured (A13; a partial window latched them dark until a power cycle, R22). The `load` run
  found the link's limit, about 53 KB/s, and that OLED traffic near it starves pad pressure input; the `budget`
  run found input unaffected with pads at 60 Hz plus up to 16 OLED frames per second in all (A47 settled
  [V:S18]).
- `spikes/drm` (done 2026-12-12, [README](../../spikes/drm/README.md)): master and mode set on `card0` with MPC
  stopped, the device's Mesa gives OpenGL ES 3.1 on panfrost through GBM/EGL, CPU and GPU scanout at 60 Hz with
  no missed vblank, touch maps to the framebuffer without swap or mirror, five contacts (A16, A31, A59 settled
  [V:S19]).
- The starter (ADR-0007), installed over the root SSH the Force has today (MockbaMod's leftover or Developer
  mode, unknown which [A60]): the stub written to the root filesystem (done 2026-12-12, A57 settled [V:S20]); boot with
  the card into `kern-launch` (done 2026-12-12: KERN instead of MPC, sound and touch [V:S21]) and the pad boot chooser; boot without the card into MPC (done 2026-12-12, 3.5 s later than stock [V:S20]); Switch to Akai MPC; the
  crash-loop guard; deleting `/data/kern` disables it; removal leaves no trace.
- The R1 audio test (done 2026-12-12: KERN played on two boots from power off [V:S22]), proposed in two steps ([the R1 test plan](../../spikes/tone/A01-PLAN.md)).
  Before the starter, with the owner's go-ahead: an early-stop test after a cold power-on, `acvs` stopped over SSH
  before MPC first opens ADA2 (23.85 s on the probed boot [V:S13]), `kern-tone ident` played and recorded through
  a cable; no eMMC write. If it is silent where M0b was audible, R1 has hit and Q4 goes to the owner before the
  starter is installed. After the starter: a boot from power off where MPC never ran, with a test card that plays
  and records before anything is sent to the surface. No route without the starter's eMMC write gives that boot.
- First desktop build with the virtual surface.

**Exit**:

- Complete control inventory and MIDI map for the owner's Force, checked against a photo of the panel
  (A07-A13, A44 settled); the control-map file for the global assignments exists
  ([08 §4](08-interaction-model.md#4-global-assignments)).
- All 64 pads and all button LEDs driven from KERN at 60 updates per second, and the 8 OLEDs on change within
  a budget of 8 frames per second in all, with pad input latency unchanged (A47; done [V:S18]).
- The screen shows a rotated test pattern at 60 Hz; touch positions land under the finger (A16, A31, A59; done
  [V:S19]).
- Power-on with the card reaches the KERN chooser with nothing of MPC or MockbaMod on the screen; "Switch to
  Akai MPC" reaches a working MPC; without the card the Force boots as stock; removing the starter leaves no
  trace (A50, A53, A55, A57, A60 settled).
- No eMMC writes by KERN at runtime (R10 check). **Estimate**: 1-2 weeks.

## M1u: The starter after an Akai update

**Goal**: run the whole update cycle once before anyone relies on it (R3): update, stock boot, reinstall
without MockbaMod, KERN boots.

- **Needs the owner's go-ahead**, and comes before the owner updates the firmware for any other reason.
- Before: confirm the way back, i.e. that Akai's updater installs the MockbaMod 3.9.0 image over the newer
  firmware [A54]; back up the cards; note the starter's files and checksums.
- Install the newest Akai firmware the normal way; boot with the KERN card (expected: stock MPC, `/data/kern`
  still there).
- Switch Developer mode on, let the card's `autorun.sh` reinstall the stub, switch Developer mode off, reboot.

**Exit**: KERN boots on the newest firmware after a reinstall through Developer mode (A51, A58 settled; A50
checked on this firmware), or the Force is back on the MockbaMod firmware with a decision on the next step.
Result recorded in the compatibility matrix. **Estimate**: 1 day.

## M2: Audio passthrough at target latency

**Goal**: the audio path KERN will use, measured.

- `kern-engine` skeleton: ALSA duplex (linked), 64-frame blocks, input to output passthrough, real-time setup
  of [02 §4](02-architecture.md#4-real-time-plan-without-kernel-changes), xrun counting, trace ring.
- Loopback-cable round-trip measurement for 64- and 128-frame periods with 2 and 3 periods.
- 1-hour soak per setting with `kern-bench` load on the render cores.
- Fork-join micro-benchmark (A46); IRQ thread priorities and affinity (A30).

**Exit**: round trip under 5 ms (or under 8 ms with the reason recorded) with zero xruns over 1 hour under
load; ALSA period decided (completes ADR-0005); A04-A06, A30, A46 settled. **Estimate**: 1-2 weeks.

**State on 2026-12-12**: the round trip is measured (64 x 2: 3.83 ms; A05 settled [V:S23]) and the fork-join
cost fits the budget (A46 settled [V:S24]); the audio DMA IRQ's priority can be raised and restored at runtime
(A30 narrowed). A 10-minute soak at 64 x 2 under load (busy threads on cores 0-2, the audio thread spinning
60% of each period) had xruns only in its first 15 s [V:S25]; a second run put them on the spin: with 2 periods
about 0.8 ms per period is left for work between input and output [V:S26]. The MVP's `kern-engine` is the
skeleton and more (ADR-0011), at 128 x 3 for now. Left: the hour-long soak under load per setting (A04), the
drift check over an hour (A06), the IRQ change's effect with audio running (A30), and the period, decided
from the engine's render time on the device (BACKLOG AU2, AU3).

## M3: The core runs

**Goal**: the shared engine with harvested parts, the two-process structure and the UI kit's base.

- `kern-core` and machines harvested (STRATA core and dsp, Enaga DSP, Werk `simd.h`, SPINE as a library);
  golden renders pass on the host and within tolerance on ARM.
- Engine: clock, scheduler, parallel render with two workers, mixer, sends, master, CPU guard.
- `kern-ui`: SDL3 KMSDRM, NanoVG, the kit's widgets and animation core, shared pages (mixer, browser, menu),
  shared-memory snapshots, crash restart.
- `kern-bench` on the device for every machine and the scenarios of [04 §2](04-performance.md#2-cpu-budget);
  GCC against Clang.
- Storage: project format, atomic saves, autosave, power-cut test.

**Exit**: a test pattern plays 16 tracks through real audio with the worst-case STEP scenario at or under 60%
of capacity p99 and zero xruns over 1 hour; the UI runs at 60 fps on the busiest page while it plays (A37);
killing `kern-ui` does not interrupt audio; 50 power cuts during saves leave no unreadable project (A33);
compiler for the first release chosen (ADR-0006); A20, A24, A25, A27, A28, A34, A35, A39 settled.
**Estimate**: 6-10 weeks.

## M4: First personality: KERN STEP

(Since 2026-12-14 there are no further personalities: M4 is "KERN STEP complete", and KERN is one instrument.)

**Goal**: a complete, playable KERN STEP ([03 §3](03-personalities.md#3-kern-step)).

**Exit**: every STEP function in 03 works from the hardware; control-map coverage check passes; the STEP task
tests pass with the screen covered, on the device, with at least two Force users besides the owner
([08 §10](08-interaction-model.md#10-testing-usability)); pad-to-sound latency measured (A36); a 1-hour
performance soak without an xrun. **Estimate**: 6-8 weeks.

## MVP: KERN STEP for live performance (parallel to M1-M4)

Decided in [ADR-0011](adr/0011-device-mvp.md), scope in [09](09-mvp-plan.md). The owner chose on 2026-12-12 to
build a device MVP now, in parallel with `spikes/surface`, accepting rework if R1 or R2 fail.

- D0: desktop MVP with the virtual surface. D1: engine on the Force, audio and surface, no screen (needs the
  `spikes/surface` result, A07). D2: UI on the Force (needs a `spikes/drm` result, A59, A31). D3: a
  20-minute set played by the owner.
- D1-D3 stop MPC like a spike ([05 §8](05-dev-workflow.md#8-spikes)); each run needs the owner's go-ahead. The
  MVP needs no starter.

**Exit**: the owner plays a 20-minute set on the Force from the hardware alone. The MVP does not replace
M2-M4's exit criteria; they still gate a release. **Estimate**: 3-5 weeks.

**State 2026-12-12 (evening)**: D0 runs on the desktop; D1 and D2 ran on the Force (from `/tmp`, 0 xruns),
then KERN booted from its own card with touch, pads, OLEDs and sound [V:S21] [V:S22]. The scope grew far past
09 §1 the same day (live set flow D1-D8, presets, the Werk synths, the STRATA live features, the machine
registry, SAMPLER, the MIDI machine, the live review's LD1-LD6, panic, set list, performance capture), all
host-tested; the card in the Force is the build of about 17:15 UTC. D3 is the live performance review's
rehearsal script ([review §5](../reviews/2026-12-12-live-performance-review.md#5-rehearsal-script-for-lv25-the-mvps-d3-set),
BACKLOG LV25), played by the owner on the next card ([09 §7-§8](09-mvp-plan.md#7-status-on-2026-12-12)).

## After M4

The personalities are dropped (owner, 2026-12-14): KERN stays one instrument with no personality switch. What M5 (CLIP) and M6 (GEN) held was built as ordinary features: the launch matrix, follow actions and arrangement record ([47](47-clip-personality.md), [30](30-clip-launch.md)) and GEN SONG on SPINE ([50](50-gen-song.md)). DRUM, LOOP and DRONE as modes are not planned; their machines exist (KICK to PERC, LOOP, GRAIN).

New machines go through the registry ([ADR-0012](adr/0012-machine-registry.md), [14](14-machines.md)): the
sample machines in the owner's order SAMPLER ([15](15-sampler.md)), LOOP ([17](17-loop.md)), then GRAIN
([18](18-grain.md)), all three built, on one RAM sample layer with no streaming until A24 is measured; then
FM4 and WAVE; a source SDK for community machines after four new machines (BACKLOG SN12, SN17, SM6, SM7,
SM13).

## Open questions

| # | Question | Blocks |
|---|---|---|
| Q1 | Is KERN only for your Force, or should other Force owners install it? They would install it through Akai's Developer mode, if the Force has it [A58]; open-mpc's catalog has an "alt OS" category for this kind of app (empty so far) | Distribution |
| Q2 | Which Akai firmware version is the target, and when may M1u (the update test) run? The owner's Force runs 3.10.1 [V:S12 "Identity"] | M1u |
| Q3 | May M0b stop MPC (`systemctl stop acvs`) and play a test tone, then restart it? Answered yes 2026-12-12; M0b ran | M0b |
| Q4 | If R1 hits (audio needs MPC's initialization; less likely since the outputs played with MPC stopped [V:S13]): is a warm handoff acceptable (MPC starts with a dark screen and adds boot time), or an external USB audio interface, or neither? | R1 fallback |
| Q5 | Personalities as one binary pair each, chosen at boot (ADR-0008)? Answered yes 2026-12-12; reversed 2026-12-14: no personality switch, no further personalities | M3 structure |
| Q6 | The control grammar and honouring printed labels (ADR-0010)? Answered yes 2026-12-12 | M1 control map, 03 |
| Q7 | Order after STEP: CLIP then GEN, as proposed? Answered 2026-12-14: moot, the personalities were dropped; CLIP's work and GEN SONG are STEP features ([47](47-clip-personality.md), [50](50-gen-song.md)). STRATA's track-level MUTATE and GEN are in STEP since 2026-12-13, [20](20-mutate-gen.md) | M5+ |
| Q8 | May the probe's optional parts run: the passive pad dump (`--pads`) and the small read-only touch helper binary? Moot: the device has no `aseqdump` or `timeout` [V:S12 "Libraries"]; both move into M1's surface and DRM spikes | - |
| Q9 | KERN's licence and whether it will be published; a name check for KERN before any release (ADR-0002). Licence decided 2026-12-13: MIT (owner, after a licence audit); publication from a fresh repository with one cleaned commit, BACKLOG PL24. Open: the name check, and when to publish | Release |
| Q10 | Should KERN import samples from the internal SD's MPC folders (read-only)? SAMPLER reads `KERN-DATA/Samples` on the KERN card today ([15](15-sampler.md)) | Storage design |
| Q11 | In M0b's listening run, which jacks gave 1, 2, 3 and 4 beeps (main outs, mix outs, headphones)? Not noted; `kern-tone ident` repeats it in M1 | Output routing |

## Pending decisions

| Decision | State | Decided by |
|---|---|---|
| [ADR-0005](adr/0005-audio-block.md) ALSA period and buffer count | Engine block decided; period open: M2 recommends 64 x 3 once the engine's render time on the device shows the headroom (BACKLOG AU3) | M2 measurement, owner |
| [ADR-0006](adr/0006-build-and-compilers.md) shipped compiler | Both built; GCC 13 with Force-only flags landed (`6ea3363`; GCC 14 and Clang gained nothing under qemu, [spikes/compiler-flags](../../spikes/compiler-flags/README.md)); the Force timing and the pick open | M3 benchmark |
| [ADR-0007](adr/0007-boot-integration.md) boot integration | Accepted (stub in the root filesystem, logic in `/data/kern`); installed on the owner's Force, boots to prove | M1 and M1u tests |
| [ADR-0008](adr/0008-personality-composition.md) personality composition | Superseded 2026-12-14 | Owner (Q5) |
| [ADR-0009](adr/0009-mesa-source.md) Mesa source | Proposed; M1's GPU spike found the device's Mesa 24.0.7 working (GLES 3.1) | Owner, now that the spike ran |
| [ADR-0010](adr/0010-control-grammar.md) control grammar | Accepted 2026-12-12 | Owner (Q6) |
| [ADR-0011](adr/0011-device-mvp.md) device MVP | Accepted 2026-12-12 | Owner |
| [11 §5](11-live-set-flow.md#5-decisions-for-the-owner) live set flow, D1-D8 | Decided 2026-12-12: all as recommended | Owner |
| [ADR-0012](adr/0012-machine-registry.md) machine registry | Accepted 2026-12-12: in-tree registry now, a source SDK later, no binary plugins | Owner |
| [Live review §6](../reviews/2026-12-12-live-performance-review.md#6-decisions-for-the-owner) LD1-LD6 | Decided 2026-12-12 with the owner's changes (click configurable, preset loads instant, a full SAMPLER instead of a one-shot); all built, LD4's kit per pattern bank (SQ10) on 2026-12-13 ([21](21-kits-and-sections.md)) | Done |
