# Reliability review of KERN-dev

Reviewed main `15e4297`. Paths and lines below are relative to `kern/` at that revision. PR #145 was inspected separately at `f5ecd6a`. No Force access, deployment or release build. Findings marked **reproduced** use small host probes. **Code trace** identifies implementation behavior with a regression scenario still to automate. High means incorrect project state, recovery failure or interrupted work. Medium means resource or verification risk.

## Priorities

Address C1–C4 before expanding asynchronous sample operations. B1 and B2 need pressure tests alongside those fixes. H1 and H2 are independent build changes. D1 is a refactoring recommendation that supports C2.

## B · Memory and storage

### B1 · High · Unused samples exhaust the bank during one session · Reproduced

`engine/samples.cpp:72–100,179–235` only collects objects already retired. `core/project_samples.cpp:31–65` drops obsolete paths from the project without retiring their bank slots. Ordinary assignment in `engine/storage_samples.cpp:382–435` does not reclaim unrelated slots on pressure. Project loading can do so at lines 29–54. Even an unsuccessful saved kit fetch at lines 113–152 can leave its earlier loads resident.

The probe uses one zone, silent voices and 257 distinct four-frame mono WAVs. It calls the real acquire, project path, publish-use and collect methods in assignment order. Assignment 257 returned `ALL 256 SAMPLE SLOTS USED` with just 4,096 PCM bytes resident. The probe models reassignment without UI or engine command dispatch.

Retire abandoned acquisitions on failure. On pressure, retry once after reclaiming slots outside a published set of references covering the live project, preload, swap-back, preview, pending jobs and undo. Respect the existing voice epochs. Test 300 replacements, failed kit loads, held notes, preview cancel and project undo. Avoid scanning the live project from the storage thread.

### B2 · Medium · Transient decode memory is outside the bank budget · Code trace

`engine/samples.hpp:23–24` caps the bank at 768 MiB. `engine/samples.cpp:108–145` reads a whole source into memory before checking decoded size. `engine/expansion.cpp:82–108,270–287` does the same for each expansion layer. A ten-minute stereo float WAV at 96 kHz needs 460,800,000 bytes for PCM. During decoding its input and output together require about 879 MiB, before other slots and processes. A file that will fail the budget check can still trigger the large read. Actual device memory exhaustion has not been measured.

Preflight the WAV format and decoded length, stream bounded blocks into the final buffer, and reserve transient resources for in-flight work. Measure peak resident memory with a large synthetic stereo WAV, a nearly full bank, malformed length fields and a cancelled preview. Ensure a rejection leaves the prior assignment audible.

## C · Integrity, recovery, undo and concurrency

### C1 · High · A multi-zone assign can silently substitute the last file · Reproduced

`engine/samples_engine.cpp:483–494,539–544` assembles a local map. `core/project_samples.cpp:31–66` runs garbage collection when the path table fills. The local map is invisible to that collection. With 127 live paths, assigning first.wav and second.wav to another track returned index 127 twice. The first zone now names second.wav. The success count can still increase twice. The probe exercises the allocator sequence directly. `tests/test_engine_samples.cpp:78–97` checks single-file reclamation.

Plan unique paths and reservations for the complete map before mutating project state. Collect once, protect intermediate reservations, and fail the whole assignment when capacity is insufficient. Verify 126, 127 and 128 live paths, repeated file references, folder-to-rack and folder-to-sampler, save/reload and undo. A failed operation must preserve the previous map and path bindings.

### C2 · High · A late sample assignment can target another project or kit · Code trace

`engine/samples_engine.cpp:86–125,270–285,447–476` validates the browser generation and track at request time. Only the special quantized queue checks a target kit. Ordinary results use the current live project and track number. `engine/storage_engine.cpp:341–368` invalidates kit load, pad swap and preset state on project swap, but no ordinary assignment generation travels with the result. `engine/song.cpp:33–49` can switch kits during playback. A pad replacement at `engine/expansion_live.cpp:108–117,182–202` checks program serial, which two kits using the same program can share.

In a host engine fixture, queue an ordinary folder assignment on track 1 in A. Hold sample polling, switch to B with a sampler on track 1, then deliver A's result. Repeat with a pattern kit change and with a swap between kits using the same XPM. Assert B stays unchanged and busy state clears. Repeat with a normal completion and a same-name project reload.

Carry a request token plus project epoch, target kit, track and assignment revision. Reject a stale completion before any project or undo mutation, release its resources, then service waiting work. Keep preview and preset cancellation independent.

### C3 · High · Kit recall undo drops previous pad edits · Code trace

`engine/kit_live.cpp:75–95` calls `sample_place`, clears the track's active pad overrides, then builds new ones. `engine/samples_engine.cpp:539–544` pushes a sample-map undo. `core/undo.hpp:121` and `core/undo.cpp:84–119,466–468` capture and restore maps only. The erased overrides never enter that record. Direct pad changes and swaps also increment edit state without a matching undo record at `engine/expansion_live.cpp:143–163,192–202`.

