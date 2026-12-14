# 02: Architecture

How KERN is built: the platform layer, processes and threads, the real-time plan, audio, surface, UI,
storage, boot and exit. Decisions referenced: ADR-0001 (new engine), ADR-0003 (two processes), ADR-0004 (UI
stack), ADR-0005 (64-frame block), ADR-0007 (boot). ADR-0008 (one binary pair per personality) was superseded on 2026-12-14: KERN is one instrument and has no personality switch.

## 1. Overview

```
kern-boot.service (stub in the root fs) --card present--> kern (transient) -> kern-launch
        |                                                                      |
        +--no card or failure--> acvs.service (Akai's normal start: MPC)      |
                         +------------------------------------------+-----------------------+
                         |                                                                  |
                 kern-engine  (real-time, mlockall)                                  kern-ui  (normal)
   ALSA PCM <-> audio thread (core 3) <-> render workers (cores 1, 2)        SDL3/KMSDRM, GLES, NanoVG
   surface MIDI <-> surface thread ---------------> command rings           touch (evdev) -> commands
                    control thread (model, undo, SPINE) ----> snapshots ---> draws from snapshots
                    storage thread (files, streaming, logs)        shared memory /dev/shm/kern-*
```

Everything runs as root from the card. The only files on the eMMC are
the starter's: a stub of about 1 KiB in the root filesystem and `/data/kern`, installed once per Akai firmware
version (ADR-0007).

## 2. Platform layer

The brief's Enaga-ABI shim is replaced by a thin platform layer of KERN's own (ADR-0001). Each interface has
a Force backend and a desktop backend ([05](05-dev-workflow.md)):

| Interface | Force backend | Desktop backend |
|---|---|---|
| `AudioDevice` | ALSA `hw:` PCM, mmap, found by card id | ALSA, CoreAudio or WASAPI through SDL3 audio or PortAudio |
| `SurfacePort` | ALSA rawmidi on the surface card's three subdevices | The virtual surface (an SDL window with 64 pads, buttons, Q-Links and OLEDs), or a real Force surface over USB-MIDI if one is attached |
| `MidiPorts` | DIN port (surface subdevice 2), USB-host MIDI devices via ALSA | Host MIDI |
| `Display` | SDL3 KMSDRM on `card0`, GLES via the device's or a bundled Mesa (ADR-0009) | SDL3 window, GLES or desktop GL |
| `Touch` | evdev multitouch, rotated and scaled from `EVIOCGABS` | Mouse and touch of the window |
| `Storage` | POSIX files on the card, atomic saves | A data folder |
| `System` | Thread priority and affinity, `mlockall`, governor, IRQ thread priorities (all optional, all logged) | No-ops |

Engine and control-map code sees only these interfaces.

## 3. Processes and threads

| Process | Thread | Core | Policy, priority | Job |
|---|---|---|---|---|
| kern-engine | audio | 3 | FIFO 80 | ALSA I/O; per 64-frame block: commands, clock, scheduler, prepare, fork render, join, mix, master, publish status |
| | render worker 1, 2 | 1, 2 | FIFO 79 | Render their share of tracks and buses each block |
| | surface | 0 | FIFO 70 | Read the surface's MIDI, run STEP's control map, write LEDs and OLEDs |
| | control | 0 (floats over 0-2) | OTHER, nice -5 | The project model, edits, undo, SPINE generation, snapshots for the UI |
| | storage | 0 (floats over 0-2) | OTHER, nice 5 | Loads, saves, sample decoding, streaming prefetch, logs |
| kern-ui | main | 0-2 | OTHER | Frame loop at vsync: read snapshots, animate, draw, read touch, send commands |
| kern-launch | (shell) | any | OTHER | Start, supervise, restart; boot chooser |

**Who owns what.**

- The **control thread owns the project model** (patterns, clips, kits, mixer, settings) and its undo history.
  Every edit, from any source, is applied there first.
