# 27: Song automation

Read after [21](21-kits-and-sections.md) (sections, the chain) and the performance capture of LV34
([BACKLOG](../BACKLOG.md)). The Force's arranger has automation lanes over the song [V:S17] [V:S29]; the gap
list of 2026-12-14 ([review](../reviews/2026-12-14-force-gap-list.md)) found KERN had only two halves of that:
a pattern's motion lanes repeat with the pattern (LV34), and a section sets a field once when its slot starts
(SQ7, MORPH and ENERGY may ramp over the slot, WM3). A filter that opens over eight bars, a macro that climbs
through a build and falls at the drop, a delay time that sits on one value for one section: those had no home.
The owner asked for it on 2026-12-14 ("song-level automation"). Built and host-tested the same day
(`test_engine_songauto`); nothing here has run on the Force. Paths are relative to `kern/`.

## 1. The model

A **song line** is a list of points on a knob. A point sits in a chain slot, at a position along that slot's
whole play (its pattern times REPEAT, so a slot played four times is one line of four bars, not four short
ones), with a value 0 to 1. Between points the line is straight; the last value is held. The data is
`core/songauto.hpp`: `SongAuto` in the Project, 8 lines of up to 48 points, 4 bytes a point (about 1.6 KB).

- **Targets.** The knobs a lane of `core/motion.hpp` already names: the PERFORM bank's 8 macros and the MASTER
  page's knobs (FILTER, COMP, DELAY TIME, DELAY FB, REVERB SIZE, REVERB TONE, WARMTH, LOW, MID, HIGH; lane
  ids 0 to 17). VOLUME and SWING stay out, as for motion lanes (a level ride is a mix move). A macro reaches
  every track it was learned onto, so one line can sweep many parameters. Track parameters stay with the step
  sequencer (locks, parameter slide, SQ5); they get no song line.
- **Positions.** 4096 along a slot, the same for a one-bar slot and a sixteen-bar slot: a point keeps its
  musical place when REPEAT or the pattern's length changes. A line across a slot boundary runs in these
  units, so it is straight in song fractions, not in seconds (slots of different lengths bend the slope
  there).
- **Before the first point** the knob has the parameter. From the first point on the line is heard while the
  chain plays; after the last point its value is held until the chain loops or stops. Stopped, or the chain
  off, a line is silent and the knob is a knob.
- **A pattern's motion point wins** over a line while it holds (LV34's lanes play after the song's, in
  `Engine::capture_block`); the knob value that the screen shows is the heard value, as for motion.

## 2. Playing and the hand

`Engine::auto_block` runs each block while the chain plays: for each line the hand does not hold it sets the
lane's bit in `lanes_on_` and its value in `lane_val_`, the road motion lanes take (`engine/capture.cpp`), so
macros, the master and the screen's "locked here" marks need no second path.

**The hand wins**, as for every performance field (21 §5). A knob moved while a line plays it is the hand's:
the line goes quiet on that knob, the knob starts from the value the line had (no jump), a toast says so.
BACK TO SONG (DELETE + LAUNCH 1 in CLIP) gives every held line back at the launch line, PLAY from the top and
a new project clear the holds. A knob moved while no line plays it is an ordinary move.

## 3. Writing a line

**AUTO REC** (CLIP, EDIT + LAUNCH 1; again: off; LAUNCH 1's light flashes while armed). Armed, a MASTER or macro
knob moved while the chain plays is written into its line instead of being a hand move: the move starts from
the value heard, is sampled once a sixteenth, and when the Q-Link is let go (or a quarter second after the last
turn, for a source without touch) it replaces the line's points over the time it took. The samples are reduced
(Ramer-Douglas-Peucker, tolerance 3 of 255, doubling until it fits) so a long sweep is a handful of points.
The move is heard while it is made; one undo step a move. REC (the pattern's own recording) at the same time is
not served: the song takes the move. Points of the line outside the move's time stay.

**Edit commands** (`Cmd::Song`, params `kSongAutoPoint`, `kSongAutoRemove`, `kSongAutoClear`): a point at a
slot and position, the point nearest to a key removed, a slot's points or a line or every line cleared (DELETE +
LAUNCH 2 in CLIP: every line, UNDO restores). They are what the screen's line editor sends (SA1).

**Undo.** One step for a recorded move, a point, a clear. Deleting a chain slot or clearing the chain moves or
drops the lines' points with it, in the chain edit's undo step (`UndoKind::Auto`, a lane before and after).
ARR REC replaces the chain: lines stay on their slot numbers.

## 4. Storage and compatibility

File chunk `SAUT` (a line per target: its points as slot, position, value), written only when a line exists, no
version change: an older reader skips it and plays without. `EngineView` v39's padding carries `auto_mask` (a
bit per target with a line) and two `song_flags` bits (AUTO REC armed, a move being recorded); no layout
version change, no new Cmd. Nothing allocates on the audio thread (`test_engine_songauto` checks).

## 5. Work

| Id | Work | State |
|---|---|---|
| SA1 | Screen: the lines drawn over CHAIN's slots, points added, dragged and removed by touch; held-line marks; OLED card for AUTO REC. Until then a line is made by AUTO REC and seen only as the knob moving | Done 2026-12-14 on stills ([45 §3](45-touch-screens.md#3-song-automation-lines-sq14a)): lines, picker, points by touch, held-line marks. A drag of a point is one `kSongAutoMove`, one undo step. Open: the OLED card for AUTO REC |
| SA2 | Try on the Force: AUTO REC on a real take, the line's smoothness at 1 sixteenth sampling, the hand taking over | Open |
| SA3 | More targets: effect parameters (FX1-FX10), tempo (a line instead of a slot's TEMPO), a track's volume; each is a lane id and a hook where the knob is read | Idea |
| SA4 | Segment shapes (hold, exponential), a RELEASE point that gives the knob back, a line per section copy | Idea |
| SA5 | A line follows ARR REC's rewritten chain | Idea |
