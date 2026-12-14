# 24: Track names

Read after [08](08-interaction-model.md) and [13](13-presets.md). On 2026-12-13 the owner reported that a new
project's track 1 is called KICK even after he puts a bass on it, and asked for a way to rename tracks and
for an empty project to name its tracks "T1 or so". Paths without a folder are relative to `kern/`. Work
item: UI23 (BACKLOG §2.8).

## 1. What a track shows

`Track::name` (`core/project.hpp`) holds only the name the user gave the track; `""` means none. What the
screen, the OLEDs and the engine's toasts show is `track_shown_name`, worked out in this order:

1. The user's name.
2. Else the name of the preset the track was loaded with (`Track::preset`), cut to 11 characters.
3. Else `T` and the track's number: `T1` .. `T64`.

An empty project and a new bank (`AddBank`) therefore show `T1` .. `T16`. Loading a preset onto an unnamed
track shows the preset's name ("ACID BASS") until the user renames it; a machine change clears the preset
([13](13-presets.md)), so an unnamed track goes back to its number. A user's name stays over preset loads
and machine changes. The factory project and the showcase song set their own names and keep them.

The engine fills `TrackView::name` with the shown name and sets `TrackView::named` when the user named the
track (`kViewVersion` 38). Names are per kit like the rest of a track's sound
([21](21-kits-and-sections.md)): a rename applies to the kit that plays.

## 2. Renaming

Names are up to 11 characters (`kNameLen` 12 with the terminating 0): A-Z, 0-9, space and `-` from the
keys; lower case is stored as upper case, leading and trailing spaces are dropped. `Cmd::SetTrackName`
carries the whole name in one command (`ipc/views.hpp` `track_name_command`). An empty name gives the track
back its preset's name or number. A rename is not undoable, like a pattern's name: it is not musical
content.

The touch keyboard is the pattern sheet's (`ui/app/sheet.cpp`) in a track mode, without the colour and kit
rows. It opens from:

| Where | Gesture |
|---|---|
| SOUND (EDIT + track select on the panel, or SHIFT + CLIP) | Tap the track's name; the title row says RENAME |
| MIXER | Long press a strip's name |
| CLIP and the other track-lane pages | Long press a lane's name, then "Rename" |

Typing a name needs the screen; the panel's part is EDIT + track select, which brings up SOUND on that
track with the name one tap away. No panel-only entry (letters by jog) was built: it would be slow, and the
touch keyboard is always in reach.

## 3. Project files

File version 10. TRCK and KTRK keep writing the 12 name bytes; `""` now means "not named". A file below
version 10 stored `<machine> <n>` ("KICK 1", "VA POLY 6") on every track nobody named; the reader turns a
name that matches any machine's default for that track number into `""` (`track_name_was_default`), so
older projects show their presets' names or numbers too. A name the user typed is kept. A build older than
version 10 reading a new file shows an unnamed track's name blank.
