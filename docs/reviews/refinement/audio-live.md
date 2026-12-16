# Audio, musical behavior and live safety

Audited KERN-dev main at `15e4297`. E2 applies only to PR #145 at `f5ecd6a`. All results are host measurements or source inspections. No Force, owner content, deployment or device writes. The two diagnostics in this directory report observations. Their exit status checks setup, so compare the printed values below when verifying fixes.

## G1 · High · A successful save drops song and performance edits

Confirmed in `kern/engine/engine.cpp:1819–1930`. The engine copies scene machine controls but omits scene insert masks, types and values. It also omits song automation and crossfader side assignments. The codec already writes all three in `kern/core/projfile.cpp:585–597,805,989–993`. The snapshot code is unchanged in #145.

With bank A playing kit 3, put track 1 on side B, give its first insert a drive scene value of 95 and add a macro automation point. Serialize the live project directly and compare with the engine's completed Save request serialized by the same codec. Reopen both with project_read. The probe printed

```text
direct kit=3 insert=19 side=2 autoPoints=1 sceneFX=1/19/95
engine kit=3 insert=19 side=0 autoPoints=0 sceneFX=0/0/0
```

The same active kit and insert survive normalization. Only the performance edits disappear. A reused destination can also retain earlier edits because these fields are never assigned. Named saves, autosaves and stage copies use the same function (`storage_engine.cpp:175`, `engine.cpp:2660–2669`, `stage_checkpoint.cpp:27–28`). Those paths share the defect by inspection. The host probe exercised slot Save.

Copy all three groups, account for bytes, and test actual named save, recovery and stage reopen with two consecutive projects, the second with the values cleared. Factory-only saves and direct codec round trips miss this.

## A1 · High · Snapshot work can exceed four blocks of its copy budget in one block

Confirmed copy size, unmeasured hardware cost. `kern/engine/engine.hpp:612–619` budgets 131,072 bytes. Both loops in `engine.cpp:1809` and `stage_checkpoint.cpp:27` check before starting a stage, then complete that entire stage. In `engine.cpp:1821–1829` all used non-live kits copy together. Assign all 16 banks distinct kits, fill 64 tracks, then save during playback or change projects with dirty edits. At 552 bytes per host Track, 15 × 64 tracks copy **529,920 bytes** at once, excluding preceding work. The probe prints sizes, not a measured deadline miss. Even a single full step-page run is 122,880 bytes and can start with little budget remaining.

Split stages by offsets and available bytes, sharing a budget across invocations in the same render block. Test maximum bytes copied per render including the initiating command and revision restarts. On Force, measure callback worst case, high percentiles and xruns at 64 frames while switching kits, saving and playing sustained notes. At 44.1 kHz that deadline is 1.45 ms.

## G2 · High · FOLLOW sometimes accepts local transport during incoming clock

Confirmed. `kern/engine/midiclock.cpp:60–65,99` stores frame + 1 as the nonzero timestamp but subtracts it from the unadjusted unsigned frame. An F8 followed by panel PLAY before rendering starts playback under FOLLOW. Waiting one 64-frame block instead correctly refuses PLAY. The same check governs local STOP and tempo. The check at line 206 also resets phase trim on the receiving block, before frame advancement in `engine.cpp:2680,2827`. No quantified phase drift is claimed.

Use the same frame origin for elapsed time and timestamp. Test F8 then PLAY, STOP and tempo in the same command batch, next block and after the timeout, plus real MIDI START/CONTINUE. Recheck phase at changing tempos over DIN. Existing steady-clock tests passed.

## G3 · High under saturation · Panic can report success with zero outbound panic messages

Confirmed under forced queue saturation. Fill the engine's 512-message outbound ring with Note Ons and issue Cmd::Panic. The probe counted **0 panic CCs and 32 drops**. `kern/engine/engine.cpp:103–115` flushes delayed traffic first, then attempts all channels once. `engine/panic.cpp:55–79` announces success regardless. At the second queue boundary `surface/runtime.cpp:373–382` also consumes messages even if a port queue rejects them. Normal traffic did not demonstrate saturation.

