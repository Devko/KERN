# ADR-0001: Engine basis: a new engine that harvests existing parts

- Status: Accepted (2026-12-12, decided by the project owner)
- Supersedes: the brief's "Enaga ABI shim for Linux so STRATA compiles mostly unchanged"

## Context

STRATA is an Enaga app for the SmplTrek. Its shape follows that platform: one C674x core
[V:S5 CLAUDE.md "Platform"], a 64-frame audio interrupt [V:S6 abi.h:32], a 120 MiB heap [V:S5 CLAUDE.md
"Code"], a 128x128 grey screen with a 5x7 font [V:S6 abi.h:29-30], 15 pads and 5 encoders [V:S6 abi.h:36-62],
and 8 tracks [V:S5 core/pattern.hpp:38]. The Force has four Cortex-A17 cores, about 2 GB of RAM, 64 RGB pads,
8 touch encoders with OLEDs and a 7-inch touchscreen [V:S1 "Hardware"; V:S4]. Porting STRATA whole through a
Linux implementation of `enaga_host_t` would reach first sound fastest, but would carry the SmplTrek's limits
into every personality. The owner's direction (2026-12-12): the project is not STRATA, a full redo is
acceptable, and the focus is not on STRATA.

## Decision

KERN is a new engine designed for the Force. Existing code is harvested as libraries where it fits:

- STRATA `core/` (sequencer model, scheduling, generation, project serialization) and `dsp/` (the machines,
  buses, effects): MIT, owned by the project [V:S5 LICENSE].
- Enaga's portable DSP library (`include/enaga/dsp*`, `runtime/dsp/*.c`): MIT [V:S6 LICENSE], vendored as a
  third-party library because the harvested machines call it.
- SPINE (S8) as GEN's pattern source; the Werk plugins' NEON vector layer, filters and benchmark harness (S7).

There is no Enaga ABI layer. Harvested modules get a sample-rate parameter in place of `ENAGA_SAMPLE_RATE`.

## Consequences

- KERN owns its process, thread, memory and UI model outright (ADR-0003, ADR-0004).
- STRATA's host test suite and golden renders come along with the modules they test, which keeps their
  sound pinned while they are adapted.
- First sound comes later than with a shim: the engine's block loop, scheduler integration and storage
  are rewritten, not wrapped ([00 §5](../00-current-state.md#5-harvest-plan-and-effort-per-module)).
- `app/` UI code (about 21,000 lines of SmplTrek screens and gestures) is not reused; its gesture design
  (docs/CONTROLS.md) is reference material only.

## Alternatives considered

- Enaga shim, STRATA nearly unchanged: rejected for the limits above.
- Clean slate: rejected; the harvested modules carry 4.88 million host checks and golden renders
  [V:S5 docs/HANDOFF.md "Where it stands"] that a rewrite would have to earn again.
