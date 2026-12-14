# ADR-0009: Where the GPU userspace (Mesa) comes from

- Status: **Proposed** (M1's GPU spike ran 2026-12-12 and supports point 2; the owner decides)

## Context

ADR-0004 draws the UI with OpenGL ES on the Mali-T760. The kernel side (panfrost, `card1`) is present
[V:S1 "Display ownership"]. The userspace side is in Akai's rootfs: Mesa 24.0.7 with libEGL, libGLESv2,
libgbm and `panfrost_dri.so` [V:S12 "GPU userspace"]. MPC does not use it; it draws with the CPU
[V:S12 "GPU userspace"]. Until M1 nothing showed that this Mesa works on the T760. M1's GPU spike (`spikes/drm`) loaded it at run time: EGL 1.4 on
GBM, OpenGL ES 3.1 on "Mali-T760 (Panfrost)", GBM scanout at 60 Hz with no missed vblank [V:S19]. Akai's rootfs libraries can change with any firmware update; KERN must not redistribute Akai
binaries, but Mesa is open source (MIT), so building our own is allowed.

## Proposed decision

1. Done: the M0 probe recorded the device's Mesa (24.0.7) and that MPC maps none of it.
2. M1's GPU spike (`spikes/drm`) tries the **device's Mesa**; M1/M3 use it if it offers GLES 2.0+ with GBM
   and EGL on KMS.
3. Switch to a **bundled Mesa build** on the card (panfrost Gallium driver only, about 20-30 MB, loaded via
   `LD_LIBRARY_PATH` in `kern-ui` only) if any of these holds: the device's Mesa lacks GBM/EGL-on-KMS, it
   fails the M3 animation test, or a firmware update breaks it.

## Consequences

- KERN depends on the panfrost kernel UAPI either way; that interface is stable upstream.
- A bundled Mesa adds a cross-build of Mesa (Meson) to the toolchain work; only `kern-ui` loads it.