Reserve emergency delivery capacity or latch pending per-port panic requests with bounded retry. Preserve partial writes, discard obsolete queued starts safely and ensure no old Note On can follow the panic. Exercise stalled and recovering fake ports including delayed traffic, then confirm DIN and USB endpoint silence on hardware. Local DSP panic is separate.

## E1 · Medium · Upward SAMPLER transposition folds bright material into the audible band

Measured quality limitation, a design decision about CPU and tone. At 44.1 kHz a synthetic 16 kHz sine with peak 0.5 at root 60 produces **12.1 kHz at peak 0.5** on note 72. At double speed the four-point Hermite interpolator reads every other source sample directly (`kern/machines/sampler.cpp:32–39,125–126,471–472,525`). The 32 kHz component folds back without rejection. This is a machine-output test before inserts or mastering.

Evaluate bounded band-limited resampling for ratios above unity, with a spectral sweep at multiple source rates, gain-matched cymbal/keygroup listening and polyphony cost on Force. Keep unity-rate drum transients as a control. Avoid committing a large per-sample kernel before profiling.

## E2 · Medium · PR #145 only · Legato changes with a one-frame timing shift

Confirmed separately against `f5ecd6a`. In `kern/machines/sampler.cpp:334–355` linked strikes require frame zero. The sequencer passes offsets into the machine (`engine/engine.cpp`, trigger_machine). With a shared sustained sample and slow attack, strike 61 over held 60. At the same elapsed time after the second strike, output was **0.20228** for offset 0 versus **0.04599** for offset 1. The latter starts a new attack. A frame-zero-only live keyboard test misses it.

Schedule the voice transition at the intended sample offset, preserving the old voice until then. Check offsets 0, 1, 32 and 63, layer changes and release of the original key. Listen to a recorded legato passage against the same phrase played live.

## What held up

The isolated host build passed test_engine_midiclock (39), test_engine_midi_timing (59), test_machines_quality (119) and test_sampler_xpm (30). Quality checks reported finite VA resonance, kick parameter response, compressor crest reduction from 12.0 to 8.7 dB and hall tail correlation 0.19 versus classic 0.88 at +0.8 dB energy. Positive internal filter peaks are floating-point intermediate levels, insufficient evidence of output clipping. Audition loudness, noise and mono translation over actual outputs before changing musical defaults.

Stage checkpoints wait for a matching edited revision. Explicit stage-write failure allows the show to continue with a warning (`storage_engine.cpp:460`, tested in `tests/test_engine_earlier_saves.cpp:270`). That intentional fallback is distinct from G1. On Force, still exercise ring-out, fades and cuts with a slow card, external clock and held notes, checking audible downbeat, tails and recoverable outgoing edits.

## Reproduce from the repository root in Bash

The headless test build below omits the unused desktop audio backend in the temporary copy only. No audio device is required.

```bash
set -e
tmp=$(mktemp -d)
git archive 15e4297 kern | tar -xf - -C "$tmp"
cp docs/reviews/refinement/audio-live-probe.cpp "$tmp/kern/tests/test_audio_live_probe.cpp"
mv "$tmp/kern/platform/desktop/audio_sdl.cpp" "$tmp/audio_sdl.cpp"
make -C "$tmp/kern" -j5 BUILD="$tmp/out" ENGINE_LDLIBS=-pthread \
  "$tmp/out/tests/"{test_audio_live_probe,test_engine_midiclock,test_engine_midi_timing,test_machines_quality,test_sampler_xpm}
for t in "$tmp"/out/tests/test_*; do "$t"; done

studio=$(mktemp -d)
git archive f5ecd6a kern | tar -xf - -C "$studio"
cp docs/reviews/refinement/audio-legato-probe.cpp "$studio/kern/"
cd "$studio/kern"
g++ -std=c++20 -I. $(printf -- '-I%s ' third_party/*/include) -O2 \
  audio-legato-probe.cpp machines/sampler.cpp -o "$studio/legato"
"$studio/legato"
```
