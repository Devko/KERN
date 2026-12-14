# 45: The touch screens of 2026-12-14

Read after [27](27-song-automation.md), [30](30-clip-launch.md), [31](31-input-looper.md), [22](22-resample.md),
[25 §10](25-effects.md#10-group-buses-fx11-as-built) and [32](32-sample-edit.md). Features 27-35 were built on the
panel first; the screen showed nothing of them. This note is the screen side: six screens in the Instrument panel
look (flat, ruled on the 8 px unit, one ink, the reversed cell the thing engaged, amber a pending change, red only
for record, crop marks the hand). Every screen is a convenience: the panel does all of it, and a screen touch sends
the command the panel sends (or the one the doc names). Code paths are relative to `kern/`. Stills of the demo
(`kern-ui --demo --page <name> --screenshot`, pages `clips`, `groups`, `capture`, `capture2`, `lines`,
`sampleedit`) are in the Library, `kern/screens/`.

## 1. What is where

| Screen | Where | Row | File |
|---|---|---|---|
| Clip matrix | PERFORM while CLIP is the mode (LANES / CLIPS tab in the head row) | CL3 | `ui/app/clip_matrix.cpp` |
| Song automation lines | CHAIN, in the project table's place (AUTOMATION / PATTERNS tab in the legend row) | SQ14a (SA1) | `ui/app/auto_lines.cpp`, `auto_logic.hpp` |
| Groups | MIXER, a seventh page GROUP (tab, or MIXER's GROUP page on the panel) | FX11 | `ui/app/group_view.cpp`, group insert slots in `fx_view.cpp` |
| Capture: RESAMPLE and the input looper | MASTER, CAPTURE tab in its head row (SHIFT + MASTER latches it on the panel, knob page 11) | RS3, IL3 | `ui/app/capture_view.cpp` |
| Sample edit | Over the main area while SHIFT + EDIT latches knob page 15 | ED3 | `ui/app/sample_edit_view.cpp` |

## 2. The clip matrix (CL3)

Eight patterns of the shown letter (A1-A8, the arrows page A-P) by the eight tracks of the track bank. A clip with
steps is a block in the track's ID colour; the clip a track plays is the reversed cell with the bars left to its
follow action as a numeral; a launch that waits for the line is an amber frame; a stopped track hatches its column.
Fine print in a cell is the follow action (`NXT 4`: next after four bars). Tap: launch at the launch line (SHIFT
held on the panel: now), again to cancel a queued launch. A column head stops its track (`Cmd::ClipLaunch`, `a = -1`).
A long press opens the follow sheet for that clip: ACTION (OFF, NEXT, PREV, RANDOM, FIRST, STOP) and AFTER (1-32
bars), `Cmd::FollowSet`. Outside CLIP, the head row's CLIPS tab presses CLIP.

## 3. Song automation lines (SQ14a)

The AUTOMATION tab replaces the project's table (the bank tabs and tiles) with the lines: a head row (AUTO REC,
CLEAR ALL which asks twice, BACK TO SONG which lights while a line is held by the hand and goes amber while it
waits for the launch line), a chip for each line (name, a sparkline over the whole chain, its point count; the
focused one reversed; the hand's lines in crop marks) and the lane of the focused line. The lane's columns are the
chain blocks' own (160 px, scrolling with the row), so a point reads against the slot above it; the slot's number,
pattern and colour are on the lane's top edge; 0 / 50 / 100 % rules; the line is a hairline, a point a small square,
the last value held to the chain's end as a thin ink3 line, nothing drawn before the first point (the knob has
the parameter there, [27](27-song-automation.md)); the playhead is the chain position plus the share of the slot's repeats played.
`+ LINE` opens a picker of the 18 targets (8 macros, 10 MASTER knobs).

Touch: a tap on empty lane puts a point (snapped to 1/32 of a slot; `kSongAutoPoint`), a drag moves one, a second
tap on a point within half a second removes it (`kSongAutoRemove`). A drag shows the point
where it will land and on release sends one `kSongAutoMove` (track = target, step and a = the point's slot and
position, b = the new key, f = the value): one undo step.

## 4. Groups (FX11)

Four columns of 160 px (G1-G4) on the left, the assign table (tracks by NONE, G1-G4) on the right. A column: the
group's name and its members, INSERT 1 and INSERT 2 (type name and the effect's picture), an engraved dB fader (byte
100 = 0 dB, 127 = +6 dB) with its readout, and M for the mute. The fader drags (`kGrpLevel`), a double tap puts it to
0 dB; M is `kGrpMute`; a table cell is `kGrpAssign`. A tap on an insert selects the group's first track and a second tap
opens the effect type sheet on the group slot (panel slots 8 and 9 of `fx_view.cpp`), where TYPE and the knobs work as
for the other inserts. The MIXER tab strip gets a GROUP tab.

