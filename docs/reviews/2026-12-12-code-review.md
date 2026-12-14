# Code review, 2026-12-12

Six parallel reviews of `kern/` at `636650e` (re-checked against `main` at `91963e4`), one per area:
the real-time audio path (AU), surface and MIDI input (SF), UI and touch (UI), project save and load
(IO), memory safety and undefined behaviour (MS), and the new synths and STRATA effects (WK). The
memory-safety review ran all 27 non-UI test binaries under ASan and UBSan (GCC 13, -O1): no error in
product code, two in test harnesses (MS-5, MS-6). Most findings were reproduced with throwaway
programs before they were written down; "confirmed" below means reproduced.

Priority was correctness and real-time safety in a live set. Findings in files another thread was
changing went to that thread instead of being edited here. Status: **Fixed** (commit on `main`,
with a test that fails before), **Handed** (sent to the owner thread named), **Owner** (needs a
decision from the owner).

## Checked and sound

- Every audio thread sets FTZ (FPSCR.FZ on armhf, FTZ|DAZ on x86) and `Engine::render` flushes
  denormals. No allocation, lock or file I/O is reachable from `render`. Seqlock memory orders are
  right and every SPSC ring has one producer. ALSA EPIPE recovery is ordered correctly.
- The MIDI parser (running status, split SysEx, real-time bytes inside messages, oversize SysEx,
  velocity 0). OLED frames are always the full area. No sibling of `636650e`'s accumulator overrun:
  every per-knob array is guarded.
- `file_write_atomic` (temp, fsync, rename to `.bak`, rename, directory fsync), the three rotating
  autosaves, file I/O only on the storage thread, toasts on ENOSPC / EIO / a pulled card.
- PolyWerk: no allocation at note-on, param change or render; `loadWavetable` is unreachable from
  KERN; `simd.h` loads are memcpy-based (unaligned-safe) and the clang shuffles are correct.

## Fixed

| ID | Sev | Finding | Commit |
|---|---|---|---|
| MS-1 | high | A NudgeParam STEPS or step-field NudgeLock with f = inf, or 1e7 (1e7 - 1/32 == 1e7 in float), spun the audio thread for ever (confirmed) | `9192b19` |
| AU-1, MS-2 | high | NaN passed `clamp01` and the tempo clamp; a NaN level or param stayed in a glide or filter and the master was silent until a restart (confirmed); NaN through `param_index` indexed out of bounds on x86 (ASan SEGV) | `9192b19` |
| IO-1, MS-3 | high | A chunk length near 2^32 wrapped `r.at + len` on 32-bit `size_t`: the reader looped for ever, so one bad file hung engine start | `cad9152` |
| IO-2 | high | A file cut short or zero-filled opened without its END chunk, with patterns missing; the `.bak` was never used and the next save replaced it (424 of 3535 cut points of the factory file opened) | `cad9152` |
| SF-1 | high | Rear DIN MIDI In decoded as panel controls: a keyboard there pressed pads, held SHIFT or DELETE, started the transport (confirmed) | `62d01b6` |
| SF-2 | high | Hold a track button, change the bank, release: HOLD TRACK stayed on and every Q-Link turn edited track 1 (confirmed) | `62d01b6` |
| UI-1 | high | `EvdevTouch::poll` dropped every event past 32 in a frame, lifts included: two fingers through a 200 ms stall left both controls held (confirmed) | `3255cdb` |
| UI-2 | high | A second down on a live pointer id overwrote it without releasing the old target | `3255cdb` |
| UI-8, MS-7 | low | A failed seqlock read left a torn engine view in the UI model (confirmed) | `3255cdb` |
| UI-10a | low | Lift and new contact in one evdev report read as a jump of the old contact; after SYN_DROPPED the slot was stale | `3255cdb` |
| UI-11 | low | Springs went to NaN at theme omega 600+ or a negative dt (confirmed) | `3255cdb` |
| MS-4 | med-low | Slot Save / Load while a project waited for its launch line wrote into the buffer holding it | `6e2fa2f` |
| MS-5, MS-6 | low | Test harness overruns and alloc-dealloc mismatch (ASan) | `221a47d` |

## Handed to the owner threads

