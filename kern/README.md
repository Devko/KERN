# kern/: the KERN code

The engine, the control map, the touchscreen and the build for the Akai Force, started as the device MVP of
[ADR-0011](../docs/concept/adr/0011-device-mvp.md) (scoped in [09](../docs/concept/09-mvp-plan.md)) and now the whole
instrument. KERN is one instrument; there are no personalities (ADR-0008 is superseded). Read
[08](../docs/concept/08-interaction-model.md) (the control grammar) and
[03 §3](../docs/concept/03-personalities.md#3-kern-step) (STEP, the data model and control map) before changing
behaviour, and [docs/BACKLOG.md](../docs/BACKLOG.md) for what each feature's status is.

## Processes

| Binary | Job |
|---|---|
| `kern-engine` | Audio thread (owns the project model and playback in the MVP), surface thread (reads the panel, runs the STEP control map, writes pads/LEDs/OLEDs), publishes views to shared memory |
| `kern-ui` | The touchscreen: SDL3 + GLES 2 + NanoVG + the KERN UI kit. Reads views, sends commands. May crash without stopping audio |
| `kern-vsurface` | Desktop only: the Force panel in a window, speaking the hardware's MIDI messages to the engine |
| `launch/kern-launch.sh` | Starts and supervises the processes |

## Tree and owners

| Path | What | Owner |
|---|---|---|
| `ipc/` | Contracts: controls, commands, views, surface shadow, shared memory | thread session |
| `platform/` | `platform.hpp` interfaces; `force/` and `desktop/` backends; shm; system tuning | platform agent (surface ports: surface agent) |
| `core/` | Project model, sequencer, undo, project files | engine agent |
| `machines/` | The 23 machines and the effects: DSP harvested from STRATA (MIT, owner's own), the Werk plugins and Enaga's DSP library; `machines/sdk/` is the machine SDK ([52](../docs/concept/52-machine-sdk.md)) | engine agent |
| `engine/` | `kern-engine` main, audio thread, mixer, scenes, perform FX, view publishing | engine agent |
| `surface/` | Force MIDI protocol, shadow diffing, OLED font and drawing, control-map runtime | surface agent |
| `personalities/step/` | The control map: modes, gestures G1-G10, pad colours, LEDs, OLED pages (the folder name dates from the personalities plan; there is only this one) | surface agent |
| `vsurface/` | `kern-vsurface` | surface agent |
| `update/` | The online update and the first-install zips: `kern-fetch`, `kern-sign`, `kern-update.sh`, `release.sh`, `card-zip.sh`, the site for kern.einblick.dev ([54](../docs/concept/54-online-update.md)) | platform agent |
| `ui/` | UI kit (springs, tweens, widgets, layout) and the pages | UI agent |
| `launch/`, `tools/`, `Makefile` | Build, cross-build, scripts | platform agent |
| `third_party/` | NanoVG, Enaga's DSP library and the Werk DSP (vendored), fetch scripts for SDL3; licences in [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md) | platform agent |
| `content/` | The factory project (NOCTURNE) and the folder layout of `KERN-DATA` | |
| `tests/` | Host tests (`make test`) | |

## Rules

- C++20, `-Wall -Wextra -Werror`. Engine side: `-fno-exceptions -fno-rtti`.
- Audio thread: no allocation, no locks, no files, no syscalls that block. Pools sized for
  `kMaxTracks` at start (ADR-0011, 09 §1).
- Samples are 44.1 kHz (ADR-0005); every DSP module takes the rate as a parameter.
- No Akai binaries or content anywhere. Fonts and assets are open-licensed; licences go next to them.
- Hard rules of [HANDOVER §2](../docs/concept/HANDOVER.md#2-the-owners-rules) apply: userspace only, no eMMC writes.

## Build

On a Windows PC (WSL2), step by step: [DESKTOP.md](DESKTOP.md); `sh tools/desktop-setup.sh` does the setup.

```sh
make            # desktop: build/desktop-gcc/{kern-engine,kern-ui,kern-vsurface}
make test       # host tests
make run        # desktop: engine + ui + virtual surface
make TARGET=force   # armhf cross-build (needs the sysroot, see tools/)
```
