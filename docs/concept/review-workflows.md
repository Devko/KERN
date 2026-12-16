# KERN beta workflow audit · 16 December 2026

## What the review covers

The desktop walkthrough used a real KERN engine with null audio, isolated project storage and the
1280 × 800 panel renderer. A second path started from an empty project and entered a beat, recorded
notes, cancelled a preset preview, saved, learned XY controls and visited GEN and settings. The
screen inventory below combines those replays, component tests and source inspection. The
[Force 3.9 panel, pp. 356–358](https://cdn.inmusicbrands.com/Software/15JM26PSBC/Force%20-%20User%20Guide%20-%20v3.9.pdf#page=356)
[V:S43] and the measured control map [V:S18] are the hardware references. The diagrams identify
reach and printed labels. They cannot establish latency, legibility under stage lighting or how
reliably a held modifier can be released with the other hand busy.

- [Every binding, grouped by function](../cheatsheet/bindings.md) and [printable panel, pads and Q-Links](../cheatsheet/kern-cheatsheet.pdf)
- [Projects, recovery, set list and updates](review-storage.md)
- [Creation, stage and sampling checklist](music-workflows.md)
- [Machines, samples, effects and mixing](review-sound.md)
- [Rehearsal, playing live and returning to the song](review-performance.md)

## Implementation checklist

| Status | Finding | Check |
|---|---|---|
| Fixed | Dirty rename, stale RECOVER and restart after an earlier restore | Interrupt rename, replace the saved baseline, resume an earlier revision and compare the saved knob reference. Earlier Saves and Projects suites. |
| Fixed | Same-name SAVE AS skipped the previous version | Exercise the engine path directly and verify the prior revision. |
| Fixed | A moved row could dispatch a different song | Defer GO, reorder the list and reject the stale launch. Test cancel and identical names. |
| Fixed | No durable copy of the outgoing performance edits | Check latest edits, late edits, failed writes, NEW, LOAD, NEXT, twenty-file rotation, restore as untitled and confirmed discard to Trash. A failed write warns and allows the switch. |
| Fixed | MASTER could recall all faders from an invisible drawer | Exercise MASTER, GROUPS, CAPTURE and a press and release on different cells with the pointer router. |
| Fixed | Earlier Saves touch and jog disagreed | Open via MENU and pinned PROJECTS, jog, push while blocked, refresh while armed, restore. Confirm date seconds and queued-load OLED feedback. |
| Fixed | Freeze lost kick ducking, choke interactions and the current cycle | Replay captured triggers. Reject coupled choke tracks. Check recall, Send D, launch and cancel. Check thaw on a sustained sound. |
| Fixed | Panic left raw input audible and loss of capture left a live indicator | Test both monitor paths, reconnect, explicit rearm and the dual-route warning. |
| Implemented | Custom XY and outgoing song endings | Test axis capacity, preview without changing saved sounds, release, cancellation, endpoint edits, and timing against the outgoing bar clock. |
| Fixed during walkthrough | Idle PLAY looked like active REC, and XY learn moved mixer baselines | NEXT REC distinguishes the future action. Test the actual recording badge separately. Check level, pan, C and D and cancelled learning. |
| Fixed during walkthrough | CAPTURE touch stop, active take settings and SAMPLE EDIT trim | Check grid stop, keep take labels through SAVING and check trim against the engine's eligibility rule. |
| Force pending | End-to-end performance | Rehearse the physical checks below before relying on a set. No card build or installation is part of this review. |

## From a blank project to an arrangement

1. **Start and name the work.** Check the start card and any recovery message before starting
   over. MENU → PROJECTS, pad 8 makes a new project. Hold it for templates. Pad 6 opens the demo.
   Check the header after the switch. Use the touch SAVE AS keyboard for a meaningful name.
   SHIFT + SAVE chooses the next project number. SAVE always concerns the open project.
2. **Choose the time base.** Set clock and routing in SETTINGS before recording. Hold TAP TEMPO,
   set tempo or turn the jog, and check the meter and beat unit. SHIFT + TAP TEMPO opens click,
   count-in and tempo controls. Use the printed Track Select quantize values with SHIFT to pick a
   launch grid. Launch timing and the quantization of played notes have separate controls.
3. **Choose an instrument.** Track Select chooses the channel. EDIT opens SOUND. SHIFT + LOAD
   opens the browser. Check the selected machine, category, preset and audition state. Try a
   different sound, compare the gain, cancel, then reopen and keep one. During playback the jog
   moves the cursor without automatically auditioning every preset. For a sample, check the
   folder, assignment, root and zone before pressing the jog. See the sound review for alternate
   paths through drum racks, recording, slicing, LOOP and inserts.
4. **Build the rhythmic anchor.** STEP SEQ shows the lanes on PERFORM. In a 16-step cycle put a
   kick on 1, 5, 9 and 13. Select a second track and add a backbeat. MATRIX shows eight tracks
   by eight steps. Check which window is active before crossing step 8. In STEP SEQ, the lower
   four rows play notes. The upper half edits steps. SELECT lets you target without toggling.
5. **Shape the groove.** Hold a step, turn the jog for timing, turn a Q-Link for a lock and
   check the lane after releasing. Use the TRIG bank for condition, probability, length and
   retrigger. Add a conditional fill. Verify it once with LAUNCH 3 held and once without it.
   Compare a different track speed or BARS length over the full common cycle. SHIFT + STEP SEQ
   exposes BARS. Watch for a change in playback rate as well as length.
6. **Play a melodic part.** Select the bass. Hold NOTE or use SHIFT + NOTE to set key, scale,
   octave, velocity, pressure and layout. Compare KEYS, DRUMS and CHORDS before recording. In
   DRUMS each column addresses a track and the row supplies velocity. In KEYS check the actual
   pitch at both ends of a row. Try ARP, its rate, direction, gate and latch. NOTE uses LAUNCH 1
   for repeat and LAUNCH 2 for its rate. Release latches before the take.
7. **Record and correct.** SHIFT + REC sets quantize, count-in, mode, RECORD TO and length.
   With FOLLOW, check the selected track. With a pin, ordinary Track Select keeps the destination.
   REC ARM plus Track Assign retargets it. Press REC, play the pass, press REC again and listen.
   OVERDUB preserves the old notes. Q3 explicitly selects REPLACE, which can clear existing notes
   even in a silent pass. During recording, hold DELETE and the intended key only as the playhead
   passes. Read the red target first. ALL on drums has a wider effect than a pitched key. COPY +
   REC captures recent playing with REC off. DELETE + REC clears recorded moves. UNDO and
   SHIFT + UNDO give a comparison before saving.
8. **Edit notes.** Open STEP and its note grid. Move a note in time and pitch, change length and
   velocity, then inspect the same step from the pads. The roll and the lane edit the same steps.
   Use [the grid](29-note-grid.md) to check collisions and chord representation. SELECT + REC
   quantizes the track and EDIT + REC humanizes it. Compare the micro-timing before accepting a
   second pass. The [quantize sheet](44-quantize-humanize.md) gives finer control.
9. **Make variations safely.** COPY a pattern to a free location and name it. CLIP uses the first
   two columns for patterns. A held Track Select narrows the launch to one clip. Compare a queued
   launch with SHIFT for immediate launch. Check the follow action and duration with Q2 and Q3 on
   the held pattern. Try MUTATE or GEN on a copy, adjust the held controls, then push the jog to
   keep or use UNDO to revert. EUCLID replaces hits unless SHIFT adds them. MASTER pad 58 opens
   GEN SONG, KNOBS switches its bank and LAUNCH 8 generates. Check the candidate before saving.
10. **Arrange.** NAVIGATE opens CHAIN. Append patterns, hold a slot to set its section and repeats,
    and compare a queued jump with an immediate jump. LAUNCH 1 enables the chain. SHIFT + LAUNCH 1
    here chooses LOOP, LAST or STOP. In CLIP the same shifted gesture records the arrangement.
    Check section mutes, kit, morph, automation and the end condition across at least two passes.
11. **Mix and finish.** Balance the channels, check cue and crossfader assignments, group related
    tracks, drive a send and compare bypass on the return. Check peaks again with the full beat.
    Save and reopen. SETTINGS → SET selects export source, file format, stems and MIDI. Render
    a pattern and a song separately, check the folder and final tail, then import into a blank
    session for comparison. [Export](35-export.md) describes the output. JAM REC captures a live
    performance, including decisions made on stage.

## Screen and overlay inventory

| Surface | Inspection and risk to check |
|---|---|
| PERFORM, lane and clip views | Compare selected track, record destination, NOW, NEXT, launch count, scene sides and bottom hint. A dark inactive step, a short track and a muted lane must be distinguishable. |
| STEP, roll, lock lanes, trig details and quantize sheet | Compare held versus released values, the touched lane and the hardware target. Confirm selection after scrolling or changing pattern length. |
| SOUND, preset and sample browser, insert picker | Check category, stopped audition, playing cursor, cancel, preset trim, user save and bypass. Compare Q1-held FX selection with the touch type sheet. |
| MIXER, GROUPS, MASTER, CAPTURE, reference and INPUT 1/2 | Check fader bank, actual destination, both monitors, return controls, meter and pan. Verify release after moving a finger outside a control. |
| CHAIN, song sections, automation and GEN | Verify repeated pattern names against slot number, manual HAND state, section return, generation and candidate acceptance. |
| PROJECTS, keyboard, templates, history, stage, recovery | Distinguish open and selected names. Compare panel and touch confirmation, blocked state, date, revision and target of SAVE. |
| SET LIST | Inspect empty, missing, queued, reordered, playing, removed and cancelled states. Check Q1 and touch on the same entry. |
| SETTINGS | AUDIO checks input, buffer and outputs. MIDI checks clock, in, thru, learn and delay. SET checks start mode, glide and export. SCREEN checks brightness, theme and saver. NETWORK checks status. CARD checks available actions. SYSTEM checks restart confirmation. PADS checks velocity and pressure. No update was installed. |
| FIND, SHIFT and pad map | Compare the shortcut, context and label before trying it. Recheck with a sheet open. The mode cell, MENU tabs and KERN mark have different functions. |
| Parameter strip and transient views | Follow touched knob, saved reset, fine turn, callout and OLED. Check NOTE, tempo, click, REC, ARP, MOD, resample, sample edit, mutation, sequencer extras, section and FX pages. |
| Other overlays | Start card, status chips, pattern and track name sheets, visualizer, screen saver and wake. Check that the first wake gesture cannot edit music. Modal tests and code review supplement the captured views. |

## Live set and exits

1. Load a known saved project and verify output levels, clock master, cue, record destination,
   input routes, CPU indication and the launch grid. Check the next song before starting.
2. In SET LIST point at the **outgoing** entry. Use Q1 or touch to choose CUT, RING or a one,
   two or four bar FADE. CUT uses the existing short swap ramp. FADE affects tracks, leaving
   the external input and looper running. RING releases voices at the line. There can be a gap
   until the next bar. The four-second decay limit precedes bar alignment. A continuous monitor
   can keep the measured main output above the silence threshold.
3. PLAY continues, SHIFT + PLAY starts at the top. Queue a clip, cancel it and launch another.
   Exercise mute, solo, cue, a momentary effect, a repeat and an A/B morph. Check the bank
   before touching a Q-Link. Use CLIP HOLD to extend a section. Compare NEXT and BACK TO SONG.
4. For XY enter SHIFT + NAVIGATE. Try built-in filter and delay, then a different layout.
   Learn two independent axes and check whether locks win. Use BACK for release or STAY for a
   held position. DELETE + MASTER resets performance at the line. Verify the reset before
   starting another transition. Check Freeze on a kick with ducking, then release during a tail.
5. Record a live pass with MASTER pad 1 and stop it with SHIFT + pad 1. Check the output file.
   SHIFT + MENU queues the next song. Repeat to cancel. Compare a normal transition with a
   SHIFT immediate entry. If the checkpoint fails, assume the latest changes are at risk even
   if audio continues. Restore from STAGE EDITS under a new name after the set.
6. STOP ALL waits for the grid. SHIFT + STOP ALL is a playing panic. STOP stops transport.
   A second STOP while stopped silences the monitored inputs. Verify the main output and cue
   physically before rearming. Save, leave a known start state and reopen the saved set.

## Binding evidence and improvements

The [199-row map](../cheatsheet/bindings.md) expands to 6,628 advertised mode, control and modifier
assignments. The expanded test checks each lookup, pad column and Force address. SCREENSTEP is
synthetic. The surface test compares the knob strip to routing in 368 mode and overlay states.
The additional `test_surface_audit --primary` replay compares 139 targets in each of nine base
modes under plain, SHIFT, DELETE, COPY, SELECT and EDIT where applicable. A gesture that leaves
the same final state is a candidate for inspection. Examples include pressing the current mode,
turning against a limit, momentary Q-Link touch and selecting an empty project row. It would be
incorrect to count all of them as broken shortcuts. The lookup sweep covers the full declared
table. The replay does not physically exercise every chord or every possible overlay combination.

## Follow-up checklist

| Completed on desktop | Evidence | Check on the Force |
|---|---|---|
| Forecast the project before a superseded BACK TO SONG | Reading, same-line swap and earlier return cases in test_ui_perform | Compare against the launch downbeat |
| Distinguish open and selected projects | Select PROJECT 01 while PROJECT 02 remains open. SAVE names the open file and DUPLICATE names the selected file. | Check similar long names at arm's length |
| Identify earlier revisions | History shows tempo and pattern from the stored revision. Unrecognized headers fall back to date and size. | Check two saves in one second |
| Require a durable checkpoint before INSTALL or PREVIOUS | Failed session, failed project write, late edit and staged retry in test_engine_projects and test_engine_settings | Verify restart and fallback on spare media with permission |
| Keep learning visible | Header shows axis or macro and capacity. Strip and XY layout identify prior targets. | Change pages with another control held |
| Label MODE help with Force controls and KERN actions | Matrix, Clip, Navigate, XY and FIND assertions in test_ui_pad_map | Compare the printed panel and held layers |
| Raise caption contrast | All bundled themes pass a 4.5 to 1 floor for solid secondary and tertiary labels on base and panel surfaces | Check fine print, inactive sends, scene marks and glare |
| Build and verify the [print guide](../cheatsheet/README.md) | Compiled dump, generator coverage, layout bounds, stale outputs and three-page PDF | Check actual A4 print size |

## Continuous musical rehearsal

Run `sh ui/tools/song-gallery.sh OUT_DIR BUILD_DIR` from `kern/` with the desktop libraries available.
The script uses scratch data, an isolated virtual surface and the engine's null audio device.
It captures the real master bus through JAM REC. The WAV and eighteen frames go into OUT_DIR.
The script checks file count, length, stereo and non-silence. Inspect the musical states separately.

1. **Compose.** At 124 BPM start NEW, place kick hits on 1, 5, 9 and 13, add snare on 5 and 13
   and record four T5 notes. Confirm the note blocks and recording destination before copying.
2. **Arrange.** Duplicate A1 onto A2 in CLIP. Add two late hits to A2 and append A1, A2, A1
   in NAVIGATE with COPY. Verify three slots and enable the loop.
3. **Mix and save.** Lower T1, raise T5, pan T2 left, then SHIFT + SAVE. The replay produced
   PROJECT 02 with the three slots intact. Check the right track bank before turning a knob.
4. **Perform.** Start JAM REC, play from the top, compare sections, engage HOLD and use
   DELETE + LAUNCH 1 to return. Learn one X target and switch to MIXER. The first run exposed
   a clipped exit instruction beside the bank tabs. The shorter prompt now shows DONE OR CANCEL
   IN LAYOUT in full. Stop JAM REC, then stop transport and pin the CLIP pad map.
5. **Reopen.** Restart the desktop engine using the same storage. A1, A2, A1 survived and
   playback advanced from A1 to A2. Select another project without loading it. Return to the
   open project, change tempo to 117, save and inspect its 124 BPM predecessor.

The resulting take was about 10.9 seconds at 44.1 kHz. A valid waveform and visible section
changes cannot establish groove, balance, transition quality or live monitoring latency.
Rehearse those by ear with the intended output and monitor setup.

## Desktop replay observations

| Rehearsal | Visible evidence | Follow-up |
|---|---|---|
| Play four kicks and enter MATRIX | The four hits and A1 stay visible. NEXT REC sits below the lanes during playback. | Check that the quieter label can still be read from standing height. |
| Record two notes on track 5 | The roll shows two note blocks and the recording strip changes. | Check the first hit at the end of count-in with real pads. |
| Learn an axis and hold a pad | The crosshair moves inside the XY area. Opening its layout replaces the pad area with target controls. | Check release with one hand on a fader. |
| Edit the outgoing set row | Q1 and touch both change the ending field beside the song detail. | Listen across the launch boundary and cancel each fade halfway. |

The desktop render sequence includes separate fixtures for menus, live play and set lists.
A screenshot confirms only the visible state. The engine tests separately check the saved data,
recording destination, event order and transitions.

See the [live reliability checks](../reviews/2026-12-16-live-reliability.md) for the updated launch,
recording, monitoring and recovery behavior and a timed rehearsal.

## Physical verification still open

Use a disposable two-song rehearsal project. Confirm pad velocity and aftertouch, printed labels,
jog push with held modifiers, screen edges and glare, OLED lengths, clock follow, cue isolation,
input latency, loop alignment, freeze seams and CPU headroom. Listen to cancellation midway
through each fade and RING with a long synth release. Check power interruption only with explicit
owner approval on scratch media. The separate stress set remains deferred.
