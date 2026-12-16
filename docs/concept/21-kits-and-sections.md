# 21: Kits per pattern bank and song sections

Read after [11](11-live-set-flow.md) (the live set) and the live performance review's LP8 and LD4
([review](../reviews/2026-12-12-live-performance-review.md)). The review found that one project held little
of a set: 16 short patterns and one set of sounds, so a second song with other sounds meant another project
and a cut at the swap (LP8). SQ3 and SQ4 (64 steps, 128 patterns, track speed) answered the first half. This
document is the second half: one project holds several songs, each with its own sounds (kits, BACKLOG SQ10),
and the chain carries the song's structure (sections, BACKLOG SQ7, STRATA's song mode). The owner said to
start both on 2026-12-13 ("Start all the other features"). Built and host-tested the same day; nothing here
has run on the Force. Paths without a folder are relative to `kern/`.

## 1. Kits

**What a kit is.** The sound of every track: machine, the 32 parameters, the preset's voice bytes and name,
the ARP settings, the track's swing share, the SAMPLER / LOOP / GRAIN zones, the track's name and colour.
Mute and solo are not in a kit: they belong to the track's place in the mixer and stay put across a swap.
Scenes, macros, the master and the tempo are the project's, not a kit's (a section sets them, §2).

**Banks and kits.** A project has 16 kits (`kKits`, `ipc/commands.hpp`). Each of the 16 pattern banks A..P
(8 patterns each, `kPatternsPerBank`) plays one of them (`Project::bank_kit`). A new project, and every file
written before kits existed, plays kit 1 on every bank: nothing changes until a bank is given another kit.
Banks may share a kit (a song spread over banks C and D).

**The swap.** `Project::tracks` is always the kit heard (`kit_live`); the other kits wait in `Project::kits`
(`core/song.hpp`). When a pattern starts whose bank plays another kit, at the same line where the pattern
switches (launch quantization, the chain, a queue, SHIFT for now), the tracks' sounds are exchanged
(`kit_switch`, then `Engine::kit_sync` in `engine/song.cpp`):

- A track whose machine changes goes through `apply_machine`, as a machine pick does: its old voices are cut
  with the machine's short fade and the new machine starts on the line.
- A track that keeps its machine keeps its voices; they take the new parameters from the next block.
- The send FX, the master, the looper and the click run on: the old song's delay and reverb ring into the new
  one, as the review asked ("tails across every change", LP8). This is the case for a set inside one project;
  a project change keeps its 20 ms fade (LV29).
- A trig the new pattern pulls early (negative micro-timing on its first step) plays on the line instead,
  with the new kit, rather than early with the old kit's sound (`fire_step`).
- The swap copies `track_count` tracks twice (384 bytes each: 48 KiB for 64 tracks), no allocation
  (`test_engine_kits`). A Project grew from 1.98 MB to 2.38 MB (16 kits of 64 tracks, 24 KiB each).

**Editing.** Every edit lands in the kit heard and stays with it: knobs, machine picks, presets, samples. To
edit bank C's sound, play a pattern of bank C. Undo reaches a kit that is no longer heard: each undo record
carries the kit it was written in (`UndoRec::kit`) and goes back into that kit, heard or not. SHIFT + touch
(saved values, D4) uses the kit's values as saved; a kit made after the last save returns to the defaults.

**Giving a bank its kit.** `Cmd::KitSet`. On the panel: hold a pattern pad (CLIP or NAVIGATE) and turn
Q-Link 1, one kit per two detents. Turning onto a kit no bank plays yet makes it a copy of the kit the bank
played, so a new song starts from the old one's sound and changes from there. The toast says which: "Bank C:
kit 3 (new, a copy of kit 1)", "Bank D: kit 3 (shared with 1 bank)". One turn is one undo step; the playing
bank's new kit is heard at once. A kit that no bank plays any more is not kept: it is not saved, and turning
onto it again starts a fresh copy (UNDO right after brings it back as it was).

## 2. Song sections

**What a section is.** Each chain slot carries one (`Project::section`, `Section` in `ipc/commands.hpp`):

