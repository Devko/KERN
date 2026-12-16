# 22: RESAMPLE

Read after [15](15-sampler.md) and [17](17-loop.md). On 2026-12-13 the owner asked for the STRATA features
still missing in KERN to be started ("Start all the other features"); resampling is one of them (BACKLOG
SM2; STRATA's resample the master, bounce a track, sample the input [00](00-current-state.md)). RESAMPLE
records a take of the master, the line input or one track into a sample on the card, and puts it on a
SAMPLER or LOOP track. It builds on JAM REC's ring (ST6, `engine/jamrec.hpp`) and the sample layer of 15
(samples whole in RAM). Paths without a folder are relative to `kern/`.

## 1. What a take is

| SOURCE | What is taken | Where it is tapped |
|---|---|---|
| MASTER | The set as heard: the block the DAC gets, with the perf FX, the looper, the beat repeat and the tape stop; the click too while CLICK OUT is MAIN or BOTH (as JAM REC has it) | After the safety clamp, beside JAM REC |
| INPUT | Inputs 1/2 as the codec delivers them, before any processing | The audio callback's input block |
| T1 .. Tn | One track after its machine and insert chain (drive, filter, lo-fi, SLAP), before the duck, the fader, the pan and the sends. A track pulled down to silence is still taken; its chain runs for the take | The insert chain's bounce tap (harvested from STRATA), made stereo: a stereo track keeps its sides, a mono track is the same on both |

A take is always stereo, 32-bit float WAV at 44.1 kHz, so a hot track before its fader is kept up to +18 dB
and never clipped. It goes to `KERN-DATA/Samples/Resample/rs-NNN.wav`; NNN is one more than the highest in
the folder, so a take never overwrites an earlier one. A take on the bar grid carries its tempo in the
name, `rs-012-124bpm.wav`, for LOOP's BEATS from the file name (17 LO5). The file is the sample: a project
names it by its path like any other (15 SP5), so it loads with the project next time.

## 2. When it starts and ends

START sets when an armed take begins:

| START | Begins | Ends |
|---|---|---|
| BAR | On the next bar line while playing; while stopped, on PLAY's first bar (a count-in's bars are skipped) | On the bar line LENGTH bars later, or for FREE on the next bar line after the RESAMPLE pad; STOP ends it where the transport stopped. Whole bars, counted on the bar lines, so a tempo change or a glide in between still gives whole bars |
| NOW | At once | After LENGTH bars at the tempo it started with, or at the pad |
| LEVEL | At the first frame where the source passes -36 dBFS (`kResampleLevel`) | As NOW |

LENGTH is FREE, 1, 2, 4, 8 or 16 bars (default 4). A take ends by itself at 10 minutes, the sample layer's
longest file (`SampleStore::kMaxSeconds`).

When it ends the storage thread closes the file, loads it into the sample bank and hands it to the engine,
which puts it on the take's track as one zone over all keys (the assign of a file, 15 SP6): one undo step,
an edit of the project. A track that plays no samples keeps the file only ("Saved rs-012.wav (T3: no
samples)"); the take is not loaded then.

## 3. Controls

SHIFT + MASTER decided by this thread on 2026-12-13 under ADR-0010 (SHIFT + mode = settings). The pads sit on
that page because MUTATE and GEN hold MASTER row 3 pads 7-8 (row 3 columns 3-4 since WM10) ([20](20-mutate-gen.md)): the owner's choice
(card, 2026-12-13 06:57Z). A take on the bar grid ends by itself, so one press does it.

| Control | What |
|---|---|
| Page open, MASTER pad 23 (row 3, column 7) | RESAMPLE: idle, arms a take of SOURCE into the selected track. Armed: cancels. Recording on the bar grid: ends at the next bar line (a second press: now); off the grid: ends now. Light: dim amber idle, amber on the beat armed, red on the beat recording, a fast amber flash while saving |
| Page open, MASTER pad 24 (row 3, column 8) | Drop the take: the file is deleted, nothing is loaded. Armed: cancels. Light: dim red, brighter while a take is armed or recording |
| SHIFT + MASTER | RESAMPLE's page: its settings on the Q-Links and pads 23-24 in MASTER, latched until the same press or a mode button (pads 23-24 are MUTATE and GEN again). Q1 SOURCE (MASTER, INPUT, T1 .. Tn), Q2 LENGTH, Q3 START, one value per two detents; Q4 shows the input's peak in dBFS (CLIP at full scale) so a sound is set before it is taken; Q8 the take: ARMED, BAR n or m:ss while recording, SAVING, else the last file's number, and its track. If the panel prints a SHIFT function on MASTER, that function wins (ADR-0010 rule 2) and the settings move [A86] |

Q5-Q7 and Q8 of the same page are the input looper's ([31 §5](31-input-looper.md#5-controls)): its LENGTH, MONITOR and LEVEL, and its state while RESAMPLE has none. START is shared.

The settings are the rig's, for the session: neither saved with the project nor undoable. A take shows on
PERFORM's LIVE card as RS ARM or RS REC. Commands: `Cmd::Resample` (track = where it goes; a = 1 the pad,
0 stop, 2 drop) and `Cmd::ResampleSet`; `EngineView` v35 `rs_*` (`ipc/commands.hpp`, `ipc/views.hpp`).

