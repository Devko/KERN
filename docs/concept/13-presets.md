# 13: Presets for every machine

Read after [09](09-mvp-plan.md), [08](08-interaction-model.md) and [12](12-werk-synths.md). The owner asked for
presets on the standard machines, which had none, and a preset browser per machine (2026-12-12). This document
is the one preset model for every machine: what a preset holds, the factory presets, user presets on the card,
loading while playing, and the controls. Paths without a folder are relative to `kern/`.

## 1. What a preset is

A preset is one machine's sound, written into one track and nothing else, so "try another kick" never takes
the rest of the beat with it (STRATA's rule, its `core/sounds.hpp`).

| Holds | Leaves alone |
|---|---|
| Params 0-14: the SOUND bank and the FILTER bank without VOLUME | VOLUME, the FX bank (sends, chorus, pan, duck, LFO), the TRIG bank: the track's mix and performance |
| The track's **voice**: up to 8 machine bytes no knob reaches | HAT's GROUP (which hat cuts which) and the drums' WIDTH (where the track sits in the mix) |
| The track's two **inserts** (type, MIX, the six bytes), where the preset speaks for them ([§8](#8-inserts)) | The sends, the returns, the master and the group buses: shared by every track |
| A name (17 characters at most) and a category | The machine: a preset of KICK loads only on a KICK track |

The voice is what makes STRATA's measured sounds sound as measured: VA and VA POLY's TON (the high-pass under
the sub) and LVL, VA POLY's SUB, the kick's PNCH (KND, TCK, DRP) and TAIL pages, SNARE's CLAP page (BRS, HUM,
VBR), HAT's CYM page. Without it a preset could only move knobs, and STRATA's basses would lose their level
match and the techno kicks their held body. `core/presets.hpp` `voice_byte_allowed` lists them;
`hidden_byte_default` is what the engine plays when a voice does not say (it was `engine.cpp hidden_bytes`).

A track remembers the name it was loaded as (`Track::preset`). The browser marks it modified when a masked
param or a voice byte differs from that preset (`preset_matches`), so moving a knob shows `ACID *` and loading
`ACID` again brings the sound back.

POLYWERK and SUBWERK keep their PRESET knob (param 0) and offset knobs [12 W3]. Factory preset *i* is the
PRESET knob at *i* and every other knob at its default; a user preset stores the knob positions, the PRESET by
its name (the Werk thread: generated indices may shift when the list is regenerated).

## 2. Factory presets

Compiled in (`core/presets_factory.cpp`), so they are there without a card and load without I/O.

| Machine | Presets | Categories |
|---|---|---|
| KICK | 15 | CLASSIC, TECHNO, HOUSE, HARD, AMBIENT, LAYER |
| SNARE | 13 | SNARE, CLAP, NOISE |
| HAT | 11 | CLOSED, OPEN, CYMBAL, SHAKER |
| PERC | 12 | WOOD, DRUM, METAL, TONAL, FX |
| VA | 14 | BASS, ACID, LEAD, DRONE |
| VA POLY | 14 | STAB, PLUCK, KEYS, PAD |
| POLYWERK | 205 | PolyWerk's 14 |
| SUBWERK | 108 | SubWerk's 7 (when SN6 lands) |
| SAMPLER | 12 | HITS, CHOPS, KEYS, TEXTURE |
| MIDI | 10 | SETUP, LANES (setups for external gear, not sounds) |
| LOOP | 10 | BEATS, REPITCH, SMOOTH |
| GRAIN | 10 | CLOUD, TEXTURE, RHYTHM |

Every machine has factory presets: `tests/test_factory_samples.cpp` fails for a machine with fewer than 8, so
a new machine lands with its table (FM4 and WAVE are coming that way).

The first preset of each built-in machine is the machine's defaults: what a new track of it is. The rest are
STRATA's factory sounds (`<DEV>\STRATA` `core/sounds.cpp`, `db936ae`), voiced against library loops and
one-shots in STRATA's sound reviews of 2026-11-27..29 [V:S7]. KERN plays the same machines, so their bytes
carry over, except:

- **KICK.** KERN's sound pass redefined TON, DRT and CLK (`machines/kick.cpp`). STRATA's values are moved onto
  KERN's curves the way that pass moved the factory 909: TON 64 + 0.6 (S - 60), DRT 0.9 S, CLK 1.22 S. This
  is arithmetic, not a listening result; the kick tour (§5) is where the owner hears whether it holds.
