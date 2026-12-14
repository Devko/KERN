# 47: The clip launcher (built as KERN CLIP, now a set of STEP features)

Read after [03 §4](03-personalities.md#4-kern-clip), [21](21-kits-and-sections.md) and [30](30-clip-launch.md). Milestone M5
(BACKLOG PS2). Paths without a folder are relative to `kern/`. On 2026-12-14 the owner asked for the CLIP personality
("yes and merge" to the coordinator's proposal), and the same day dropped the personality switch: what CLIP built stays as
ordinary features of the one KERN, not a mode of its own; this step closes what [30 §4](30-clip-launch.md#4-open-items) left open for a
track that plays a clip off its row. Nothing here has run on the Force [A132].

## 1. What KERN CLIP is, as built

03 §4 sketched a clip launcher on its own data model (clips with notes, scenes, a separate arrangement). KERN did not build a
second model. CLIP is a **layout and a set of gestures over STEP's data**: a clip is one track's slot in one pattern
([30 §1](30-clip-launch.md#1-what-it-does)), a scene row is a pattern, the arrangement is the chain with its sections
([21](21-kits-and-sections.md)). This was the cheaper path and keeps every STEP edit (locks, chords, the note grid, MUTATE)
working on clips. The cost is that 03 §4's per-clip loop region and launch modes do not exist: a clip loops its own length.

| 03 §4 | Where it is |
|---|---|
| Matrix, tracks x scenes, launch quantization | CLIP mode pads (patterns, columns 1-2) and the touch matrix ([45 §2](45-touch-screens.md#2-the-clip-matrix-cl3)); a track's clips by holding its select button ([30](30-clip-launch.md)) |
| STOP ALL, CLIP STOP, tap to cancel | CLIP STOP on the assign row; STOP ALL; a launch tapped again |
| Follow actions | [30 §2](30-clip-launch.md#2-follow-actions): NEXT, PREV, RANDOM, FIRST, STOP after 1-32 bars |
| Record a new clip | Section 3 below |
| Arrangement record | ARR REC ([21 §5](21-kits-and-sections.md#5-performing-a-song)): every pattern start writes a chain slot with its repeats and section state |
| Launching with the hand over the song | HOLD / NEXT / BACK TO SONG, RAMP ([21 §5](21-kits-and-sections.md#5-performing-a-song)) |
| Clip colour and name | The pattern's (`pattern_colour`, `pattern_name`): a row, not a cell |
| Editor, piano roll | STEP, the note grid (ROLL, [29](29-note-grid.md)) |
| Launch mode (trigger, gate, toggle), loop region per clip | Not built (CL10) |

## 2. Edits and REC address the clip a track plays (CL2)

Until now every edit went to the playing pattern's clip, so a track that a launch or a follow action had moved to another row
was edited somewhere it did not sound. Now a track's **edit target is the pattern whose clip it plays**
(`Engine::edit_pat(t)`: the playing pattern's, or the row `clip_ref_` names; a stopped track edits the playing pattern's
clip, which is where it comes back to).

| What | Does |
|---|---|
| Step toggles, locks, chords, step fields, the note grid, copy of steps, CLEAR TRACK, COPY TRACK, EUCLID, QUANTIZE, HUMANIZE, LENGTH / SPEED / MODE / BARS | Act on the clip the track plays. Undo records the pattern it edited, so UNDO puts back what was edited even after the track has moved on |
| Live recording | Writes into that clip. The step is counted from where the clip began (`clip_t0_`), as playback counts it, so a clip launched mid-bar records on the step the track is on, not the cycle's |
| The step views (the screen's grid and the pads) | Show the clip the track plays; every track's mask in the view is its clip's |
| The screen's header | The pattern chip and the PATTERN field read `CLIP B3 NAME` when the clip is off the playing row (`Model::edit_pattern`) |
| MUTATE and GEN | Only on the playing row's clips: a track off it is refused with a toast; MUTATE ALL skips such tracks (CL8) |
| Motion recording (LV34), SWING | Pattern-level: the playing pattern's, as before |

A follow action that moves the track while the hand edits moves the edit with it. That is the price of "what you edit is what
you hear" and is what A132 asks the owner to judge: if it bites, HOLD on a clip (CL11) is the fix.

## 3. Record a new clip

With CL2 a new clip needs no gesture of its own: in CLIP hold the track's select button and press an empty clip's pad with
SHIFT (now; the empty clip is silence for that track), release, press REC and play. The take lands in that clip, the other
tracks play on, and a follow action set on the clip sends the track on when the take is long enough. UNDO takes the pass back.

## 4. Copy and clear one clip (CL9)

| Gesture | Does |
|---|---|
| CLIP, hold a track's select button, hold COPY, press a pattern pad, then another | The first pad is the source, the next the destination: that track's clip with its length, speed, play mode and follow action. Another track's button held at the second pad: onto that track's clip of the destination |
| The same with DELETE | Clears that track's clip (length 16, 1X FWD, no follow action). As for patterns it asks twice: press the pad again within 3 s |
| Without a track held | The whole pattern, as before |

While a track is held the pads show its clips (the clips with steps lit); DELETE lights those, COPY flashes the source. One
undo step (`UndoLabel::Clip`). Either may hit the clip the track is playing, which then changes under the hand.
`Cmd::ClipCopy`, `Cmd::ClipClear` (layout 65, no view field), `Engine::clip_edit_command` in `engine/clips.cpp`.

## 5. Tests

`test_engine_clips`: edits land in the clip (steps, undo, stopped track, CLEAR TRACK); REC lands at the clip's step, not the
cycle's (fails without the `clip_t0_` offset); MUTATE refused off the row; clip copy and clear (follow action, undo, another
track, out-of-range). `test_surface_clips`: the COPY and DELETE gestures with and without a held track. The binding dump and the
cheat sheet carry the changed descriptions.

## 6. Open items

| Id | Item |
|---|---|
| CL8 | MUTATE and GEN on a clip off the playing row (their candidate lives on one pattern, `vary_pat_`) |
| CL10 | GATE **Done** (below, section 7). Open: TOGGLE, and a loop region per clip (03 §4): it needs a field in `TrackSlot` and a file chunk |
| CL11 | A follow action waits while its track's take is recording **Done** (section 7). Open: a manual HOLD for editing without REC |
| CL12 | Touch COPY TO the next slot and CLEAR in the matrix's follow sheet **Done** (section 7), on the sheet's layout only: not rendered or tried |
| CL13 | ARR REC writes pattern starts only; a track launch or a follow action is not recorded. The model it needs is a clip per track in each chain slot (up to 64 bytes a slot in the SECT chunk, a file version): not built |
| CL1, CL4-CL7 | As in [30 §4](30-clip-launch.md#4-open-items) |

## 7. Gate, take hold, touch copy and clear (CL10-CL12)

| What | Does |
|---|---|
| Gate (CL10) | In CLIP, a clip pad (track's select button held) held for 0.5 s or more is a gate: letting go sends the track back to the clip it played before, at the launch line. A tap is a plain launch. A gate released before its launch landed only drops the launch. `Cmd::ClipLaunch` with `a = -3` is the release; `Engine::clip_prev_` keeps the clip before the last change |
| Take hold (CL11) | While REC is armed on a track (`clip_follow_held`), its follow action does not fire and its countdown reads 0; the action runs when the take ends. A queued launch still lands |
| Touch (CL12) | The matrix's follow sheet (long press a cell) has COPY TO the next pattern slot (this track's clip, `Cmd::ClipCopy`) and CLEAR CLIP, which asks twice (`Cmd::ClipClear`) |

Tests: `test_engine_clips` (gate release, a dropped launch, back to the clip before; the action waits for the take),
`test_surface_clips` (the 0.5 s threshold). The sheet's new row is compiled only; no screen test runs in the cloud.
