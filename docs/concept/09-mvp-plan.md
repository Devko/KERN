# 09: MVP plan: KERN STEP for live performance

Decided 2026-12-12 in [ADR-0011](adr/0011-device-mvp.md). Priorities, from the owner: (1) UI and a workflow
for ongoing live performance, with animation; (2) sound character; (3) sound quality.

## 1. Scope

**In: a performance-first subset of KERN STEP** ([03 §3](03-personalities.md#3-kern-step)), on the grammar of
[08](08-interaction-model.md) (ADR-0010).

| Area | MVP |
|---|---|
| Tracks | 8 by default; "add bank" adds 8 more (arrows switch banks, 03 §3). Pools are allocated at start for 64 tracks, since the audio thread cannot allocate; the CPU guard and a load meter in the header set the practical limit. With one audio thread, about 16-24 tracks of a typical mix are expected; the three-core estimate is about 40-80 [A27, A39] |
| Machines | Harvested from STRATA (S5): kick, snare, hat, perc; VA mono; VA POLY (8 voices). Insert: filter, drive. Sends: reverb, delay. Master: compressor, limiter |
| Patterns | 16 (2 banks x 8), up to 32 steps per track, own length per track (polymeter) |
| Steps | Trig, note, velocity, length, probability, up to 8 parameter locks |
| Perform | Mutes and solos; pattern queue at the bar (SHIFT = now); FILL; beat repeat 1/8, 1/16, 1/32; scenes A/B with crossfader morph; XYFX on master filter and delay; tap tempo; undo and redo |
| Matrix modes | STEP SEQ (home), MATRIX, NOTE, CLIP (pattern select), XYFX |
| Storage | One project, autosave, 8 save slots on the card; no browser |
| Screen pages | PERFORM (home), STEP (lanes and locks), SOUND (selected track), MIXER |

**Out**: other personalities (dropped later, 2026-12-14), sampling and audio input, MIDI out and sync, song chain, project browser, ARP,
conditions other than probability, micro-timing, retrig.

## 2. Architecture

As decided: two processes on shared memory (ADR-0003), SDL3 + GLES 2 + NanoVG + own kit (ADR-0004), 64-frame
blocks at 44.1 kHz (ADR-0005), GNU Make with GCC and Clang (ADR-0006), personality built in (ADR-0008, since superseded).

MVP simplifications, each reversible:

- **One audio thread, no render workers.** The STEP worst case is estimated at about 610 us a block with
  NEON-shaped machines and 1,120 us before reshaping ([03 §3](03-personalities.md#3-kern-step)), against a
  1,450 us block. The MVP has fewer voices than that case; workers come with M3 if the bench says so.
- **Shared memory**: header, status seqlock, one triple-buffered model view, UI-to-engine command ring. No bulk
  region until a page needs one.
- **Surface output** in the engine (ADR-0003, 08 §8): shadow state for pads, LEDs and OLEDs, diffed at most
  60 times a second.
- **kern-launch** is a shell script that starts both processes and restarts `kern-ui`; no boot chooser.

Platform backends:

| Interface | Desktop (always working) | Force (depends on) |
|---|---|---|
| `AudioDevice` | SDL3 audio | ALSA `hw:CARD=ADA2` mmap, 128-frame period to start [V:S12 "ALSA"; A04] |
| `SurfacePort` | Virtual surface window speaking the hardware's MIDI messages ([05 §3](05-dev-workflow.md#3-desktop-build-and-the-virtual-surface)) | rawmidi, message map measured by `spikes/surface` [V:S18] |
| `Display` | SDL3 window | SDL3 KMSDRM on `card0`, device Mesa (GLES 3.1 on panfrost [V:S19]) |
| `Touch` | Mouse | evdev, rotated like the screen [V:S19] |

## 3. UI and animation

- **One visual language with the pads.** Track hue on the screen equals the pad hue; brightness carries state
  as on the pads (08 §6). Dark background, high contrast, readable at arm's length on a stage.
- **Screen follows hardware** (08 §7): a mode button, Q-Link touch or track select moves the screen there.
- **Motion with meaning only**: every animation shows a state change or time. Playhead sweep and step
  pulses on the beat; queued patterns pulse until the bar; mute and solo fade (80 ms); page transitions slide
  in the direction of the hardware gesture (under 200 ms, critically damped springs, interruptible); Q-Link
  touch raises the parameter and dims the rest; crossfader morph shows both scenes blending; meters and
  master scope at 60 fps from the status seqlock.
- **PERFORM page (home)**: 8 track lanes with live step activity and level, mute/solo state, the pattern
  grid with the queued pattern, scene A/B and crossfader position, tempo and bar counter, the Q-Link strip.
  It answers "what is playing, what comes next, what is my hand on" at a glance.
- **Animation core**: springs and tweens advanced once per frame on vsync, redraw only while something moves
  ([02 §7](02-architecture.md#7-ui-rendering)). Frame time budget 16.7 ms on the Mali-T760 [A37].

## 4. Bring-up on the Force

| Step | Needs | Run |
|---|---|---|
| D0: desktop MVP | Nothing on the device | Desktop |
| D1: engine on the Force, audio and surface, no screen | `spikes/surface` result (A07) | Invasive: stops MPC, `/tmp`, `EXIT` trap restarts `acvs` |
| D2: UI on the Force | A `spikes/drm` result (A59, A31) | Invasive, as D1 |
| D3: performance session | D1, D2 | Invasive, as D1; the owner plays a 20-minute set |

## 5. Work split

Four agents in parallel, each on its own subtree, integrated and reviewed by the thread session:

| Agent | Owns | First deliverable |
|---|---|---|
| Engine and sound | `kern/core`, `kern/engine`, `kern/machines`: harvest of STRATA's machines and sequencer core with their golden renders | Headless engine renders a pattern to WAV; goldens pass on the host |
| Surface and control maps | `kern/surface`, `kern/platform/*/surface`, `kern/personalities/step` maps | Control-map runtime with the 08 §9 checks; virtual surface; rawmidi backend |
| UI kit | `kern/ui`: NanoVG, layout, springs, widgets, the four pages | PERFORM page animating from a recorded status stream |
| Platform and build | Makefile, vendored SDL3 and NanoVG, shared memory, ALSA backend, armhf cross-build, `kern-launch`, run script | `make desktop` and `make force` both link; GLIBC check passes |

## 6. Assumptions this touches

A04 (period), A07-A13 and A44 (surface messages), A31 (touch), A37 (UI frame time), A47 (surface bandwidth),
A48 (desktop audio), A59 (Mesa). The MVP settles none by itself; D1-D3 feed the M1 and M2 checks.

## 7. Status on 2026-12-12

The feature-by-feature status of the MVP and everything discussed beyond it is in [BACKLOG §2](../BACKLOG.md#2-backlog);
this section keeps the detail.

D0, the desktop MVP, runs: `kern-engine`, `kern-ui` and `kern-vsurface` on shared memory, with the
factory project (GROOVE, BREAK, BUILD, DROP at 124 BPM). `kern/tests` holds 82 test programs at `139d959`
(29 when this section was first written); `make TARGET=force` links both Force binaries against glibc 2.31 or
older. At `3c5ae21` the MVP thread reported `test_ui_hints` and `test_ui_shift` failing (the overlay's preview
rows against the real bindings; *design* owns the fix); the rest pass. Details: [kern/README](../../kern/README.md), [kern/ui/DESIGN.md](../../kern/ui/DESIGN.md),
[kern/machines/QUALITY.md](../../kern/machines/QUALITY.md), [kern/tools/README](../../kern/tools/README.md).

On the Force (D1/D2, 2026-12-12, three runs from `/tmp`, MPC stopped and restored each time; logs in
`kern/build/force/runs/` on the owner's PC): audio on ADA2 at 44.1 kHz, 128 x 3 periods, 0 xruns and 0
stalls over 9, 3 and 20 minutes; the panel answers the identity request; kern-ui draws at 800x1280 rotated
270 on KMSDRM. Touch did not work in the first run (the Force SDL3 build has no udev); kern-ui now reads the
ILI2117 touchscreen through evdev, and the owner confirmed touch in the second run. The OLEDs stayed dark:
KERN's packing was wrong and a partial-window OLED message latched them dark, in MPC too, until a power
cycle. KERN now sends only full-area frames in the bit-stream encoding settled by `spikes/surface` check 11
(A13), at most 8 frames/s for all displays (A47: up to 16 leave input unaffected [V:S18]), and resends its
whole panel state 3 s and 6 s after start (the surface clears early output once, check 6).

From the card (2026-12-12 afternoon): KERN booted from the KERN card with MPC never running, and twice from
power off; sound, pads, touch and the OLEDs worked, and the power key powered the Force off [V:S21] [V:S22].
The owner played it and reported clicks when turning knobs on a sounding VA POLY, Q-Links that stepped, a
small machine chip and a visible mouse cursor; all four were fixed (BACKLOG AU5, AU12, AU13, SN3, UI10). The
card in the Force is the build copied at about 17:15 UTC; a card from `4cab5a9` was built at 18:27 UTC and not
copied; nothing later has run on the Force.

The evening of 2026-12-12, host-tested only, each row in [BACKLOG §2](../BACKLOG.md#2-backlog): presets for
every machine and their browser ([13](13-presets.md), SN14, SN15, LV27); POLYWERK and SUBWERK
([12](12-werk-synths.md), SN4-SN6); the STRATA live features ST1-ST7; the machine registry
([14](14-machines.md), SN16); SAMPLER ([15](15-sampler.md), SM6) and the MIDI machine ([16](16-midi-machine.md),
SM8), both out of reach of SOUND's 8-tile picker until UI13; the live performance review's decisions LV26-LV31,
SQ3, SQ4, SQ11; panic (LV33); the set list (LV23); performance capture (LV34); the panel look (UI1) and the
live-state row (UI12); code review rounds 1-3 (RV1-RV6); the Force-only compiler flags (AU7, `6ea3363`) and
the resolved-parameter cache (`a429003`, about 10% fewer instructions a block, bit-exact). Versions at
`139d959`: `kViewVersion` and `kLayoutVersion` 30, project file 8.

Done beyond §1: mixer on the Q-Links (level, pan, send A, send B), quantized mutes and solos, tap tempo,
count-in, scene capture from the current sound, pattern names and colours, a click page, a master
saturation stage (WRM, default 0.3), on a second Q-Link bank of the master page as WARMTH (KNOBS on MASTER;
the eight master knobs stay). Performance controls: the launch quantization (SHIFT + track select [A63])
times pattern changes, STOP ALL, mutes and solos from the panel and the screen, and scene recall (a tap on
LAUNCH 4 / 5 or ASSIGN A / B [A62] snaps the crossfader at the line; SHIFT + tap at once); the header and
the OLEDs read it from the view. Pad pressure on keys has a dead zone, two-pole smoothing and a glide back
on release; STOP, a project load, the track's last key up and a pattern change with no key down clear it.
The dead zone and time constants are starting values for D3 to tune.
Recording (SHIFT + REC) gained RECORD TO (Q4: record into a chosen track whatever is selected;
FOLLOW = the selected track; not saved) and LENGTH (Q5: OFF, 1, 2, 4, 8 bars; after that many bars
the pass ends by itself and the pattern plays on, chosen over looping into overdub so a take frees
the hands on stage; saved with the project). Host-tested only ([kern/ui/DESIGN.md](../../kern/ui/DESIGN.md)).

STEP depth for live play (branch `mvp-step`; desktop tests only, nothing played on the Force): every §1 row
has code and host tests. Added: a Q-Link turned while steps are held, a step-field turn and the STEPS knob are
each one undo step per turn, however many steps are held (`kern/core/undo.cpp` `push_step_turn`; before,
every detent was its own step and a turn could fill the 256-step ring); steps copy across tracks
(`Cmd::CopyStepTo`: COPY in MATRIX, or COPY + step, jog to another track, step in STEP SEQ); the CPU
guard refuses "add bank" while the audio thread's peak load is above 70% of a block (the threshold is an
estimate [A27]). The code also holds conditions, micro-timing, retrigs, ARP and the chain, which §1 lists
as out; they stay outside the MVP's acceptance.

Live set flow ([11](11-live-set-flow.md), D1-D8 decided as recommended; branches `mvp-backlog` and
`mvp-backlog2`, host tests only): DELETE asks twice for patterns, tracks and the chain; the crossfader picks
up after a snap; STOP ALL again cancels; DELETE + MUTE / SOLO clears every mute or solo with one toast; a
project load while playing lands on the launch line and UNDO right after takes it back; SHIFT + touch a
Q-Link returns to the value as saved; a tempo gesture is one undo step; UNDO's toast names what came back;
a crashed engine comes back on the newest autosave with the tempo and pattern, PLAY to resume. No pad boot
chooser (D8). The screen's side of these (NEXT for a project, the saved mark, the restart card) is the
design thread's, from the EngineView fields of `kViewVersion` 13.

Learned on the way:

- S10's header is CC BY-NC 4.0, not CC0 ([README](README.md#sources), corrected). KERN takes only MIDI
  numbers from it, in `kern/surface/force_map.hpp`, which keeps every unconfirmed surface message with its
  assumption id (A07-A13, A44). `spikes/surface` corrects that one file.
- CPU, estimate only: the factory set takes about 17 us per block on the cloud host; scaled to the A17,
  about 87-131 us, 6-9% of a block on one core; 64 tracks about 390-585 us [A27]. A device run measures it.
- The Ubuntu cross `libstdc++.a` expects glibc 2.39; `kern/platform/force/sys_glibc_compat.c` supplies the
  few symbols glibc 2.31 lacks. A cross GCC built against the sysroot would remove it.

## 8. What needs the owner

The current list across all threads: [BACKLOG §3](../BACKLOG.md#3-waiting-on-the-owner). Rows 3-5 of the first
version of this table (the read-only check, `spikes/surface`, D1/D2) ran on 2026-12-12.

| # | What | Kind |
|---|---|---|
| 1 | Build a card from `main` on the PC and copy it to the KERN card (a session can do both when the PC and the Force are on) | PC |
| 2 | D3: the live review's rehearsal script on the Force, render-time log on ([review §5](../reviews/2026-12-12-live-performance-review.md#5-rehearsal-script-for-lv25-the-mvps-d3-set), [rehearsal sheet](../reviews/2026-12-12-rehearsal-sheet.md); BACKLOG LV25) | On the Force, KERN mode |
| 3 | The listening pass: the factory demos, the preset tours, then the Force through a PA during row 2 (BACKLOG SN19) | PC, then the Force |
| 4 | The ALSA period after row 2's render times: 64 x 3 recommended (BACKLOG AU3) | Decision |
| 5 | MIDI clock and the MIDI machine with real gear on the rear MIDI ports and USB (BACKLOG ST7, SM9) | On the Force, KERN mode |
| 6 | A kit per pattern bank (BACKLOG SQ10, LD4): the owner said to start it on 2026-12-13; built and host-tested ([21](21-kits-and-sections.md)), to play in row 2 | Done |
| 7 | Order after STEP (Q7) | Decision |
| 8 | The live set flow's decisions D1-D8: decided 2026-12-12, all as recommended ([11 §5](11-live-set-flow.md#5-decisions-for-the-owner)); built, to play in row 2 | Done |