- The **audio thread owns playback state** (transport, playheads, voices, smoothing) and a render copy of
  the parts of the model it plays. The control thread updates that copy through commands, never by writing
  shared structures.
- Pad presses and Q-Link turns that must sound or move at once go from the surface thread straight to the
  audio thread's command ring; the same event also goes to the control thread, which records it in the
  model. Pad-to-sound never waits for the control thread or the UI.
- Live recording: the audio thread timestamps recorded events into a ring; the control thread merges them
  into the model and sends the updated render copy back, well within one bar.

**Rings and wake-ups.** Every queue is single-producer, single-consumer, lock-free, with fixed-size messages
(64 bytes). Real-time consumers poll their rings at block start; non-real-time consumers sleep on an
`eventfd`. Rings: surface->audio, control->audio, audio->control (recorded events, notices), surface->control,
ui->control (in shared memory), control->ui notices (in shared memory).

**Shared memory** (`/dev/shm/kern-<build-id>`, created by the engine, mapped by the UI):

| Region | Size | Writer | Mechanism |
|---|---|---|---|
| Header | 4 KiB | engine | Magic, layout hash, build id, heartbeat counter |
| Status | 4 KiB | audio thread, each block | Seqlock: transport, playheads, meters, CPU per core, xrun count |
| Model view | 4-16 MiB | control thread | Triple buffer of position-independent structs (offsets, no pointers), with a change counter per section so the UI re-reads only what changed |
| Bulk | 32-64 MiB | control and storage threads | Waveform overviews, scope buffers, generated thumbnails, each with a generation counter |
| UI -> engine ring | 256 KiB | kern-ui | Commands (touch edits, navigation, file actions) |
| Engine -> UI ring | 256 KiB | control thread | Notices (errors, toasts, completed jobs) |

The UI never writes model data; it sends commands and waits for the change to come back through the model
view, the same rule STRATA follows [V:S5 app/engine.hpp:1-5].

## 4. Real-time plan without kernel changes

Everything here is a runtime setting a root process may make; the bootloader, kernel, kernel command line
and drivers stay untouched. Each setting is applied by `kern-engine` at start, logged, and undone at exit
where it is global.

| Measure | How | Assumption |
|---|---|---|
| Real-time threads | `pthread_setschedparam` SCHED_FIFO 70-80 for audio, workers, surface. A root process may: MPC runs its audio threads SCHED_RR 20 under the same `acvs` limits | [V:S12 "Threads and IRQs"] |
| Core layout | Audio thread on core 3, one worker on core 2, a second worker on core 1; UI, surface I/O, storage and everything else on cores 0 and 1. Akai's kernel command line already isolates cores 2 and 3 (`isolcpus=2-3`), so no other task runs there unless pinned; KERN pins its threads with `pthread_setaffinity_np`. There are no cpusets to configure | [V:S12 "Kernel config", "CPU"] |
| All cores online | All four are online and no hotplug was seen; nothing to do | [V:S12 "CPU"] |
| CPU frequency | Akai already sets `performance` on all cores; KERN checks it at start and logs the frequency. Sustained clock under load [A20] | [V:S12 "CPU"] |
| Interrupt threads | Under PREEMPT_RT, IRQ handlers are threads, today at FIFO 50. Raise the audio DMA's IRQ threads (on core 3) and the EHCI controller's (surface, card reader and drive bay; on core 2) to FIFO 85; on a KERN boot the audio DMA's land on core 0, so kern-engine moves them to core 3 at start and puts back what it found at exit (2026-12-13: clicks with the panel busy, S28) | A30 |
| Memory | `mlockall(MCL_CURRENT | MCL_FUTURE)` in the engine; all pools allocated and touched at init; thread stacks sized and pre-faulted; no allocation, file access or blocking lock in audio and workers. Debug builds trap `operator new` on those threads | |
| Denormals | FPSCR flush-to-zero set on every real-time thread (NEON flushes anyway) | |
| Fork-join | Workers spin briefly on a cache-line flag, then sleep on a futex; built as `engine/render_pool.cpp` with one join per block (tracks, then the group inserts; [49](49-render-workers.md)) | A46 |
| CPU guard | Each block's render time is measured; above 80% of the block the guard sheds the oldest release-phase voices first, then grains (STRATA's `cpuguard` [V:S5 app/engine.hpp:28]); the header shows it | |
| Xruns | `-EPIPE` or `-ESTRPIPE`: `snd_pcm_prepare`, refill one period of silence, restart; count and log with a timestamp; the header shows the count | |

