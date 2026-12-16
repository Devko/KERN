# Runtime and build repair verification

Part of the [consolidated repair checklist](2026-12-16-repair-checklist.md). Development-only source
changes; no Force installation, hardware access, release publication or deployment.

## A5: trial readiness

The original disposable dead-UI probe reproduced `update confirm` after the UI supervisor gave up.
The launcher now requires the current engine PID and current UI child PID to publish readiness, remain
alive, and remain the same pair throughout the confirmation interval. The engine publishes after audio
starts; the UI after its first rendered frame attached to the engine. A supervisor PID alone does not
count as UI readiness. The UI acknowledges the exact engine PID after rendering an attached frame;
detaching or changing engines clears that acknowledgment. A stale UI readiness marker from before an
engine restart cannot confirm the replacement. Failed confirmation is retried; successful confirmation runs once.

The regression [trial-health.sh](../../kern/launch/tests/trial-health.sh) uses disposable stand-ins for
all binaries and checks dead UI, a healthy pair, late UI restart, unready live UI, unready engine, engine
restart and stale UI readiness. The seventh case also reproduced confirmation before the additional
engine-specific acknowledgment fix. All seven now pass. This test is included in `make test-update`.
No device updater is invoked.

The integer monotonic clock now rounds the start upward to guarantee the entire requested interval.
A deterministic virtual-clock regression reproduced confirmation after only 29,030 ms before the fix;
the corrected launcher waits 30,031 ms in the same scenario. This is included in `make test-update` as
[trial-minimum.sh](../../kern/launch/tests/trial-minimum.sh).

## A6: atomic snapshot payload

The earlier payload memcpy overlapped another thread's ordinary writes: rejecting a torn copy afterward
does not remove that C++ data race. The payload is now an array of lock-free atomic 32-bit words. Its
representation is copied through local words without accessing beyond the object on a partial final word.
The shared-memory layout version advances to 76; mismatched builds are refused by existing attachment checks.

Ordering: the writer publishes the odd sequence before a release fence, writes relaxed atomic payload
words, then publishes the even sequence with release order. The reader acquires its first sequence,
reads relaxed words, executes an acquire fence and checks the sequence again. Observing a word from a
later publication synchronizes its acquire fence with the writer's earlier release fence; the final sequence
check cannot then accept a sequence predating that writer's odd value. Acquiring the completed even sequence
orders earlier payload stores. This retains the existing single-writer rule and 32-bit sequence-wrap limit.
The writer never waits for a reader; its work is a fixed word loop and two fences. Readers keep bounded tries.
The storage and MIDI snapshot consumers use the same template, so the protocol applies to them too.

The [concurrency test](../../kern/tests/test_snapshot_concurrency.cpp) stresses four readers with 99,999
publications, verifies every field and the final publication, and tests a seven-byte payload. Strict GCC
13.3 desktop execution passed with zero inconsistent copies. Strict ARM cross-compilation passed, including
the compile-time `is_always_lock_free` requirement. ARMv7 assembly inspection confirms inline word loads,
stores and barriers without atomic-library or locking helper calls. GCC 13 sanitizer binaries initially
aborted with `unexpected memory mapping`. GCC 14.2, non-PIE linking and `setarch x86_64 -R` permit execution:
the supplied probe reports a data race against the original header, while the fixed four-reader stress
passes without sanitizer reports. The ARM stress also passes under QEMU (223,156 accepted reads, zero
inconsistent copies). Actual interprocess stress on ARM and Force callback timing remain required before
release. No physical timing claim follows from an emulated or desktop stress test.

A desktop microbenchmark compares the old protocol in a single thread (where memcpy has no data race)
against the fixed protocol, 10,000 publications/reads per payload at `-O2`. Concurrent builds affected
scheduling; recorded maxima are observations rather than callback bounds. Mean publish/read costs in
microseconds:

