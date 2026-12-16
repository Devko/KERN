# Performance workflow review

This review covers the KERN-dev workflow branch on the default instrument panel theme. It follows a set
from project selection through recording, live changes and recovery. The input and mixer findings include
host reproductions. Physical checks still require the Force with the intended theme, audio routing and clock.

The Force 3.9 panel locates EDIT to the left of the pad matrix, the Data Dial above the crossfader on the
right, and the eight Row Launch buttons to the right of the pads. REC ARM chooses the function of the
lower Track Assign row. The numbered Track Select row remains a separate control. The guide documents the
Data Dial as both a selector and Enter, SHIFT + NAVIGATE for XYFX, and double STOP to silence playback.
KERN extends those controls with its own performance actions. [Akai Force User Guide v3.9, pp. 356–358](https://cdn.inmusicbrands.com/Software/15JM26PSBC/Force%20-%20User%20Guide%20-%20v3.9.pdf#page=356)

## 1. Before playing

| Screen or control | Rehearsal action and expected feedback |
|---|---|
| PROJECTS | Open MENU or LOAD, select a project and confirm its name in the header. Check unsaved edits, card activity and any crash recovery offer before choosing a different project. A playing load should identify the queued project and its launch bar. Confirm cancellation with the currently open or queued project selected. |
| EARLIER SAVES | Choose a project, open EARLIER SAVES on touch or hold EDIT and press its project pad. Check dates and sizes and select a previous save. It opens under the project’s name marked unsaved. Leave without SAVE, then reopen the project and confirm its current version returns. Repeat after explicitly saving the restored revision and verify that the previous current version enters history. |
| SET LIST | Open MENU pad 5. Confirm the open project, the next entry and the read-ahead state. Change a selected song's ending by tapping its ending control or turning Q-Link 1. Confirm the displayed value and the selected OLED card. While playing, SHIFT + MENU queues the next song and a second press cancels it. Try selecting an entry instead and confirm the queued label matches that entry. |
| SETTINGS | Open MENU pad 3. Confirm the internal or followed clock, launch quantization, audio output and pad dynamics used for the set. Run the same rehearsal under external clock if that is the live setup. |
| FIND | Open MENU row 8 and choose PROJECT, SONG or PERFORM. Earlier Saves appears under PROJECT with its EDIT gesture. Use the held modifier overlay when an action depends on the active mode. |
| SOUND | Open EDIT and confirm the selected track name before working with instruments, presets and inserts. Audition a preset and cancel. Check that the selected track sounds as before and that meter or gain-matching feedback is present before accepting a preset at performance volume. |
| MIXER | Open MIXER. Check channels, returns, cue, group buses and main peaks at rehearsal level. Open FADER REFERENCE from the track mixer, capture current faders, move a strip and recall it. Verify the change is ramped and the reference is limited to the running session. |

### Monitor an external instrument

1. In MIXER, open **INPUT 1/2** and play the external instrument. Confirm a raw input peak while the mixer
   monitor is off. Start with one monitoring path and raise its level while listening to the main output.
2. Use **ENABLE MIXER MONITOR** for level, pan and four sends. The mixer panel reports the direct Looper path
   separately. CAPTURE's **MONITOR** choice on Q6 or touch controls the direct Looper path. REC monitors a
   pass as it arms and records. ALWAYS also monitors when no loop exists.
3. If both routes are active, both panels say so. Turn one off and repeat the sound check. The host tone
   probe measured a 0.235 peak through the mixer and 0.200 through the Looper alone. Simultaneous routing
   produced a 0.435 peak. Gain, pan and sends apply to the mixer path. The direct feed bypasses them.
4. Record a short INPUT take with the mixer monitor muted and listen to the result. The take receives the
   raw signal. A MASTER take and JAM REC receive the sound heard in the main mix.
5. Press STOP once while playing and confirm the chosen monitor continues. A stopping panic mutes the mixer
   monitor and pauses the raw Looper monitor. Its OFF, REC or ALWAYS choice remains visible. Select the
   mode again on CAPTURE or change Q6 to rearm it. Loss of capture also disarms both live feeds. Returning
   input updates availability and the peak. Monitoring resumes only after an explicit action.

## 2. Playing and moving between sections

| Screen or control | Rehearsal action and expected feedback |
|---|---|
| PERFORM | Start with PLAY and confirm the title, pattern, tempo and bar. Queue a different pattern. Read NOW and NEXT, the queued bar and the receipt on arrival. Queue and cancel, then let a different launch land while the effects are active. Expect the playing name and meters to stay legible together. |
| CLIP and MATRIX | In CLIP, queue a pattern and launch one track’s clip with its track select held. Compare matrix and lane views. Check the playing and queued cells and confirm a track’s clip change does not also change the whole pattern. In MATRIX, edit a step and leave another track playing. |
| STEP and NOTE | Use the STEP tab for a detailed trig edit, then switch to NOTE for live playing. Check the selected track, playhead and step page. Record a pass with a pinned RECORD TO target. Ordinary Track Select changes the editing context. With REC ARM active, Track Assign explicitly retargets the pin. Follow mode tracks selection until a pin is chosen. |
| Transport during record | Tap REC to overdub. Watch red recording feedback, the take count-in where set and the destination track. Choose replace explicitly at SHIFT + REC when needed. Rerecord changes, then UNDO and compare the preserved trigs. COPY + REC captures notes played with REC off. |
| CHAIN | Open NAVIGATE, select the slot and confirm pattern, repeat, section values and kit. Hold a slot to edit its section with the Q-Links. Hear two repeats and make a manual scene, morph or mute change. The HAND row and the affected track's mute cell should reflect the override. |
| HOLD and NEXT | In CLIP use LAUNCH 1 for HOLD and LAUNCH 2 for NEXT. Check that HOLD repeats the intended slot and that queued NEXT can be cancelled. Touch BACK TO SONG on PERFORM or CHAIN, or use DELETE + LAUNCH 1 in CLIP. Confirm the return time, cancel while it waits and retry. Listen to the current section's ramp when the return lands. |
| Song automation | Open the CHAIN automation tab. Arm automation, move a parameter during playback and inspect the resulting line. Defeat a line temporarily by hand and use BACK TO SONG to hand it back. Check that the automation tab and PERFORM agree about a waiting or cancelled return. |
| Scenes and fader | Pick scene A and B, move the crossfader and recall a scene at a launch line. Confirm the screen shows physical pickup when the fader position differs. Temporarily alter ENERGY and TRANSPOSE, then use RESET PERFORM at the grid. Test scene recall with audio and MIDI tracks separately. |

Repeat the launch and BACK TO SONG checks in 4/4 and an odd meter. Use a short pattern cycle in a long
launch grid so a natural section boundary can occur before the return. Queue a project on the return line.
The new project clears the old hand state. While it loads, check READING. When ready at or before
the return line, its name takes priority. An earlier return should still forecast the song section.

## 3. XY, effects and macros

1. **XYFX.** Enter with SHIFT + NAVIGATE. Compare a pad tap that latches with a pad held and released
   momentarily. Move across the touchscreen XY field, release it and check the heard filter and delay.
   The pad tap and touch hold are separate demonstrated gestures. Confirm their indicators agree with
   the active state before returning to PERFORM. The built-in mapping remains X filter and Y delay.
   Use LEFT or RIGHT for a custom slot. SHIFT + KNOBS starts X, advances to Y, then finishes.
   Verify the header keeps showing the axis and target count when switching to MIXER. Check
   the previous assignments in LAYOUT before replacing them.
   Turning up to eight controls per axis previews the endpoints. Finishing a nonempty axis replaces its
   previous assignments. The Layout editor can cancel the current pass, change the curve, set an
   absolute or relative endpoint and remove targets. BACK returns to neutral on release. STAY holds
   the position until RESET PERFORM or a layout change. Verify the saved layout after reopening.
2. **Macros.** Hold KNOBS and touch Q8 to reach the PERFORM bank. Select a macro and use SHIFT + KNOBS
   to learn targets. Move an allowed control, finish learn and sweep the macro while checking the strip
   and heard parameter. Try the macro on a track with a step lock and on an automated master parameter.
   Confirm which source wins and how the display presents the value. Save, reopen and check the macro
   assignments and settings with the same project.
3. **MASTER and GROUPS.** Hold and release a performance effect, then latch it and release it with its
   documented gesture. Check that the effect has its own receipt and the main limiter still reads.
   Move between the channel mixer, GROUPS, MASTER and CAPTURE. The right pane should respond to the
   controls drawn for the active page. A fader reference captured earlier is available on returning to
   the track mixer.
4. **Input looper and FREEZE.** On CAPTURE, record a free pass and a one-bar pass. Overdub, undo, redo,
   mute and export a cycle to a LOOP track. Check the bar-grid return and the direct monitor indication.
   For FREEZE, use a selected audio track in a standalone pattern at a fixed internal tempo. Playback
   crosses a cycle to capture and then plays the frozen buffer with the mixer still live. Cancel a
   pending freeze and try unfreezing during a sustained sound. Confirm the next live notes, listen across
   the change and compare render time on the Force. A host kick probe did not establish an audible exit click.

## 4. Findings and verification

| Finding | Evidence and state |
|---|---|
| Invisible fader recall on MASTER, GROUPS or CAPTURE | The host touch router sent recall-all on MASTER when the visible master cell at x=1100, y=330 was tapped after the header. The reference now has matching drawing and input conditions and closes outside the track mixer. Tests also cover a press begun on one tool and lifted over another. |
| STOP panic left ALWAYS audible | The host tone peak stayed at 0.200 before and after the stopping panic. The panic now pauses the direct route in both the idle and active looper paths. The loop stays muted until the existing loop control brings it back. The monitor has a separate explicit rearm. |
| Input status stayed available after capture disappeared | Null capture previously kept the last availability state. The engine now marks it unavailable, clears its peak and disarms monitoring. Tests cover a rejected enable without input and silence on reconnect until rearmed. |
| Touch opened Earlier Saves while the jog stayed on the hidden project list | The touch command asked for archive data without setting the panel's browser state. Panel Jog Push could open the ordinary project instead of the selected save. Both paths now use the same cursor and confirmation. A queued load blocks Open with a cue on the OLED. |
| Stage transitions and custom layouts | CUT, RING and FADE are editable per SET LIST entry. Confirm the on-device handoffs, including a cancelled fade and a non-silent ring tail. Rehearse stage recovery and custom XY playback separately from transport timing. |

The regression suites cover host touch routing, capture presence, both monitor paths, active and idle looper
panic, resampling, overlays and song status. Hardware checks are still open for pad and OLED legibility,
pickup, monitored gain and latency, timed scene and section returns, FREEZE transitions and render headroom.
Use a scratch project or rehearsal set. End with one normal STOP, one stopping panic, confirmation that the
main and cue outputs behave as expected, and a fresh PLAY with the intended starting scene.
