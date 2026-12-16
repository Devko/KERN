# KERN refinement review · 16 December 2026

**Priority for integration** — preserve work across save, undo and performance first. The companion branch `codex/protect-project-edits` targets KERN-dev main. The design artifacts here are standalone. No production theme, project format, panel binding or musical default changes in this review.

Baseline `15e4297`, with selected comparisons to sampler PR #145 at `f5ecd6a`. References in individual reports describe the baseline, including issues since covered by the companion branch. The checklist below is the implementation status. A tick means a change verified on the host in the indicated PR. The first group lives in #148 unless otherwise noted. It does not imply a merge or a device sign-off.

## Read and reproduce

- [Live audio and timing](audio-live.md) includes two small C++ probes, measured outputs and build instructions. Read the observations even when the probe exits successfully.
- [Project integrity, memory, code quality and build reliability](reliability.md) includes [a synthetic storage and build probe](check_reliability.py). Its launcher controls intentionally produce failures.
- [Creation, performance and interaction](workflow.md) covers the path from an empty project to the next song, the official v3.9 panel comparison and [witness tests](workflow_probe.py). These reproduce old behaviors on the specified commit.
- [Theme and interaction studies](design/README.md) contains build instructions for the local comparison. Start with the native default and Graphite. Try the Signal transition countdown against the same section and compare Ivory under daylight.

The clean desktop baseline passed 208 test binaries and 124 update checks. HTTPS tests were skipped. New targeted probes still exposed the following gaps. Synthetic samples and fictional projects only. No expansion packs, card images, device writes or releases.

## Implementation checklist

### Preserve work first

- [x] **G1** · Restore song automation, crossfader sides and scene insert settings in named, recovery and stage snapshots. Test reopened data and clearing a previously populated snapshot.
- [x] **A1** · Bound copies across stages in each render block. Test all kit banks against the 128 KiB budget. Hardware deadline remains open.
- [x] **C4** · Treat a failed session write as an autosave failure. Rotate the project identity during the fault, let the next interval retry without another edit and restart.
- [x] **C1** · Reserve the entire incoming sample map, including repeated paths, before reclaiming unused references. Reject partial placement.
- [x] **C2** · Check the original project, kit and assignment on delayed sample, edit, pad replacement and preset replies.
- [x] **C3 / I1** · Treat kit overrides, velocity replacements and map as one undo group. Verify same-program recall, redo, path reuse and ring wrap. If referenced data has gone or no longer fits, refuse the group without moving history.
- [x] **I5** · Check capacity before clip, track and pattern copies, including motion pages. Preserve destination, undo and dirty state on refusal.
- [x] **F1–F3** · Reject retargeted delete, recovery, set movement, removal and launch gestures. Verify ordinary success and interrupted holds.
- [x] **F4** · Release the original sounding track and guard changed roll, quantize and clip targets. Test the clip menu appearing under a held finger.
- [x] **F6 safety** · Reject an assignment that conflicts with the active preview before cancelling it. Require explicit touch assignment in expansions.
- [x] **F6 design** · One visible expansion cursor in #145. Jog moves silently, push previews and touch commits. Block stale events and mismatched active previews. OLED follows the audible file. See the combined checks below.

### Live performance, sound, interface and build

- [x] **G2** · Correct same-block FOLLOW time arithmetic in #149. Cover transport and tempo near F8 and timeout.
- [x] **G3** · Reserve panic delivery in #149. Exercise saturated queues, obsolete Note Ons, partial writes and independently stalled endpoints.
- [x] **B1 / B2** · Reclaim unused acquisitions under pressure, reserve staged bytes and stream WAVs into final PCM in #145. Exercise 300 replacements, cancellation, live references and partial kit failure.
- [x] **E1** · Use a 16-tap filter on upward reads in #145. The synthetic octave-up check reduced the folded peak from 0.500 to 0.0031. Measure the extra CPU cost at actual polyphony on Force.
- [x] **E2** · Start legato at the scheduled sample and preserve the final note in dense layered mono chords in #145.
- [x] **F5 / I3** · #152 shows the live pass, Q3 next preference, destination and written steps. #145 shows effective key and kit maps, bank and note erase while retaining the Q8 preference.
- [x] **Graphite** · #152 renders a ruled panel and launch countdown. Compare nine real demo views with `kern/ui/tools/panel-proof.py`. Panel remains the default.
- [x] **H1 / H2** · #150 checks launcher and per-shard results, object flags and link flags. Exercise failed and repeated builds with `kern/tools/test-build.py`.

### Separate decisions still open

- [ ] **I4** · Rehearse the two printed track rows and A/B chords. Agree on any shortcut change first.
- [ ] **D1** · Replace overloaded reply fields with explicit operation and destination data.
- [ ] **I2** · Check SLICE KIT save and recall separately. Agree on any new persisted slice representation before implementation.

## Combined integration

The combined build includes #145, #148, #149, #150, #151 and #152 against 15e4297. The sampler branch incorporates #148 and #151 through merge commits 9b1154f and 6fd842b, with long-path coverage in 5b6131f.

- Project recovery uses the batch allocator with the bounded path check. Sample edits retain both the target guard and slice state. Earlier saves wait for multiple snapshot blocks.
- Both expansion browsers use the same Jog counters and the visible cursor. Turn silently, hold SHIFT for eight rows per detent and press to preview. Tap ASSIGN to commit. Sampler queues a running track change for the next bar. Drum Rack targets a single numbered pad. Ordinary folder controls are unchanged.
- The combined branch retains #145's shared view 83 and layout 88. Rebuild engine, surface and UI together. Panel remains the default theme.
- Combined runs on desktop and ARM emulation passed 328 browser, 40 surface browsing and 133 expansion engine checks. They cover rapid scrolling, page boundaries, stale gestures, selection and replacement with a long WAV path. No owner media was used.

The final combined build passed 212 desktop binaries (231 shard results), 124 update checks and 11 targeted ARM suites under QEMU. The build skipped HTTPS. All 18 native comparison frames matched the reviewed gallery byte for byte. Physical Force verification remains open.

## Physical verification still required

1. On disposable test media, edit automation, routing, scene FX and kit layers, save twice, restore after interrupted metadata writes and switch through all set endings. Validate file identity and audible output. Include a slow card and a full project.
2. Run the workflow script with the actual printed panel, capacitive encoders, display, pads and a second MIDI device. Repeat holds while jogging, changing tracks or receiving a launch. Watch the original note release, queued destination, undo, LEDs and OLED.
3. At 44.1 kHz and 64 frames the callback has about 1.45 ms. Measure maximum, p99 and p99.9 callback times, xruns, memory peak and display responsiveness during save, switch, sustained notes and browsing. The byte limit alone cannot establish real-time headroom.
4. Compare the three studies at normal playing distance under glare and stage lighting. Record errors, missed transitions, search time and accidental actions. Keep the current mapping and theme until the replacement carries all live functions and is reviewed.
