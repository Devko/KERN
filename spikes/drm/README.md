# Spike: the screen without MPC: DRM master, the device's Mesa, touch ranges (M1)

**Question.** With MPC stopped (`acvs` stopped), can a KERN process become DRM master on `card0`, set the mode
on DSI-1, and draw through GBM/EGL/GLES with the Force's own Mesa, loaded from the root filesystem at run time
(not copied)? Which GL renderer and version does that Mesa give on the Mali-T760? At what vsync interval and
frame time? Which way must a landscape image be turned to stand upright? What ranges, slots and orientation
does the touchscreen report? (A16, A31, A59; input to ADR-0009; A45 if the panel reports its size.) See
[ASSUMPTIONS.md](../../docs/concept/ASSUMPTIONS.md) and
[01 §6-§7](../../docs/concept/01-target-platform.md#6-display-drmkms-and-gpu).

**Status.** Written 2026-12-12; `info`, `gl` and `draw` ran on the owner's Force the same day with the owner's
go-ahead (logs `docs/concept/probe/drm-2026-12-12_*.txt`), then the guided `touch` mode; A16, A31 and A59 are settled [V:S19]. `info` is read-only; `gl` leaves MPC running but drives the GPU;
`draw` is **invasive** (stops MPC for about 50 s). Each run needs the owner's go-ahead
([05 §8](../../docs/concept/05-dev-workflow.md#8-spikes)). Nothing is written to the eMMC.

## Known before this spike

From the probe and M0b:

- `card0` has one connector, DSI-1, 800x1280, mode line `60 73000 800 877 901 925 1280 1292 1296 1314`,
  so 73 MHz / (925 x 1314) = 60.06 Hz, a 16.65 ms frame; MPC scans out one 800x1280 XR24 buffer on plane 0
  with the plane's `rotation` at 1 (rotate-0); three more planes are idle [V:S12 "DRM and display"].
- Mesa 24.0.7 is in `/usr/lib`: `libEGL.so.1`, `libGLESv2.so.2`, `libgbm.so.1`, `libdrm.so.2`, and one
  Gallium driver under 35 names in `/usr/lib/dri` (`panfrost_dri.so`, `rockchip_dri.so`, `kms_swrast_dri.so`
  among them); MPC maps none of it [V:S12 "GPU userspace"]. The GPU is `card1`/`renderD128`, panfrost [V:S1].
- Touch: `ILI2117 Touchscreen` on `event0`, multitouch protocol B [V:S12 "Input"].

From the MVP thread (commit cdfbfa9 and later). `kern-ui` draws with SDL3's KMSDRM backend, a GLES 2.0
context and NanoVG's GLES2 back end; it has no software renderer of its own (`kern/ui/main.cpp`). It ran on
the Force three times on 2026-12-12 through `kern/tools/force-session.sh`, with MPC stopped. Its logs are in
`kern/build/force/runs/20261212-140145/`, `20261212-142311/` and `20261212-144609/` (local, git-ignored, **not yet a source** in
[docs/concept/README.md](../../docs/concept/README.md#sources); [09 §7](../../docs/concept/09-mvp-plan.md#7-status-on-2026-12-12)
still says nothing has run). Before this spike they narrowed the assumptions without settling them:

- `kern-ui: kmsdrm 800x1280, rotate 270`: SDL3 opened `card0` and created a GL window at the panel's size,
  so taking the display without MPC got at least that far (A16).
- Mesa printed `Failed to create /root/.cache for shader cache (Read-only file system)---disabling.`: the
  device's libEGL and a Gallium driver loaded and created a screen. Which driver (panfrost through
  `rockchip_dri.so`, or the `kms_swrast` software fallback), `GL_RENDERER` and `GL_VERSION` were not
  logged (A59).
- `touch: /dev/input/event0 "ILI2117 Touchscreen" multitouch x 0..2048 y 0..2048 slots 0..9`, read with
  `EVIOCGABS` (A31). Whether the mapping it used (no swap, no flips, then rotate 270) put touches under the
  finger is not in the logs; the logged touches are consistent with an owner tapping UI elements, nothing more.
- Nothing about frame time, vsync, or whether the picture stood the right way up was logged.

What this spike adds: the renderer and version strings and the list of shared objects Mesa actually loaded
(settles whether the GPU or a software rasterizer draws), the EGL/GL extensions KERN cares about, the
measured vblank interval and frame times on the GPU path and on a CPU dumb-buffer path, the rotation checked
by eye on four labelled patterns, raw touch positions at the four corners (settles swap and flips), the
touch report rate and the most contacts at once, and every plane's formats and properties (which rotations
the display controller offers in hardware).

## Files

- `drm.c`: `kern-drm`, C11. Links libc and libdl only. DRM goes through the kernel's ioctls, using libdrm's
  copy of the UAPI headers from the sysroot (headers only); `libgbm`, `libEGL` and `libGLESv2` are
  `dlopen`'ed from the device: `$KERN_DRM_LIBDIR` if set, then `/usr/lib`, `/usr/lib/arm-linux-gnueabihf`,
  `/lib`, then the loader's search; every attempt and the file that loaded are logged. It sets
  `MESA_SHADER_CACHE_DISABLE` before loading Mesa, so Mesa does not try to write `/root/.cache`. Every line
  starts with `CLOCK_MONOTONIC` seconds (matches `/proc/uptime` in `drm.sh`'s lines). Its own `alarm()`
  ends it: 30 s (`info`), 60 s (`gl`), about 70 s (`draw`).
- `build.sh`: cross-compiles it dynamically against `kern/build/force/sysroot` (glibc 2.31, from
  `kern/tools/make-sysroot.sh`) with the include and library directories spelled out as in `kern/Makefile`'s
  `force` block; strips it; checks that `NEEDED` is only `libdl.so.2`, `libc.so.6` and the loader
  `ld-linux-armhf.so.3` (it supplies `__stack_chk_guard` on ARM) and that no `GLIBC_` version is newer than
  2.31. A static binary cannot `dlopen` the device's glibc-linked Mesa.
- `drm.sh [info|gl|draw ...]`: the run on the device, the pattern of `spikes/surface/surf.sh`: runs from
  `/tmp`, logs to stdout, `draw` stops `acvs` and restarts it from an `EXIT` trap.

Build result on 2026-12-12 (Ubuntu's `arm-linux-gnueabihf-gcc` 13, `-Wall -Wextra`, no warnings): 46,540
bytes stripped; `NEEDED` `libdl.so.2`, `libc.so.6`, `ld-linux-armhf.so.3`; newest symbol version
`GLIBC_2.17` (`clock_gettime`).

## The modes

| Mode | MPC | Touches | Time |
|---|---|---|---|
| `info` | keeps running | Read-only. Opens `/dev/dri/card*` and `renderD*` without asking for master; lists driver versions, caps, whether this process is master (expected: no), connectors with status, size in mm and modes (read without a re-probe), encoders, CRTCs, planes with type, formats and all properties, connector and CRTC properties; the touchscreen's name, id, axes and `EVIOCGABS` ranges (no grab). No Mesa | seconds |
| `gl [node] [frames]` | keeps running | Mesa on the panfrost render node (default `/dev/dri/renderD128`), no `card0`, no display, no master: libraries loaded, EGL and GL strings, extensions, limits, a shader, a read-back check, 120 frames of 4 blended full-screen layers timed with `glFinish` | about 5 s |
| `draw [frames] [hold_s] [touch_s]` | **stopped** | Master on `card0`, mode set, drawing, touch capture; details below. Defaults 300, 3, 12 | about 37 s; MPC down about 50 s |
| `touch [timeout_s]` | **stopped** | Guided touch, nothing for the owner to report: one flashing yellow square at a time at known framebuffer positions (the four corners, then an off-centre point), first drawn by the CPU, then by the GPU; each waits for a tap (default 20 s, then skipped); then 2 bars (put 2 fingers down) and 5 bars (5 fingers). The CPU corner taps give the touch-to-framebuffer mapping (least squares), printed with the axis swap and mirroring; the off-centre tap and the GPU taps check it, and show whether GPU output lands where CPU output does or y-flipped | about 30-60 s; MPC down about 1 minute, at most about 5.5 |

`gl` is the first use of the GPU on this device by anything (A59): MPC does not use it [V:S12 "GPU
userspace"], and `kern-ui` may or may not have (see above). A GPU fault is handled by the panfrost kernel
driver; the worst case is a kernel fault and a reboot. It needs the owner's go-ahead like an invasive step,
although MPC keeps running. It can be skipped: `draw` covers the same and more.

### What `draw` does

`drm.sh draw` first refuses to run if any process holds `/dev/watchdog`, saves a read-only `info` listing
to `/tmp/drm-info.log`, lists who holds `/dev/dri/*`, stops `acvs`, waits for MPC to exit, lists the holders
again (expected: none), waits 3 s (the frozen screen is the cue), then runs `kern-drm draw` with a 90 s
limit. `kern-drm draw`:

1. Opens `card0`, logs whether it is master on open, calls `SET_MASTER`, logs the result; stops if not
   master. Lists the KMS state as `info` does. Picks the connected connector, its preferred mode and CRTC.
2. **CPU path, no Mesa.** Two dumb buffers (XRGB8888). **Pattern 1** (one cyan dot): drawn by the CPU,
   rotated 270 in `kern-ui`'s convention (`kern/ui/kit/xform.hpp`: logical top-left at the panel's
   bottom-left), shown with `SETCRTC` (time logged), held 3 s. **Pattern 2** (two dots): rotated 90, shown
   with a page flip, held 3 s. Then 120 page-flipped frames, each a full-frame CPU write: vblank interval
   from the flip events' timestamps, CPU write time, flip-to-event time, missed vblanks from the sequence.
3. **GPU path.** `gbm_create_device` on the same `card0` fd (Mesa picks the display's driver, `rockchip`,
   which renders on panfrost), a scanout GBM surface, EGL on the GBM platform, a GLES 3 context or else 2,
   an XRGB8888 config with stencil 8 if offered. Logs every library and symbol step, `EGL_VENDOR`,
   `EGL_VERSION`, the EGL driver name, extensions (length, count, the ones KERN needs), `GL_VENDOR`,
   `GL_RENDERER`, `GL_VERSION`, `GL_SHADING_LANGUAGE_VERSION`, limits, and every shared object loaded. Then
   full-screen red, green, blue (0.7 s each), a read-back check; **pattern 3** (three dots, GPU, rotate 270)
   and **pattern 4** (four dots, GPU, rotate 90), 3 s each; 30 frames timed with `glFinish` (4 blended
   full-screen shader layers); then 300 pipelined frames (no `glFinish`, a white bar moves) with page flips:
   vblank interval, loop period, CPU time per frame, `eglSwapBuffers` time, flip-to-event time, frames shown,
   missed vblanks. If EGL fails it says so; the CPU path's numbers stand alone.
4. **Touch.** **Pattern 5** (five dots, CPU, rotate 270) as corner targets, the GPU path torn down, then
   12 s of capture (no grab): every contact's raw position at down and up, moves, report interval, most
   contacts at once.
5. Prints `RESULT draw master … modeset … dumb … egl/gles … renderer … version … ES …`, frees its buffers,
   drops master, closes the card.

The patterns: dark ground, magenta border, **red** square at the logical top-left, **green** top-right,
**blue** bottom-left, **white** bottom-right, a **yellow arrow** pointing up, and 1-5 **cyan dots** naming
the pattern.

**What the owner does during `draw`** (the log prompts with `SHOW` and `TOUCH NOW` lines): watch the screen
and note, for patterns 1-4, which ones show red at the top-left as seen from the player's position with the
arrow pointing up, and whether 3 and 4 look like 1 and 2 (not mirrored); at `TOUCH NOW`, touch the red,
green, blue and white squares in that order, about 1 s each, then two fingers, then five fingers anywhere.

### How long MPC is down, and how it comes back

MPC was gone within a second of `systemctl stop acvs` and back 7-8 s after `systemctl start acvs` in
earlier runs [V:S13; kern-ui session logs]. `draw` keeps MPC down for about 3 + 37 + 8 = 48 s with the
defaults. `kern-drm`'s own alarm ends it at about 70 s; `drm.sh` sends `kill -9` at 90 s.

The `EXIT` trap kills any `kern-drm` still alive and runs `systemctl start acvs` however the run ends: done,
crash, time limit, `Ctrl-C`, a dropped SSH session (the script runs under `setsid`). The kernel drops
`kern-drm`'s master and buffers when it exits, and MPC sets its own mode when it starts. If `kern-drm` cannot
be killed (stuck in the kernel), it may still hold the master and MPC cannot draw: the log says so; then
power-cycle the Force, which boots MPC as normal. Nothing was written outside `/tmp`.

## Running it

```sh
sh spikes/drm/build.sh                                         # in WSL or on Linux
# ssh options as in 05 §4 (the project's known-hosts file, BatchMode); <force> = the address the owner gives
ssh root@<force> 'cat > /tmp/kern-drm && chmod 755 /tmp/kern-drm' < spikes/drm/build/kern-drm
ssh root@<force> 'cat > /tmp/drm.sh' < spikes/drm/drm.sh
ssh root@<force> 'sh /tmp/drm.sh info' > drm-info-raw.txt      # READ-ONLY, MPC keeps running
ssh root@<force> 'sh /tmp/drm.sh gl' > drm-gl-raw.txt          # GPU only, MPC keeps running; go-ahead first
ssh root@<force> 'setsid sh /tmp/drm.sh draw > /tmp/drm.log 2>&1 < /dev/null &'   # INVASIVE; go-ahead first
ssh root@<force> 'tail -f /tmp/drm.log'                        # second window: SHOW / TOUCH NOW; Ctrl-C at "done"
ssh root@<force> 'cat /tmp/drm-info.log /tmp/drm.log' > drm-draw-raw.txt
ssh root@<force> 'rm -f /tmp/kern-drm /tmp/drm.sh /tmp/drm.log /tmp/drm-info.log'
```

`drm.sh` runs `gl` and `draw` with `EGL_LOG_LEVEL=debug LIBGL_DEBUG=verbose`, so Mesa's loader messages
(which driver it tried) land in the log. Have the Force in front of you for `draw`. Before storing a log
under `docs/concept/probe/`, check it for anything to redact (host name, serial numbers); `kern-drm` prints
none on purpose, but Mesa's debug lines are worth a look.

## What it can answer, and what not

| Assumption | `draw` settles it if … |
|---|---|
| A16 | `SET_MASTER` is ok or the process is master on open, `SETCRTC` on DSI-1 succeeds, patterns show |
| A59 | EGL on GBM initialises, `GL_RENDERER` names the Mali-T760 through panfrost (not `llvmpipe`, `softpipe` or `kms_swrast`), `GL_VERSION` gives the GLES level, and the GPU patterns show |
| A31 | `EVIOCGABS` ranges and slots are logged, and the corner touches give the raw-to-panel mapping (swap, flips) for rotate 270; the report rate and the most contacts at once come with it |
| A45 | only if the connector reports its size in mm: then pixels per inch follow; otherwise it stays open |
| ADR-0009 | a panfrost renderer with GBM/EGL on KMS and GLES 2.0 or later keeps the device's Mesa for M1-M3 (point 2); a software renderer or a failed EGL points to the bundled Mesa (point 3) or to finding why |

The rotation direction (which of patterns 1-4 stands upright) settles the open part of 01 §6 ("M1's test
pattern checks the direction").

It cannot answer: the cost of KERN's real UI (NanoVG, text, animation) on the GPU, which is the M3 animation
test; frame pacing under audio load (`kern-engine` does not run here); whether the device's Mesa survives an
Akai update (R3); touch latency. The 4-layer load is a fill-rate probe, not a UI benchmark. The dumb-buffer
write time is an upper bound for a CPU renderer writing straight to scanout memory; the
`DUMB_PREFER_SHADOW` cap in the log says whether a shadow buffer is advised.

## Answer

Runs of 2026-12-12 (`drm-2026-12-12_info.txt`, `_gl.txt`, `_draw.txt`, `_touch.txt`) [V:S19]:

- **Display** (`info`, MPC running): `card0` is `rockchip`, one DSI connector, 800x1280 at 60.06 Hz, 94 x 151 mm,
  panel orientation property "Left Side Up"; 1 CRTC; planes: primary and overlay with XR24/AR24/NV12 and more,
  a 64x64 cursor plane, a second overlay with RGB formats. `card1` and `renderD128` are `panfrost` (render only).
  Touch: `ILI2117 Touchscreen`, ABS_X/Y and MT positions 0-2048, 10 slots (A31).
- **GPU** (`gl`, MPC running): the root filesystem's `libgbm`, `libEGL`, `libGLESv2` and
  `/usr/lib/dri/panfrost_dri.so` load at run time; EGL 1.4 on the GBM platform, driver `panfrost`;
  `GL_RENDERER` "Mali-T760 (Panfrost)", OpenGL ES 3.1 Mesa 24.0.7; a GLES 3 context; red-clear read-back exact;
  4 blended full-screen layers at 800x1280 with `glFinish`: 7.8 ms mean, p99 12.2 ms (A59).
- **Mode set and scanout** (`draw`, MPC stopped about 45 s): master on `card0` at open, `SETCRTC` in 11.8 ms;
  CPU dumb buffers: 120 page flips, vblank interval 16.649 ms, none missed, full-frame CPU write 3.1 ms;
  GBM/EGL scanout: 300 of 300 frames shown, vblank 16.649 ms (p99 16.656), CPU per frame 0.21 ms,
  `eglSwapBuffers` 0.11 ms, none missed (A16, A59). MPC came back from the `EXIT` trap.
- **Touch in `draw`**: 0 reports in 12 s; the owner did not know what to tap (the colour-order instructions
  were only in the log). Rotation evidence from the dot patterns: none (the owner could not tell them apart).
  Hence the guided `touch` mode.
- **Touch** (`touch`, MPC stopped about 30 s): the owner tapped all ten targets (five drawn by the CPU, five by
  the GPU) within 8 s, then two and five fingers at once, both seen (most contacts 5). Least squares over the
  four CPU corners: fb x = 0.362 raw x + 0.010 raw y + 27.6, fb y = -0.016 raw x + 0.624 raw y + 12.1. So raw x
  follows framebuffer x and raw y framebuffer y, same directions, no swap or mirror; the scale is near the
  nominal 800/2048 = 0.39 and 1280/2048 = 0.625. The off-centre CPU tap and all five GPU taps map 26-99 px from
  the target centres (targets are 280 px squares; y-flipped would be 516-1075 px off), so GPU output is not
  y-flipped against the CPU path. Touch maps through the same 270 rotation as the screen, as `kern-ui` does.
  The touch report rate was not logged. The rotation by eye (which way is up) was not checked separately; `kern-ui`
  has shown its UI upright on the Force.
