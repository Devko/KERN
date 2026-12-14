# 30: Clips and follow actions

Read after [08](08-interaction-model.md) and [21](21-kits-and-sections.md). On 2026-12-14 the owner asked for "clip
launching with follow actions" after the Force gap list ([BACKLOG](../BACKLOG.md) LV37, WM17; the Force has launch rows with
follow actions since 3.5 [V:S29]). Paths without a folder are relative to `kern/`. Not played on the Force yet.

## 1. What it does

A **clip** is one track's slot in one pattern: the 128 patterns are the rows of a launch matrix, the tracks its columns.
Until now only a whole row could be launched (a pattern queue, the chain, SWITCH). Now one track can leave the row and
play another pattern's clip while the rest play on, and a clip can send its track on by itself.

| Gesture | Does |
|---|---|
| CLIP, hold a track's select button + a pattern pad (columns 1-2) | That track plays that pattern's clip from its first step at the launch line (the project's launch quantization, default 1 bar). SHIFT: now. The pattern itself, the other tracks, the chain and the sections are untouched |
| The same pad again while the launch waits | Cancels it |
| The pad held 0.5 s or more | A gate: letting go sends the track back to the clip it played before, at the line ([47 §7](47-clip-personality.md#7-gate-take-hold-touch-copy-and-clear-cl10-cl12)) |
| A launch made while stopped | Waits for the first line of play, even with SHIFT. STOP puts every track back on its row |
| A pad whose clip has no steps | Silence on that track: the way to stop one track and keep the rest |
| A pattern launch (a pad tap, the chain, a section jump, SWITCH) | Every track goes back to its row. Tapping the playing pattern's pad while a track is off its row queues the pattern (it brings them home) instead of cancelling a queue |
| Hold a pattern pad (CLIP or NAVIGATE; SELECT + pad holds it without queueing in CLIP) + Q-Link 2 FOLLOW | The selected track's clip in that pattern: OFF, NEXT, PREV, RANDOM, FIRST, STOP; two detents a value |
| The same + Q-Link 3 AFTER | After 1, 2, 4, 8, 16 or 32 bars (4 on a clip's first action). Means nothing while the action is OFF |

While a track's select button is held in CLIP the pads are that track's clips: the one it plays is the brightest (the
pattern's own while it is on its row), a queued one pulses, clips with steps show in their colour (lighter with a follow
action), the rest are nearly dark. The OLEDs of Q-Links 2 and 3 show FOLLOW and AFTER for a held pattern, tagged with
the pattern and the track (`A3 T2`). Toasts name each change. **Edits and REC address the clip a track plays** (CL2, [47 §2](47-clip-personality.md#2-edits-and-rec-address-the-clip-a-track-plays-cl2)): a track on another row's clip is edited and recorded in that clip, and the screen's pattern chip reads `CLIP B3`. COPY and DELETE with a track's select button held act on that track's clip ([47 §4](47-clip-personality.md#4-copy-and-clear-one-clip-cl9)). CLIP STOP on the assign row is unchanged (silent until the
pattern's end); a launch of any clip ends it.

## 2. Follow actions

The action lives on the clip, so every pattern's clip of a track has its own, and a clip followed to another starts
that clip's action in turn. A chain of NEXT clips is an arrangement for one track, in the clips' own bar counts.

- **When.** N bars after the clip began: from the line a launch (or an earlier follow action) started it, or from the
  pattern's start while the clip plays on its own row. Bars are 16 sixteenths. A clip shorter than N bars loops until
  then. The action fires on that line; no launch quantization applies, and it does not wait for the pattern's end.
- **Where to.** Among the track's clips that hold steps in the same 16-pattern bank (the pad columns' A-B, C-D ...) and
  play the same kit (one kit is live at a time, [21 §1](21-kits-and-sections.md)). NEXT and PREV wrap inside that list,
  FIRST is its first, RANDOM any but the clip it leaves. A clip with nowhere else to go plays again. STOP silences the
  track until a clip or a pattern launches.
- **A pattern change ends it.** A queue, the chain, a section jump or a project change starts every track's clip of the
  new row from scratch: the counts begin again. A chain slot with REPEAT does so on each repeat.
- **Edits.** Q-Link 2 and 3 are undoable (one step a gesture). COPY of a pattern brings its clips' actions, CLEAR of a pattern
  clears them, both in the same undo step as the steps.

Not a launch: nothing on the pattern, the chain or the sections changes, so section states (MORPH, ENERGY, mutes) and
the scene crossfader are as they were.

## 3. How it is built

| Part | Where |
|---|---|
| The action and its bars | `TrackSlot::follow` (`core/project.hpp`, the byte that was padding): bits 0-2 the action, 3-5 an index into `kFollowBars`. Zero is OFF. Helpers and the choice of the next clip (`follow_pick`): `core/follow.hpp` |
| Per-track state | `Engine::clip_ref_` (0 the pattern's own, else pattern + 1, `kClipRefStopped`), `clip_qref_` (queued), `clip_t0_` (the cycle step the clip began on); runtime only, not saved (`engine/clips.cpp`) |
| Playing | `fire_step` reads the track's slot from its clip and counts the clip's steps from `clip_t0_`; `clips_step()` lands queued launches and fires follow actions on each step's line before the tracks play. A trig the next line would have pulled early (negative micro-timing) is not pulled when the clip changes there |
| Commands | `Cmd::ClipLaunch` (track, a = pattern or -1 stop, b bit 0 = now; not saved, not undone), `Cmd::FollowSet` (track, a = pattern, param 0 action / 1 bars, step 1 = a turn; an edit, `UndoKind::Follow`) |
| View | `EngineView` v48: `clip_pat`, `clip_queued`, `clip_bars_left` per track; `clip_follow`, `clip_used` for the selected track |
| File | `FOLW` chunk, one per pattern that has actions (u8 pattern, u8 n, n x (u8 track, u8 byte)), under file version 12; an older reader skips it and the clips play on |
| Panel | `Act::ClipLaunch` (`Mod::HoldTrack` + a pad in CLIP), `Act::FollowTurn` (`Mod::HoldPattern` + Q-Link 2 / 3), the pad lights in `feedback.cpp`, `follow_card` in `oled_pages.cpp` |

Tests: `test_engine_clips` (the trigs each track sounds bar by bar for launch, queue, cancel, now, pattern launch, NEXT chain, N bars
and countdown, STOP, RANDOM, another kit refused, undo, copy and clear, file round trip, nothing allocates), `test_surface_clips`,
`test_surface_oled_pages`, the binding coverage and the cheat sheet.

## 4. Open items

| Id | Item |
|---|---|
| CL1 | Run it on the Force and play with it: the launch gesture (a held track button + a pad), the lights, AFTER's range |
| CL2 | The step editor and REC addressed the pattern shown, not the clip a track plays off its row | Done 2026-12-14 ([47 §2](47-clip-personality.md#2-edits-and-rec-address-the-clip-a-track-plays-cl2)); MUTATE / GEN stay on the playing row (CL8), CAPTURE and motion are the pattern's |
| CL3 | The touchscreen: a CLIP matrix (tracks x patterns) with the clip states and the follow actions, tap to launch (`Cmd::ClipLaunch` is the only command it needs; `a = -1` stops a track), a follow-action sheet | Done 2026-12-14 on stills ([45 §2](45-touch-screens.md#2-the-clip-matrix-cl3)); not tried on the Force touch |
| CL4 | More actions: ANOTHER (a chosen clip), a chance between two actions, a follow action on a section ("after N bars play the next / a random slot") |
| CL5 | Clips across kits: a launch into a bank with another kit is refused now (one kit sounds at a time) |
| CL6 | Launching clips from a held SCENE row of the matrix (one pad = every track's clip of a row is a pattern launch today) |
| CL7 | MIDI clock in: clips count bars from the steps of the incoming clock, as the pattern does; not tried |