## 5. Capture: RESAMPLE and the input looper (RS3, IL3)

One page, two halves. Left, RESAMPLE: state (READY, ARMED, REC with the bars done as a run of cells, SAVING), SOURCE
with arrows (MASTER, INPUT, TRACK n), LENGTH, START, the input's peak as a dB meter, TAKE and DROP (the panel's pad 23
and 24), and where the take goes. Right, the INPUT LOOPER: the state word, the loop as a field with bar ticks, one
stripe a layer, the playhead, six cells (LOOP IN, UNDO, REDO, CLEAR, MUTE, EXPORT; the panel's pads 27-29 with SHIFT and
DELETE), LENGTH, MONITOR and a LEVEL scale that drags. The PERFORMANCE tab goes back to MASTER's view.

## 6. Sample edit (ED3)

While knob page 15 is up a sheet covers the main area (the header and the Q-Link strip stay). The waveform of
the selected track's zone 1 across the width, four pixels a column (three drawn), a ruler in seconds, the cues as
numbered ticks. On a SAMPLER track START and END are two handles, bright where TRIM would keep the audio and faint
outside; a drag shows the new place and on release sets the START and LENGTH knobs (two `SetParam`, the second with `step = 1`, which joins the first one's undo step: one step; END = START +
LENGTH x (1 - START)). Under it, ruled rows: EDIT (seven cells, `kEdOp`), AMOUNT (the cells of that edit's steps,
named by `sample_edit_amount_text`, greyed with a note when the edit has none; `kEdAmount`), CHOP BY (`kEdChop`,
greyed unless EDIT is CHOP), RESULT (`ed_text`, amber WORKING while `sample_busy`) and APPLY (`Cmd::SampleEdit`).

The engine publishes the waveform because the view had no sample data: `EngineView.smp_wave` (lowest and highest of
304 columns, -127..127), `smp_cue`, `smp_frames`, `smp_rate`, `smp_channels`, `smp_done`. It is built on the audio
thread inside the view build, so it is scanned 4096 frames a publish, one division a column and none a frame (`Engine::build_view_wave`), restarting when
the slot, its serial or its length changes; a 10 s sample draws itself in within about four seconds and `smp_done`
says how far (the screen shows READING). The sample is read through the table's pointer for that call only (a
retired sample is freed two blocks after, [15](15-sampler.md) SP2).

## 7. Data the screens added (view 58, layout 61)

Appended to `EngineView` (`ipc/views.hpp`): `auto_target[8]`, `auto_n[8]`, `auto_pt[8][48]`, `auto_held` (the song
lines' points and the hand's lines); `clip_used_all[64][2]`, `clip_follow_all[64][128]` (every track's clips, not
only the selected track's; kept in the engine, redone whole when the project was edited (`edit_seq_`) or its track count changed, and a slice of eight patterns each publish besides, so a publish costs a few hundred `track_empty` calls); `group_ins_type[4][2]`,
`group_ins_bypass` (every group's inserts); and the sample edit's `smp_*` of §6. No new command. The version is 58 and
the layout 61 (the PRs that landed first took views 50-55 and layouts 53-58; main is merged into this branch).

## 8. Not in this step

- Looper layers' arcs and waveforms (the view has only the count), the loop as a mixer channel (IL4).
- A group's insert knobs for a group that is not the selected track's (the effect sheet shows the selected track's group).
- Group faders by two fingers, solo.
- CL4: ANOTHER, chance, section actions on the matrix.
- SA1c: AUTO REC's OLED card.
- ED3b: the chop's points previewed on the waveform before APPLY (they appear in the new file's cues), a loop
  region and an audition from the waveform, zooming.
- Every screen is checked on stills only (`kern-ui --demo`); none has run on the Force's touch panel.
