# ADR-0004: UI stack: SDL3 + OpenGL ES + NanoVG + an own UI kit

- Status: Accepted (2026-12-12, decided by the project owner: "a great UI with great animations")

## Context

MPC owns `/dev/dri/card0` (the DSI touchscreen) directly; no compositor runs [V:S1 "Display ownership"].
With MPC not running, KERN is the DRM master. The GPU is a Mali-T760 driven by the kernel's panfrost driver
(`card1`, render-only, `renderD128`) [V:S1 "Display ownership"]. The panel is mounted rotated: every tool
that draws or grabs the screen rotates by 90 degrees [V:S3 MockbaMod/env.sh `display()` "transpose=2";
V:S1 MidiLoop screenshot "transpose=1", DrmVncServer `-r 90`]. A CPU-drawn UI at 1280x800 would compete
with audio for four cores and pay for the rotation in software.

## Decision

- **SDL3** for window and context setup: the KMSDRM backend (GBM + EGL) on the Force, a normal window on the
  desktop. Touch input is read from evdev by KERN's own reader (or SDL's, if it handles the panel), so the
  desktop and the device share code.
- **OpenGL ES 2.0 baseline**, 3.0 where M1's GPU spike shows it: the device gives ES 3.1 [V:S19].
- **NanoVG** for antialiased vector drawing and text: the approach VCV Rack uses for its whole interface.
- **KERN UI kit** on top: retained widgets, layout for the landscape screen, an animation system (springs,
  easing, timelines, page transitions), frame pacing on vsync, redraw only while something changes or moves.
- The rotation is a projection matrix: free on the GPU.

## Consequences

- Small and permissively licensed (SDL3 zlib, NanoVG zlib); same C++ as the engine; the same UI binary
  runs on the desktop.
- KERN builds its own widgets, text layout and animation system: weeks of work, mostly in M3-M4.
- Depends on a working Mesa/panfrost userspace: the device's own (probe) or a bundled build (ADR-0009).
- Runs in `kern-ui` (ADR-0003), so a GPU driver fault cannot stop audio.

## Alternatives considered

- Qt 6 Quick: the most polished declarative animation system, but 60-100 MB, a project of its own to
  cross-build, needs CMake, LGPLv3 obligations, 1-3 s start-up.
- Flutter via flutter-pi: superb animations, but Dart plus C++, community-maintained armv7 engine builds, and
  unverified on panfrost Midgard.
- LVGL, CPU-drawn: no GPU dependency, but full-screen animation at 1280x800 plus software rotation on the
  CPU the audio needs.
- An own CPU renderer: the same CPU problem, and the most work.
- Slint: GPLv3 or commercial licence for embedded use.
