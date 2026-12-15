# 05: Development workflow

Toolchains, the desktop build with a virtual surface, deploying over SSH, debugging, tests and CI.

## 1. Repository layout (proposal)

```
kern/
  core/              sequencer, model, project format, undo (harvested STRATA core/)
  engine/            block loop, parallel render, mixer, clock and sync
  machines/          synth, drum, sample, grain, FX (harvested STRATA dsp/ + Werk)
  platform/force/    ALSA, rawmidi surface, KMSDRM, evdev, system tuning
  platform/desktop/  host audio, virtual surface, window
  surface/           control-map runtime, LED/pad/OLED shadow, OLED font
  ui/                KERN UI kit (NanoVG), shared pages
  personalities/step/  STEP's control map and pages (the folder name dates from ADR-0008, superseded: no other personalities)
  spine/             SPINE as a library
  launch/            kern-launch, boot-hook.sh, installer
  third_party/       enaga-dsp, nanovg, SDL3 (source), Mesa (only if ADR-0009 bundles it)
  tests/  bench/  tools/  spikes/  docs/
```

## 2. Toolchains

| Target | Compiler | Sysroot and libraries |
|---|---|---|
| Force (armhf) | GCC 13 `arm-linux-gnueabihf-g++` (default); Clang 18 `--target=armv7a-linux-gnueabihf` (ADR-0006) | Debian bullseye armhf sysroot: glibc 2.31, so binaries run on any firmware with glibc 2.31 or newer (MPC OS 3.10.1 has 2.39 [V:S12 "Libraries"]). The Werk plugins build against the same glibc and run on firmware 3.9.0 [V:S7] |
| Desktop (x86-64 Linux, WSL2 with WSLg) | Host GCC 13 and Clang 18 | Distribution packages |

Linking on the Force:

- **Static**: libstdc++, libgcc. The device's libstdc++ (GCC 13 [V:S1]) is then irrelevant, and a firmware
  update cannot break it.
