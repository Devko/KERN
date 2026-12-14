# 50: GEN SONG: a generated song into free patterns (PS3)

Read after [20](20-mutate-gen.md) (MUTATE and GEN, the candidate and its KEEP / REVERT), [21](21-kits-and-sections.md)
(patterns, sections) and [03 §5](03-personalities.md#5-kern-gen) (the concept this builds from). On 2026-12-14 the owner
dropped the personalities as modes: one KERN, no personality switch; the song
generator stayed, as a feature of STEP ("keep and integrate", the owner). GEN SONG writes a whole song, up to seven
sections of six parts, into free patterns of the project and, on request, into the chain. Code paths are relative to
`kern/`.

## 1. What it is

A generated arrangement from a handful of macro dials, heard at once and kept or dropped as MUTATE and GEN are
(20 §2): one panel on MASTER, one candidate, KEEP on the jog push, REVERT on UNDO. It is not a mode and it takes no
tracks of its own: a part plays on the project's tracks of the right role (a kick on the kick track, the bass on the
bass track), so the sounds are the ones the player already made.

| | |
|---|---|
| Open | MASTER pad 58 (row 8, column 2; the visualizer is pad 57). Any mode button leaves it |
| Parts (columns 1-6) | KICK, BASS, HAT, CHORD, ARP, LEAD |
| Sections (rows 1-7) | INTRO, BUILD, GROOVE, DROP, BREAK, OUTRO by an arc that depends on how many sections (SECTIONS 1-7) |
| A section | One pattern of 16, 32 or 64 steps (BARS 1, 2, 4), written into the block `TARGET` .. + SECTIONS - 1 |
| Key | The project's (WM1): KEY and SCALE on bank 2 are the project's own key |

## 2. Controls

| Control | Effect |
|---|---|
| Pad, rows 1-7, columns 1-6 | Before the first generation: generate. After: put the part in or out of that section (lit = it plays there) |
| Pad, rows 1-7, column 7 / 8 | Queue the section's pattern at the launch line / switch to it now |
| Pad, row 8, columns 1-6 | Draw that part again (its own counter; the rest stays). SHIFT + tap: lock the part (a new generation keeps it; shown white). SELECT + tap: the selected track plays it. DELETE + tap: back to the automatic track |
| Pad, row 8, column 7 / 8 | PREVIOUS generation (the engine keeps eight) / GENERATE (a new master seed) |
| LAUNCH 1-7 / 8 | Queue the section (SHIFT: switch now) / generate (SHIFT: previous) |
| Q-Links, bank 1 SHAPE | DENSITY, VARIATION, BRIGHTNESS, TENSION, MUTATION, SWING, HUMANIZE, SPACE, each 0-100 % |
| Q-Links, bank 2 HARMONY (KNOBS) | KEY, SCALE, VIBE (DRIVE, HOUSE, BROKEN, DRIFT), PROG (AUTO or one of six), BARS, SECTIONS, TARGET (AUTO or a pattern A1..), TO (CLIP or STEP) |
| Jog push / UNDO | KEEP / REVERT the candidate |

The dials move the draft at once while a candidate plays: the song is drawn again from the same seed. The screen
shows the same names on the knob strip (`ui/app/knobs.hpp`, KnobTarget::Gen) and the OLEDs
(`personalities/step/oled_pages.cpp`, KnobPage::Gen = 18). The screen's pad map draws the panel's pads (`ui/app/pad_map.cpp` gen_cell: the part and its section in each cell).

## 3. The composer

`core/spine.{hpp,cpp}`: `spine_generate(params, keep, locked, out)` is pure and deterministic, integer, allocation-free,
about 80 us for seven sections of four bars (`test_spine` prints it). The same parameters give the same score, so
a generation is a few dozen bytes of parameters, PREVIOUS needs no stored song and a dial turn redraws the draft the
same way. Draws are hashes of (seed, part, section, bar, step), not a running generator, so changing one dial moves
the parts that depend on it and leaves the others. The pieces:

- **Harmony.** One chord a bar, a four-chord progression of the scale's degrees (AUTO takes one of six from the seed),
  chords stacked in thirds of the scale, voiced near a centre that rises with BRIGHTNESS. The lead is folded into one
  register around the chord root so it does not climb with the degree.
- **Drums.** A priority table of sixteen steps a vibe and a part (kick, hat; the anchors, priority 100, always play);
  DENSITY lets the lower priorities in. TENSION adds ghost notes and a fill at the end of a section.
- **Bass, chord, arp, lead.** Priority tables as well; notes from the chord, the scale's tones as passing notes at
  TENSION; SPACE thins the melodic parts and lengthens notes.
- **Variation.** VARIATION is how often a bar draws again instead of repeating the first; MUTATION how often a
  section draws again instead of repeating the last.
- **Timing.** SWING and HUMANIZE are micro-timing and velocity on the steps (96 PPQN ticks), so the pattern's own
  swing stays free.

## 4. In the engine

`engine/spine.cpp`; command `Cmd::Spine` (`ipc/commands.hpp`, op in `param`); EngineView v61 `gen_*`; SurfaceView
`gen`, `gen_bank`; knob page 18.

- A generation writes the score as a **candidate** into the block of patterns and keeps the steps it replaced
  (`SpineState::orig`, 42 patterns at most) until it ends. It is heard at once.
- **KEEP** is one undo step ("GEN SONG") from the old steps to the candidate; with TO = CLIP the section patterns are
  appended to the chain in the same step. **REVERT** puts the old steps back and makes no undo step. A step edit, REC
  and a save keep the candidate first (`vary_settles`), as for MUTATE; a project load drops it.
- **TARGET AUTO** is the first run of SECTIONS patterns in which every track a part plays on is empty, so a song never
  overwrites a pattern; a fixed TARGET overwrites what is there (REVERT restores it).
- **Tracks.** A part takes the first track of its role (`core/vary.hpp` roles); ARP takes a second lead or the chord
  track after them. A part with no track is not written and its pad is dark.
- **Cost.** Generating runs on the engine's control path, not in the audio callback; `test_engine_spine` prints about
  100 us a generation and 80 us a dial turn for seven four-bar sections, far inside A28's 100 ms.

## 5. Compared with the concept (03 §5)

03 §5 describes a mode with six more banks and its own project. What is built is the part that makes a song fast:
the matrix, the dials, the harmony bank, sections as patterns, lock, re-roll, PREVIOUS, KEEP / REVERT and the chain.
Not built: the perc and FX parts, the MIX and SOUND banks (the project's own mixer does them), tempo and seed knobs,
REC ARM over a part, the crossfader energy (the track crossfader of [37](37-crossfader-cue.md) is separate), the
commit page (KEEP is the commit), saving the parameters in the project file. The composer is written for KERN from the
concept: the owner's RackForce SPINE source was not reachable, so its dial names and parts are kept and its code is
not used [A138].

## 6. Open items

| # | Item | Needs |
|---|---|---|
| GS1 | A screen for it: the knob strip and the pad map are done, a section grid of its own is not | The design thread |
| GS2 | Save the parameters (seed, dials, locks, assigned tracks) in the project file so PREVIOUS and re-draws survive a reload | A file chunk; the owner says if he wants it |
| GS3 | Compare with the owner's RackForce `spine.h` when it is reachable and match what he likes in its output | The file |
| GS4 | A way to hear the chain before KEEP (TO = CLIP appends on KEEP only) | The owner's view of it |
| GS5 | Perc and FX parts; SECTIONS beyond 7 | The owner |
| GS6 | Time the generate and the dial turn on the Force; ear check of the four vibes | A card on the Force [A138] |