| Field | Range | When the chain starts the slot |
|---|---|---|
| REPEAT | 1-16 | the slot's pattern plays this many times before the chain moves on |
| SCN A, SCN B | KEEP, scenes 1-8 | the stored scene at the crossfader's A or B end (as SCENE PICK, a scene at the other end swaps over) |
| MORPH | KEEP, 0-100 % | the crossfader jumps there (RAMP: glides there over the slot, §5); the physical fader picks up (D3) |
| ENERGY | KEEP, -64..+64 | ENERGY (RAMP: glides there over the slot) |
| TEMPO | KEEP, 30-300 BPM | the tempo, on the line (ignored while a MIDI clock is followed) |
| TRANSP | KEEP, -12..+12 | TRANSPOSE |
| MUTES | KEEP, set | the tracks muted when it was set are muted, every other track unmuted; a track whose mute the hand holds (§5) keeps it, a quantized one too |
| RAMP | OFF, ON | MORPH and ENERGY glide from where the slot finds them to their values over the slot's length (pattern × REPEAT) instead of landing on its first step (§5) |

A field at KEEP leaves that state as the performer left it, so a slot never edited is a plain chain slot and
every older chain plays as before. The kit comes with the slot's pattern (§1): a section in bank D plays
bank D's kit. Scenes, ENERGY, TRANSPOSE and mutes are performance state; a section sets them as the
performer would, and the performer can move them again inside the section; a field the performer moves
while the chain plays is the performer's from then on (§5).

**When it lands.** When the chain starts the slot: at the end of the previous slot's last repeat, on a chain
jump (at the pattern's end; SHIFT: now), on PLAY from the top with the chain on (slot 1), and when a project
change lands with its chain on (`Engine::section_enter`). A repeat of the same slot sets nothing again.
Changing the playing slot's REPEAT counts the plays already made (`test_engine_sections`).

**Editing.** `Cmd::SectionSet`, `SectionCapture`, `SectionClear`, each undoable (knob turns within a second
are one step); a chain edit (append, delete, clear) carries the sections with the slots. On the panel,
NAVIGATE:

- **Hold a chain slot** (rows 1-4) and turn a Q-Link: Q1 REPEAT, Q2 SCN A, Q3 SCN B, Q4 MORPH, Q5 ENERGY,
  Q6 TEMPO, Q7 TRANSP, Q8 MUTES; SHIFT + Q4 or Q5 turns RAMP on (right) or off (left), and the MORPH and
  ENERGY OLEDs show a RAMP chip. MORPH and TEMPO move one value a detent, the others one per two. A field at
  KEEP turned right starts at the value now (the tempo playing, the crossfader where it is, the mutes as they
  are); turned fully left it is KEEP again. The toast names the field and value.
- **Tap a slot**: the chain jumps to it at the pattern's end. Since a slot can now be held to edit it, the
  tap fires on release, and only when no Q-Link was turned while it was held. SHIFT + slot still jumps now,
  on the press.
- **EDIT + slot**: the section takes the whole state now (both scenes, crossfader, ENERGY, TRANSPOSE, tempo,
  mutes); REPEAT stays. Build the moment by playing, then store it.

## 3. File, view and limits

**Project file version 9** (`core/projfile.hpp`): `SECT` (the slots that are not plain), `KITS` (the live kit
and the bank map) and `KTRK` (a track of a stored kit: a chunk a track, the live kit stays in `TRCK` and its
companions). All three are written only when used, so a project without kits or sections writes what
version 8 wrote apart from the version number. A version-8 reader skips them and opens the live kit on every
bank with plain chain slots. MKEY lists the stored kits' machines too; a stored kit's sample zones keep their
files through the sample collection (`project_sample_used`).

**For the screens** (EngineView v34, layout 34): `kit_live`, `bank_kit[16]`, `kits_used`, `section[64]` and
`chain_rep_left`; SurfaceView `held_slot` (the slot whose section the Q-Links edit). KS3 draws them
(`personalities/step/song_view.hpp`, read by the OLEDs and the screen): the header's kit chip, amber
while the next pattern brings another kit; CHAIN's blocks with their sections (×n, the fields set,
PLAY n OF m), its SECTION and KIT cells; the strip and the OLEDs show a held slot's eight fields, Q1's
OLED a held pattern's kit; the pattern sheet's kit row sets a letter's kit by touch.

