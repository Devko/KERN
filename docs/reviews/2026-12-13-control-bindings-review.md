# Control binding review, 2026-12-13

Every control binding KERN STEP has, checked against the code and against the interaction model
([08](../concept/08-interaction-model.md)), [ADR-0010](../concept/adr/0010-control-grammar.md) and the Force workflow
study ([10](../concept/10-force-workflow-study.md)). Base: GitHub `main` `5b82a9d`. Scope: the Force's buttons, SHIFT
and hold layers, pads per mode, Q-Links and their pages, jog, arrows, crossfader, the touchscreen's control events, and
both desktop key maps. Nothing ran on the Force; the desktop suite ran (86 test binaries, then 87 with the new dump
test, all passing; 100 after merging `main` and the parallel review below). The merge showed the sync check at work:
`main`'s 18 new bindings failed it until the sheet showed each one.

A second review ran the same morning: [key binding review](2026-12-13-key-binding-review.md) (B1-B13). Its fixes are
merged into this branch. Where the two overlap: its B2 is R1 below (the owner decided it), B3 is F3, B4 settles R2,
B5 is F2, B8 is part of F6, B10 is part of R3 (it keeps the fall-through, this review does not), B12 is R4. B1
(SHIFT + touch acts on the lift) and B6 (simulator hover) are only there; F1, F4, the cheat sheet and R5-R10 only here.

The owner asked for the review and for a cheat sheet that shows the Force's buttons with their functions. Both are here:

- **Cheat sheet**: [kern-cheatsheet.pdf](../cheatsheet/kern-cheatsheet.pdf), three A4 landscape pages (the panel; the
  pads mode by mode; Q-Link pages, the grammar, live moves and the simulator keys), also as SVG. KERN's own schematic
  of the panel, arranged like kern-vsurface's; no Akai artwork.
- **Full binding map**: [bindings.md](../cheatsheet/bindings.md), all 158 bindings grouped by control (after merging `main` with MUTATE / GEN, RESAMPLE, kits and sections), generated.

## 1. How the map stays in sync

The control map is one table, `kern/personalities/step/bindings.cpp` (08 §9). Three things now hang off it:

1. `tests/test_surface_binding_dump.cpp` writes the table as text to
   [docs/cheatsheet/bindings.txt](../cheatsheet/bindings.txt) (`--write`) and, as part of `make test`, fails when the
   table and the file differ.
2. `docs/tools/cheatsheet.py` reads that file. Every element of the sheet names the bindings it shows; the script fails
   when a binding is shown nowhere (one is left out on purpose: the screen-only step hold) or an element names a binding
   that no longer exists, and when a box's text does not fit. It then writes the SVGs, the PDF and `bindings.md`.
3. The simulator keys on page 3 are read from `kern/vsurface/panel.cpp`'s legend.

So a binding change fails `make test` until `test_surface_binding_dump --write` and `python3 docs/tools/cheatsheet.py`
have run, and the sheet cannot silently leave out the new binding. The short texts on the sheet are written by hand;
the check makes sure each binding has one, not that it is still right after the binding's meaning changes.

## 2. Fixed in this pass

Clear bugs and drift, fixed directly (commit `8e369d6` and the docs commit after it):