The ALSA period wakes the audio thread through `poll()` on the PCM; there is no other timer in the audio
path.

## 5. Audio I/O

| Setting | Value | Notes |
|---|---|---|
| Device | `hw:CARD=ADA2,DEV=0` (found by id, not number), no ALSA plugins: 4 channels out, 2 in | [V:S12 "ALSA"] |
| Access | mmap interleaved, capture and playback linked (`snd_pcm_link`) | [A06] |
| Format | S32_LE, the format MPC uses; float inside the engine; conversion with NEON at the edges | [V:S12 "ALSA"] |
| Rate | 44.1 kHz, the only rate ADA2 accepts; every module takes the rate at init | [V:S13], ADR-0005 |
| Engine block | 64 frames (1.45 ms at 44.1 kHz) | ADR-0005 |
| Period | 64 or 128 frames; 2 or 3 periods per buffer; decided in M2 | [A04] |
| Target latency | Analog round trip under 5 ms; 8 ms is the release ceiling. Measured: 3.83 ms at 64x2 | [V:S23] |

Measured round trip through a cable, at 44.1 kHz [V:S23]: the ALSA buffer of a linked passthrough, N x P
frames, plus 0.92-0.95 ms for converters, I2S and the start, both directions together. The earlier budget
counted the capture period on top of the playback buffer; in a linked passthrough that writes one period per
captured period, the capture period is part of the N x P cycle.

| Period x periods | Buffer | Round trip | Against the target |
|---|---|---|---|
| 32 x 2 | 1.45 ms | 2.37 ms | under 5 ms |
| 32 x 3 | 2.18 ms | 3.10 ms | under 5 ms |
| 64 x 2 | 2.90 ms | 3.83 ms | under 5 ms |
| 64 x 3 | 4.35 ms | 5.28 ms | under the 8 ms ceiling |
| 128 x 2 | 5.80 ms | 6.73 ms | under the 8 ms ceiling |
| 128 x 3 | 8.71 ms | 9.64 ms | over the ceiling; MPC's setting [V:S12 "ALSA"] |

Each setting ran 10 takes, linked, with 0 xruns and a spread of one frame. Which of them holds for an hour
under load is open [A04].

Audio inputs are always open (LOOP records them; every track can monitor or sample them).

## 6. Surface driver

- **Ports**: the three rawmidi subdevices of the surface card (Public, Private, MIDI Port), opened
  non-blocking; they are free because neither MPC nor MidiLoop starts in KERN mode. Input needs no start-up
  sequence. KERN sends all output on Public, which takes it at once (Private took output only after an identity
  request or earlier Public output), and reads the MCU identity at start [V:S18].
- **Input path**: the surface thread polls the ports, parses MIDI (running status, SysEx), stamps each event
  with `CLOCK_MONOTONIC`, and hands it to STEP's control map ([08 §9](08-interaction-model.md#9-control-maps-as-data)).
  Sounding events go to the audio thread's ring with their timestamp; the audio thread places them at the
  start of the next block (lowest latency) or, in "stable timing" mode, at timestamp + one block for
  constant latency with no jitter.
- **Encoders**: the MCU reports an absolute value per Q-Link (CC 0x10-0x17), which the host can set; KERN
  turns the difference from the last value into ticks, with acceleration computed from the interval between
  ticks; touch events (G9) arrive as notes 0x53-0x5A [V:S18].