| Payload | Bytes | Old publish/read | Atomic publish/read | Atomic observed max publish/read |
| --- | ---: | ---: | ---: | ---: |
| EngineView | 61,192 | 1.090 / 1.100 | 13.324 / 13.428 | 113.923 / 240.202 |
| SurfaceView | 360 | 0.040 / 0.039 | 0.107 / 0.107 | 13.654 / 11.925 |
| SurfaceOut | 4,484 | 0.095 / 0.090 | 1.190 / 1.197 | 24.586 / 24.198 |
| ProjectListData | 2,704 | 0.063 / 0.061 | 0.627 / 0.633 | 30.948 / 38.435 |
| PresetListData | 50,956 | 0.981 / 0.984 | 5.872 / 5.888 | 49.756 / 83.528 |
| MIDI map | 386 | 0.032 / 0.032 | 0.695 / 0.286 | 22.889 / 0.940 |

These are the final preview/mix-reference snapshot payload sizes, measured from the frozen source used
for the final desktop and ARM builds.

## B3 and B4

`kern-fetch features` reports compiled TLS capability without making a network request. The updater suite
uses it and validates its output; launcher transitions use bounded state polling. With pinned Mbed TLS
3.6.8 the suite passed 132 checks, zero failures; without TLS it passed 121 checks, zero failures and correctly
skipped HTTPS tests. All release/card operations in that suite are disposable local fixtures.

Both reported diagnostics were independently reproduced with GCC 14.2.0 on the original source. Initializing
the SubWerk temporary still triggers that compiler's diagnostic, so the generic branch uses a direct vector
shuffle instead, with a `KERN:` source marker and vendor README record. The chain number buffer covers the
complete signed-integer range. Both fixed translation units pass the actual Makefile's strict GCC 14.2 flags
with pinned SDL 3.4.22. The shuffle preserves the specified lanes; the NEON branch is unchanged.

## Background preset comparison meter

The preview worker owns one serial, reused engine and cached Project/stem/window scratch buffers. New
module allocations use checked nothrow ownership; optional rendering is refused before Engine initialization
when `/proc/meminfo` reports less than 128 MiB available. Thread creation failure returns unavailable.
It runs at the platform's background priority (nice 15), with no render helpers. On Force the preview
worker narrows its own affinity to CPU 0, keeping off both main audio and render-helper cores; if that
affinity cannot be established, comparison is unavailable. The global background helper is unchanged.
Live engine/model/sample state is not used as rendering scratch.

Sample admission checks file size before decoding: four times raw bytes bounds 8-bit-to-float expansion;
existing sample bytes plus five times the incoming file size also bounds the raw read plus decoded data
against 16 MiB. Missing, oversized, silent or MIDI sources produce unavailable, rather than a guessed gain.
Cancellation is checked between loads and every render/clearing block, and obsolete results are dropped.
One pending result is retained while its result ring is full.

The comparison uses each sound's track insert stem before crossfader, shared returns and master processing.
Two pitches receive one-second probes with 0.6-second gates; the meter compares maximum stereo K-weighted
400 ms energy and only attenuates a louder candidate, up to 18 dB. A worker-only panic clears actual FX
buffer history and gain ramps before each attack; clearing must finish within its explicit block bound.
This changes no live project-tail behavior. Repeated long-delay plus hall probes verify job-order stability
within 0.1 dB. The rendered-meter regression passed 35 checks, including known gain differences, no boost,
silence, missing/oversized WAVs and obsolete jobs. Critical listening and real Force performance remain pending.

Local verification scripts and logs are ignored under `build/runtime-results/` and `build/runtime-*.sh`.
Documentation checker reported zero problems. Full integration build/suite results belong in the shared checklist.

## ARM build and emulated regressions

A clean build from the final frozen source uses the existing Force sysroot and pinned SDL 3.4.22, with
default strict diagnostics. Engine, UI and fetch build; the compatibility check reports maximum GLIBC
versions 2.30, 2.29 and 2.28 respectively. No card, install or deployment target is run.

The broad project suite passes 558 checks under QEMU ARM. After the final recovery and sample-pin changes,
an incremental rebuild and focused recovery acceptance/dismissal probe pass 64 checks. The final emulated
batch also passes audio-write errors (51), export regressions (26), recording (310), no-allocation (6),
snapshot concurrency (14,959 accepted reads, zero inconsistent copies), preset meter (35), preset matching
(28), matching samples (17) and mix reference (18). These validate ARM instructions and functional behavior,
not physical audio deadlines or panel behavior. Logs are retained under `build/review-validation/final-arm-*`.