| # | What was wrong | Fix |
|---|---|---|
| F1 | **Hold TAP TEMPO + jog, then TAP again within 2 s, jumped the tempo to about 60 BPM.** Every TAP press is a tap for the engine; the second press timed against the first. `test_engine_perform` reproduced it (124 to 60.4 BPM) | A TAP press used for a jog or Q-Link tempo move tells the engine to forget the series on release (`Cmd::Tap` a = 1, also in the screen demo's engine, not refused while following MIDI clock). Test added |
| F2 | **MATRIX: SELECT + pad toggled the step**, against G7 (SELECT never toggles), unlike STEP SEQ | SELECT + MATRIX pad holds the step without toggling; a Q-Link then locks it. Test added |
| F3 | **Preset browser: LAUNCH switched to CLIP with the browser open**; the other mode buttons cancel it | LAUNCH cancels as well. Test added |
| F4 | **kern-ui's own keys (two windows) had another map than the panel window**: Tab KNOBS (panel: MENU), F2 NOTE (MATRIX), F3 MIXER (NOTE), F5 an XYFX button the Force has not got (a dead key), O the OLED mirror (STOP ALL) | The same keys as kern-vsurface: Space, Backspace, R, Shift, Tab, K, E, F1-F8; F9 = OLED mirror. `ui/DESIGN.md`, `kern/DESKTOP.md` §8 |
| F5 | Labels: the arrows' label hid UP / DOWN = octave and SHIFT + UP / DOWN = root; NOTE said "hold + Q-Link 1-3: scale" (the note page has 8); the note page label lacked LAYOUT; ChainToggle's comment said SHIFT + NAVIGATE (that is XYFX) | Labels corrected (they feed the SHIFT overlay and the sheet) |
| F6 | 08 §4 described functions KERN STEP does not have: SHIFT + MUTE / SOLO (solo as cue), SHIFT + MIXER (per-voice mixer), the assign row's SHIFT labels, ASSIGN A / B as crossfader sides, SHIFT + LAUNCH as settings, the jog as focus and fine control, the arrows' per-mode axes | 08 §4 now says what KERN STEP does for each, and what is not built |

## 3. The map in short

The full map is [bindings.md](../cheatsheet/bindings.md); the sheet draws it. What it adds up to:

- **Global** (every mode): transport, TAP, UNDO, STOP ALL, SHIFT, DELETE, COPY, SELECT, EDIT, KNOBS, MENU, LOAD, SAVE,
  MASTER, MIXER, the assign functions, both track rows, arrows, jog, ARP, crossfader, - / +. The 08 §9 check passes:
  every performance action has a panel binding, no conflicts, no global overridden.
- **Mode buttons**: tap latches, hold peeks (G2, G3); SHIFT + STEP SEQ, NOTE, ARP, TAP TEMPO, REC, CLIP open settings
  pages; SHIFT + NAVIGATE is XYFX [A61]; SHIFT + KNOBS learns a PERFORM macro.
- **Launch column**: LAUNCH 1-2 step pages (NOTE: note repeat and its rate; NAVIGATE: LAUNCH 1 chain on / off),
  LAUNCH 3 fill, 4-5 scenes A / B, 6-8 beat repeat. ASSIGN A / B duplicate LAUNCH 4 / 5 [A62].
- **Pads**: ten layouts (STEP SEQ, MATRIX, NOTE keys, NOTE drums, CLIP, NAVIGATE, XYFX, MASTER, MIXER, MENU), page 2 of
  the sheet.
- **Holds** checked in this order: DELETE, COPY, SELECT, EDIT, KNOBS, LAUNCH 1 / 2, a scene, TAP, NOTE, ARP, a pattern,
  the drum layout, steps, a track, a beat repeat, the browser, SHIFT, plain. A held modifier with no binding of its own
  falls through to the next (finding R3).
- **Touchscreen**: sends panel events for Q-Links, PLAY, KNOBS, the mode buttons, arrows, track select and a held step
  (`Control::ScreenStep`), so the screen goes through the same table (`ui/app/routing.hpp`).

## 4. Findings for the owner, ranked

Binding changes are the owner's muscle memory, so none is made without the owner. R1 is decided and built, R2 is
settled by the other review's B4, R3 is decided and built.

| # | Finding | Why it matters live | Recommendation |
|---|---|---|---|
| R1 | **SHIFT + ASSIGN A / B clears the scene at once**, while SHIFT + LAUNCH 4 / 5, the same two scenes on the buttons beside them, recalls the scene at once. SHIFT means opposite things on two buttons that otherwise do the same | Reaching for "scene A now" on ASSIGN A wipes scene A in the middle of a set (undoable, but an undo during a set). On the Force, SHIFT + ASSIGN clears a crossfader side, which only unassigns tracks and destroys nothing [V:S14 p.16]; in KERN STEP a side is a captured scene | **Decided** (the owner, 2026-12-13; B2): SHIFT + ASSIGN A / B = recall now, as SHIFT + LAUNCH 4 / 5. Clearing stays on DELETE + ASSIGN (G5). The written reason ADR-0010 rule 2 asks for: KERN's "side" holds stored work, the Force's does not |
| R2 | **SHIFT + UP / DOWN moves the keys' root** in every mode but MATRIX, CLIP and NAVIGATE. Everywhere else, and on the Force (SHIFT + cursors = eight steps [V:S14 p.9]), SHIFT + arrow means "further in that direction" | A player reaching for the first or last bank by habit transposes the keys by a semitone with no other sign than the OLED. The root is already on the note page (Q2, hold NOTE) | **Settled by B4**: octave and root now move only where keys are on the pads (STEP SEQ, NOTE's keys layout), so they never change unseen. SHIFT + UP / DOWN = root there is kept; the root also stays on the note page |
| R3 | **A held modifier with no binding of its own falls through to the plain action.** DELETE + an assign row button flips the mute; DELETE + a kill, loop or effect pad (CLIP, MASTER) fires it; COPY + a scene button recalls the scene; DELETE + an XY pad moves XY | G5 says DELETE + target clears; firing the target instead is the opposite of what the hand asked for. A slip on the assign row mutes a track on stage | **Decided and built** (the owner, 2026-12-13: "delete or copy should delete or copy"). With DELETE or COPY held, a control without a DELETE or COPY binding does nothing (the screen's DELETE / COPY overlay already lists what can be cleared or copied). SHIFT keeps falling through, as G4 implies. B10 keeps the fall-through for the pads as harmless; the assign row slip is the case that matters |
| R4 | Hold TAP + Q-Links: only Q1 sets the tempo; Q2-Q8 do nothing. The tempo page (SHIFT + TAP) has TEMPO on Q5 | Two places for one knob | Low (B12 keeps it). Leave until the screen's hold-TAP view is drawn; then make the held page the tempo page (TEMPO on Q5 both ways) |
| R5 | Arrow axes differ by mode: the pattern bank is UP / DOWN in CLIP and LEFT / RIGHT in NAVIGATE (the same bank); the track bank is LEFT / RIGHT except in MATRIX (UP / DOWN). Each follows its pads' geometry (CLIP's letters are columns, but LEFT / RIGHT stays the track bank so the assign row can mute tracks 9-16 while in CLIP) | Some relearning between CLIP and NAVIGATE | Keep; now written in 08 §4 and on the sheet. The arrow LEDs already point to the playing pattern's bank |
| R6 | The jog only selects tracks (and scrolls the menu and the browser); JOG PUSH does nothing outside MENU and the browser. The Force's jog edits what the screen has in focus | Force users will turn it expecting to edit the touched value | Backlog idea (UI19): jog edits the last touched on-screen value, push = enter. Not a binding change today |
| R7 | SHIFT + MUTE / SOLO (solo as cue, 10 §2.4) is in 08 §4 and the workflow study but not built | A cue before unmuting is a live tool | Already in UI9; needs a cue output (LD1 routes the click to outs 3/4; the same path could carry a cue) |
| R8 | The assign row's REC ARM only picks the record target (no armed state); CLIP STOP toggles (a second press restarts the track), where the Force's only stops | Small; the LEDs show it | Keep for the MVP |
| R9 | LAUNCH 1-2 do nothing in CLIP, MIXER, MASTER, XYFX and MENU. On the Force the launch column launches scenes in the clip matrix | A free pair of buttons in the live mode | Later: in CLIP, LAUNCH 1-2 could be the pattern bank (now UP / DOWN), freeing the arrows to mean what they mean elsewhere |
| R10 | Desktop: with pad keys on (\`), the letter rows are pads, so REC, UNDO, DELETE, COPY, SELECT, EDIT, TAP and KNOBS have no key | Recording a beat from the keyboard needs the mouse for REC | Simulator idea (PL21): keep REC, UNDO and DELETE on keys outside the pad rows in both modes |

**Force muscle memory, kept.** STOP twice, SHIFT + UNDO, SHIFT + REC, SHIFT + TAP TEMPO, SHIFT + CLIP, SHIFT + KNOBS,
SHIFT + a pad-mode button, hold a mode button to peek, SHIFT + track select = launch quantize, EDIT + track select,
STOP ALL. **Changed, with written reasons in 08 §4**: arrows move whole banks; ASSIGN A / B are scenes in STEP;
the launch column is pages, fill, scenes and repeats in STEP. **Different and not yet written down**: hold NOTE shows
the note page (the Force: the layout chooser, or on drum tracks the note repeat rate [V:S14 p.10]); the jog (R6).

## 5. Desktop key maps

One-window mode (kern-vsurface owns the keyboard) and DESKTOP.md §5 agree; the legend on page 3 of the sheet is read
from the same table. Two-window mode used another map in kern-ui's window (F4) and now uses the same keys. Pad keys:
R10.

## 6. Owner decisions

R1 is decided (SHIFT + ASSIGN recalls now) and R2 settled by B4. R3, asked on a card, is decided: DELETE or COPY + a
pad, launch button, track button, assign function, ASSIGN A / B or - / + with no such binding does nothing
(`bindings.cpp` lookup). COPY + a pattern in NAVIGATE kept its append as a binding of its own. Test:
`test_surface_gestures` test_binding_review. R4-R10 are recorded in the backlog ([BACKLOG](../BACKLOG.md)
UI18-UI19, PL21).