- **Output**: a shadow state of all 64 pad colours, every button LED and the eight OLED bitmaps. The control
  map writes the shadow; the surface thread diffs it at most 60 times a second and sends the minimum:
  single-pad messages for a few changes, one multi-entry `65` message for many, LED CCs [V:S18], a full-area
  frame for each changed OLED; partial windows are not sent, one probably latched the OLEDs (R22) [V:S18]. The surface clears output sent in its first seconds without MPC, so the thread
  re-sends the whole shadow a few seconds after start [V:S18]. OLED bitmaps are drawn in the engine with a small bitmap font, so they need no UI
  process.
- **Bandwidth**: the link carries about 53 KB/s sustained, and OLED traffic near that limit starves pad
  pressure input. With the pad repaint at 60 Hz plus up to 16 OLED frames per second in all, input was
  unaffected [V:S18]. The surface thread sends an OLED only when its bitmap changed, at most 8 OLED frames per
  second in all (configurable up to 16), coalescing later changes to the same OLED; pads and LEDs go first, and
  it meters bytes per second.
- **Exit**: on exit KERN clears the pads and LEDs so the panel is dark before MPC or a reboot takes over.

## 7. UI rendering

- `kern-ui` is DRM master on `card0` through SDL3's KMSDRM backend, renders with GLES through the panfrost
  driver, and presents at vsync (ADR-0004).
- **Frame loop**: read the status seqlock and changed model sections; advance animations; draw only when
  something changed or moves; otherwise sleep until the next notice or input. Idle costs nearly nothing.
- **Coordinates**: logical 1280x800 landscape; the panel's rotation (270, from the device tree's
  `inmusic,panel-rotation` [V:S12 "DRM and display"]) is in the projection matrix, since the display controller
  is not asked to rotate (MPC does not either).
  Touch goes through the inverse transform.
- **Widgets and animation**: KERN UI kit on NanoVG: retained widget tree, layout, springs and easing,
  page transitions under 200 ms, text with NanoVG's font rendering (TrueType, open fonts shipped on the card).
- **Startup**: the UI shows the KERN splash within 1 s of `kern-launch` starting; the engine may still be
  loading behind it.
- **Crash**: `kern-launch` restarts `kern-ui`; the new UI maps the shared memory and continues from the
  current model view. Audio is unaffected (ADR-0003).

## 8. Storage and projects

**Card layout** (the KERN card, label `KERN`, exFAT; in KERN mode the starter mounts it at `/run/kern/card`
with `exec` [V:S21], in MPC mode Akai's `edisksd` mounts it `noexec` under `/media/<label>`):

```
<card>/
  autorun.sh            install route through Akai's Developer mode (ADR-0007, point 8)
  KERN/                 program: replaced as a whole by an update
    kern.id             marker the starter looks for
    bin/                kern-launch, kern-engine-<p>, kern-ui-<p>
    lib/                bundled libraries under their soname (exFAT has no symlinks): SDL3; Mesa if ADR-0009 says so
    share/              fonts, UI assets, factory KERN content (KERN's own, never Akai's)
    install/            kern-install.sh and the starter's files (stub and /data/kern), tested firmware list
    dev/                dev-mode sshd configuration and host keys (off by default)
  KERN-DATA/            the user's: never touched by an update
    Projects/<name>/    project.kern, project.kern.bak, samples/
    Samples/ Kits/ Presets/
    boot.cfg            (not built: one KERN, no boot chooser)
    settings.cfg
    autosave/           the last 3 autosaves
    logs/               size-capped, rotated
```

- **Atomic saves**: write `name.tmp`, `fsync`, rename over `name` (keeping the previous file as `.bak`),
  `fsync` the directory. exFAT has no journal; this leaves the old or the new file after a power cut [A33].
- **Autosave** every 2 minutes when the project changed, and before exit.
- **Project format**: chunked binary, versioned, with a section table: sections (tracks, kits, patterns, mixer, tempo, and later ones such as METR) that an older reader skips when it does not know them. The
  harvested STRATA serialization primitives write the chunks.
- **Samples**: WAV (16, 24, 32-bit float), decoded to float in the storage thread. Preloaded into locked
  memory up to the sample budget; LOOP streams longer files through prefetch rings.
- **Import**: read-only access to the user's own samples on the internal SD (`/media/az01-internal-sd`) and
  external drives. KERN never reads or ships Akai's factory content.
- **No eMMC writes at runtime**: nothing in `/data`, `/etc` or `/var` (their overlays' upper directories are on
  `/data` [V:S12 "Storage"]); logs go to the card; KERN's stdout and stderr go to its log file. journald keeps
  its journal in RAM only [V:S12 "Journald"], so whatever does reach it never touches the eMMC. The one
  exception is installing or removing the starter, an explicit user action (ADR-0007).
- **Card removal**: binaries and preloaded samples are in locked memory, so playback continues; saving waits
  for the card and says so on the screen [A34].

## 9. Boot integration and exit

Summary of ADR-0007 (accepted; mechanism proven in M1):

1. **Starter**: a stub in the root filesystem (one unit, its enabling symlink, a drop-in beside Akai's
   `acvs.service`; about 1 KiB) and the logic in `/data/kern`. Nothing in `/etc`, whose units systemd reads
   before it mounts the overlay [A50]. Akai's files are not edited. Written once per Akai firmware version,
   because an update replaces the root filesystem [A51].
2. **At boot** `kern-boot.service` runs before `acvs`. If the partition labelled `KERN` appears [V:S21], it
   mounts it with `exec` at `/run/kern/card`; if the versions match and the drop-in is in place, it writes
   `/run/kern-active` and starts KERN as a transient unit. The drop-in's `ExecCondition=` (systemd 255 on the
   Force [V:S12 "Services"]) then skips `acvs`: MPC never starts.