- **Levels.** KERN's chain and VA drive make up less level than STRATA's, so driven presets came out louder.
  `tools/preset_probe.cpp` renders every preset alone on a phrase that suits its category and measures its
  loudest 400 ms (BS.1770 K-weighted, ungated, as STRATA did); LEVEL (drums) and the voice's LVL (VA, VA POLY)
  bring each to within about 1.5 dB of its machine's anchor. Left louder on purpose: TECHNO, WAREHOUSE, FAT and
  HEAVY, 2.5-4.7 dB over the 909, as the library kicks they were matched to are; their drive sets their
  level, and STRATA's note stands: turn the fader down, not LEVEL.
- **Chords.** VA POLY plays a CHORD from one step's note in KERN, so a chord preset carries the chord it was
  meant for (TECHNO STAB MIN7, RAVE FIFTH, HOOVER OCTAVE, PAD MIN9, ...). PLUCK plays single notes.
- **Names** are longer than STRATA's six characters (`WHOUSE` is `WAREHOUSE`, `TCLAP` is `TECHNO CLAP`).

**Sample machines.** The SAMPLER's, LOOP's and GRAIN's presets are KERN's own: ways to play whatever the
track holds. Each also names one of KERN's **factory samples** (15 SP8), which it loads only onto a track that
holds no samples: on a fresh track every preset is heard, and once the track has a sample, browsing keeps it
(a break stays the break while CHOP 16, REV CHOPS and CUE CHOPS are tried on it). The factory samples are
synthesized by KERN itself (`engine/factory_samples.cpp`: sines, additive saws, seeded noise; no recording,
nothing of Akai's or anyone else's), 16 WAVs, 2.5 MB, the same bytes on every run:

```
KERN-DATA/Samples/KERN Factory/Kit/     01 Kick .. 08 Perc           one-shots
KERN-DATA/Samples/KERN Factory/Keys/    Keys C2, C3, C4              three zones (smpl root notes)
KERN-DATA/Samples/KERN Factory/Pad/     Pad C3                       sustained, smpl loop
KERN-DATA/Samples/KERN Factory/Loops/   Beat, Break, Chords, Vox     2 bars at 120 BPM, cue markers
```

The storage thread writes the folder on its first sample request when the card has no `KERN Factory` folder
yet (first start); after that nothing is written, so files the player deletes stay deleted, except that a
preset naming a missing factory file writes that file again before loading it. They are ordinary files: the
sample browser lists them and a project names them by path, as any sample.

Not here yet: KERN-original presets for the synth machines beyond STRATA's, and kits (all tracks at once,
SN13).

## 3. User presets on the card

One text file a preset, so a rename is a file rename and a delete moves one file:

```
KERN-DATA/Presets/<MACHINE>/<name>.kpre        MACHINE as machine_name: KICK, VA POLY, POLYWERK
KERN-DATA/Trash/Presets/<MACHINE>/<name> <date-time>.kpre
```

```
KERN PRESET 1
MACHINE VA
CATEGORY BASS
TUNE = 0.50000
WAVE = 0.00000
F.MODE = LP24
...
VOICE 11 = 94
```

A SAMPLER, LOOP or GRAIN preset adds its samples: `SAMPLE = KERN Factory/Loops/Break 120 BPM.wav`, a path
below `KERN-DATA/Samples/`, a file (one zone) or a folder (its files as zones, 15 §2). SAVE writes it from the
track: one zone gives its file; zones whose files all sit in one folder give the folder; anything else (files
from several folders) writes none. A user preset's samples load whenever the track's differ, since it was
saved with them; a factory preset's only onto an empty track (§2). A path that leaves `Samples/` (absolute,
`..`) is ignored.

Parameters by name, enum choices by their names, the rest as 0..1. A table reordered later still reads right;
an unknown line is skipped; a parameter the file lacks keeps the machine's default; CRLF and lower case read
(a file edited on Windows). Names follow the project rules (`project_name_valid`), 1-17 characters. A user
preset may share a factory preset's name; the list marks it USER.

The storage thread scans the machine's folder when the selected track's machine changes and after every save,
rename and delete, as it does for projects (`engine/storage.cpp`).

## 4. Loading while playing

- A load is never queued to a launch line (the owner, 2026-12-12): it writes the preset's params and voice into the track at once, between two blocks. The knobs it moves
  glide as SetParam's do (`8787d56`); playback, the pattern and the other tracks never stop.
- Each load outside the browser is one undo step. While the browser is open, loads replace each other; KEEP
  makes the whole browse one undo step (as-was to kept), CANCEL puts the as-was sound back and leaves no step.
