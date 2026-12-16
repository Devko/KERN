# Music workflows · desktop verification checklist

These checks use the panel theme. A check mark means that a desktop test covers the behavior.
Run the hardware checks below before treating these workflows as stage tested.

## Write a part

Use [STEP → QUANT → CREATE](44-quantize-humanize.md#5-creating-from-a-take).
See `test_engine_create` and `test_ui_create`.

- [x] Copy timing and velocity, then apply at partial or full strength to coincident hits.
- [x] Vary a forward pattern at three strengths while protecting held steps and bar starts.
- [x] Compare the latest take during playback. Return to B before editing to retain the take.
- [x] Write a bass line from another track's harmony while retaining the destination rhythm.
- [x] Append four editable sections over a shared pattern to make a 16-bar phrase.

## Perform and arrange

Open [NAVIGATE → STAGE](live-stage.md). See `test_engine_song_live` and `test_ui_stage`.

- [x] Hold a temporary fill and release it without editing the sequence.
- [x] Capture and recall four session slots. The XY slot and position follow the snapshot.
  Edits to learned assignments still belong to the layout. Finish XY learn before recall.
- [x] Prepare levels, sends and energy privately, then launch with a pattern in the same kit.
- [x] Record macro and master moves with ARR REC + MOVES and inspect the editable automation.

## Sample and compare

See [SHIFT + EDIT](32-sample-edit.md#previewing-an-edit), `test_engine_sample_edit`,
`test_ui_sample_proposals`, `test_ui_capture_listen` and `test_engine_fx_listen`.

- [x] Preview chop marks and audition individual slices before writing a file.
- [x] Find a loop, listen to one pass, then trim to the suggested boundaries.
- [x] Apply detected tempo to a compatible LOOP track's beat count. The project tempo stays put.
- [x] In CAPTURE choose FILE ONLY before arming to save the take without assignment.
  AUTO ASSIGN also keeps the file separate for a full rack, a non-sample instrument,
  a multi-zone sampler or a destination whose machine or mapping changed during the take.
  The selection lasts for the session. Look in Samples/Resample for the recording.
- [x] Open an active effect's type sheet and hold HOLD DRY / MATCH. Compare a track,
  group or master insert, or a return. A return compares the mix before and after its addition.
  KERN measures 250 ms of stereo RMS and trims the comparison between −12 and +6 dB.
  Silence can leave the button measuring. Release to fade back over 20 ms. Wet processing
  continues and the trim is never saved. This is a level estimate, especially for sparse tails.

## On the Force

- [ ] Play held steps, groove transfer and take comparisons against an external clock.
- [ ] Rehearse queued transitions, manual overrides, XY switches and fill release with both hands.
- [ ] Check chop tap accuracy, loop joins, monitoring latency and storage during a long capture.
- [ ] Listen for clicks and misleading level differences on inserts and long returns.
  Measure CPU headroom and check for audio dropouts with a dense arrangement.