3. **Otherwise** (no card, any check fails): nothing is written, and `acvs` runs Akai's normal start.
   Without the card the Force behaves as stock.
4. `kern-launch` starts the engine and UI pair. (A pad boot chooser, one pad per personality, was planned and is not built: there is nothing to choose; the way back to MPC is MENU > AKAI MPC.) No MockbaMod add-ons run: they belong to
   MockbaMod's chain inside `acvs`.
5. **Exit to MPC**: MENU > Switch to Akai MPC saves, stops both processes, clears the pads, and
   `/data/kern/kern-exit.sh` unmounts the card, removes `/run/kern-active` and runs `systemctl start acvs`.
   **Back to KERN**: reboot.
6. **Crash-loop guard**: if the engine fails to start twice within 2 minutes, `kern-launch` writes
   `/run/kern-failed` and takes the same way back to MPC; the starter skips KERN until the next reboot.
7. **Install** needs root once per firmware version: Akai's Developer mode (`autorun.sh` on the card, one YES)
   [A58], or SSH from MockbaMod or Developer mode. After an Akai update the Force boots as stock until the
   stub is written again.

## 10. MIDI and sync

- **DIN MIDI** through the surface's third port; **USB-host MIDI devices** (controllers and synths on the
  Force's USB ports) through ALSA, discovered by name.
- Every track can send MIDI instead of, or as well as, sound; GEN's parts and STEP's tracks can sequence
  external gear.
- **Clock**: KERN is master by default (MIDI clock out on chosen ports); as slave it follows MIDI clock with a
  phase-locked loop and keeps its own sample-accurate tick placement.

## 11. Failure handling

| Failure | Response |
|---|---|
| UI crash or hang | `kern-launch` restarts it; audio continues |
| Engine heartbeat stops for 2 s | `kern-launch` kills and restarts it from the last autosave; the UI shows what happened |
| Xrun | Recover in place, count, log ([§4](#4-real-time-plan-without-kernel-changes)) |
| CPU over budget | CPU guard sheds voices, header warns |
| Card removed | Keep playing; block saves until it returns |
| Save fails | The previous file stays; error on the screen; retry offered |
| Audio device missing at start | Start without audio, show the reason, keep the surface usable (R1 diagnostics) |
