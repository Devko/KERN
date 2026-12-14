# 40: The effects backlog as built: CPU budget, presets, phase 2 types, mastering and sidechain

Read after [25](25-effects.md) (the effects system) and [34](34-sounds-effects.md). 2026-12-14, one PR on
`KERN-dev`: BACKLOG FX4b, FX6, FX7, FX9, SN10 and SN11. Desktop tests only; no device run, no Force bench
(FX8 stays open, so every cost here is a class estimate [A90] [A128]). Paths are relative to `kern/`.

## 1. FX6: the CPU budget and the refusal toast

`core/fx_budget.hpp` adds the slots up from their declared cost classes (S 0.5 %, M 2 %, L 8 % of the block,
in tenths of a percent), over what runs: the inserts of the tracks that exist, the group inserts, the four
returns (a STOCK return A or C is S, STOCK B is L, the mixer's own hall) and the master slots. A bypassed slot
costs 0. The defaults sum to 9 %.

`Engine::fx_slot_command` (`engine/fx_engine.cpp`) applies every `Cmd::FxSet`, and if the edit **adds** cost
and passes 20 % or the pool of 4 heavy inserts it puts the slot back and shows "FX FULL: 18 % OF 20 %" or "FX
FULL: 4 HEAVY INSERTS (REVERB, LONG)". An edit that lowers cost is never refused, so a project already over (a
file from before) stays playable and can only be brought down. A TYPE turn goes on to the next type that
fits, so one refused reverb does not wall off the types after it. `EngineView.fx_cost_tenths` and
`fx_heavy_inserts` carry the figures.

## 2. FX9: thirteen more types

Registry order is the TYPE knob's order, by category (`machines/fx_slot.hpp`; keys never change, files store
keys). All are in `machines/fxphase2.cpp`, `kFxTypesMax` is 40, the pool is about 47.7 MiB (252 engines).

| Category | Type | Knobs (Q2-Q7) | Where | Cost |
|---|---|---|---|---|
| DELAY | DUB | TIME FDBK TONE DRIVE MOD SPRING: band-limited saturating loop, may self-oscillate | ins, ret | M |
| DELAY | REVERSE | TIME FDBK TONE WIDTH: the last TIME played backwards, two crossfaded heads | ins, ret | M |
| REVERB | ROOM | DECAY PRE TONE SIZE ER WIDTH: early reflections, damped combs | all | M, heavy |
| REVERB | SPRING | DECAY TONE TENSION DRIP WIDTH | all | M, heavy |
| REVERB | GATED | HOLD CLOSE THRESH SIZE TONE WIDTH | all | M, heavy |
| DRIVE | TAPE SAT | DRIVE TONE BUMP FLUTTER: head bump, asymmetric curve, head loss | ins, master | S |
| FILTER | COMB | NOTE FDBK TONE SPREAD: a tuned comb, negative feedback allowed | ins, ret | S |
| DYNAMICS | GATE | THRESH RELEASE PAT RATE DEPTH SMOOTH: a level gate, or 8 trance patterns on the tempo | ins | S |
| DYNAMICS | TRANSIENT | ATTACK SUSTAIN SPEED GAIN: +-6 dB per region, total clamped to -24..+15 dB | ins, master | S |
| SPECIAL | RING | FREQ SHAPE TONE DRIFT | ins, ret | S |
| SPECIAL | SHIFT | SHIFT FDBK TONE SPREAD: a frequency shifter (all-pass pair), about 50 dB sideband rejection | ins, ret | M |
| SPECIAL | STUTTER | RATE REPEATS GATE DECAY PITCH: captures a slice and repeats it | ins | M |
| SPECIAL | GRAIN | SIZE DENSITY PITCH SPREAD TIME FDBK | ins, ret | M |