*MVP* (engine, surface runtime, platform, storage). The MVP thread handed its whole share back to
the review thread, which fixed it in a second round on `main`, each with a test that fails before
(`test_engine_clicks`, `test_engine_robust`, `test_surface_robust`, `test_audio_alsa`,
`test_platform_power`; `kern-launch.sh` through shellcheck and a fake engine):

| ID | Sev | Finding | Status |
|---|---|---|---|
| AU-2 | high | XY throw (`buses.cpp` `throw_`) and delay feedback step unsmoothed; the click repeats in every echo (+57 dB HF in the tail, confirmed) | **Fixed** `e462963`: throw glides in the block, feedback glides in 16-frame chunks (tail -24.4 -> -72.6 dBFS) |
| AU-3 | high | Switching a sounding track between melodic and drum machine moves its tail onto the drum bus in one block (+37 dB, confirmed) | **Fixed** `e5338d9`: per-track drum-bus share glides (+35.8 -> -1.5 dB) |
| AU-4 | med | Crossfader crossing 50% and back inside the cut fade snaps the fading machine to full gain (+18.6 dB); no hysteresis at the centre | **Fixed** `0f3e294`: fades swap on re-adopt, side switches at 0.5 / 0.48 (+18.6 -> -1.3 dB) |
| AU-5, IO-7 | med | Save and autosave copy up to 880 KB in one render block (64 tracks); `cpu_load` excludes the view build | **Fixed** `bda5220`: the copy runs over blocks, at most ~128 KiB each, again from the start after an edit; 8 tracks still in one block. Load measured after the publish |
| AU-6 | med | ALSA: 10 empty polls or EBADFD/EIO kills audio for the session; PREPARE after a good RESUME | **Fixed** `18016cb`: DROP, PREPARE, refill, else reopen every second; no PREPARE after a good RESUME. Tested on a scripted device, not yet on the Force |
| SF-3 | high | A panel read/write error is never recovered: pads, LEDs and OLEDs dead until restart; may spin at SCHED_FIFO | **Fixed** `d335aba`: `SurfacePort::close`, holds released, reopen every 2 s |
| SF-4 | med-high | A second press on a held pad (panel + screen) overwrites its state: XY stays on; a screen press without release blocks the mode buttons | **Fixed** `d335aba`: one hold per control across panel and screen; a (re)attached kern-ui releases the old one's presses |
| SF-5 | med | rawmidi short writes drop the tail after the encoder marked it sent; the exit `clear()` is 5.2 KB, past the 4 KB buffer, and can cut an OLED frame | **Fixed** `fc947f2`: a pending tail holds new frames back until it drains; the exit clear drains up to 500 ms |
| IO-3 | high | The crash-recovery offer is not kept across a second crash, and Recover loads the newest autosave, which may be the new session's | **Fixed** `ef9cb18`: the offered autosave is copied to `autosave/recover.kern`, `session.cfg` keeps `recover=1` until answered |
| IO-4 | med | `session.cfg` names the queued project when its file is read, not when it opens: a crash in that window reopens the wrong project | **Fixed** `ef9cb18`: the engine sends `StorageOp::Opened` after the swap |
| IO-5 | med | If the autosave crashes the engine, the crash-loop guard ends the set instead of trying the saved file | **Fixed** `9d4bdf2`: the second crash within 120 s restarts without `--restarted`; the third ends the session |
| IO-6 | med-low | Autosave fallback tries the newest slot last and can load content older than the project file | **Fixed** `e3e73ed`: newest by file time, none older than the project's file |
| IO-9 | low | Duplicate copies a broken file byte for byte, ignoring a good `.bak` | **Fixed** `e3e73ed`: copies whichever of the file or its `.bak` opens, byte for byte |
| MS-8 | low | The detached wavetable-build thread can outlive `main` at exit | **Fixed** `f247ae4`: joined on every way out of `main`, stopping between two tables |
| SF-6 | low-med | One power-key press ends the set | **Fixed** `1e997aa`: the owner picked a 1.5 s hold (RV6) |
| AU-1b | high | A NaN made inside the DSP still silences for good: the final scrub zeroes the output, not the state | **Fixed** `2650f91`: the next block finds the module (a track's voices or chain, drum bus, delay, long delay, chorus, reverb, hall, master), clears it, logs it, toasts "Audio reset: <module>"; no allocation. `tests/test_machines_nan.cpp` |
| AU-7 | low | Pending-event and event queues drop whole steps when full (8 tracks of 16-hit retrigs) | **Fixed** `ed544cf`: `kMaxPend` 4096; a full queue gives a step's trig the place of the latest retrig/arp/repeat hit; a full event table keeps the rest for the next block and its last `kMaxTracks` rows for step trigs; `steps_dropped()`, `hits_dropped()`, `events_late()`. `tests/test_engine_queues.cpp` (64 tracks of 16-hit retrigs: no step dropped) |
| AU-8 | low | Hat choke and p-locks act at block start, up to 63 frames (1.4 ms) early | **Choke fixed** `c668a6c` (`Hat::choke(frame)`, `tests/test_machines_hatchoke.cpp`). **P-locks open**: a step trig's locks are resolved for its whole block, so the previous note's last <=63 frames hear them. The fix splits the track's render at the lock frame (machine `render_add` and the insert chain twice, triggers before / after the split) and touches the block's hot loop in `Engine::render`; not a contained fix. Owner: MVP thread |

*Design* (`ui/app/`, `ui/main.cpp`). **Fixed** by the design thread on `main` in `c9dd2dd` (UI-5 mostly
by `c3ddcb4`; the rest of it was the UI-4 id collision), with tests:

| ID | Sev | Finding | Fix proposed |
|---|---|---|---|
| UI-3 | med | During a peek the leaving page (veiled) still takes touches: a step tap fires mute or solo on the hidden mixer | Only the current page's slot is hittable |
| UI-4 | med | Per-finger state indexed by `p.id & 3`: ids 1 and 5 collide, a pad stays pressed | Index by `p.id` (0..9) |
| UI-5 | med | Screen Q-Link Untouch re-evaluates `screen_lock`: a knob touch can stay on | Remember `touch_sent_[slot]` at press |
| UI-6 | med-low | Context-menu items (Clear track, Delete slot) fire on touch-down | Commit on up over the same item |
| UI-7 | med-low | ~2 s of dead touch with no overlay after the engine dies; counters not reset on detach | Detach at once when `engine_pid` is gone; reset counters |
| UI-9 | low | Moves in one frame share a timestamp: the project-list fling is ~16x too fast | Velocity per frame in `update()` |
| UI-12 | low | Counts and indices from shm used unclamped (`proj_count`, `selected_track`) | Clamp once after a good read |

*PolyWerk*: WK-1 (high: a POLYWERK track can stay silent for good when the pool was full at a project
switch; apply PolyWerk tracks last and retry `acquire()` in render), WK-2 (high, confirmed: tables
built after the first `prepare` are never used, so presets play Classic until a knob moves), WK-3 (med:
tempo-synced LFOs run at 120 BPM; implement `set_tick_frames`), WK-8 (med-low: LFO DEST can modulate
PRESET and swap the patch every block), WK-9 (low: a full gate or event table drops note-offs; stuck
voices). **Fixed** in 883677c, with tests (test_engine_werk, test_machines_polywerk test_review).

*STRATA port*: WK-4 (med, confirmed: the master looper clicks at its seam every cycle; record a seam
and crossfade it), WK-5 (med, confirmed: clearing a newly armed take hard-cuts the loop still
playing), WK-6 (med: loop resync jumps without a crossfade after a tempo nudge), WK-7 (med-low: echo
freeze loop has no seam crossfade), WK-10 (low: tape stop pressed again during its release fade
clicks). **Fixed** together (STRATA port, RV5): the looper and the freeze record a short tail
behind the loop and fade from it into the head after every wrap; a looper resync that moves the
read crossfades; a clear fades whatever is heard; a tape stop pressed again during its release goes
on from where it is. Tests: test_machines_seams (each fails on the old code), test_machines_tapestop.

*Presets*: IO-8 (low: a project from a newer build loses unknown chunks when an older build saves it;
every new `Project` field must also go into `snapshot_to_storage`, tested through SAVE).

## Tests added

`tests/test_engine_robust.cpp`, `tests/test_surface_robust.cpp`, `tests/test_ui_touch_robust.cpp`,
`tests/test_audio_alsa.cpp`, `tests/test_platform_power.cpp`, and click cases in
`tests/test_engine_clicks.cpp`. Each fails on the code before its fix. `make test`: 47 of 47 binaries
pass at `221a47d`; 61 of 61 at `f247ae4`.
