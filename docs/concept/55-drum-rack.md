# 55: Drum rack

Read after [15](15-sampler.md) and [43](43-chords-on-steps.md). **Status: RK1 to RK6 built 2026-12-15 (§5 to §7), not tried on the Force; the screen (RK5) is not seen on a display yet.** On 2026-12-15 the
owner asked whether the sampler can hold a full drum set on one track, as the Force's Drum program does
[A150], and whether "we need something like a drum rack". BACKLOG SM29. Paths are relative to `kern/`.

## 1. What the SAMPLER does today (read from the code, not run)

| Need of a drum kit | SAMPLER MULTI | |
|---|---|---|
| One sample a pad | A zone is a sample, a root, a key range and a velocity range, 16 a track (`core/sample_data.hpp`) | yes |
| Load a kit from a folder | `sample_zones_from_files` takes roots from the `smpl` chunk or a note name in the file name; a file with neither is **skipped** when the folder has more than one file. `KERN Factory/Kit/01 Kick.wav` ... `08 Perc.wav` therefore make no zones | **no** |
| Tune, level, pan, decay a pad | TUNE, FINE, the amp ADSR, PLAY are knobs of the track, one value for every pad; PAN and VOLUME are the track's | **no** |
| Open hat cut by the closed hat | No choke between zones of one track (SN11's choke groups work between tracks) | **no** |
| Kick and hat on one step | A step holds up to 5 notes ([43](43-chords-on-steps.md)); the SAMPLER plays chords | yes |
| Play the pads | NOTE KEYS plays pitched notes; the DRUMS layout is one *track* a column (LV31), not one pad a sound | **no** |
| See the kit in the grid | The note grid ([29](29-note-grid.md)) labels rows with note names | **no** |
| 8 voices a track | Enough for one kit; the shared voice budget caps all tracks | yes |

So today a kit costs 8 to 16 tracks, one per sound. That is fine for mixing (each has inserts, sends, a fader and
a group bus), but a kit cannot be loaded, saved or swapped as one thing.

## 2. Recommendation

A new machine **RACK** (display DRUM RACK, `MachineId` 22, category SAMPLE) on the SAMPLER's voice code, built
through the machine SDK ([52](52-machine-sdk.md)). Not a fourth MODE of the SAMPLER: MODE is `byte * 3 / 128`, so
a fourth value would move every stored MODE byte into another mode, and the SAMPLER's 32 parameter slots are full.

- **16 pads = 16 zones**, pad n answers one note: pad 1 = note 36 up to pad 16 = 51, `key_lo = key_hi = root`,
  all velocities. One pad bank, the same 4 x 4 block as 16 LEVELS.
- **Per pad** (stored with the zone, new fields, file version bump, older readers skip the chunk): sample, TUNE
  (-24..+24 semitones, fine), LEVEL, PAN, DECAY (shortens a long hit), PLAY (ONE SHOT or GATE), START, REVERSE,
  CHOKE group 0-8 (a pad in a group cuts the others of its group in 2 ms, `Sampler::choke` exists).
- **Per rack** (the 32 track knobs, so they lock and record as ever): GLOBAL TUNE, DECAY, the insert chain's
  CUTOFF / RESO, VOLUME, sends.
- **Load a kit**: SHIFT + LOAD > SAMPLES, SHIFT + push on a folder ([15 §3a](15-sampler.md#3a-samples-from-the-panel))
  fills the pads in file-name order (01 Kick, 02 Snare ...), up to 16. Hat names (`Hat Closed`, `Hat Open`) get
  one choke group. Pads can be reassigned one by one.
- **Play and edit**: NOTE layout RACK shows the pads as a 4 x 4 block (the other pads do nothing); touching a pad
  selects it, Q-Link 1-8 edit the selected pad (a command, one undo step), jog edits the touched value.
- **Write**: a held step plus a pad sets that pad (a second pad joins, as a chord). The note grid labels its 16 rows
  with the pad names (KICK, SNARE ...). Locks on a step apply to all pads of that step.
- **Presets**: a `.kpre` gains `PAD n = sample, tune, level ...` lines, so a whole kit saves, loads and goes into
  the preset browser; factory kits built from `KERN Factory/Kit/` (the 8 existing hits) plus two more kits made by
  `engine/factory_samples.cpp`. No Akai or third-party audio.

What a rack does not do: **one fader, one insert chain and one send set for the whole kit**. Mixing the kick apart
from the hats still wants separate tracks. A later RK6 could send a pad to its own group bus (FX11) or track.

## 3. Cost and order

| # | What | Size |
|---|---|---|
| RK1 | Folder to pads by file-name order (also for the SAMPLER MULTI: unnamed files become consecutive roots from C1), the pad fields in `SampleZone` / `SMAP`, `Cmd::RackSet`, file version, undo | M |
| RK2 | RACK machine: per-pad tune, level, pan, decay, play, start, reverse, choke on the SAMPLER's voice; `test_machine_contract`, a choke and a pan test | M |
| RK3 | Panel: NOTE layout RACK, pad select, Q-Link page, step write, SHIFT + LOAD folder fill | M |
| RK4 | Presets: `PAD` lines, 3 factory kits, `test_factory_samples` | S |
| RK5 | Screen: the rack sheet (16 pads, the selected one's values), note grid row names (*design*, needs kern-ui) | M |
| RK6 | A pad to a track of its own (§7: split, built); a mix bus per pad stays an idea | M |

RK1 to RK4 are three PRs without any screen work; RK5 waits on the UI build. Nothing here touches the Force, so
the first run on the unit is a normal card swap, and the owner's OK to restart KERN applies as always.

## 4. Decisions

- **RK-D1.** *Decided 2026-12-15, the owner: a separate RACK machine.* The options were: a separate RACK machine (recommended) or the SAMPLER's MULTI with per-zone fields. The second
  saves a registry entry, but needs the MODE byte re-quantized (stored presets move) and gives a SAMPLER panel with
  two jobs.
- **RK-D2.** 16 pads, or 32 / 64 (the Force's banks)? 16 first: it is one pad block and the zone map stays 16 a track
  (a project holds 64 tracks of them). More banks later cost memory in every track's map.
- **RK-D3.** Should I read the Force manual's Drum program chapter first [A150]? It would settle whether per-pad
  outputs or layers belong in the first version.

## 5. What is built (2026-12-15)

Code paths relative to `kern/`. Run in the cloud only (`test_machines_rack`, `test_surface_rack`, the registry and
contract tests, 146 desktop tests green); **not run on the Force** [A150 still open].

- **Machine.** `MachineId::Rack` = 22, key `RACK`, display `DRUM RACK`, category SAMPLE, flags Poly | Stereo |
  SampleMap. It is a `mach::Sampler` instance with `set_rack(true)` (`TrackMachines::rack`), forced to MULTI,
  one-shot, start 0. Its knob table `kRack`: TUNE, FINE, VEL > LEVEL, ATTACK, DECAY, SUSTAIN, RELEASE, CUTOFF,
  RESO, F.MODE, VOLUME (the rest NONE). SAMPLER output is bit-exact as before (the pad factors are 1).
- **Pads.** Pad n (0..15) is the zone whose `root` is note 36 + n (`kRackFirstNote`, `kRackPads`). Per-pad fields
  are `SampleZone::pad` (`PadVoice`, 7 bytes): TUNE and FINE (semitones, cents), LEVEL (dB), PAN, DECAY (10 ms
  times 2^(8u) to -60 dB, 0 = off), START, flags (choke group 0-8 in the low 4 bits, GATE 0x10, REVERSE 0x20).
  Pan is constant power, centre is unity. A pad in a choke group cuts the other pads of its group in 2 ms.
- **Kit fill (RK1).** `sample_zones_from_files`: a folder of more than one file where none gives a root (no `smpl`
  root, no note in the name) now takes consecutive roots from 36 in file-name order, up to 16, the rest counted
  as left. Names with `Hat`, `HH` or `Hihat` get choke group 1. This holds for the SAMPLER too (its folder load
  no longer skips such files, so `KERN Factory/Kit/` loads). A single file or a folder with note names loads as
  before. On a RACK a single file goes to the first free pad (or to the pad the zone index names); "RACK is full"
  is a toast.
- **Command.** `Cmd::RackPad` (track, param = pad note, step = field, a = 0 set / 1 turn by b / 2 reset pad /
  3 clear the pad's sample, b = value). One undo step per gesture: turns of one pad's one field within one
  second merge (`UndoLabel::RackPad`, `kRackGesture`). A track that is no RACK refuses it.
- **File.** `SMAP` and the zones of `KTRK` get a trailer after the zones (u8 n, n x (u8 zone, 7 pad bytes)),
  written only when a pad is not default, so older files are byte-identical and older readers skip the tail.
  `EngineView` v71 (`rack_pad[16][8]`, `rack_have`), `ShmLayout` v75.
- **Panel (RK3).** On a RACK track NOTE's pads are the 4 x 4 pad block repeated over the grid (pad n = note
  36 + n); pads with a sample are lit, the pad struck last is brightest, the others dim. SHIFT + EDIT's page
  edits the pad struck last: Q1 TUNE, Q2 LEVEL, Q3 PAN, Q4 DECAY, Q5 CHOKE, Q6 PLAY (ONE SHOT, GATE, REVERSE),
  Q7 START, Q8 FINE; one unit a detent, SHIFT ten, PAN / DECAY / START two, CHOKE and PLAY one value per two
  detents; a pad with no sample is left alone. OLED 1-8 show the pad's values (greyed with NO SAMPLE). On any
  other track SHIFT + EDIT is SAMPLE EDIT as before.
- **Presets.** `kRack[]`: INIT, KERN KIT, TIGHT, LOOSE, LOW, SMALL, DUSTY, CRUNCH, DYNAMIC, FLAT, each names the
  `KERN Factory/Kit` folder; the hat choke comes from the fill rule.

## 6. Later the same day: drum input, presets, screen

- **Drum input.** On a RACK track the step pads (STEP SEQ, and a step held in NOTE) are the lane of the pad struck last
  (a strike on the key pads, SHIFT + EDIT's page edits the same pad). A press toggles that pad in the step
  (`Cmd::RackStep`, track, step, param = pad note): an empty step takes it as its note, a step that has it loses it, the
  last pad takes the trig with its locks, a step takes up to 5 pads (the chord of [43](43-chords-on-steps.md); a sixth
  gives the toast "A step holds 5 pads"). A step held while another pad is struck toggles that pad in the step, so a
  kick and a hat land on one step. A step with other pads but not the lane's is dim, so a lane reads alone. A tap is a
  toggle at once, a hold is still the target of the Q-Links (locks, micro timing). One undo step each, as StepChord.
- **RK4b, pads in presets.** A user preset saves `PAD n = TUNE FINE LEVEL PAN DECAY CHOKE PLAY START` for every pad that
  is not at its defaults (`Preset::pad_has`, `pad[16]`), and a load writes them into the pads the track has (one undo step
  with the preset), or into the pads whose files come in afterwards (`sample_place`). A factory preset says no pad.
- **RK5, screen.** SOUND for a RACK shows a 4 x 4 block of pad tiles (pad 1 bottom left, each with its number and
  its file's name from `EngineView::rack_name`, 6 letters), and under it the selected pad's TUNE, LEVEL, PAN, DECAY, CHOKE,
  PLAY and START; a tap on a tile selects it and sounds it, a tap on the left or right half of a value cell turns it a step
  (`Cmd::RackPad`). The note grid labels its rows 36..51 with the pad names. Code only: the UI compiles (`sound.cpp`,
  `roll_view.cpp`) and `test_ui_roll` passes, but nobody has looked at the layout on a display.
- **Category table.** `ui/app/machines.hpp` fallback table lacked DRUM RACK (a `static_assert` in the UI build); fixed.
- **A150** is settled in part from the public user guide: the Force's pad also has layers (Cycle, Velocity, Random),
  a per-pad filter and amp envelope with velocity modulation, and a mute group of 32.

Still open:

- **RK7 (idea).** Layers on a pad (Cycle, Velocity, Random) and a per-pad filter, from A150.
- **Cost.** A RACK track holds its own `mach::Sampler` next to the SAMPLER's (`TrackMachines` is per track), as
  every machine does; no shared pool yet (MR3).

## 7. RK6: split a pad to its own track

The owner's pick (2026-12-15) over a mix bus per pad: `Cmd::RackSplit` (track, param = the pad's note, a = destination
track, -1 = the first track after it that has no steps in any pattern and no samples) moves one pad out of the rack.

- The pad's zone leaves the rack and is the only zone of a new RACK track (same note, same pad values, so the moved steps
  play it as before). The new track takes the rack's knobs, voice and name; **its inserts stay off** (a copy would double the
  FX cost; set them on the new track).
- Its steps move in every pattern: a step with only this pad leaves the rack track whole (its trig and locks go), a step
  with other pads keeps them and loses this pad. The new track keeps the pattern's length, speed and play mode.
- One undo step (`UndoLabel::RackSplit`): the sound, both sample maps and every changed pattern of both tracks come
  back together. Refused with a toast when the pad has no sample, no track is free, the destination is in use, or the pad
  sits in more than 60 patterns (the undo ring is 256 records).
- **Panel:** SHIFT + EDIT's page on a RACK, jog push (it was SAMPLE EDIT's apply; a RACK has no zone 1 to edit); OLED 8
  says PUSH: SPLIT PAD n. **Screen:** the SPLIT key at the right of the pad values on SOUND. The cheat sheet row of
  JOG PUSH still says sample edit: it is generated from `bindings.cpp`, whose row is unchanged.
- Not done: the choke group stays in the split pad's flags (nothing else shares it); no per-pad send to a group bus.

## 8. Expansion sounds

On **DRUM RACK**, **SHIFT + LOAD** > **EXPANSIONS** opens the WAV list.
Preview a hit with the jog or by touch, choose a pad from 1 to 16, then tap
**ASSIGN PAD** or **REPLACE PAD**. For a full XPM kit with its own pad map
and velocity layers, use **SAMPLER** > **EXPANSIONS** > **DRUMS**.
See [Expansion browsing](sm32-expansions.md) for search and scrolling.

