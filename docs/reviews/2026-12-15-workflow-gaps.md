# Workflow gaps 2026-12-15: ordinary tasks with no way to do them, or only a hidden one

The owner, 2026-12-15, on the chain: "so how do I scroll to the end of the chain? how to add then a pattern to an
empty place? ... how do I change one? select the chain place plus the pattern does not work", then "check the
rest of all our ui and workflow if we have other gaps like that". The binding audit
([UI41](../BACKLOG.md), PR 118) looked for knobs and screens that disagree. This note looks for the other kind
of gap: a task a user expects (edit, insert, replace, move, copy, rename, undo, find, get back) that the unit
cannot do, or does only through a combination nothing points to.

**Method.** The checks run on `main` at `b910a93` and read the code, not the unit. (1) Every `Cmd` of
`ipc/commands.hpp` has an emitter on the panel or the screen (none is dead); so the question is which verbs
have no command. (2) Every panel binding (183 actions of `personalities/step/bindings.cpp`) against FIND
(`personalities/step/find.hpp`), the "where is X" page. (3) The pages that manage things (PROJECTS, SET LIST,
the preset and sample browsers, SETTINGS) against copy, rename, delete, move and restore. Nothing was tried
on the Force. The chain's own gaps (insert, replace, move a slot, reach the end) belong to the thread that is
fixing NAVIGATE and are not repeated here.

## 1. Gaps

| # | Task | State | Fix | Row |
|---|---|---|---|---|
| 1 | Delete or rename a sample file (RESAMPLE takes, CAPTURE, JAM recordings, your own) | Presets have DELETE (to Trash) and RENAME; the sample browser has neither, so files pile up on the card | DELETE (to Trash) and RENAME in the SAMPLES browser | WG1 |
| 2 | Rename a project; bring back something deleted | PROJECTS has LOAD, SAVE, SAVE AS, DUPLICATE, NEW, DEMO, DELETE; rename is SAVE AS plus DELETE. Trash is never listed, restored or emptied on the unit | RENAME on PROJECTS; a TRASH list (projects, presets, samples) with RESTORE and EMPTY | WG2 |
| 3 | Find a function by what you want to do | FIND listed 53 of 183 actions; COPY or CLEAR a pattern or step, QUANTIZE, HUMANIZE, EUCLID, CAPTURE, scene capture and clear, set list add and remove, mute states, macro learn, SONG HOLD and NEXT, ARR REC, chain remove and jump, LOCK were missing | Rows for all of them; a test that fails when a bound action is neither in FIND nor in the short exempt list | WG3 |
| 4 | Remove or move a track; move or swap a pattern | AddBank only adds; CLEAR TRACK clears one pattern; no swap, no move | Remove the last empty bank; SWAP track and SWAP pattern as one UNDO step. `track_group` follows the track number, so a move must move it | WG4 |
| 5 | Use a pattern or track from another project | None; a sound travels as a user preset, a groove does not | IMPORT on PROJECTS: pick a project, then a pattern or a track, into the open one | WG5 |
| 6 | More than one set list | One `setlist.txt`; no clear all, no rename on the unit (`Cmd::SetListClear` has no control) | Named set lists, CLEAR ALL | WG6 |
| 7 | Transpose or shift a whole track or pattern | Only COPY RANGE onto itself with Q1 / Q2 does it, which nothing points to | TRANSPOSE and NUDGE on the selected track (SELECT + a held range or the whole track) | WG7 |
| 8 | Take back a mixer move | Fader, pan and send are "playing, not editing" and not undoable; only SHIFT + touch restores the saved value | Keep the gesture un-undoable but add a MIXER step to UNDO when the transport is stopped, or a RESTORE ALL | WG8 |
| 9 | Select and copy several notes in the note grid | One note at a time (NG5) | NG5 | NG5 |

## 2. What was built (PR 120)

- **WG3** FIND: 40 rows, 24 functions a category on pads 9-32, `test_ui_find` lists every bound action that is neither a row nor in `kNotListed`.
- **WG1** sample files: `Cmd::SampleDelete` and `SampleRename` (appended to `ipc/commands.hpp`), storage ops of the same names on the samples' ring, the answer a `SampleResult` with `audition` 4 / 5. Delete moves the file to `Trash/Samples/<folder>/<name> <yyyymmdd-hhmmss>.wav`; rename keeps the extension. Both refuse a folder, a stale list and a file the open project plays (its zones would lose it). Other projects that name the file show MISSING when they load, as for any file that is gone. Touch only: DELETE (two taps) and RENAME (the name keyboard) share a row under the sample actions.
- **WG2** project rename: `Cmd::ProjectRename`, RENAME on PROJECTS (the SAVE AS keyboard with the selected project's name). The folder is renamed on the card; the open project stays open (`session.cfg` follows); set list entries naming it follow; a name that exists or is invalid is refused. Not built: the Trash list.

## 3. Order

FIND first (cheap, and it turns every hidden binding into a findable one), then samples (1), then projects
(2). 4 and 7 follow when the owner wants them; 5, 6, 8 are decisions about taste and cost.