- A preset's samples (§2, §3) cannot be instant: they are files. The sound loads at once as above; the
  storage thread then loads the samples (writing a missing factory file first) and the zones arrive a few
  blocks later, joining the load's undo step, so one UNDO takes back sound and samples together. One sample
  request is out at a time; while one is out, the newest load's samples wait and are sent after it (a factory
  preset's only if the track is still empty). CANCEL in a browse puts the sound back; samples an empty track
  took stay.
- A scene that stores a param of the track keeps winning over the preset's value for that param, as it wins
  over a knob (`scene_morph`); a scene with another machine on the track plays that machine's defaults.
- Saved in the project: file version 5 adds a `VOIC` chunk per track (voice bytes and preset name). Older
  builds skip it and play the machine's defaults.

## 5. Controls

Usability first (08, ADR-0010): one gesture per job, the same on every machine, nothing that stops the music.

| Control | Does |
|---|---|
| `-` / `+` | The previous / next preset of the selected track's machine, loaded at once; a toast names it (`ACID  9/14  ACID`) [A62: the two buttons' labels; `open_map.hpp` kBindMinusPlus unbinds them] |
| SHIFT + `-` / `+` | The first preset of the previous / next category |
| SHIFT + LOAD | The browser on the screen and the OLEDs. Stopped, or on a muted track: the jog loads each preset it lands on (audition). Playing on a heard track (LV27, the owner's call 2026-12-12): the jog moves only a cursor (OLED 1: PUSH), so scrolling is not heard on the PA; jog push loads the cursor's preset at once, push on the loaded one keeps; LOAD loads it and keeps; any mode button cancels to as-was |
| SAVE while browsing | Saves the track's sound as a user preset ("<name> 2", or the next free "USER nn"); rename on the screen |
| Touch: the preset name on SOUND's machine chip | The browser sheet over the Q-Link strip: category tabs, the list, tap to load, KEEP / CANCEL, SAVE AS, RENAME, DELETE (user presets) |

The Q-Links keep editing the sound while the browser is open, so a preset can be loaded and shaped in one
pass. OLED 1 shows the preset name and `n/N` while browsing.

**Audition (SN14b, the owner 2026-12-14: "I can only prelisten when something is on the sequencer").** A load
(`-` / `+`, the browser's jog or push, LOAD, a touch pick, a machine pick) plays one note at the track's NOTE
whenever the track is not playing its pattern: the transport stopped, STOP ALL, a stopped clip. A drum plays its
hit, any other machine a held note of 0.6 s (a drum 0.3 s) at velocity 100, on the track's own sound with no step's
p-locks. While the transport plays and the track is heard the pattern is the audition (LV27), so nothing extra
sounds and the jog still only moves a cursor. A LOOP, GRAIN or SAMPLER preset that asks for a sample file plays
when the file is in. CANCEL, UNDO and a MIDI track play nothing. An effect preset (FX7) on the selected track's
slot plays the selected track the same way. SETTINGS > AUDIO > AUDITION (Q7, default ON, `session.cfg`
`preset_audition=`) turns all of it off [A139]. The engine side is `Engine::preset_audition`
(`engine/storage_presets.cpp`); the view carries the setting in `set_audition` (kViewVersion 66).

## 6. Engine contract (ipc/)

Landed with P4. Commands appended to `ipc/commands.hpp` in the preset thread's block (none renumber anything):

| Command | Fields |
|---|---|
| PresetBrowse | track, a = 1 open (the sound as it was kept for CANCEL), 0 keep, -1 cancel, 2 load the cursor's preset (on it already: keep) |
| PresetLoad | track, a = list index, b = list generation (a stale generation is refused with a toast) |
| PresetStep | track, a = -1 / +1, param = 0 preset, 1 the first preset of the previous / next category; wraps. step = 1: the browser's jog, which only moves the cursor while playing on a heard track |
| PresetName | a = chunk 0..2, b and f = 8 name bytes, as ProjectName; chunk 0 clears |
| PresetSave | track, a = 0 the staged name, 1 the next free name from the track's preset ("ACID" -> "ACID 2", none -> "USER 1"); b = 1 overwrites |
| PresetRename | a = list index, b = generation: the staged name; tracks playing it under the old name follow |
| PresetDelete | a = list index, b = generation: to Trash/Presets/<MACHINE>/ |
| PresetRescan | read the selected track's machine's folder again |

`EngineView` (kViewVersion 18) appends the selected track's list: `preset_machine` (255 while the card is being
read), `preset_track`, `preset_browsing`, `preset_modified`, `preset_current` (-1 none), `preset_count`,
`preset_factory` (entries below it are factory), `preset_ncat`, `preset_busy`, `preset_gen`, `preset_seq` (+1 per
load, for a flash), `preset_name`, `preset_cat[16][12]` and `preset[336]` (name, category index, `kPresetEntryUser`); kViewVersion 22 adds `preset_cursor` and `preset_quiet` (the jog moves only the cursor).

How it runs (`engine/storage_presets.cpp`, `engine/preset_store.*`):

- The storage thread builds the list of one machine: factory presets from `core/presets`, then the user files by
  name, with their contents. It publishes it through `Engine::preset_list` (a seqlock, like the project list); the
  audio thread swaps its copy in when the version changes. A load never waits for the card: a factory preset is
  built from its table, a user preset copied out of the list.
- Preset requests have rings of their own (`to_presets` / `from_presets`), served by the storage thread when no
  project request waits, so they never sit behind a project load or hold one up.
- When the selected track's machine is not the list's, the engine asks for one scan and the view shows no list
  until it is there (a few ms).
- Undo: one step per load (`UndoLabel::Preset`, a whole-sound record: machine, params, voice, name). Loads on one
  track less than 2 s apart, or anywhere inside one browse, merge into it. CANCEL restores the preset's part of the
  sound (masked params, voice, name) and drops the browse's step when it is still the newest. Selecting another
  track, a machine change, UNDO and a project switch keep a browse.

## 7. Work

| # | What | Owner | State |
|---|---|---|---|
| P1 | Model, text format, factory lists, tests (`core/presets*`, `tests/test_presets.cpp`) | *presets* | Done |
| P2 | Factory presets for the six built-in machines, levelled; tours | *presets* | Done; the owner's listen is open |
| P3 | Track voice and preset name, `VOIC` chunk, engine plays the voice | *presets*, in *MVP*'s files with its OK | Done with P1 |
| P4 | Commands, list view, storage scan and files, undo (`tests/test_engine_presets.cpp`) | *presets* | Done |
| P5 | Force controls (- / +, SHIFT + LOAD, SAVE), OLED 1 while browsing (`personalities/step`, `tests/test_surface_presets.cpp`) | *presets* (step map, *MVP*'s OK) | Done |
| P6 | Touch browser sheet, preset name on SOUND (absorbs 12 W4) | *design* | Next, after P4's view |
| P7 | SUBWERK's list through the same API | *SubWerk* | Done (`85c15a5`) |
| P8 | KERN-original presets; kits (SN13) | | Idea |
| P10 | Presets carry the track's two inserts (FX7b, [§8](#8-inserts)): `Preset::fx`, `.kpre` `INSERT` lines, every factory preset's inserts (`core/presets_inserts.cpp`), the FX budget on a load, undo, a level trim (`tests/test_preset_inserts.cpp`) | *presets* | Done 2026-12-14 |
| P9 | Presets for every machine (the owner, 2026-12-13): factory presets for SAMPLER, MIDI, LOOP, GRAIN; factory samples so the sample machines' presets are heard on a fresh track; `SAMPLE` line in `.kpre`; test that no machine lacks presets (`tests/test_factory_samples.cpp`) | *presets* | Done 2026-12-13 |

## 8. Inserts

*The owner, 2026-12-14: "should the presets include usage of the track fx?" and, on the answer, "update all".*

A lot of a sound's character lives in its inserts: the drive on an acid line, a phaser on a pad, the transient
shaper that makes a kick tight. A preset without them sounds different from what was designed, so a preset
carries the track's **two insert slots** ([25](25-effects.md) §2). It leaves the sends and returns (A-D), the
master slots and the group buses out: they are shared by every track, and loading a preset must not change the
mix.

**Model.** `Preset::fx[2]` (an `FxSlot`: type, MIX, six bytes) and `fx_has`, one bit an insert. A preset that
speaks for an insert **replaces** the slot, an OFF type included, so "no insert" is a statement ("PUNCH KICK" has none,
and loading it takes a drive off the track). A preset that does not (`fx_has` bit clear) leaves the slot alone:
every `.kpre` saved before this, every MIDI preset, and the project the player has just built. The slot is
written not bypassed and with no FEED (a return's), and only a type allowed on an insert counts.

**File.** `.kpre` gains, for each insert the preset speaks for:

    INSERT 1 = drive
    INSERT 1 MIX = 64
    INSERT 1 P0 = 40
    INSERT 2 = off

The type by its registry key ([25](25-effects.md)); `MIX` and `P0`..`P5` bytes 0..127, the type's defaults where
a line is missing, the parameters the type has (an OFF writes nothing more). An unknown type, a return-only type
or a value out of range is skipped, as any unknown line. SAVE writes both inserts (a bypassed one as OFF: it is
not part of what is heard). The file format version stays 1: a reader that does not know `INSERT` skips the
lines, and a file without them loads as before.

**Loading.** One load is one instant step (LV27 holds: nothing is queued): the sound and both inserts are written
together, and one undo step takes all of it back (`SoundState` holds the inserts, so UNDO, REDO and a browse
CANCEL restore them; KEEP keeps them). The browser's "modified" mark compares the inserts too: a turned insert
knob, a bypass or another type is `ACID *`. A byte the type does not use is not compared. The mixer reads the
slot every block like any edit of it, so a load changes an insert the way a hand on its knobs does (the click
handling of an effect change is the effects code's, not the preset's).

**FX budget.** Inserts come out of the 20 % of the block ([25 §4](25-effects.md), `core/fx_budget.hpp`). A load
that would take the project past 20 %, or past the pool of four heavy inserts, does not refuse: the sound loads,
and the insert that would add the most cost **keeps what the track had** (the next one too if that is not
enough). The toast ends `FX FULL`, and the level trim below, which was for the inserts, is not taken. A project
already over budget is never made worse, and one load never makes it better by itself: a preset that adds no
cost always loads.

**Factory presets.** Every factory preset of every machine that makes sound says what its inserts are
(`core/presets_inserts.cpp`): of 536, 428 have one or two and 98 none (the INIT sounds, the clean sub basses, the
hats that are fine as they are, the rumble layer); MIDI presets leave them alone. The rows are references into
the factory effect presets ([25 §9](25-effects.md)), so a byte lives in one place: `"drive/CRUNCH@40"` is DRIVE's
CRUNCH with MIX 40. POLYWERK (205) and SUBWERK (108) get theirs from the preset's category and a word in its name
(ACID, DEEP, STRING ...) instead of a row each. A preset with no row has no inserts (it clears them); a test
holds that every row names a real preset and a real effect preset. **No factory preset uses a heavy insert**
(reverbs, LONG, SPRING, GATED, ROOM): they are a pool of four for the whole project, and a reverb belongs on a
send. The types are cost class S almost everywhere (drive, tape saturation, crush, EQ, compressor, transient,
chorus, ensemble, flanger, tremolo, the clean DIGITAL delay), M where the sound is that effect (DISTORT, DUB,
PHASER, TAPE).

**Level.** A saturator or a chorus adds level (a tape saturation on a -19 LUFS bass: +6 dB), and the factory
sounds are levelled to within 1.5 dB of their machine's anchor ([§2](#2-factory-presets), `tools/preset_probe.cpp`).
So a row may carry a **trim** (`Preset::fx_trim`, tenths of a dB), taken off the preset's own LEVEL (the drums'
LEVEL, the voice's LVL byte of the others; both square law) when, and only when, its inserts are applied. The
trims are the answer of `preset_probe --compare`, which renders each preset with and without its inserts: all of
the built-in machines' 139 rows with inserts are within 2 dB of the dry sound (most within 0.5 dB). POLYWERK and
SUBWERK have no level knob: their inserts are kept to a MIX that adds about 1 dB, and 15 of 313 land at 2 to 3 dB.
The SHOWCASE generators and `preset_probe --dry` apply presets with `with_fx` false, so their songs and the
level table are as before.

**KEEP INSERT** (SETTINGS > AUDIO, Q-Link 8, default OFF, `session.cfg` `keep_inserts=`, the owner's call
2026-12-14). ON: a load, a browse step and a machine change bring the sound only (`preset_apply` with `with_fx`
false): the track's two inserts stay as they are, the level trim is not taken, no FX FULL check runs, "modified"
ignores the inserts, and a browse CANCEL leaves them as they are now. OFF: everything above (a preset replaces the
inserts). The user `.kpre` files and SAVE are the same either way.

**Not done.** Inserts of the return and master slots in a
preset (a set, not a sound); hand-tuned rows for the two Werk synths; the owner's listen to the 428
(`/mnt/project-files/kern/audio/preset-inserts/` has before/after pairs of 35 of them) [A141].

