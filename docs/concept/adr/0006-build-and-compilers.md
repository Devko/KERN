# ADR-0006: GNU Make; GCC and Clang both built; the benchmark picks

- Status: Accepted (2026-12-12, decided by the project owner)

## Context

There is no compiler on the Force; everything is cross-compiled [V:S1 "Build environment"]. STRATA and the
Werk plugins build with GNU Make, and the dev machine has no cmake [V:S5 CLAUDE.md "Running commands"].
The Werk plugins ship GCC builds for the Force with `-O3 -march=armv7-a -mtune=cortex-a17 -mfpu=neon-vfpv4
-mfloat-abi=hard -funsafe-math-optimizations`, profile-guided, and check the newest GLIBC symbol a build
needs [V:S7 PolyForce/Makefile:44-49, 193]. GCC and Clang are close on ARMv7 NEON float code and neither
wins every loop [A25]. The owner asked which compiler is faster; the answer is to measure both.

## Decision

- **GNU Make**, with the toolchain selected by variable (`TOOLCHAIN=gcc|clang`).
- **GCC 13** (`arm-linux-gnueabihf-g++`) is the default; **Clang 18** (`--target=armv7a-linux-gnueabihf`,
  same sysroot) is built in CI on every change.
- Each release ships the faster of the two on the `kern-bench` aggregate run on the Force
  ([04 §4](../04-performance.md#4-how-to-benchmark)); profile-guided optimization and LTO for both.
- `ccache` for compile time; Clang usually compiles faster [A25].
- libstdc++ and libgcc linked statically; glibc, libasound, libdrm, GBM, EGL and GLES dynamically. CI fails a
  build that needs a newer GLIBC symbol than the oldest supported firmware has.

## Consequences

- Two compilers keep the code portable and catch more warnings; CI time roughly doubles for the ARM lanes.
- Floating-point results differ slightly between compilers (FMA contraction, reciprocal estimates): golden
  renders compare with a tolerance on ARM, exactly on the host reference.

## Alternatives considered

- Make with GCC only: proven by the Werk plugins, but leaves a possible gain unmeasured.
- CMake + Ninja: needed only if the UI were Qt (ADR-0004 chose otherwise); a new dependency.
- Meson: also a new dependency.