Customize one pad and its velocity replacement. Load another saved kit, undo and redo. Compare the map, pad shape, tuning, replacement path and audible velocity split on each pass. Also recall two variants of the same program, where both maps can be identical. Capture a bounded before/after delta for the affected kit and track alongside the map, with path-safe replacement references. Group recall as one undo step. Specify gesture coalescing for direct edits separately.

### C4 · High · Ordinary autosave can acknowledge an unreachable recovery snapshot · Code trace

A named save rotates the recovery identity at `engine/storage.cpp:1084–1094`, ignoring a failed session write. At lines 1066–1082, a successful snapshot plus failed session write reports failure only for an update checkpoint. `engine/storage_engine.cpp:254–277` then clears the autosave retry condition for an unchanged edit sequence. Startup at `engine/storage.cpp:385–399,438–454` requires the on-disk identity and matching baseline. A previously durable identity can still work. The failing case requires a changed or unpublished identity.

Extend `RecoveryRig` in `tests/test_engine_projects.cpp:834–876,1002–1040`. Save A, make `session.cfg.tmp` a directory, perform another named save rotating the identity, edit tempo, then let an ordinary autosave finish. Remove the blocker, advance one interval without editing, simulate restart without shutdown. Require a warning, bounded retry and recovery of the new tempo. A restart during the fault must never accept another project's snapshot.

Track whether the current session identity is durable. Retry failed metadata publication and preserve the dirty retry flag until recovery can locate the snapshot. Distinguish a successful named-file write from unavailable recovery in the UI. Retain the identity and revision checks.

## D · Maintainability

### D1 · Medium · Overloaded reply fields hide cancellation rules · Recommendation

`engine/sample_browser.hpp:31–56` describes an audition flag and a zone index. `engine/samples_engine.cpp:238–285` dispatches values 1 through 8 across audition, resampling, editing, file operations and kits. A pad swap additionally encodes flag 127 as zone 126 at `engine/expansion_live.cpp:108–115`. Handlers release different busy flags and pending work. This complicates verification of C2.

Use a typed internal operation discriminator and explicit target token. Keep the queue records fixed-size and trivially copyable. Test every operation's success, failure and cancellation route, including an old answer arriving while a newer request owns the busy flag. This recommendation concerns internal messages only.

## H · Tests and reproducible builds

### H1 · High · A failed test launch can report an old pass · Reproduced

`Makefile:338–342,361–369` ignores the exit status of the xargs pipeline and reads persistent status files. The probe extracts the exact runner recipe in a private directory, seeds one prior PASS and requests a failing runner. With invalid `TEST_JOBS=bad`, xargs rejected the command and Make returned 0 with “all 1 test binaries passed”. With one worker the same failing runner returned Make exit 2. This tests launcher failure, not ordinary test failure handling.

Check the pipeline result before summarizing. Give each run its own status directory and require a fresh result for every shard. Add a runner test with a prior pass, invalid worker count, prematurely terminated worker, missing status and a successful rerun.

### H2 · Medium · Changed optimization flags reuse old objects · Reproduced

`Makefile:129–136,215–245` tracks source/header dependencies and a special shared-memory build ID stamp. Compile commands have no general configuration dependency. In a private BUILD, the probe compiled `core/project_samples.cpp` with `ENGINE_OPT=-O0`, then requested the same object with `-O3`. Its modification time did not change. The Makefile already warns about separate directories for benchmark definitions.

Use per-target command fingerprints or distinct build directories keyed by compiler, flags, target, sysroot and feature configuration. Verify a changed option recompiles its affected objects, an identical invocation is a no-op, and fresh and incremental test results agree. Use fresh build directories for release validation in the meantime.

## Separate check of PR #145

At `f5ecd6a`, `engine/expansion.cpp:360–371,448–462` advances by layer, reducing blocking between members. Each layer still has the B2 whole-file peak. `engine/samples.cpp`, `engine/storage.cpp`, `engine/storage_engine.cpp`, `core/undo.cpp` and `Makefile` are unchanged relative to this review in the relevant paths. Ordinary placement still calls the allocator at `engine/samples_engine.cpp:487` before publishing at line 540. The new multisample recall preflight in `engine/kit_live.cpp:66–89` provides a useful precedent for C1. Program recall at lines 111–120 still clears overrides and adds a performance field to the state C3 must restore. The probe ran on main only.

## Reproduction and hardware gates

Run `python3 docs/reviews/refinement/check_reliability.py` from the repository root with Linux, Python 3, GNU Make, GNU xargs and a C++20 g++. It prints observations, including intentionally failed test-launch controls. It uses a temporary directory, small synthetic WAVs and checked-in sources. It neither runs the full suite nor changes project files.

Retain the existing strengths of per-file atomic replacement with fault injection, recovery identity and saved-revision checks, explicit update checkpoint gating, serial checks and deferred voice retirement. Use host fixtures for all deterministic regressions first. On an owner-approved test card, measure load latency, peak memory, recorded dropouts, ringing voices across replacement, and restart behavior after interrupted session writes. Use only disposable test projects. Physical card durability, runtime headroom and uninterrupted audio remain unverified.
