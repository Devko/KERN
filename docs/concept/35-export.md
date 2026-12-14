# 35: EXPORT

Read after [22](22-resample.md) (a take writes a WAV the same way) and [23](23-settings.md) (where it is
started). The Force gap list ([§6](../reviews/2026-12-14-force-gap-list.md#6-samples-and-export)) names export as
the production gap: the stock Force writes a song or pattern to WAV faster than real time, with a stem for each
track, and a MIDI file [V:S29][V:S30]; KERN had only JAM REC and RESAMPLE, both in real time (BACKLOG SM26).
EXPORT renders the song, or a pattern, to the card without playing it, with a stem for every track and a MIDI
file of the notes. Paths without a folder are relative to `kern/`.

## 1. What a run writes

One folder a run, `KERN-DATA/Export/<project>-NNN/` (NNN one past the highest there, so a run never writes over
an earlier one; the project's name is cut to 40 characters and loses `/ \ : * ? " < > |`):

| File | What |
|---|---|
| `<project>.wav` | The master as heard: the block the DAC gets, 44.1 kHz stereo |
| `stems/NN <track>.wav` | Track NN after its machine, inserts, duck, fader and pan (§4); only tracks that sound; named by the track's shown name ([24](24-track-names.md)) |
| `stems/FX.wav` | What the track stems do not hold: the drum bus's work, the send returns (delay, reverb, chorus, the FX slots), the master FX are *not* in it (they follow the pre-master tap) |
| `<project>.mid` | The notes the sequencer played, one MIDI track a KERN track (§5) |

All files have the same length: the song's, plus the tail (§3). A stem starts at 0:00 like the mix, so they line
up when dropped into a DAW.

## 2. Choices

Kept for the session, like RESAMPLE's: not saved with the project (EX6 would keep them in `session.cfg`).

| Choice | Values | Notes |
|---|---|---|
| EXP SOURCE | SONG, PATTERN, PATTERN X4 | SONG plays the chain from slot 1, each slot as often as its REPEAT, section state as written ([21](21-kits-and-sections.md)); no chain refuses with "no chain: set EXP SOURCE to PATTERN". PATTERN is the selected pattern once, X4 four times: a loop for a sampler |
| EXP FORMAT | 24 BIT, 16 BIT, 32 FLOAT [A103] | 24 bit PCM is the default (no dither: the 24-bit floor is far under the engine's); 16 bit has TPDF dither; 32 float is the engine's own value, no clipping |
| EXP STEMS | OFF, ON | OFF writes the mix and the MIDI file only (a quarter of the card's work) |
| MIDI FILE | OFF, ON | |

## 3. How it runs: offline, and only while stopped

The audio thread renders nothing for an export. The run is a second `Engine` on a worker thread:

1. SET > EXPORT (push twice) on the stopped transport: the audio thread copies the project to the storage
   thread as an autosave does (`StorageOp::Export`, one block for a small project, [AU-5](../BACKLOG.md)).
2. The storage thread copies that into a project of its own, sets it up for the render (`export_prepare_project`:
   the chain from slot 1 and its end set to STOP, no count-in, no click; PATTERN builds a one-slot chain), loads
   the project's samples again into the new engine's bank, makes the folder and starts the worker.
3. The worker (`kern-export`, ordinary scheduling at nice 15, off core 3 where the audio thread and its DMA
   interrupt live [02 §4](02-architecture.md#4-real-time-plan-without-kernel-changes)) plays the song from its top, 64
   frames at a time, as fast as the processor allows. The chain's end stops the transport; the tail rings out
   until it has been quiet for 0.5 s below -80 dBFS, 8 s at most. A song is cut at 30 minutes (the files are
   closed and valid).
4. The live engine goes on as before. It renders silence beside the worker; `Cmd::Setting` kExGo while a run is
   going cancels it, and a cancelled run deletes its files and folder.

Two rules keep the live set safe, and both are checked in the test: a transport that plays refuses the request
("Export: stop the transport first"), and the audio thread allocates nothing while a run is going
(`test_engine_export`, allocation guard on the live render).

What a run costs: a second engine's pools (about 65 MiB, measured on the host) plus the project's samples loaded
a second time [A101]. A card is written as fast as the render goes: 24-bit stereo is 265 KB a second of music a
file. A stem's file opens at the track's first sound (silence before it written then), so silent tracks cost
nothing; a 64-track song at 4x real time is about 70 MB/s, more than an SD card takes, so the card, not the
processor, sets the speed there [A102]. The host renders the factory set at 35 to 40x real time with the
processor alone; the Force's figure is not measured [A102].

## 4. What a stem is

Each track's block leaves the mixer after its insert chain (drive, filter, lo-fi, the two insert slots), the duck
curve, the fader and the pan, and before the drum bus and the sends: the same block that joins the mix
(`Mixer::set_export_taps`). The tracks that feed the drum bus (KICK, SNARE, HAT, PERC) are therefore stems
without the bus's drive, glue and boom; those, the three sends' returns, RETURN D, the line input and the FX
slots are in `FX.wav`: it is the mix before the master chain minus the sum of the stems. The stems and
`FX.wav` add up to that mix; the master chain (DJ filter, kill EQ, MASTER FX 1 and 2, mono lows, glue
compressor, limiter, clipper, warmth) shapes only `<project>.wav`.
A track's mute is respected (a muted track has no stem and no MIDI track); a track pulled down to silence by its
fader or hidden by a solo is silent in its stem too: export what the mix has.

With the taps on, the mix is the mix of a run without them, to the bit (`test_engine_export`, 3000 blocks
compared); the stems cost one extra pass over each track's block.

## 5. The MIDI file

SMF type 1, 480 ticks to the quarter, the project's time signature (4/4 unless SQ13 set another, [48](48-time-signatures.md)). Track 0 holds the project's name, the time signature and the tempo
map (an entry each time the tempo moves: a section's tempo, TEMPO GLIDE is not a section). Each track that played
a note has a MIDI track named by its shown name, with every note the sequencer fired on it, after trig
conditions, probability, retrigs, micro-timing, swing, ARP and ENERGY, as heard: what you hear is what the file
holds. A note's length is its gate; a note with no gate (a tie or a held note) is a sixteenth. Notes are the
sequencer's, so live-played notes (there are none in a run) and the MIDI machine's own events are not extra.

| Track | Channel | Note |
|---|---|---|
| KICK, SNARE, HAT, PERC | 10 | General MIDI: 36, 38, 42, 39 (clap) whatever the pad's own note |
| Any other machine | 1, 2, ... skipping 10 (T1 is 1; T16 wraps) | The note as the sequencer played it (TRANSPOSE and the key are in) |

Velocity is the step's, 1 to 127. The file does not carry the sound: it is for a DAW's instrument or an outboard
synth.

## 6. Controls

MENU > SETTINGS > SET (the section the START IN and TEMPO GLIDE rows already hold): Q3 EXP SOURCE, Q4 EXP FORMAT,
Q5 EXP STEMS, Q6 MIDI FILE, Q7 EXPORT (hold the cell on the screen, or push twice on the panel), Q8 EXP STATE
(a reading: READY, STOP FIRST, 42 %, DONE -003, the error). The section has no pad of its own to add: the pad
row for the eight sections is full ([23](23-settings.md)). The toasts say where it went ("Exporting to
Export/NOCTURNE-003", then "Exported 4:12, 11 files: Export/NOCTURNE-003"). Pushing EXPORT again while it runs
cancels. The panel's OLED for Q7 reads EXPORT, or CANCEL while it runs.

`Cmd::Setting` ids kExSource .. kExMidi set the choices, kExGo starts or cancels (`core/settings.hpp`).
`EngineView` v51: `ex_source`, `ex_format`, `ex_stems`, `ex_midi`, `ex_state`, `ex_percent`, `ex_err`,
`ex_seq`, `ex_files`, `ex_seconds`.

## 7. Not in this step

- **The tuner** (BACKLOG UI25, "if it is cheap"): it is not. It needs the input monitored into an analysis (YIN
  or an autocorrelation on `kern-engine`'s main thread, off the audio thread, as the visualizer's FFT is, [26
  §2](26-visualizer.md#2-the-analysis)), a screen and an OLED page; each is a day of work with the input path of
  RESAMPLE ([A85]) unproven on the Force. UI25 stays an Idea with this note.
- **MIDI file import** (the Force loads one since 3.1 [V:S30]): the other half of SM26, EX5.
- **A pattern or a track from the pads** and **export of a set list**: SOURCE covers the selected pattern; a clip
  from CLIP ([30](30-clip-launch.md)) and a chain of projects are EX7.
- **The hand's moves**: the run plays the song as written. A performance (mutes, MORPH, MUTATE) is JAM REC's
  ([ST6](../BACKLOG.md)); automation lines (SQ14, [27](27-song-automation.md)) play when they are in the project.
- **Normalizing, trimming silence, naming the files**: EX8.

## 8. Work

| # | What | Owner | State |
|---|---|---|---|
| EX1 | Mixer taps, the worker, WAV in three formats, stems, the MIDI file; the tests | *export* | Done 2026-12-14 (`engine/export.*`, `machines/buses.*` set_export_taps, `tests/test_engine_export.cpp`: 24 / 16 / 32f read back, stems and mix, MIDI parsed, taps neutral to the bit, cancel, the request path with the allocation guard) |
| EX2 | Storage and engine plumbing: `StorageOp::Export`, `Engine::export_status`, view v51, toasts | *export* | Done 2026-12-14 |
| EX3 | SET rows, the panel push and the screen's cell | *export* | Done 2026-12-14 (`test_engine_settings`, `test_surface_settings`; the screen's cell compiled, `test_ui_*` not run in the cloud) |
| EX4 | On the Force: speed with the card, RAM, the audio thread's render-time log during a run [A101] [A102] [A104] | Owner | With the next card |
| EX5 | MIDI file import: a file on the card into a pattern or a song | - | Idea |
| EX6 | The choices kept in `session.cfg`; a stem naming scheme | - | Idea |
| EX7 | Export a CLIP, a chain of projects, a range of bars | - | Idea |
| EX8 | Normalize, trim, stems of the sends (RET A-D apart), a card-speed warning before a long run | - | Idea |