"Heavy" types count against the pool of 4 of §1. MULTI (named in BACKLOG FX9) is FX13's MULTITAP of
[34](34-sounds-effects.md), already merged. `tests/test_machines_fx9.cpp` judges each engine on a signal (the
ring's sidebands, the shifter's partials, the comb's peaks, the gate's pattern, the transient's onset and tail,
reverse's order, the pitch of grain ...), and runs every new type on silence, noise and a track insert.

## 3. SN10 and SN11: mastering, sidechain and choke groups

The values the engine held as constants are the project's now (`core/mastering.hpp`).

- **MASTERING** (Project::mastering, 7 bytes in `MasterField` encoder units): PSH, CLP, MNO, and the drum bus's
  DRUM DRV, BOOM, GLUE, OTT. The defaults are the old constants, so an old project renders to the sample.
- **SIDECHAIN** (Project::sidechain): SOURCE (KICKS, as before: every ducking machine; or any one track), ATTACK
  (0.5 ms units), HOLD, RELEASE (5 ms units, or **a note value of the tempo with SYNC**: this is FX4b's "kick
  duck release in note values"), REV DUCK (how deep the reverb return ducks). One envelope as before
  (`machines/chain.hpp Duck`): each track's DUCK knob and COMP's SC read its curve.
- **CHOKE** (Project::choke_group[track], groups 1-4): a trig on a track cuts the other tracks of its group,
  with the 2-block fade of `Engine::cut`, so an open hat can be choked by a closed one on another track, or a
  bass by a lead. The hats' own GROUP stays.
- **File**: chunk `MSTR` (the two arrays) and `CHOK` ((track, group) pairs), each written only off the
  defaults; older readers skip them, so file v13 stays.
- **Panel**: MASTER's KNOBS cycle gets MASTERING and SIDECHAIN after GROUP INS 2 (`kRetBanks` 11); Q1-Q7 turn
  the bytes (`Cmd::MasteringSet`, param = bank, step = knob). MIXER's KNOBS cycle gets a **CHOKE** page after
  GROUP: a group per two detents, the pads bottom row none then 1-4 going up (`Cmd::ChokeSet`). On screen: the
  MASTER band and Q-Link cells name the bank; the MIXER screen still draws LEVEL for the two routing pages.

## 4. FX7: effect presets

`core/fx_presets.*`: 151 factory presets over the 37 non-OFF types (3-6 each, bytes picked from each knob's
text table: "SLAPBACK", "DOTTED DUB", "BIG PLATE", "CATHEDRAL", "80S SNARE", "8-BIT", "TRANCE A" ...). A preset
sets the six bytes and, on an insert, MIX; never the type, bypass or FEED. Row 8 of the type picker (hold Q1
on a slot bank): pad 1 BYPASS, **pads 2-7 the presets** of the current type (the one the bytes equal lit
full), pad 8 OFF. `Cmd::FxPreset` loads one; a toast names it; moving a knob after it is "modified"
(`EngineView.fx_preset_cur` is -1). One undo step with the type change before it inside a second (a browse).

**User presets** are specified and tested as pure functions: `fx_preset_write` / `fx_preset_parse`, the text

    KERN-FX 1
    type=dub
    name=MY DUB
    mix=64
    p0=57 ... p5=30

meant for `KERN-DATA/Presets/FX/<TYPE>/<name>.kfx`. **Built (FX7b, the first half, 2026-12-14, §4b):** the storage thread's
scan, save and delete of those files and the browser on the slot. **Built (FX7b, the second half, 2026-12-14):** track presets carry the track's two inserts
([13 §8](13-presets.md#8-inserts)): `INSERT n` lines in `.kpre`, a load that replaces both inserts in one undo
step and is held to the budget of §3 (an insert that would pass it keeps what the track had, toast `FX FULL`),
and an insert for every factory preset of every machine, from the factory effect presets above, none heavy.

### 4b. FX7b: user presets on the card (built)

- **Storage** (`engine/fx_user_store.*`, `Storage::fx_user_op`): the storage thread reads every type's folder
  into one `FxUserLibrary` (at most 16 presets a type, by name; a file that does not parse, or of an unknown
  type, is left out) and publishes the whole library through a seqlock (`Engine::fx_user_lib`), like the preset
  list; the audio thread keeps a copy (about 15 KB, allocated at start, copied only when a new version is
  there) and loads from it with no card access. A first scan is asked for by the first block; a save and a
  delete scan again. The requests ride the presets' rings (`to_presets` / `from_presets`).
- **Commands**: `Cmd::FxUser` (param = the slot, as `FxSet`'s `kFxTgt*`; step = `kFxUserSave`, `kFxUserDelete`,
  `kFxUserRescan`). SAVE writes the slot's type, MIX and six bytes; name "<TYPE> n" (n the first free), or the
  staged name of `Cmd::PresetName` (a = 1; b = 1 replaces a file of that name). DELETE moves the file to
  `<data>/Trash/Presets/FX/<key>/<name> <stamp>.kfx`; it never erases. A delete quotes the library's generation
  and index, so one made against an older list is refused ("List changed, try again"). Errors toast: exists,
  name not allowed, 16 of a type (delete one first), card error.
- **Load**: `Cmd::FxPreset` takes a **combined index**: the type's factory presets first, then the user's
  (a >= `fx_preset_n`); b is the library's generation for a user one. `EngineView` appends `fx_user_n[type]` and
  `fx_user_gen`; `fx_preset_cur` counts in the combined list (a user preset matches by its six bytes). Loading
  keeps the cost, so no budget check; an insert takes MIX, a return or master slot keeps LEVEL.
- **Panel** (Q1 held on a slot bank, `fx_panel.cpp`): row 8 pads 2-7 are the first six of the combined list,
  yours white; the **jog** and **- / +** step the whole list (past six pads); **SAVE** keeps the slot as a user
  preset; **DELETE + a white pad** moves it to the Trash (a factory pad ignores DELETE). New bindings
  `Act::FxSave`, `Act::FxStep` (cheat sheet regenerated).
- **Not built**: a preset's name on the OLED and a renaming sheet (the toast names it; rename = rename the file),
  the screen's list (`ui/app/fx_view.cpp` does not show presets yet), sharing a library through the card's
  `Presets/FX` for the other type families beyond what the 16-a-type cap allows.

## 5. FX4b: what is done

| Item | State |
|---|---|
| Kick duck release in note values | Done: SIDECHAIN SYNC / RELEASE (§3) |
| Undo of FX edits | Done: effect slot edits and presets, MASTERING and SIDECHAIN, choke groups: one `UndoKind::Fx` record, merged within a second, toast "Undo: effect". **Group bus** fader, mute and a track's group (`GroupSet`) are undoable too (`kUndoFxGroup`, `kUndoFxGroupOf`) |
| Step locks, scenes, macros, motion on slot parameters | **Done for a track's two inserts** (below). Returns, master slots and group inserts stay edit-only: they are not per-track |
| D4's saved value on slot banks | **Done** for the inserts: `RestoreParam` takes the address (SHIFT + touch) |

**The key space [A142].** `kTrackParams` (32) is the machine's Q-Link parameters and stays as it is: no key
changes, so old projects, old locks and the golden renders are bit-exact. An insert parameter gets an address
**past it** (`core/fx_addr.hpp`): `kFxAddrBase` (32) + slot x 7 + field, field 0-5 the type's P0-P5, 6 MIX, so
32-45 (`kFxAddrs` 14, `kAddrs` 46). The value is the byte / 127 as a float, so the 128 byte values round-trip
through a lock's byte exactly (tested). Everything that took a `param < kTrackParams` now takes `< kAddrs`:
`step_set_lock`, the lock arrays and masks (`uint64_t`), `Resolved`, macros (`macro_apply_track`), `Scene`,
`rec_motion_*`, `RestoreParam`, `NudgeLock`. A lock on a field the slot's type does not have is ignored; the
type change itself (the TYPE knob) is never locked or recorded.

- **Locks**: hold a step, turn the INSERT knob (Q2-Q8): `NudgeLock` with the address. The heard byte
  (`Engine::fx_heard_insert`) is the lock, then the scene's morph, a macro, the live motion; the slot handed to
  the mixer each block carries it. A stepped field (TIME's divisions, a mode) steps a detent a turn, through
  `fx_slot_turn` on a scratch slot. A jump of 24 counts or a stepped change dips the wet as FX14 does, so a lock
  changing between steps does not click. Q-Link restore (DELETE + touch) with a step held clears the lock.
- **Scenes**: `Scene` has `fx_mask`, `fx_type`, `fx_val` per track; the stored byte counts only while the slot
  still holds the type it was stored with (a changed type drops it); the crossfader morph interpolates knobs
  and switches a stepped field at the middle. File chunk `SCFX` (the type stored by key; older readers skip).
- **Macros**: learn takes the insert knob turned while learning; the sweep moves the byte; `learn_end` puts the
  slot back.
- **Motion**: REC + a turn on an insert knob records a lock a step (`rec_motion_fx_turn`), erase with DELETE;
  the view's `rec_motion_fx` bits show it.
- **Panel**: the INSERT knobs' OLED chip shows LOCK, the caret the stored value, and the D4 box the saved value.
- **Open**: the screen (`ui/app/*`) does not draw a lock or scene value on the insert knobs; a kit's per-track
  saved insert bytes are not stored (the live project's only, D4 reads the project as saved); a Q-Link turn of a
  held-step insert knob is checked on the host, not on the Force.

## 6. Versions

`kViewVersion` 60, `kLayoutVersion` 63 (FX4b / FX7b raise them: 68 / 72 on PR landing, below) (`fx_cost_tenths`, `fx_heavy_inserts`, `mg_knob`, `choke_of`,
`fx_preset_n`, `fx_preset_cur`; `Cmd::MasteringSet`, `ChokeSet`, `FxPreset` at the enum's tail). File
v13 unchanged. Tests: `test_engine_fxbudget`, `test_machines_fx9`, `test_engine_mastering`,
`test_engine_fxpresets`, `test_surface_fx` (banks, CHOKE page, preset pads); the golden renders are unchanged.

FX4b / FX7b (PR 86): `kViewVersion` 69, `kLayoutVersion` 73 (appended `fx_saved`, `rec_motion_fx`,
`rec_motion_fx_erase`, `fx_user_n`, `fx_user_gen`; `Cmd::FxUser` at the enum's tail; `kUndoFxGroup`). The
reviewer renumbered on landing (panel code gates `view.version >= 69` for the insert locks and the user presets).
File v15: chunk `SCFX` only when a scene holds insert bytes, locks above 31 load only where the reader knows
them. Tests: `test_engine_fxlocks` (353 checks), `test_engine_fxuser` (the card on a temp directory),
`test_surface_fx` (pads, jog, SAVE, DELETE), `test_surface_binding_dump`; the golden renders are unchanged.
