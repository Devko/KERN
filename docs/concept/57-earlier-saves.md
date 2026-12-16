# 57. Earlier saves

PROJECTS > EARLIER SAVES lists up to five previous manual saves of the selected project, newest first.
Each row shows the saved date and time and file size. OPEN SAVE loads that version under the same project
name and marks it unsaved. Leave the project and reopen it to hear the current file again. To make the
restored version current, press SAVE. The previously current file then joins the history.

On the Force, hold EDIT and press the project's pad in MENU > PROJECTS. Turn the jog to select a save
and push it to open. The OLEDs show the dates and the highlighted row. Press pad 1 to return to the
project list. If the open project has unsaved edits, the touchscreen or jog asks for a second press before
switching. A waiting project load must be cancelled before opening an earlier version.

Manual saves archive previous named revisions under `KERN-DATA/Projects/<name>/Earlier/`. The project
reader checks the current file first, then its emergency `project.kern.bak`, then the remaining archives.
A manual save with no changes keeps the existing history. The storage worker writes archives atomically
before replacing the named file, and removes older archives after the replacement. Earlier saves use
the same project format as manual saves. The autosave rotation and startup RECOVER action handle crash recovery.

`test_engine_earlier_saves` covers the storage path, `test_ui_projects` covers touch and command routing, and
`test_engine_projects_menu` covers the EDIT gesture and jog. Verify the OLED date and dirty confirmation on
the Force with a scratch project before relying on the workflow during a set.

## Stage Edits

The STAGE EDITS tab lists the latest twenty automatic checkpoints from dirty set-list changes, LOAD, NEW
and restores. During live playback, SAVING STAGE EDITS can remain visible after a song change. Until it
clears, the outgoing copy may still be in memory. A normal shutdown finishes a queued stage write.
A power cut can lose an unfinished write. SAVE FAILED names the outgoing project for ten seconds.
RESTORE opens an untitled, unsaved copy so saving it does not overwrite the source project. DISCARD takes
two presses and moves the checkpoint to Trash. A stage checkpoint can outlive the named source project.

From Earlier Saves on the panel, SHIFT + jog push opens Stage Edits. In Stage Edits the jog selects a
checkpoint, push restores it, and DELETE + jog push asks before discarding. With no named projects, SHIFT +
jog push from MENU > PROJECTS opens Stage Edits directly.
