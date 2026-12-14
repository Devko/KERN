# ADR-0003: Two processes: kern-engine and kern-ui

- Status: Accepted (2026-12-12, decided by the project owner after a pros and cons comparison)

## Context

The UI is GPU-drawn with animations (ADR-0004): a GPU driver stack and a UI kit that allocate freely. The
engine must keep real-time guarantees: locked memory, SCHED_FIFO threads, no allocation in the audio path.
A crash or a stall in the UI must not silence a performance.

## Decision

- **`kern-engine`**: audio I/O, rendering (audio thread plus render workers), the surface (pads, buttons,
  Q-Links, LEDs, OLEDs), personality logic, sequencer, storage and I/O. It locks its memory (`mlockall`) and
  owns every real-time thread.
- **`kern-ui`**: draws the touchscreen and turns touches into commands. Normal scheduling, no locked memory.
- **Shared memory** (`/dev/shm/kern-<build-id>`): a command ring (UI to engine), a notice ring (engine to UI),
  a triple-buffered state snapshot (engine to UI) and bulk regions (waveform overviews, scopes, meters).
  Wake-ups through `eventfd`/futex.
- **`kern-launch`** (shell) starts both, restarts `kern-ui` on exit, and restarts `kern-engine` from its
  autosave if its heartbeat stops.

Pads stay inside `kern-engine`: a pad press reaches the audio thread without crossing a process.

## Consequences

- A UI crash costs the screen for 1-2 s; the sound continues.
- Only the engine's footprint is locked; the UI toolkit and GPU mappings are not.
- The shared-memory layout is a versioned contract. Both binaries come from one build and carry one
  layout hash; a mismatch refuses to attach.
- Two binaries to deploy, supervise and debug; touch-to-engine crosses a process (tens of microseconds,
  inaudible) [A35].
- The desktop build runs the same two processes ([05](../05-dev-workflow.md)).

## Alternatives considered

- One process with pinned threads: simpler (no shared-memory schema, one debugger), but any UI or GPU
  driver crash stops the audio, and `mlockall` would lock the UI toolkit and GPU mappings as well.
