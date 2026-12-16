# Live performance checks · KERN beta

This pass targets KERN-dev revision `d8d0e63c`. The engine and UI share EngineView 85 and layout 90.
Use them together. No project file migration is required.

## What changed

- The SET LIST, PERFORM, project header and set-list OLED count down in the current meter's beats.
  RING IN counts to note release. RING TAILS means the final bar is still undecided. The next
  countdown starts when the engine chooses the handoff bar. The four-second decay cap still applies.
- The RING detector samples the track mix before the master, click and looper. It subtracts the dry
  monitor. When the enabled monitor feeds a shared send, it measures before the returns as well.
  Wet tails still play through the project change. A monitored input can therefore stay audible.
- A quantized launch can proceed once the storage worker owns a complete copy of the outgoing edits.
  While SAVING STAGE EDITS is visible, the write can still fail or be interrupted by power loss.
  A newer edit needs another snapshot and may defer the launch. Stopped loads still wait for the worker.
  See [Stage Edits](../concept/57-earlier-saves.md#stage-edits) for restore and discard.
- Check NEXT REC before recording on an empty track. A set pass length shows the punch-out interval.
  Changing length during a pass now uses the project's bar length, including 3/4.
- The header's V percentage is the larger of weighted polyphony cost and voice count as fractions of
  their limits. It covers the machines in the shared voice budget. XRUN takes precedence. Sustained CPU
  pressure suggests freezing a track. The voice-limit warning suggests shortening release.
- Frozen loop seams and FX comparison release ease into their endpoints. Factory presets, project
  levels and master dynamics are unchanged.

## Installed build

Read-only observation of the owner's Force on 2026-12-16 [V:S45]. The card identified build
`7f5c8f84` and the running session log confirmed v0.09. ALSA playback and capture both reported
stereo 44.1 kHz, 128 frames per period, with playback and capture buffers of 384 and 512 frames.
AUTO had two helpers. Across 517 logged intervals, the largest reported callback was 834 µs.
No shared render blocks or xrun messages appeared in that sample. This establishes a light-load
baseline for the installed version only. The new build has not run on the unit.

## Reproduce the desktop checks

From `kern/` with the desktop dependencies installed, choose a fresh output directory.
The heavy run writes about 212 MB of stereo PCM. Use a quiet host for timing comparisons.

```sh
out=$(mktemp -d)
b="$PWD/build/desktop-gcc"
make all test
KERN_BENCH_FREEZE=1 "$b/tests/test_engine_track_freeze"
"$b/kern-engine" --headless-render 1200 "$out/heavy.wav" --heavy
"$b/kern-engine" --headless-render 60 "$out/factory.wav"
"$b/kern-engine" --headless-render 60 "$out/poly.wav" --poly-bench
sh ui/tools/song-gallery.sh "$out/song" "$b"
KERN_SHM_PREFIX="kern-live-$$" SDL_VIDEODRIVER=offscreen sh ui/tools/setlist-gallery.sh "$out/set" "$b"
```

The measurements below are from the initial implementation on `3cbde4f`, before the KERN-dev port.
The desktop gallery recorded 480,192 stereo frames at 44.1 kHz and reopened the scratch project.
The 60-second factory render measured −11.4 LUFS integrated and −1.5 dB true peak with FFmpeg's
EBU R128 meter. The dense 24-track stress passage measured −5.5 LUFS and the same peak. Its sustained
chords mask the drums. Use it for load tests. In the factory take, compare the repeat, high-pass
sweep and delay release around 27–34 seconds at matched listening levels. The short excerpt of
NOCTURNE in the repository is a separate mix. Its file measured −14.0 LUFS and −2.8 dB true peak.

## Timing and test results

The heavy run rendered 52,920,000 stereo frames at 44.1 kHz twice with finite output and zero
denormals. The script changes patterns, sweeps XY, triggers repeat and fill, then loops the first
pattern. It does not simulate a person interacting with the hardware for twenty minutes.

| Host run | Mean block load | p99 | p99.9 | Maximum |
|---|---:|---:|---:|---:|
| 20 minutes during compilation | 14.88% | 187.7% | 282.2% | 3196.9% |
| 20 minutes under lighter load | 6.64% | 12.1% | 22.5% | 357.2% |

These are elapsed render times divided by the duration of a 64-frame block. Both runs had outliers
above the block deadline. The histogram saturates near 4 ms. The two WAVs differ. The heavy bench
feeds measured load back into voice management, so use a separate reference for sample comparisons.
The one-track SUPERSAW and chorus test measured 11.87 µs of process CPU per block live, 7.67 µs frozen
and 11.33 µs after thawing. The benchmark checks audible output in all three states and identical
serialized project data after thawing. No speed threshold is enforced.

Desktop tests include a held input with and without a reverb send, cancelled 1/2/4-bar fades,
slow and failed checkpoint writes, shutdown before the worker runs, a dirty Earlier Saves restore,
a 3/4 punch-out and a sustained FX comparison release. ARM builds passed the GLIBC 2.31 ceiling.
QEMU ran selected engine and UI tests. It cannot verify device deadlines.

## Twenty-minute Force rehearsal still required

Use two disposable projects with distinct tempos and a sustained synth release. Keep the existing
[rehearsal sheet](2026-12-12-rehearsal-sheet.md) for the full control checklist.

| Minutes | Play and observe |
|---|---|
| 0–4 | Check output and cue separately. Play soft and hard hits across the last count-in beat. Confirm one downbeat note and the intended destination. |
| 4–8 | Overdub through a loop boundary. Change pass length mid-take in 3/4. Verify punch-out, undo, HOLD, manual overrides and BACK TO SONG. |
| 8–12 | Monitor input and queue CUT, RING and each fade. Cancel each fade halfway. Listen for uninterrupted monitoring and check that the launch agrees with the display. |
| 12–16 | Run the demanding project with JAM REC, preview and saves. Compare frozen, live and thawed playback. Check the bass attack, stereo image, FX release and limiter reduction. |
| 16–20 | Switch after an edit, restore the previous song from STAGE EDITS and verify the named primary. Stop and reopen the recording. Note any audible dropout, missed launch, xrun or warning. |

Compare callback maxima and high percentiles with the period at the device's actual sample rate.
Leave the period unchanged until the loaded run is available. The host tests inject interrupted writes,
full-file errors and missing media. Physical removal and power interruption are separate scratch-media tests.
