# 15: The SAMPLER machine

Read after [14](14-machines.md) and [13](13-presets.md). On 2026-12-12 the owner asked for a proper sampler with
slices and multisamples, no one-shot stopgap ([live review](../reviews/2026-12-12-live-performance-review.md)
LD6), and set the order of the sample machines: SAMPLER, then LOOP, then GRAIN (BACKLOG SM6, SM7, SN12). The
SAMPLER is the first machine added through the registry alone (14 MR7), and it builds the sample layer LOOP
and GRAIN will reuse. Paths without a folder are relative to `kern/`.

## 1. Samples in RAM

- **Files.** WAV, PCM 16 / 24 / 32-bit or 32-bit float, mono or stereo, any sample rate, from
  `KERN-DATA/Samples/` and its folders (02 §8's card layout). A sample is named by its path below `Samples/`
  (at most 255 bytes), which is what projects and presets store. RESAMPLE's takes are written to
  `Samples/Resample/` and named the same way ([22](22-resample.md)).
- **Whole files in RAM, no streaming.** The card's random-read time is not measured [A24]; a sample read
  whole before it plays cannot stall the audio thread. The budget is the sample memory of
  [01 §3](01-target-platform.md#3-memory), 768 MB, about 36 minutes of stereo at 44.1 kHz as 32-bit float. A
  file over 10 minutes or past the budget is refused with a toast.
- **Who does what.** The storage thread reads, parses and converts a file into a slot of the engine's
  `SampleBank` (256 slots), then publishes the slot; the audio thread only reads published slots. A slot no
  project uses is freed by the storage thread after the audio thread has passed two blocks without it, so
  the audio thread never frees and never allocates (`test_engine_noalloc`).
- **Loading a project** loads its samples before the project is swapped in, as the project's file is read
  now: a set never starts with silent tracks waiting for the card. A sample missing on the card leaves its
  zone silent and says so (`MISSING <file>`), as a missing machine does (14 §4).
- **What a file brings.** Its `smpl` chunk's root note and loop, its `cue ` markers as slice points. Read at
  load, kept in the slot.

## 2. The machine

One SAMPLER a track, 8 voices (the VA POLY budget's size), stereo: a stereo sample keeps its image, a mono
one is placed by PAN. Pitch by the read step (file rate / 44.1 kHz x 2^(semis / 12)), 4-point Hermite
interpolation, a 2 ms fade at a voice's start and end against clicks. Three ways to play, the MODE knob:

| MODE | A note plays | For |
|---|---|---|
| ONE | Zone 1's sample, pitched from its root | One-shots, a pitched sound |
| SLICE | Slice (note - 60 + 1) of zone 1's sample at its own pitch; C3 is slice 1, as on the pads of NOTE | Chopped breaks, vocal chops |
| MULTI | The zone whose key and velocity range hold the note, pitched from that zone's root | Multisampled instruments |

**Slices** come from the file's cue markers, else from SLICES: an equal grid of 2-64, or AUTO, up to 64
onsets found at load (rises of a high-passed energy envelope, on the storage thread). A slice plays to its end (or, GATE on, until the
note's length), so a pattern of notes re-sequences a break.

**Zones**: up to 16 a track, each a sample, a root note, a key range and a velocity range. Built by assigning a
folder: each file's root from its `smpl` chunk, else a note name in its file name (`Rhodes C3.wav`,
`Pad F#2 v100.wav`), keys split half way between roots, velocity layers from `v<n>` in the name, round-robin takes from `rr<n>` (§2a). A folder of several files where none gives a root (no `smpl` root, no note name) is a drum kit: the files take consecutive roots from C1 (note 36) in file-name order, up to 16 ([55](55-drum-rack.md)).

**Knobs.** SOUND: TUNE, FINE, MODE, SLICES, START, LENGTH, PLAY (one-shot, gate, loop, reverse), VEL > LEVEL.
FILTER: ATTACK, DECAY, SUSTAIN, RELEASE (the amp envelope), then the insert chain's CUTOFF, RESO, F.MODE as on
the drums (chain.cpp), and VOLUME. START and LENGTH work inside the slice in SLICE mode. Presets (13) hold
the knobs and the zone map by sample path; loading one loads its samples first.

## 2a. Round robin and layer crossfade

Both work in MULTI, from the file names of an assigned folder (2026-12-14, BACKLOG SM24; `core/sample_zones`,
`core/sample_data.hpp` `sample_zone_pick`).

**Round robin.** A file name with the token `rr<n>` (1-99: `Snare C3 rr1.wav`, `Snare C3 rr2.wav`) is another take of the same
note. Takes share the key and velocity range of their sound, and the zones with identical ranges are one group: each
note that falls in the group plays the next zone of it in turn, wrapping, with one counter a group (a note of
another group never moves it). Without `rr` tokens, two files on the same root with no `v` token used to give a second zone that no note could reach (its velocity range was empty); they are now round-robin takes of one zone. A folder with such duplicates plays differently than before, as intended.

**Layer crossfade.** Velocity layers (`v<n>` in the name) overlap at their border by `kLayerXfade` = 10 velocity
steps on each side. A note inside the overlap plays both layers with equal-power gains (sin and cos of the position),
so a velocity sweep has no step. Outside the overlap one layer plays, as before. The width is fixed: the SAMPLER's
32 parameter slots (4 banks of 8) are full, so there is no knob (ED6 in [32](32-sample-edit.md)). A crossfade partner
takes a second voice; voice stealing is as for any note.

## 3. Registry, files, controls

- **Registry**: `MachineId::Sampler` = 8, key `SAMPLER`, category SAMPLE, flags POLY and STEREO, pool 0 (the
  voices are small, the sample data is shared in the bank).
- **Project file**: a `SMAP` chunk per sampler track (mode, zones: sample path, root, keys, velocities);
  older builds skip it, and a project with a SAMPLER opened by a build without one gets 14 MR2's missing
  machine handling.
- **Assigning samples**: a sample list in the view (the folder of `Samples/` being browsed), commands to open
  a folder and assign a file to a zone or a folder as zones, audition before assigning (the 13 browser's
  open / keep / cancel). On the panel: the browser of 14 §7 at the preset level gains a SAMPLES level on a
  SAMPLER track; on the screen, the design thread's sheet.

## 3a. Samples from the panel

For read-only drums, keygroups, performance controls, sample memory estimates
and reusable multisample slots see [SM32](sm32-expansions.md).

### Create an instrument on a free track

On a SAMPLER track using your own WAV, open SAMPLE EDIT and choose CHOP.
Use TRANSIENT to detect hits, or choose THRESHOLD, BEATS or EQUAL. Check the
markers before creating a kit. **SLICE KIT** creates a second SAMPLER track in
SLICE mode with AUTO markers. The STEP surface maps up to 64 slices starting
at MIDI note 60. **KIT + REMIX** also creates a 16-step phrase on the new
track. The destination and pattern select one of three variations. Each puts
the first slice on the downbeat. Undo removes the target changes together.

To play a recorded track as a pitched instrument, select the source, open
CAPTURE and use **Txx > INST** while idle. The current start and duration
settings apply. A completed take goes to a free SAMPLER track. A free lane
must have its initial sound settings, empty patterns and no scene overrides.
If no lane is available the operation is refused. A take whose destination
changes while recording can survive as a card file without replacing a track.

Expansion material is read-only. For these operations use your own recordings.
A master resample is blocked while any track references an expansion or a
browser audition is active. Individual track taps check the selected source.

The owner did not find the path to a sample without the screen (workflow review W5, WM8). Since 2026-12-13
the browser does it on the panel (`personalities/step/browse_samples.cpp`). SHIFT + LOAD on a track whose
machine plays samples (SAMPLER, LOOP, GRAIN: `kMachSampleMap`) opens the browser on its SAMPLES level, as
the screen's sheet does. The pads stay the machine browser (14 §7).

| Control | On the SAMPLES level |
|---|---|
| Jog | The cursor through the folder: folders first, then `.wav` files. A file under the cursor is heard once where CLICK OUT sends the click (`SampleAudition`); a folder stops it. SHIFT: eight entries a detent |
| Jog push | A folder: open it. A file: the track's sound (`SampleAssign` a = -1, one undo step); the browser stays open for the next |
| SHIFT + jog push | A folder: its files become the zones (SAMPLER; LOOP and GRAIN play one file, so the folder opens) |
| LEFT | The folder above; at the top of `Samples/`: back to the presets |
| RIGHT | On the presets: the samples. On a folder: open it |
| LOAD | Keep and close, as on the presets |
| A mode button | Cancel, as on the presets; what is heard stops |

On a machine that does not play samples, LEFT and RIGHT keep their arrow meaning. OLED 1 names the
entry (FOLDER or FILE, its place, CUE while heard), OLED 3 the folder and the track's zones. The screen's
sheet follows the panel: LEFT and RIGHT switch its PRESETS / SAMPLES row, the jog's entry is its pick
(`SurfaceView` `browse_samples`, `sample_cursor`, v43). From an empty track: SHIFT + LOAD, the SAMPLE
category pad, the SAMPLER pad, then jog and push: five actions, no touch.

## 4. Work

| # | What | Owner | State |
|---|---|---|---|
| SP1 | `core/wav`: WAV parse (formats, `smpl`, `cue `), tests | *machines* | Done 2026-12-12 (`tests/test_machines_sampler.cpp`, also a sanitizer fuzz) |
| SP2 | `engine/samples`: SampleBank, slots, publish and free without the audio thread allocating; loads on the storage thread | *machines* | Done 2026-12-12: `SampleStore` in `MachineBank`, slots in `core/sample_data.hpp`'s `SampleTable`; a retired sample is freed once two blocks have passed and no voice holds its slot (the engine publishes the held slots each block) |
| SP3 | `machines/sampler`: voices, ONE, SLICE, MULTI, PLAY modes, envelope; tests | *machines* | Done 2026-12-12: 8 voices plus 2 for 2 ms cut fades, the same note retriggers by cutting the old one; AUTO slices use the cues, else a grid of 16 until SP6's onsets |
| SP4 | Registry entry, params, MachineBank instance, stereo path | *machines* | Done 2026-12-12: `MachineId::Sampler` = 8, 12 factory presets of knobs only (ways to play, no samples), 0 allocations on a sampler track, goldens unchanged. Not in SOUND's picker at first (it showed the first 8 machines until 14 MR6's browser, now done on screen) and no way to assign samples before SP5-SP7 |
| SP5 | Project `SMAP` chunk, samples loaded with the project, missing-sample toast | *machines*, in *MVP*'s storage with its OK | Done 2026-12-12: `Project::sample_path` (128 names) and `Track::smap`, an `SMAP` chunk a track in project file v7 (paths, older readers skip it); `engine/storage_samples.cpp` loads a project's samples from `KERN-DATA/Samples/` before it plays (names stay below it), toast `MISSING <file>`; a reloaded slot is told apart by its serial. Short of memory, the samples the incoming project does not name are retired first (the project playing loses them for new notes until the swap). `tests/test_engine_samples.cpp` |
| SP6 | Sample list view and assign commands; AUTO slices | *machines* | Done 2026-12-12 (engine side): AUTO onsets and a folder's zones from file names (`core/sample_zones`); `Cmd::SampleBrowse` (open a folder, up, top), `SampleAssign` (a file as one zone over all keys or into one zone, a folder as zones), `SampleClear`; `EngineView` v25 `sample_*` (the folder, the selected track's zones, slices); storage thread `engine/sample_browser`, `storage_samples.cpp`. An assign and a clear are one undo step each (`UndoKind::Samples`, labels SampleAssign / SampleClear; a zone finds its file again by its path's hash if the file's index was reused meanwhile, and is dropped if the file left the project). Audition: `Cmd::SampleAudition` plays a file of the list once at its own pitch on a voice of its own (the knobs' defaults, -6 dB), where CLICK OUT sends the click (3/4: the cue alone); the file stays loaded only while it sounds or once it is assigned (`SampleStore::audition`); `EngineView` v31 `sample_audition`, `sample_audition_entry` |
| SP7 | Panel controls (browser SAMPLES level) and the screen sheet | *MVP*, *design* | Screen sheet done 2026-12-12 (*design*, branch mbrowse, `kern/ui/DESIGN.md` "Machine browser and sample sheet"): the browser's SAMPLES level on a SAMPLER track (folder crumb with TOP / UP, the file list, the track's zones with key, velocity and root, missing ones in the quiet warn ink, ASSIGN TO TRACK, TO ZONE n, CLEAR, the cut list said), SOUND's zone map. Audition and undo on screen done 2026-12-12 (*design*, branch ui-audition): a tap on a file picks it and plays it (`SampleAudition` a=1), a tap on the file heard stops it, its row says loading / sounding, the folder row says where it is heard (CUE 3/4 or MAIN, CLICK OUT); leaving the level or closing the sheet stops it; the legend and CLEAR's arm say UNDO takes an assign or clear back. Panel controls done 2026-12-13 (WM8, §3a; `test_surface_browse_samples`) |
| SP8 | Factory presets with sample content | *presets* | Done 2026-12-13: KERN-synthesized factory samples (`engine/factory_samples.cpp`, `KERN-DATA/Samples/KERN Factory/`, 16 WAVs, no third-party or Akai audio), written on first start; every SAMPLER preset names one and loads it onto a track with no samples (13 §2-§4) |
