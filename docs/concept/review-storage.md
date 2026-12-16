# Project, set-list, recovery and update workflow review

## Project and file screen

1. Open MENU > PROJECTS. The touch list shows the open project and its dirty state. Selecting another row shows
   the actions for that row. LOAD confirms when leaving unsaved edits. During playback a normal open follows
   launch quantization. SHIFT opens immediately on the panel.
2. SAVE updates the open named project. SAVE AS uses the touch keyboard and suggests an unused variation of the
   name. DUPLICATE copies the selected saved file. RENAME moves the project folder and updates its occurrences in
   the set list. DELETE moves a non-current folder to Trash after confirmation. NEW EMPTY and LOAD DEMO create
   named files with the next free project name.
3. EARLIER SAVES lists up to five prior manual saves of the selected project. On the panel, hold EDIT and press
   its project pad, turn the jog to select a version, and push the jog to open it. The touchscreen and OLED show the
   version and save date. The touchscreen also shows tempo and pattern when available.
   An earlier save opens unsaved under the project name. The current file changes only after
   an explicit SAVE. Current saved values remain available after resuming the earlier version from an autosave.

The distinction between the selected row and the open project matters most for SAVE and DUPLICATE. Keep the
open project's name beside SAVE, and keep the selected project's name in the archive and rename confirmation.
For long names, check that the first and last differing characters remain visible when two related projects
have similar names. Verify that a list refresh retains the intended choice and that an empty or unreadable
history offers a clear way back. [Earlier saves](57-earlier-saves.md).

## Set-list screen

1. Open SET LIST from PROJECTS or use MENU pad 5. ADD OPEN PROJECT adds the current project. MOVE UP, MOVE DOWN
   and REMOVE edit the planned order. Missing files stay visible so the order can be repaired.
2. Select a row and use GO, or press SHIFT + MENU to advance from the open song. A second NEXT cancels a waiting
   transition. The queue names the next song and shows the launch bar. A request deferred by disk activity
   validates the same row and project before launching.
3. Dirty changes to another song, a named project, NEW or a previous revision checkpoint the outgoing edits
   under `KERN-DATA/autosave/stage/`. Stopped and immediate changes wait for the storage result.
   A quantized live change may land once the worker has the latest immutable snapshot. The buffer remains
   reserved until the write finishes. Further edits can move the launch to a later line while a new copy is
   prepared. A write failure names the outgoing project and leaves a log entry. The current song keeps playing.

Keep the incoming name and launch line visible while the card is working. If preserving edits makes the launch
miss a line, show the revised line and why the old song is still playing. Keep the outgoing row visible when the
performer cancels. Stage files have bounded retention. In EARLIER SAVES, STAGE EDITS browses automatic stage
snapshots separately from manual saves. RESTORE opens an untitled, unsaved copy. DISCARD asks for a second
press and moves the file to Trash. Host checks cover the CUT, FADE and RING transitions. Verify launch timing and tails on the Force. [Live set flow](11-live-set-flow.md), [Handover](HANDOVER.md).

## Recovery screen

1. After an interrupted session, the PROJECTS recovery banner offers the validated snapshot from that activation.
   RECOVER opens the offered version as unsaved. DISMISS closes the offer. An interrupted or unreadable write
   leaves the named file and any valid matching snapshots as the remaining recovery paths.
2. Renaming a dirty open project checkpoints the latest coherent snapshot before moving the folder. Startup follows
   the journaled rename if the folder moved before the new name reached the session file. A newer saved baseline
   invalidates a pending offer on startup and immediately before recovery.
3. Saved-version fallback tries the main named file, its emergency backup, then the earlier archives. Listen for
   the older version before saving it. The saved version, Earlier Saves history, crash recovery offer and stage
   snapshot answer different questions and should keep their own labels.

The recovery banner should show the project name and snapshot time together before RECOVER. Keep a card write
failure distinct from a stale offer closed because the main file changed. Stage Edits shows the original
song name and timestamp. On the panel, SHIFT + jog push switches the history tabs and also opens Stage Edits
when no projects are named. Jog selects a copy, push restores it, and DELETE + jog push asks before discarding.
Check that a recovery warning does not imply the named file is damaged when only an autosave failed.
[Repair checklist](../reviews/2026-12-16-repair-checklist.md).

## Card update screen

1. In MENU > SETTINGS > CARD, CHECK requests the selected channel. DOWNLOAD verifies and stages the release.
   FROM STICK uses local media when a network is unavailable.
2. INSTALL uses a stopped transport and restarts KERN. PREVIOUS selects the preceding build. The trial and fallback
   mechanisms preserve the previous build. A project created or saved by a newer build can contain settings an
   older build cannot represent.
3. INSTALL and PREVIOUS require a successful project snapshot and session write before restart.
   A failed checkpoint leaves the update staged. If work changed while saving, stop and retry.
   During the final handoff, editing pauses until restart or an updater error.

Use separate status wording for a verified download, a ready-to-install build and a restarted build. Show the
installed and staged version together at confirmation. Verify the stopped requirement, local-media path, failed
checkpoint and rollback on a scratch card before relying on them at a gig. [Card update guide](../guides/UPDATE.md),
[Settings](23-settings.md), [Online updates](54-online-update.md).

## Verification

Host regressions cover interruption after a project rename, current-name SAVE AS history, replacement of a
recovery baseline, saved values after resuming an earlier save, row changes while GO is deferred, and the stage
checkpoint boundary. On the Force, use a scratch card and two projects with distinguishable names and tempos.
Verify dirty confirmation on touch and OLED, cancellation while a line is queued, a later launch when the card is
slow, a stage-copy failure, and recovery after interruption. Check date readability and test the update sequence
on the scratch card separately from the launch sequence.