- **Dynamic, from the device**: glibc, libasound [V:S1 "Build environment"], libdrm, libgbm, libEGL,
  libGLESv2 (linked against the sysroot's versions of the same sonames).
- **Bundled on the card** (`KERN/lib`, loaded through `LD_LIBRARY_PATH` set by `kern-launch`): SDL3, built
  from source for armhf with only the KMSDRM video and no audio backend; Mesa only if ADR-0009 bundles it.
- **Checked before a card is built** (no hosted CI, §7): no `GLIBC_` symbol newer than 2.31 (`readelf -V`, as the Werk builds do [V:S7
  PolyForce/Makefile:193]); no dependency outside the list above (`readelf -d`).

Builds run in a container (Debian bookworm x86-64 with the bullseye armhf sysroot and both cross compilers),
the same image in cloud sessions and on the dev machine (WSL), with `ccache` mounted.

**Today** (2026-12-12) the container does not exist yet. Spikes build in WSL (Ubuntu 24.04) with the
distribution's `gcc-arm-linux-gnueabihf` 13.3 and link statically, so its glibc 2.39 does not matter
([`spikes/tone/build.sh`](../../spikes/tone/build.sh)). `qemu-arm` is not installed there.

## 3. Desktop build and the virtual surface

The desktop build is the same two processes (ADR-0003) with the desktop platform backend
([02 §2](02-architecture.md#2-platform-layer)):

- **kern-ui** draws the 1280x800 touchscreen; mouse and touch stand in for touches. By default it draws
  offscreen (`--embed`) and the virtual surface shows it next to the panel, so the desktop is one window;
  `KERN_DESKTOP=windows` gives it a window of its own.
- **kern-engine** with host audio (through WSLg's audio server: fine for development, not for timing
  [A48]).
- **The virtual surface**: a second window drawn as the Force's panel: 64 pads (click; vertical position in
  the pad sets velocity), launch column, both track rows, every labelled button, 8 Q-Links (mouse wheel or
  drag; hovering counts as touch), the crossfader, and the 8 OLEDs. It sits behind the `SurfacePort`
  interface and speaks the **same MIDI messages** as the hardware: it parses pad-colour SysEx, LED CCs and
  OLED bitmaps, so the protocol layer is exercised on the desktop too. Keyboard shortcuts for SHIFT, the
  transport and the edit buttons make two-handed gestures (G1, G5-G7) possible with a mouse; every other
  button, the jog and the bottom three pad rows have keys too. What KERN sends out of the MIDI port shows
  in a MIDI OUT box. Setup and use on a Windows PC (WSL2): [kern/DESKTOP.md](../../kern/DESKTOP.md).
- **Replay**: every input (surface, touch) can be recorded with timestamps and replayed. Scenario tests and
  usability task scripts use this ([§6](#6-tests)).

Most feature work (control maps, pages, sequencer behaviour) happens on the desktop; the Force is needed
for audio timing, performance and the real panel.

## 4. Deploy over SSH

The owner-facing path (build, card, starter, first boot, updates) is [INSTALL.md](../../INSTALL.md) (build: [BUILD.md](../guides/BUILD.md), updates: [UPDATE.md](../guides/UPDATE.md)); this section is the developer's.

The owner's Force accepts root SSH on MPC OS 3.10.1, logged as the `none` method (no key, probably an empty password) [V:S12]; whether it comes from MockbaMod's leftovers or
from Developer mode is unknown [A60]. The only enable link visible in `/etc` is MockbaMod's leftover; the root
filesystem's own `/etc` enables `sshd` as well (link dated 2026-11-15) [V:S20]. Akai's Developer mode
also starts root SSH [A58]; in KERN mode, where MPC (and maybe Developer mode's SSH) does
not run, KERN's dev mode starts a second `sshd` with key-only login, configured from the card (ADR-0007,
point 11) [A55]. Without any of these, a build is copied to the card in a PC card reader.

| Command | Does |
|---|---|
| `make deploy FORCE=root@<ip>` (planned: today the same steps are done by hand, [UPDATE.md](../guides/UPDATE.md)) | Builds, uploads to `<card>/KERN.new/` with `tar` over `ssh` (the device has no `rsync` [V:S12 "Libraries"]), then swaps it into place with `mv`. Writes only to the card |
| `make restart FORCE=...` | Restarts KERN: `kern-launch restart` if KERN runs; otherwise `systemctl restart kern-boot`, which decides again between KERN and MPC |
| `make logs FORCE=...` | Follows `KERN-DATA/logs/kern.log` |
| `make bench FORCE=...` | Deploys `kern-bench`, runs the scenarios, copies results back |
| `make probe FORCE=...` | Runs the read-only probe ([01 §9](01-target-platform.md#9-probe-script-spec-read-only)) and stores its output under `docs/concept/probe/`. Until the Makefile exists: `spikes/probe/run-probe.ps1 -Target root@<ip>` |

`make install-starter FORCE=...` runs `sh <card>/KERN/install/kern-install.sh` on the device: it writes the
stub into the root filesystem and `/data/kern`, reloads systemd and verifies (ADR-0007). It is the only target
that writes to the eMMC, and it asks for a typed confirmation. `make remove-starter` reverses it; neither touches
`KERN-DATA/`. Without SSH, the same installer runs from the card's `autorun.sh` through Developer mode. After an
Akai update the stub is gone and this step is repeated.

### The owner's Force today

- **Address**: on the owner's LAN, assigned by DHCP, so it changes. Ask the owner; it is not stored here.
- **Host key**: ED25519 `SHA256:mJJSam/Cuszh8DXPcDLCwDP1kgJZbwxBjrTRLDirRA8`. Compare it on the first connection;
  keep it in a known-hosts file of the project's own (`-o UserKnownHostsFile=<file>`, first time with
  `-o StrictHostKeyChecking=accept-new`), plus `-o BatchMode=yes` so a missing key fails instead of prompting.
- **Client on Windows**: Git Bash's OpenSSH (10.2 here). Windows' bundled `ssh-keyscan` fails on the Force's
  key exchange (`sntrup761`).
- **Shell**: BusyBox `ash`. `head` needs `-n N`; `od` has no `-A`/`-t` (use `od -b`); `netstat` has no `-p`;
  there is no `timeout`, `bash`, `python3`, `rsync`, `curl`, `gdb`, `strace` or `aplay` [V:S12 "Libraries"].
- **Throwaway binaries** go to `/tmp`: tmpfs of about 1 GB in RAM, not `noexec` [V:S13]. While MPC runs, the
  card is mounted `noexec` by `edisksd` [V:S12 "Storage"].

## 5. Debugging on the device

- **Logs**: one log file per boot on the card, size-capped; every thread writes through a lock-free log
  ring drained by the storage thread, so logging is allowed on real-time threads.
- **Traces**: a per-thread trace ring of timestamps (block start, render units, joins, I/O, surface events)
  dumped to the card on demand (SHIFT + MENU, or over SSH) as Chrome trace JSON, viewed in Perfetto on the
  PC. This answers "where did the time go" for xruns and latency.
- **Crashes**: a signal handler writes a backtrace and the last trace window to the card log, then
  `kern-launch` restarts the process. No core dumps (that would need changing the kernel's global
  `core_pattern`).
- **gdb**: a static armhf `gdbserver` in `KERN/tools/`, attached over SSH.

## 6. Tests

| Level | What | Where |
|---|---|---|
| Unit | Core, sequencer, machines, project round-trip, SPINE conversion, shared-memory layout hash | Host (GCC and Clang) |
| Golden renders | Every machine and effect against stored renders: exact on the host, within tolerance on ARM. Harvested STRATA goldens carried over [V:S5 docs/HANDOFF.md:171] | Host, `qemu-arm` |
| Determinism | Parallel render bit-identical to single-threaded ([04 §6](04-performance.md#6-spreading-work-across-four-cores)) | Host |
| Scenarios | Replayed input scripts run headless; assert model state and an audio hash | Host |
| Control maps | Coverage and conflict checks ([08 §9](08-interaction-model.md#9-control-maps-as-data)) | Host |
| Sanitizers | ASan, UBSan; TSan on the rings and shared memory | Host |
| Fuzzing | Project loader, MIDI parser, WAV reader (libFuzzer) | Host, nightly |
| ARM | Unit tests under `qemu-arm`; instruction counts per machine (5% regression flag) | By hand (§7) |
| Device | `kern-bench`, 1-hour soak, smoke test after each deploy (start, play a scenario, zero xruns) | Device, by script from the dev machine |
| Usability | Task tests, screen covered ([08 §10](08-interaction-model.md#10-testing-usability)) | Virtual surface from M3, device from M4 |

## 7. CI

**No hosted CI.** The owner decided on 2026-12-12 that the repository gets
no GitHub Actions workflows and no other hosted runner: there is no budget for them. STRATA's GitHub Actions
setup [V:S5 docs/HANDOFF.md:30] is not carried over. The lanes below run by hand, where the work is done:

- **Host**: `make test` with GCC and Clang, on the PC (WSL) or in a cloud session; sanitizers when a change
  touches the rings, shared memory or file parsing.
- **ARM**: `make TARGET=force` (GLIBC and dependency checks), unit tests and instruction counts under
  `qemu-arm` ([spikes/compiler-flags](../../spikes/compiler-flags/README.md)); the card folder is built on the
  PC from one commit's snapshot.
- **Docs**: `python docs/tools/check_docs.py` (links, anchors, assumption ids, sources) before every docs
  commit.

There is no device in any lane. `tools/device-ci.sh` (planned) runs the device lanes (deploy, smoke, bench)
from the dev machine against the owner's Force, and is part of every release checklist. Where §6 says "nightly", read
"run by hand before landing".

## 8. Spikes

`spikes/<name>/` holds throwaway code that answers one question; each has a README with the question, the
answer and a date, and nothing in `kern/` includes it. The first spikes are the probe (M0), the R1 audio test
(M0b) and the surface and DRM tests (M1) ([07](07-roadmap.md)). Device output is redacted (IP and MAC
addresses, UUIDs, serial numbers, passwords, host name) before it is stored under `docs/concept/probe/`.

A spike that stops MPC runs only with the owner's go-ahead, and like M0b
([`spikes/tone/m0b.sh`](../../spikes/tone/m0b.sh)):

- its binaries go to `/tmp`, so nothing touches the eMMC;
- it runs detached (`setsid ... &`) and restarts MPC (`systemctl start acvs`) from an `EXIT` trap, so a dropped
  SSH session cannot leave the Force without MPC;
- stopping MPC is safe: no process holds the hardware watchdog open (the kernel's `watchdogd` feeds it),
  systemd's runtime watchdog is off, and only `multi-user.target` wants `acvs` [V:S13]. `systemctl stop acvs`
  does not trigger `Restart=always`. Re-check this after an Akai update;
- if the owner should listen or watch, the spike waits a few seconds after stopping MPC, so the frozen screen
  is the cue.