**Limits.** Scenes and macros name tracks and parameters, not kits: a scene captured on one kit morphs the
same parameter numbers of another kit's machines (a section can pick other scenes per song). A section's
tempo jumps on the line; a glide like TEMPO GLIDE's is not built. Kits have numbers, not names. A kit cannot
yet be taken from another project (SN13's kit library). Track launch (SQ7's other part) is not built; ARR REC
is (§5).

## 4. Work

| # | Work | Status |
|---|---|---|
| KS1 | Kits: model, swap at the line, undo into stored kits, saved values per kit, file, KitSet on hold pattern + Q1 | **Done** 2026-12-13, host-tested (`test_engine_kits`, `test_surface_song`) |
| KS2 | Sections: REPEAT and the state a slot sets, capture, undo, file, hold slot + Q-Links, EDIT + slot | **Done** 2026-12-13, host-tested (`test_engine_sections`, `test_surface_song`) |
| KS3 | Screens: the kit on the pattern sheet and the header, the sections on CHAIN, the held slot's fields on the OLEDs | **Done** 2026-12-13, host-tested (`test_surface_song_view`, `test_surface_oled_pages`, `test_ui_hints`; [kern/ui/DESIGN.md "Kits and song sections"](../../kern/ui/DESIGN.md)); not seen on the Force |
| KS4 | On the Force: a set of two songs in one project, kits swapping at the line, listening for clicks at machine changes | **Owner** (LV25's card) |
| KS5 | A section's tempo as a glide over its last bar; kit names; kits from another project (SN13) | **Idea** |
| KS6 | The hand wins (workflow review WM3): held fields, BACK TO SONG, RAMP; HOLD and NEXT in CLIP (WM4); ARR REC (WM5) | **Done** 2026-12-13, host-tested (`test_engine_song_live`); not played on the Force |
| KS7 | CHAIN and PERFORM: show the fields the hand holds and when BACK TO SONG returns them | **Implemented**, host-tested. Verify touch and the panel shortcut on the Force. |
| KS8 | ARR REC: a pattern launched inside a cycle shortens that slot's last play; the take keeps it whole (the chain plays whole cycles). Moves between two pattern starts land on the next start; recording them inside a slot is LV34's lanes | **Idea** |

## 4a. Editing the chain on the pads (SQ18)

The owner, 2026-12-15 (v0.06): "how do I add a clip to the chain? ... how do I change one? select the chain place plus
the pattern does not work". Until then COPY or NAVIGATE held + a pattern only appended, an empty slot could not be
pressed, and nothing replaced or inserted. Now, on NAVIGATE:

| Gesture | Result |
| --- | --- |
| hold a filled slot, tap a pattern | the slot plays that pattern (its section stays); more taps replace again |
| hold a filled slot + COPY, tap a pattern | the pattern goes in before the slot; the next one goes in before the same slot, after it |
| hold an empty slot, tap patterns | each goes onto the end of the chain, one after the other (any empty slot is "the end") |
| NAVIGATE or COPY held, tap a pattern (no slot held) | appended, as before |
| DELETE + slot | remove, as before |

One `Cmd::ChainSet` per tap (a = slot, b = pattern; param 1 inserts; a slot at or past the end appends), so one undo step
per tap, sections and song-automation points moving up with the slots they belong to (`auto_slot_inserted`). A slot
let go after a pattern tap does not jump. Past slot 32 the pads turn to slots 33-64 by themselves, so the slot just
filled is on them; UP / DOWN turn the pages by hand. Lights: the held slot white-ish, the first empty slot faintly lit
(pulsing white while a pattern would land there), the patterns brighter while a slot is held. Screen (CHAIN): the
held slot in crop marks (as for sections), the end slot's "+ PRESS A PATTERN" while an empty slot is held, the title
row's SLOT n HELD prompt, the hint row and the strip band say what the next pad does, and the pad window's tab names the other page
("DOWN: 33-64" / "UP: 1-32"). Tests: `test_surface_gestures` test_chain_slot_edit, `test_engine_sections`
test_chain_set_and_insert. Not tried on the Force.

## 5. Performing a song

The workflow review of 2026-12-13 (WM3-WM5) found the song overruling the performer: a section's MUTES undid
a mute played in the slot before, a section with MORPH snapped the crossfader under the hand, holding a
breakdown or skipping to the drop needed NAVIGATE, and the song could only be written cell by cell. What
KERN does since (`engine/song.cpp`, `Cmd::Song`):

**The hand wins.** A field the performer moves while the chain plays is the hand's from then on: a mute
(also one waiting for its line), a scene pick, the crossfader or a scene recall (MORPH), ENERGY,
TRANSPOSE, the tempo. Later sections leave it as the hand left it; a ramp on it stops where the hand took
over. A move made with the transport stopped or the chain off is set-up, not performance, and is not held.
The hand gives fields back:

- **BACK TO SONG** (CLIP, DELETE + LAUNCH 1): at the launch line every field goes back to the song; the
  playing slot's section applies again (a ramp glides over what is left of the slot); HOLD ends. Again while
  it waits: cancelled. LAUNCH 1 alternates on the eighths while it waits.
- **PERFORM and CHAIN** show the fields, mute count, automation count and HOLD under HAND. PERFORM also
  marks each held mute on its track. Tap BACK TO SONG to return at the shown position, or immediately
  while stopped or on the NONE or 1/16 grid. The preview shows the section's settings when the slot is
  known. If a launch can change it first, the active section at the return line applies. Tap CANCEL RETURN
  to keep the current overrides while the return is waiting.
- **RESET PERFORM** gives back ENERGY and TRANSPOSE (it sets both to rest, the next section sets them).
- **PLAY from the top** gives back everything: the song as written. A project change too.

**RAMP.** A section with RAMP on glides MORPH and ENERGY from the state it finds to its own over the slot's
length (its pattern × REPEAT), one value per sixteenth, instead of landing on the first step: a build rises
over its 8 bars. HOLD does not stretch it; it ends at its value. The physical crossfader picks up a ramping
morph as after a snap (D3). File: `SRMP` under version 11 (older readers skip it; the fields land).

**HOLD and NEXT** (CLIP, chain on; the chain off, both do nothing and their LEDs are off):

| Control | Does |
|---|---|
| LAUNCH 1 | HOLD: the playing slot plays again until LAUNCH 1 again; its REPEAT is not counted, its section not set again; the chain then goes on from there (lit while held). NOW / NEXT on CHAIN reads HOLD |
| LAUNCH 2 | NEXT: the chain's next slot at the launch line, or the pattern's end if that comes first; again while it waits: cancelled (alternates on the eighths); SHIFT: now. A landing ends HOLD |

CLIP keeps its kills, loops and effects on the pads while the song is steered; NAVIGATE's slot jumps are
unchanged (they keep to the pattern's end).

**ARR REC** (CLIP, SHIFT + LAUNCH 1; again or STOP: done). Armed, the next pattern start begins the take
(PLAY, or the next cycle while playing); LAUNCH 1 flashes. The chain is put aside (turned off and emptied,
kept for UNDO) and written by playing:

- every pattern start adds a slot with the state at that start as its section (scenes at A and B, MORPH,
  ENERGY, TRANSPOSE, tempo, mutes), or counts one more REPEAT of the last slot when the pattern and that
  state are the same; a 17th play starts a slot that sets nothing;
- a move made between two pattern starts lands on the next start;
- STOP, ARR REC again, turning the chain on, or a full chain (64 slots) ends the take: a field no slot
  changed goes back to KEEP (the song sets only what the take moved), the chain is on, and UNDO takes the
  whole take back (the chain before it returns).

Played back with the hand-wins rules, the written song can still be bent live: rehearsing it is writing it.

**For the screens** (EngineView v39, layout 40): `hand_set` (kSec* the hand holds; kSecMutes for any mute),
`hand_mutes`, `song_flags` (kSongFlagHold, Next, Back, Armed, Taking, Ramp), `arr_slots`; `Section::ramp`.