## 4. How it works

- **Audio thread** (`engine/resample.cpp`). Armed, it looks for the start in each block; recording, it
  copies the block's frames from the start (or 0) to the end (or the block's end) into a `TakeRing`, JAM
  REC's lock-free ring of 2^19 stereo frames (11.9 s) with the take's track, bars and tempo beside it. The
  track source asks the mixer for that one track's tap (`Mixer::add_track_tapped`, `add_pair` with a
  right tap). No allocation and no file access; `test_engine_resample` renders every take with `operator
  new` guarded.
- **Storage thread** (`TakeWriter`, `Storage::poll` beside JAM REC). Opens the file when the take starts,
  writes what the ring holds (the header rewritten every 2 s, so a cut power leaves a file that plays),
  and when the take ends closes it, loads it with `SampleStore::acquire` and answers through
  `Engine::from_samples` (`SampleResult::audition` = 2). A dropped take's file is deleted. A folder or a
  write that fails stops the take with a toast ("cannot write Samples/Resample", "the card is full or
  gone"); what reached the card stays there. A card too slow for the ring drops blocks and counts them
  (`rs_dropped`, GAPS on Q8).
- **Input** (`platform/force/audio_alsa.cpp`). The capture PCM is opened beside playback, 2 channels S32_LE
  at the same rate and period, 4 periods of buffer, not linked: an overrun or a failure there never touches
  playback. It starts with playback; each period reads what capture holds without blocking before the
  engine renders, pads a short read with silence, skips a backlog past two periods forward, restarts on an
  overrun, and closes for the session on any other error (logged at stop). Codec and DMA share one clock
  [V:S13] and the linked offset held within a few frames over 10 minutes [V:S25]; unlinked capture on a boot
  where MPC never ran is not measured [A85]. `KERN_AUDIO_INPUT=0` keeps capture closed. On the desktop
  (SDL3) the default recording device is opened only with `KERN_AUDIO_INPUT=1`.

## 5. Monitoring and further work

- **Hearing the input (SM3).** Tap **INPUT 1/2** beside the master in MIXER. The strip shows the raw input peak
  and provides a monitor switch, level, pan and four post-fader sends. It starts off with the level around
  −12 dB. The controls last for the running session. An audio input must be open before monitoring can
  be enabled. A normal STOP keeps monitoring active. STOP twice or SHIFT + STOP mutes it without changing
  the strip settings. Muting the strip ramps its direct signal and send
  feeds down while the returns finish ringing. The monitored sound goes to the main bus and is included in
  JAM REC and a MASTER take. An INPUT take and the input looper still get the direct input signal.
  Offline export uses the project and has no live input. The routing is host-tested; hardware monitoring
  latency and gain staging still need a Force pass.
- **FREEZE** on the CAPTURE page takes one cycle of the selected track from the same pre-fader tap.
  Start playback with REC off, then touch FREEZE. The button waits for the current pattern's next start,
  captures one cycle and switches to that audio. The instrument voices and inserts are bypassed while
  the cycle plays. Level, pan, mutes, solos, sends, group and master processing stay live.
  One forward 1× audio track can be frozen at a time in a standalone pattern at a fixed internal tempo.
  A cycle can be up to 16 seconds. Playback repeats the captured performance, including its probability
  choices and effects, for the current session. CANCEL FREEZE drops the pending capture. UNFREEZE returns
  to the instrument at its next trig. Changes to the frozen source, pattern, tempo or transport clear
  the capture. The cache uses RAM and saves no audio files; projects keep the original instrument, trigs
  and inserts. On the Force, verify the touch control, cycle seams, return to live trigs, and CPU headroom
  on a dense synth track with expensive inserts.
- **Trim and normalize** after the take (PREP, SM1), a take to a new track of its own, the screen (RS3).

## 6. Work

| # | What | Owner | State |
|---|---|---|---|
| RS1 | Engine: sources, START / LENGTH, bar grid, ring, storage writer, assign with undo; stereo bounce tap; tests | *resample* | Done 2026-12-13 (`engine/resample.*`, `tests/test_engine_resample.cpp`: bit-exact master take of one bar from PLAY, a pulled-down track, the input from its level, drop, cancel, an unwritable folder, 0 allocations) |
| RS2 | Panel: SHIFT + MASTER page, MASTER pads 23-24 on it, OLED cards, pad light, LIVE card | *resample* | Done 2026-12-13 (`test_surface_gestures`, `test_surface_bindings`) |
| RS3 | Screen: the take's state and the settings on MASTER's page, the input meter | *screens* | Done 2026-12-14 on stills ([45 §5](45-touch-screens.md#5-capture-resample-and-the-input-looper-rs3-il3)): the CAPTURE page, left half |
| RS4 | Input on the Force: capture unlinked beside playback; a take of a synth on inputs 1/2, a master take into LOOP, both heard back in time [A85] | Owner | With the next card (LV25's run) |
| RS5 | FREEZE one track within the current pattern (§5) | | Implemented on the CAPTURE page. Force audio, CPU and touch verification pending. |
