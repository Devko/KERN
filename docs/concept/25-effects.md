# 25: Effects

Read after [08](08-interaction-model.md), [13](13-presets.md) and [14](14-machines.md). On 2026-12-13 the owner
said effects are still a gap: per-track effects, global effects, big reverbs, several reverb and delay types,
a long delay, effect stacking; and that distortion and the other standard effects should be there too,
configurable, with presets. This document is the design; the owner picked its recommended scope on 2026-12-13
(§9). Paths without a folder are relative to `kern/`. Work items: FX1-FX10 (BACKLOG §2.5a).

## 1. What KERN has today

| Where | What | Code |
|---|---|---|
| Track strip (fixed order) | DRV drive, filter or TON, LOF lo-fi, duck, WID width, SLAP (a short echo), level, pan | `machines/chain.hpp` |
| Send A | Classic stereo delay (enaga-dsp, clean, linear interpolation), or STRATA's LONG delay (up to 12 s, wow, diffusion, freeze) | `machines/buses.hpp`, `ambient.hpp` |
| Send B | STRATA's HALL reverb since SN20 (the classic reverb is still in, unheard); duck, drive and low-pass on the return | same |
| Send C | Two-line chorus, one sine | same |
| Master | DJ filter, kill EQ, glue COMP, PSH, WRM, CLP, limiter, MNO, drum bus | same |
| MASTER pads | 14 perf FX with DEPTH and TIME (LV35) | `core/perffx.cpp` |

What is missing: a choice of effect per slot, any per-track effect beyond the fixed strip, more than one
reverb or delay at a time, a big reverb, the standard insert effects (EQ, compressor, distortion, phaser,
flanger ...), and effect presets. The sends are three fixed effects with a mode switch each.

## 2. Routing

```
machine -> STRIP (DRV, filter / TON, LOF) -> INSERT 1 -> INSERT 2 -> duck -> WID -> SLAP -> level, pan
                                                                                 |-> dry -> master bus
                                                                                 '-> SEND A B C D (post-fader)
RETURN A..D:  effect -> LOW CUT / HIGH CUT -> duck -> LEVEL -> master bus
              FEED: A -> B, B -> C, C -> D (forward only, so no loop; today's delay-to-reverb is A -> B)
MASTER:       DJ filter -> kill EQ -> MASTER FX 1 -> MASTER FX 2 -> COMP -> PSH -> WRM -> CLP -> limiter
```

- **Inserts.** Two slots a track, after the strip's filter and lo-fi, so the strip stays the track's
  channel and the slots are its effects. The order of the two can be swapped. The line input's strip gets
  the same two slots.
- **Returns.** Four, A-D, each holding one effect of any return type (§3). Defaults: A DIGITAL delay, B HALL,
  C CHORUS, D OFF. An old project loads with A, B, C as it sounds today (DIGITAL or LONG by its
  `delay_mode`, B HALL, C CHORUS) and D OFF: bit-exact against the golden renders.
- **Master FX.** Two slots before the glue compressor, so COMP and the limiter catch what they add.
- **Stacking limit.** 2 inserts a track, 1 effect a return plus forward FEED, 2 on the master. The longest
  path a sound can take: strip, 2 inserts, a return, up to three FEEDs, 2 master slots. The file and the
  engine hold up to 4 slots a strip (§7), so going to the Force's size later is a count, not a format change.
  Two, not four, because a page of 8 Q-Links is one slot, two slots already make SOUND six banks deep, and
  CPU (§4) runs out before slots do.
- **Perf FX** on MASTER's pads stay as they are.

## 3. The effects

Every effect is a descriptor in a registry, like the machines (14, ADR-0012): a stable key, name, category,
up to 6 parameters (name, unit, range, default, curve), a cost class (§4), memory, and where it may go
(insert, return, master). One module per effect; adding one touches no table elsewhere.

**Standard knob places.** Within a category a knob means the same thing in every type, so a hand that knows
TAPE knows DUB: Q1 TYPE, Q8 MIX (inserts) or LEVEL (returns); delays Q2 TIME (tempo divisions; a SYNC / FREE
switch on the screen's TIME cell for milliseconds), Q3 FDBK, Q4 TONE; reverbs Q2 DECAY, Q3 PRE, Q4 TONE, Q5 MOD; drives Q2 DRIVE, Q3 TONE, Q4
CHAR (the curve); modulation Q2 RATE (synced), Q3 DEPTH, Q4 FDBK or SHAPE.

| Category | Type | What | Q2-Q7 | Goes on | Cost | Phase |
|---|---|---|---|---|---|---|
| DELAY | DIGITAL | Clean stereo or ping-pong delay (today's send A) | TIME FDBK TONE PING WIDTH DUCK | I R | S | MVP (wrap) |
| | TAPE | Tape echo: wow and flutter, saturation and darkening in the loop, age | TIME FDBK TONE WOW SAT AGE | I R | M | MVP |
| | LONG | STRATA's long delay: division x 1-8, up to 12 s, diffusion, freeze (today's LONG mode) | TIME FDBK TONE MULT WOW DIFF | R | M | MVP (wrap) |
| | DUB | Bucket-brigade echo: band-limited, saturating feedback that self-oscillates | TIME FDBK TONE DRIVE MOD SPRING | I R | M | 2 |
| | REVERSE, MULTI | Reversed echoes; four rhythmic taps | | I R | M | 2 |
| REVERB | HALL | STRATA's modulated hall (today's send B) | DECAY PRE TONE MOD SIZE SHIMMER | R (I) | L | MVP (wrap) |
| | PLATE | Dense, bright plate (Dattorro's published topology, KERN's own code) | DECAY PRE TONE MOD DIFF WIDTH | R (I) | L | MVP |
| | SPACE | The big one: decays 2-60 s, FREEZE, shimmer, heavy modulation | DECAY PRE TONE MOD SHIMMER FREEZE | R | L | MVP |
| | ROOM | Short room, early reflections in front | DECAY PRE TONE SIZE ER WIDTH | R (I) | M | 2 |
| | SPRING, GATED | Dub spring; gated 80s / techno tail | | R (I) | M | 2 |
| MOD | CHORUS | Today's two-line chorus (send C) | RATE DEPTH | I R | S | MVP (wrap) |
| | ENSEMBLE | Three-voice ensemble chorus (the DSP thread's pick) | RATE DEPTH VOICES TONE | I R | S | MVP |
| | FLANGER | Through-zero optional | RATE DEPTH FDBK MANUAL | I R | S | MVP |
| | PHASER | 4 to 12 stages | RATE DEPTH FDBK STAGES | I R | S | MVP |
| | TREMOLO | Tremolo and auto-pan, synced shapes | RATE DEPTH SHAPE PAN | I | S | MVP |
| DRIVE | DRIVE | Warm overdrive: asymmetric soft clip, tone after | DRIVE TONE CHAR BIAS | I M | S | MVP |
| | DISTORT | Fuzz, hard clip, foldback, rectify (CHAR), 2x oversampled | DRIVE TONE CHAR GATE | I M | S | MVP |
| | CRUSH | Bits, rate, jitter, anti-alias off or on | BITS RATE JITTER TONE | I M | S | MVP |
| | TAPE SAT | Tape saturation, head bump, hiss off | DRIVE TONE BUMP FLUTTER | I M | S | 2 |
| FILTER | EQ | 3 bands (low shelf, bell, high shelf) plus low and high cut | LOW MID FREQ HIGH LOCUT HICUT | I M | S | MVP |
| | AUTOFILT | LP / BP / HP 24 dB, synced LFO and envelope follower | CUT RES MODE RATE ENV DEPTH | I M | S | MVP |
| | COMB | Tuned comb / resonator to the scale | NOTE FDBK TONE SPREAD | I R | S | 2 |
| DYNAMICS | COMP | Compressor; sidechain from the kit's duck (the kick) | THRESH RATIO ATTACK RELEASE GAIN SC | I M | S | MVP |
| | GATE | Gate, and TRANCE GATE: a 16-step synced pattern | | I | S | 2 |
| | TRANSIENT | Attack and sustain shaper | | I | S | 2 |
| SPECIAL | RING, SHIFT, STUTTER, GRAIN | Ring mod, frequency shifter, synced stutter, grain delay | | I R | M | 2 |

I = insert, R = return, M = master slot; (I): allowed on an insert, counted heavy (§4). The strip's own
DRV, filter and LOF stay where they are, so a track has drive and a filter without spending a slot.

**Sources.** KERN's own code on enaga-dsp's primitives (MIT, already vendored). PLATE and SPACE use the
tank topology Jon Dattorro published (J. Audio Eng. Soc. 45(9), 1997), written from the paper. Where outside
code helps, only permissive licences: Mutable Instruments' eurorack code, Signalsmith DSP for
interpolated delay lines, Airwindows as the reference for TAPE and DRIVE character, all MIT [A91]. No
GPL or LGPL code (DaisySP-LGPL's reverb is out): KERN may be published.

## 4. CPU and memory

The block is 64 frames, 1,451 us. `Engine::kCpuGuard` is 70 %. Today's sets peak at about 19-26 % of the
block on the owner's Force, and four POLYWERK tracks add about 26 % [A39] [A90].

- **Cost per type** [A90] [A128] [A152]: each type's mean time at its dearest setting, in hundredths of a percent of the
  block, measured with `--fx-bench` on the Force ([58 §3](58-fx-budget.md#3-the-bench)). OFF, and MIX 0 once the tail has died, cost 0. (The classes S 0.5 %, M 2 %, L 8 % of the first design are gone.)
- **FX budget: 30 % of the block**, all slots together, summed from the types' costs; the defaults (DIGITAL, HALL,
  CHORUS) use about 2.8 %. An edit that would pass the budget is refused with a toast ("FX FULL: 30.4 % OF 30 %"), as the
  fifth POLYWERK is. **Live check**: an edit that adds cost is also refused when the audio thread's recent peak plus that
  cost would pass 70 % (`FX FULL: CPU 66 % + 5.1 % PAST 70 %`), so the guard that stops AddBank also stops FX past it.
- **Heavy inserts** (any reverb, LONG) come from a pool of 4.
- **Headroom when it is needed**: the returns can move to a worker core, as [04 §2](04-performance.md#2-cpu-budget)'s fork-join plan draws
  (reverb on core 1, delay on core 2). Not in the MVP.
- **Memory**, all taken at start, nothing on the audio thread: each return owns buffers for its largest
  type (LONG 12 s stereo 4.2 MiB, SPACE about 2 MiB), about 25 MiB for four; insert delays from a pool of
  16 lines of 4 s stereo (22 MiB), insert reverbs from the pool of 4 (8 MiB); small effects live in the
  slot. About 55 MiB of the 1.9 GB free with MPC stopped [V:S13].
- The costs are the Force's (FX8, 2026-12-15); 14's MR4 cost budget uses the same numbers.

## 5. Controls on the panel

ADR-0010: printed labels first. The Force's mixer reaches returns and master from the mixer [V:S14 p.30,
p.211]; EDIT opens the selected track, MASTER the master, MIXER the sends (08 §4).

| Where | Gesture | What |
|---|---|---|
| Track inserts | EDIT (SOUND), KNOBS to bank 5 INSERT 1 or 6 INSERT 2 | Q1 TYPE, Q2-Q7 the effect, Q8 MIX. TYPE fully left is OFF |
| Pick a type | Touch and hold Q1 on any slot bank | The pads become the effect picker, as the machine browser is ([14 §7](14-machines.md#7-finding-a-machine-live)): rows 1-7 the categories (DELAY, REVERB, MOD, DRIVE, FILTER, DYNAMICS, SPECIAL), the current type lit; row 8 BYPASS and the slot's presets. A tap loads it, lifting Q1 closes. Turning Q1 steps through the types too |
| Effect presets | SHIFT + LOAD with a slot bank on the knobs | The preset browser ([13 §5](13-presets.md#5-controls)) on that slot: the jog loads, push keeps, a mode button cancels; SAVE saves the slot as a user preset |
| Bypass | Q1 held, the BYPASS pad (row 8) | The slot on or off, its settings kept; the TYPE's OLED shows BYP. Not SHIFT + touch: that is D4's saved value (G10), which now also reaches an insert's knobs (FX4b, [40 §5](40-effects-backlog.md#5-fx4b-what-is-done)) |
| Swap 1 and 2 | Touch only: drag one insert row over the other on SOUND | Rare, so no panel gesture |
| Send amounts | MIXER, KNOBS cycles LEVEL, PAN, SEND A, SEND B, SEND C, SEND D | Eight tracks at once, as the Force's mixer. SOUND's bank 3 keeps SEND A-C beside PAN, DUCK and the LFO; SEND D is on MIXER and the screen |
| Returns | MASTER, KNOBS cycles MASTER, MASTER 2, then RETURN A-D, MASTER FX 1-2 as bank 3 onwards | A tap on MASTER while MASTER is up jumps to RETURN A, the next tap back (UI38). Q1 TYPE, Q2-Q6 the effect, Q7 FEED (to the next return), Q8 LEVEL; hold KNOBS shows the banks, a touched Q-Link picks one |
| Freeze | Today's delay freeze perf FX | Takes return A's, or SPACE's FREEZE where a return holds SPACE (built: FX4 below) |

MASTER's set-up bank (bank 2 after WM7: COMP, WARMTH, DLY TIME, DLY FDBK, REV SIZE, REV TONE, LOOP MIX, FX
GLIDE) keeps DLY TIME, DLY FDBK, REV SIZE and REV TONE as shortcuts; they follow what returns A
and B hold (A's Q2 and Q3, B's Q2 and Q4) and take that effect's names. Insert and return parameters are
ordinary parameters: step locks (G1), PERFORM macros, scenes A / B with the crossfader, and motion capture
(LV34) reach them without new code paths. TYPE itself is not lockable.

## 6. On the screen

- **SOUND**: the bank list grows to six rows; rows 5 and 6 read "5 INSERT 1 · TAPE" with a small picture
  of the effect (echo taps, a decay curve, a transfer curve for drives, the EQ curve). The bank on the
  Q-Links takes the room as today. A tap on TYPE opens the touch picker sheet (categories, FAV, presets),
  the same sheet as the machine browser's.
- **MIXER**: right of the eight strips, four RETURN strips A-D (type, LEVEL fader, meter, FEED) before
  MASTER BUS, and a MASTER FX row under MASTER. Tapping a return puts its bank on the Q-Links.
- **OLEDs**: name and value as for any bank; Q1 shows the type name.

## 7. Storage

- **Track inserts** are part of the sound: they live with the track's voice in the kit ([21](21-kits-and-sections.md), SQ10), so a kit
  change at the line swaps them, the old tails faded over 50 ms. A track preset (`.kpre`) carries its
  inserts; loading one replaces them. Sends stay mix, not sound (13 §2), and are not in presets.
- **Returns and master FX** are the project's mixer, as `SendSettings` is today.
- **File**: new chunks for a track's slots (live and per kit) and for the returns, FEED and master slots,
  each slot as the effect's key, a bypass bit, MIX and its parameter bytes. Keys, not numbers, as MR2 did
  for machines, so an effect this build lacks is recognised and reported (FX1 loads it OFF). A file
  without these chunks plays as today (§2). FX1's chunk names are in §8.
- **Effect presets**: factory presets per type compiled in (3-8 each: "Dub 3/16", "Slapback", "Big Plate",
  "Cathedral 30 s", "Fuzz", "8-bit"...); user presets as `KERN-DATA/Presets/FX/<TYPE>/<name>.kfx`, a text
  file like `.kpre`. One preset model for machines and effects (13).
  FX7 built the factory presets, the picker pads and the `.kfx` text format; the card scan and the browser are
  FX7b ([40 §4](40-effects-backlog.md#4-fx7-effect-presets)). **Track presets carry their two inserts**
  (2026-12-14, [13 §8](13-presets.md#8-inserts)), not the sends, returns or master.

## 8. Work and order

| Step | What | Depends on |
|---|---|---|
| FX1 | Effect registry and slots in the engine: 2 inserts a track, 4 returns with FEED, 2 master slots; today's DIGITAL, LONG, HALL, CHORUS wrapped as types; the file chunks; old projects bit-exact | - |
| FX2 | The asked-for types: TAPE delay, PLATE, SPACE reverb, ENSEMBLE | FX1 |
| FX3 | The standard inserts: EQ, COMP, DRIVE, DISTORT, CRUSH, AUTOFILT, PHASER, FLANGER, TREMOLO | FX1 |
| FX4 | Panel: SOUND banks 5-6, the pad picker, MIXER SEND C / D, MASTER's RETURN and MASTER FX banks, bypass | FX1 |
| FX5 | Screen: SOUND insert rows and pictures, MIXER return strips, the touch picker | FX4 |
| FX6 | CPU budget with the refusal toast, the heavy pool | FX1 |
| FX7 | Effect presets: factory sets, `.kfx`, the browser on a slot | FX2, FX3 |
| FX8 | Force bench: every type's p99 cost, the budget checked | FX2, FX3 |
| FX9 | Phase 2 types: DUB, REVERSE, MULTI, ROOM, SPRING, GATED, TAPE SAT, COMB, GATE / TRANCE GATE, TRANSIENT, RING, SHIFT, STUTTER, GRAIN | FX8 |
| FX10 | Returns on a worker core, or 3-4 inserts a track, if FX8 shows room or need | FX8 |

FX1 first, then FX2 and FX4 together (the owner hears the new reverbs and delays from the panel early),
then FX3, FX5, FX6, FX7 and FX8. Each step lands with `make test` and a Force build.

**FX1 as built (2026-12-13).** `machines/fx_slot.hpp` (the slot data, the registry, the edits) and
`machines/fx.hpp` (the engines, the pool, `FxUnit`). Where it differs from the plan above:

- Returns A-C stayed the mixer's own delay, HALL and chorus in FX1; FX2 made them slots (below).
- The pool holds 8 DIGITAL, 2 LONG, 4 HALL and 8 CHORUS engines (about 19 MiB of lines, all taken at
  start). A type whose pool is spent leaves the slot silent and `Mixer::fx_refused()` says so; FX6
  makes that the toast and sizes the pool from FX8's bench.
- An engine given back holding sound (a type changed while its tail rang) is zeroed 64 KiB a block
  before another slot may take it; the panic clears every slot that ran and holds them as wires
  meanwhile, as it does the sends.
- MIX on an insert: dry and wet both full at 64, the dry going out above it, the wet below; MIX 0 is
  the dry track. An insert is stereo, so a mono track runs as a pair while one runs: WID on a mono
  track is not heard then.
- Slot parameters are bytes in `Track::fx` and `Project::fx_return` / `fx_master`, set with
  `Cmd::FxSet` (`ipc/commands.hpp`), not track parameters: step locks, scenes and macros on them come
  with FX4, where the parameter space grows. FX edits are not undoable yet.
- File version 11: `FXTR` (a track's slots and SEND D), `FXKT` (a stored kit's track's), `FXPR` (RETURN
  A-D, MASTER FX 1-2), written only when set, so a project without slots writes the bytes it wrote
  before. A type this build lacks loads OFF and is counted (`ProjectReadNotes::fx_missing`).

**FX2 as built (2026-12-13).** `machines/fxdsp.*` holds the new engines. Where it differs from the plan:

- RETURN A-C are slots whose OFF is **STOCK**: the mixer's own delay (or LONG), reverb (or HALL) and
  chorus, set from MASTER exactly as before, with the freeze, the throw, the reverb duck and the rumble
  stage. Any other type takes that return's bus and the stock effect rings out unfed. A slot on B goes
  through the same duck and rumble. BYPASS on a return stops its feed and lets it ring out at its LEVEL
  (a stock return the same). A STOCK return is OFF on TYPE's knob only in name: the screen (FX5) names
  the stock effect. The NOCTURNE excerpt renders byte for byte as on main.
- FEED (`FxSlot::feed`, `FxField::feed`) is the wet before LEVEL into the next return's bus, as the
  stock delay's "to reverb" is: LEVEL 0 with FEED up is a delay heard only through the reverb. FEED A on a
  stock A adds to its "to reverb". With FEED B up, C runs after B (so B can feed it) and the chorus's own
  "to reverb" is then not heard.
- HALL's knobs follow §3 now: DECAY PRE TONE MOD SIZE SHIM. The low cut is fixed at send B's 180 Hz.
- New types: TAPE (one loop, two heads, wow and flutter, the loop low-cut, darkened and saturated; past
  FDBK 1 the saturation holds a self-oscillating roar), PLATE and SPACE (the tank of Dattorro's 1997
  paper, KERN's own code; SPACE at 2.2 times the size, 2-60 s, slow deep modulation, an octave-up
  shimmer in the loop, FREEZE), ENSEMBLE (three swept voices a side and a vibrato, string-machine
  style). SPACE is a return type only. Desktop cost per block, against HALL at 1: DIGITAL 0.3, TAPE 0.6,
  LONG 0.7, PLATE 0.9, SPACE 1.7, CHORUS 0.4, ENSEMBLE 0.7 [A90]; FX8 measures the Force.
- The pool adds 4 TAPE, 4 PLATE, 2 SPACE and 8 ENSEMBLE engines: 22.7 MiB of lines in all.
- Not yet on a slot: the stock delay's freeze and LONG hold (a perf FX), SEND THROW's feedback move and
  MASTER's DLY / REV shortcuts act on the stock effects only; FX4 points them at the slot. The kick duck's
  release in note values moved to FX4 (it needs a knob).

**FX3 as built (2026-12-13).** `machines/fxinsert.cpp`: FLANGER, PHASER, TREMOLO, DRIVE, DISTORT, CRUSH,
EQ, AUTOFILT, COMP with §3's knobs. Where it differs from the plan:

- These are **processors** (`FxDesc::processor`): their wet is the whole signal changed, so MIX crossfades
  (0 the dry, 127 the effect alone, the default; FLANGER and PHASER default to 64, where the notches are
  deepest). Delays, reverbs, CHORUS and ENSEMBLE keep FX1's law (both full at 64).
- COMP's SC is the kit's duck curve (the kick's, `Mixer::begin_block`), handed to every engine through the
  pool: SC up pumps the insert with the kick, as the strip's duck does, but after the compressor.
- DISTORT runs its shaper at twice the rate (a 4-pole band limit up and down); CHAR picks FUZZ, CLIP,
  FOLD or RECT. DRIVE and DISTORT bring their level back by 2 / sqrt(DRIVE), held between 0.4 and 1.
- TREMOLO and AUTOFILT's RATE are tempo divisions, free-running (not locked to the bar). AUTOFILT is two
  state-variable stages (24 dB), RES on the second; ENV follows the input, either way.
- Desktop cost per block against HALL at 1: TREMOLO, DRIVE, COMP 0.3, CRUSH 0.2, EQ 0.5, FLANGER and
  AUTOFILT 0.6, DISTORT 0.7, PHASER 1.4 (PHASER and DISTORT are class M) [A90].
- The pool adds 8 FLANGER, 8 PHASER, 8 TREMOLO, 16 DRIVE, 8 DISTORT, 8 CRUSH, 24 EQ, 8 AUTOFILT and 16
  COMP engines (144 in all, still 22.7 MiB of lines: the processors hold none but FLANGER's 16 ms).

**FX4 as built (2026-12-13).** The panel reaches every slot. `ipc/fx_panel.hpp` lays the knobs out,
`engine/fx_engine.cpp` names and values them in the view (`EngineView.fx_knob`), so the surface, the screen
and kern-vsurface carry no effect code; `personalities/step/fx_panel.cpp` and `fx_pick.hpp` are the panel.
Where it differs from §5:

- **Banks.** SOUND's KNOBS cycles SOUND, FILTER, FX, TRIG, INSERT 1, INSERT 2. MASTER (and XYFX) cycles
  MASTER, MASTER 2, RETURN A-D, MASTER FX 1-2; hold KNOBS and touch Q1-Q8 picks one as before. MIXER's
  KNOBS cycles LEVEL, PAN, SEND A, B, C, D; SEND C is the chorus send (`Cmd::NudgeSend` a = 2), SEND D
  the track's `FxSlot` send (`Cmd::FxSet`).
- **Knobs.** Q1 TYPE (two detents a type, fully left OFF, STOCK on RETURN A-C), Q2-Q7 the type's six
  parameters, Q8 MIX on inserts and master FX, LEVEL on returns. On RETURN A-C, Q7 is FEED, so the sixth
  parameter (SPACE's FREEZE) is reached by the freeze perf FX, not a knob. A STOCK return shows MASTER's
  own knobs: A's Q2 / Q3 are DLY TIME / DLY FDBK, B's Q2 / Q4 REV SIZE / REV TONE. Turns go as
  `Cmd::FxSet` b = 2 (detents, the size of a turn), so fine and fast turning work as on other knobs.
- **Picker.** Q1 held on a slot bank lights the pads: rows 1-7 the categories in §5's order, a type a
  pad, the current one full (blinking when the pool refused it), the others the slot can hold dim; row 8
  pad 1 BYPASS (amber when on), pad 8 OFF / STOCK. A tap loads the type; lifting Q1 closes. The places
  come from the engine's catalogue, so a new type gets a pad with no panel edit. The preset row waits
  for FX7.
- **Shortcuts.** MASTER 2's DLY TIME / DLY FDBK turn return A's Q2 / Q3 when A holds a type, REV SIZE /
  REV TONE turn B's Q2 / Q4, and their OLEDs take that effect's names and values.
- **Freeze and throw on slots.** The delay freeze perf FX holds a delay type on A (input off, FDBK full;
  TAPE a little under, so it does not roar) and FREEZE on a SPACE return; SEND THROW's feedback ride
  raises A's FDBK on a slot as on the stock delay. Both act on a copy the engine hears, so the stored
  slot is untouched when they let go.
- **Stock delay and chorus upgraded** (owner's pick, 2026-12-13): `machines/stockfx.hpp`, KERN's own code
  on enaga-dsp primitives (MIT). The delay (send A and DIGITAL) reads its lines with Hermite
  interpolation (no zipper on TIME moves) and its loop darkens softly: the TONE low-pass, a 150 Hz
  one-pole low cut and a cubic soft clip, so high feedback stays round instead of building bass or
  clipping. The chorus (send C and CHORUS) is two swept voices a side (7 ms and 11 ms, the second at
  0.73 times RATE, the sides a quarter and a half cycle apart), Hermite reads, about the old level
  (+0.2 dB). Old projects sound different on sends A and C; the golden renders `mixer/*` were re-pinned
  (machines/QUALITY.md).
- **Since** (FX4b, 2026-12-14, [40 §5](40-effects-backlog.md#5-fx4b-what-is-done)): the duck's release in note
  values, undo, and step locks, scenes, macros, motion and D4's saved value on a track's inserts. The
  screen's slot pictures and touch picker are FX5.

**FX5 as built (2026-12-13).** `ui/app/fx_view.*` (the pictures, the type sheet), SOUND
(`ui/app/sound.cpp`), MIXER (`ui/app/mixer.cpp`), the strip's tabs. Screens: `kern/ui/tools/fx-gallery.sh`.
Where it differs from §6:

- **SOUND**: rows 5 INSERT 1 and 6 INSERT 2 sit under the four banks as legend rows: the type, a small
  picture, MIX, BYP (amber) and FULL (red). With an insert on the Q-Links the four banks fold to their
  legend rows and the insert takes the page (the other insert one row); its TYPE cell shows the type
  large with a large picture. A tap on a row brings it to the Q-Links (KNOBS presses), a tap on TYPE
  opens the type sheet, the other cells drag as their Q-Links turn. FX / SENDS names the return each
  send feeds and what it holds ("TO A · TAPE").
- **Pictures** are drawn from the category and Q2 / Q3: echo taps (TIME, FDBK), a decay (DECAY, PRE),
  two swept voices (RATE, DEPTH), a transfer curve (DRIVE), a response (corner, peak), a gain curve
  (threshold, ratio), a staircase.
- **The type sheet** is the pads' picker on the screen, in the pads' places (rows 1-7 the categories,
  row 8 BYPASS and OFF / STOCK): it shows itself while Q1 is held on a slot bank, so the screen names
  the lit pads, and closes when Q1 lifts; opened by a tap, a tap that picks closes it. The preset row
  waits for FX7.
- **MIXER**: no return strips (eight 120 px strips and the master column fill the 1280 px). KNOBS on
  SEND C / D turns the strips' send rows into SEND C / D. In MASTER, a RETURN or MASTER FX bank on the
  Q-Links takes the MASTER FX block (TYPE with its picture, then its knobs), and the scope's cell beside
  WARMTH lists RETURN A-D and MASTER FX 1-2 (type, LEVEL or MIX, BYP, FULL; the one on the Q-Links
  reversed); a tap on a line opens its type sheet. The scope is gone from MIXER.
- The strip's tabs are six where the engine has the slots: SOUND, FILTER, FX, TRIG, INSERT 1, INSERT 2;
  LEVEL .. SEND D on MIXER.

## 9. Decision for the owner

**Decided 2026-12-13**: the owner picked the recommended shape. Recommended was: the model above, 2 inserts a track, 4 returns, 2 master slots, MVP = FX1-FX8. The other
shapes: a lean one (the three returns get a TYPE each, 1 insert a track: about half the work, no stacking on
a track) and the Force's size (4 inserts a track, 4 returns, 4 master: more pages and CPU for slots that a
64-track set cannot afford together).

## 10. Group buses (FX11), as built

2026-12-14, from the Force gap list ([§5](../reviews/2026-12-14-force-gap-list.md#5-sound-effects-and-mixing)):
several tracks on one fader with its own inserts, so a set can pull DRUMS or MUSIC down with one move.

- **Four groups**, G1-G4. A track is in none (the mix, as before) or one. Routing is the project's, not the
  kit's: a kit change leaves it. A group has a fader (a byte, 100 is 0 dB, 127 is +6 dB, a square below
  unity), a mute, and INSERT 1 and 2: the same slots as a track's (any insert type, MIX dry / wet, the pool
  of heavy engines and the 20 % budget of §4 are shared).
- **Where it sits.** `track -> its chain (strip, inserts, duck, WID, SLAP, level, pan) -> group bus -> INSERT 1
  -> INSERT 2 -> fader / mute -> mix`, before the drum bus and the returns. The track's sends (A-D) stay its
  own and are taken after the track's fader, so muting a group silences the dry sound and leaves what the
  track sends to the returns, as muting a fader does on a console that sends post-fader. A group at unity
  with no insert renders bit-exact against the same tracks in the mix; a project that uses none is
  unchanged to the sample.
- **A drum track in a group leaves the drum bus** (SN10): its dry sound goes to the group, so the group's
  inserts (COMP, DRIVE) do the glue there. The drum bus keeps the ungrouped drum tracks.
- **Moving a track** between groups cross-fades its dry sound over one block. The fader glides 0.3 of the gap
  a block (a mute is gone in about 10 ms); the inserts fade as a track's do.
- **Not in a group:** the line input (its own strip, stereo) and the RESAMPLE taps (they tap the track before
  the group). Both are open items.
- **Controls.** MIXER, KNOBS past SEND D: the GROUP page. A knob is a track: a turn picks NONE, G1-G4 (a group
  per two detents), the pad column is the same (bottom pad NONE, going up G1-G4). MASTER, KNOBS past MASTER
  FX 2: GROUPS (Q1-Q4 the faders of G1-G4; Q5-Q8 the mutes of G1-G4, a touch toggles, a turn right mutes), then
  GROUP INS 1 and GROUP INS 2: the inserts of the group the selected track is in (Q1 TYPE, Q2-Q7 the effect,
  Q8 MIX; Q1 held is the type picker). Select a track of the group first; a track with no group answers
  NO GROUP. The screen shows each strip's group (G1-G4) on MIXER.
- **File and view.** Project file version 13: chunk GRPS (the four groups' level, mute and slots, and the
  grouped tracks), written only when a group is in use; older readers skip it and play every track into the
  mix. View version 47 (`group_of`, `group_level`, `group_muted`, `group_fx_*`), Cmd::GroupSet and
  FxSet targets `kFxTgtGroup1/2`.
- **Screen (2026-12-14, [45 §4](45-touch-screens.md#4-groups-fx11)):** MIXER's GROUP page: four group columns with the engraved fader, M and the two inserts (a tap opens the type sheet on the group slot), and the track assign table. View 52 adds `group_ins_type`, `group_ins_bypass`.
- **Open:** groups in the scenes and
  the PERFORM macros (the fader and the mute as targets); undo for group edits (as FxSet's, none yet); a
  group solo; the line input in a group; `track_group` is indexed by track number, so a track delete, move or resize (no such command yet) must move it with the track; whether a drum track should keep the drum bus when it joins a group.

## 11. FX6, FX7, FX9, FX4b as built

2026-12-14: the CPU budget with its refusal toast (§4 as written, enforced for every edit), 13 more types
(FX9), factory effect presets on the picker's row 8 (FX7), undo of effect edits and the kick duck's release in
note values (FX4b, with SN10 / SN11's MASTERING, SIDECHAIN and choke groups), then the user presets on the card (FX7b) and
locks, scenes, macros and motion on the inserts (FX4b). What was built, what is left and
the numbers are in [40](40-effects-backlog.md).

## 12. Switching without clicks (FX14)

2026-12-14, Roland on the Force: switching an effect while a track plays clicks. Measured on the host
(`tests/test_engine_fxclick.cpp`): a held dark bass, one `Cmd::FxSet` or `Cmd::FxPreset` at a block boundary,
the peak above 5 kHz in the 12 ms after it against the steadier side (the method of `test_engine_clicks.cpp`).
Before: 184 of 447 type and bypass switches over 12 dB, up to +55 dB; every one of the 36 types and the stock
RETURN C chorus. The causes and what was done (`FxUnit`, `Mixer::return_c`):

- **A slot leaving cut its input.** OFF, bypass and a type change faded the wet over ~20 ms but fed the engine
  silence at once. A processor's wet is the signal itself (DRIVE, EQ, COMP, GATE ...), so the signal dropped out
  at the block and came back through the dry. An insert or master slot now keeps feeding its engine while the wet
  fades out; the dry and the wet cross over.
- **A new engine starts with empty lines.** A delayed copy of a held note (CHORUS, FLANGER, COMB, ROOM ...) then
  began at the signal's level, a step. The engine's input now fades in with the glide of the other gains (about
  20 ms) on a new engine, and out on a return that is bypassed or changes type (a return keeps its bypass
  behaviour: the feed stops, the wet rings out at LEVEL). The gain still moves on silent blocks, so a hit after a
  quiet start is not faded.
- **The stock chorus on RETURN C** ended and started its 13 ms lines on a step when a type took C, left it or the
  stock return was bypassed. Its feed now fades (`chorus_feed_now_`).
- **A preset gave every byte to the engine in one block** (filter coefficients, gains, times). A change of 24 or
  more counts in one block on the continuous bytes, or any change of a stepped FxCurve byte (a mode, voices, taps),
  now dips: the wet (and on an insert the dry crossing over) goes out, the bytes change unheard, the wet comes
  back, about 50 ms in all. A Q-Link's turn is a few counts a block and passes as before, as does a TIME division
  (the engines glide a time themselves).

After: 0 of 778 cases over 15 dB (the clean cases reach +12 dB, the master chain's own HF). A project in which no
slot is switched renders as before (the golden tests are unchanged). Not covered: a Q-Link's turn of one knob
(a few counts a block) goes to the engine as before, and an engine whose filter coefficients step once a block
may click on a dark held note; the Q-Link scan of `test_engine_clicks.cpp` does not cover the slots.

## 13. Ambient returns

On MASTER, cycle KNOBS to RETURN D. Hold Q1 to pick a type, then use pads 2–7 of the bottom row for
its factory presets. Raise SEND D on the source track. Q8 sets the wet level. On returns A–C, Q7
remains FEED and the preset supplies the sixth parameter.

| Picker row | Type | Q2 | Q3 | Q4 | Q5 | Q6 | Q7 on D |
|---|---|---|---|---|---|---|---|
| REVERB | HUGE | DECAY | PRE | DARK | MOD | FREEZE | WIDTH |
| REVERB | SHIMMER | DECAY | PITCH | DARK | AMOUNT | FREEZE | MOD |
| MOD | NIGHT | DECAY | RATE | DARK | MOTION | FREEZE | AMOUNT |
| DELAY | MOSAIC | RATE | MODE | SPAN | PITCH | SPREAD | FDBK |

HUGE, SHIMMER and NIGHT share eight modulated delay lines in `machines/fxatmos.cpp`. DECAY sets a
nominal 4–120 s decay. Turning DARK up removes more high frequencies on every pass. FREEZE or the
performance echo freeze stops new input, fixes the delays at whole samples and recirculates the tail
at unity without filtering or pitch changes. Release to resume the decay. Bypass also releases the
hold. Panic clears the stored sound.

SHIMMER mixes a fifth (+7) or octave (+12) into one feedback path. NIGHT moves both the interval
and the filter at RATE. STEPS cycles through +7, +12, +4, +7, +2, +9, +12, +5 semitones.
RANDOM draws from the same sequence. AMOUNT sets the shifted proportion.

MOSAIC writes the incoming stereo send continuously. RATE sets a slice from 1/64 through 1/8,
including 1/16 and 1/8 triplets. Both RATE clocks follow tempo and run locally while processing.
PITCH transposes grains up to two octaves either way. SPREAD scatters their stereo positions.

| MODE | What you hear | SPAN controls |
|---|---|---|
| LOOP | A captured slice repeats before the next capture | 2 to 8 plays |
| GLITCH | Short gated subdivisions, sometimes reversed | Maximum subdivision count |
| REVERSE | Each slice plays backwards | Half to all of the slice |
| MOSAIC | Earlier slices shuffled on the grid, some reversed | History up to 2 s |
| CLOUD | Eight overlapping grains with scattered start points | History up to 2 s |

### Measuring on the Force

All four reserve 800 basis points each until measured [A128], with two engines per type. The Force CPU measurement
remains open. From `kern/`, build the standalone ARM test with
`make TARGET=force "$PWD/build/force-gcc/tests/test_machines_fxatmos"`. On an idle Force, run
`KERN_FX_BENCH=1 ./test_machines_fxatmos` from the directory containing that binary. It opens no
audio device. It measures the DSP alone over 8,192 warm blocks per case and prints mean, p99, p99.9
and maximum as percentages of the 64-frame deadline for SPACE, the three new reverbs and all five
MOSAIC modes. Without the variable it runs the signal tests.

## 14. Performance and studio effects

Hold **TAPE STOP** on the MASTER performance pads to brake the stereo master. Q2 TIME sets the
brake length. Let go to spin back up from the current speed, then crossfade onto the live beat.
The spin takes a quarter of the brake time from a standstill, up to 250 ms. A second press during
the spin brakes again. Panic cuts the spin short. The transport keeps playing throughout.

The other effects use the usual slot controls. Hold Q1 on an insert, return or master FX bank for
the picker. Each new type has three factory presets on the bottom row. Q8 sets MIX or return LEVEL.

| Picker row | Type | Where | Q2 onwards |
|---|---|---|---|
| DYNAMICS | SQUASH | Insert, master | AMOUNT |
| DYNAMICS | TRANCE | Insert, master | PAT, RATE, DEPTH, FILTER, SMOOTH |
| DYNAMICS | MID SIDE | Insert, master | WIDTH, MONO, LOW, MID, SIDE |
| FILTER | RESONATOR | Insert, return | DEGREE, VOICES, DECAY, TONE, WIDTH |
| FILTER | VOCODER | Insert, return | NOTE, RELEASE, SHIFT, NOISE, BRIGHT |
| FILTER | VOWEL | Insert, return | VOWEL, RES, RATE, SWEEP |
| FILTER | BARBER | Insert, return | RATE, DEPTH, FDBK, WIDTH |
| FILTER | SPECTRAL | Insert, return | BLUR, SMEAR, DARK, WIDTH, FREEZE |
| SPECIAL | SHIFT | Insert, return | SHIFT, FDBK, TONE, SPREAD |
| DRIVE | FOLDER | Insert, master | DRIVE, BIAS, TONE, SYMMETRY |
| DRIVE | CASSETTE | Insert, master | WOW, FLUTTER, DROP, HISS, WEAR, DRIVE |
| MOD | ROTARY | Insert, master | SPEED, DEPTH, HORN, WIDTH, DRIVE |

### Playing the effects

- **SQUASH** splits the stereo input at 160 Hz and 2.8 kHz. AMOUNT brings up quieter detail and
  pushes peaks down in each band. At zero it passes the input unchanged.
- **TRANCE** shares GATE's eight 16-step patterns. It follows pattern position while playing, including
  a restart on a queued launch, and free-runs at tempo when stopped. DEPTH controls volume chopping.
  FILTER closes the low-pass on the gaps. For filter motion alone, turn DEPTH to zero.
- **RESONATOR** turns a hit into a triad, seventh or ninth. DEGREE moves its root in scale steps.
  It follows the project key and uses the same seven-note harmony as chord progressions for
  pentatonic and chromatic scales.
- **VOCODER** follows the spectrum of the signal arriving at the slot. Use a track insert for
  that track, or select VOCODER on RETURN D, enable INPUT 1/2 monitoring and raise its SEND D.
  Other tracks sent to D also modulate the carrier. NOTE tunes the built-in saw, NOISE blends in
  noise and SHIFT moves the synthesis bands. **VOWEL** sweeps A, E, I, O and U on the original
  signal. Set SWEEP to zero to move the vowel entirely by hand.
- **SHIFT** is the existing frequency shifter. SHIFT adds or subtracts Hz. **BARBER** sweeps
  staggered phaser banks continuously. Turn RATE left for falling motion, right for rising.
- **SPECTRAL** analyses the mono sum. BLUR extends individual frequency bins. SMEAR spreads their
  energy and varies their phases. Q6 FREEZE holds the spectrum and pitch movement between frames.
  Engage it before playing to capture the first sound. The performance echo freeze also holds this
  effect on returns. Try SPECTRAL on C with FEED into HUGE on D.
- **FOLDER** reflects the waveform repeatedly as DRIVE rises. BIAS and SYMMETRY change the balance
  of harmonics. **CASSETTE** combines slow and fast pitch drift with soft dropouts, hiss, high
  frequency loss and saturation. Hiss follows the input to keep silence quiet.
- **ROTARY** has BRAKE, SLOW and FAST. The horn changes speed faster than the drum.
- **MID SIDE** sets overall width and independent mid and side gains. MONO sets the bass crossover
  and LOW sets how much low side signal to remove. Set LOW to full for narrow bass under wide pads.

The new processors live in `machines/fxstudio.cpp` and `machines/fxspectral.cpp`. The spectral
processor shares the visualizer's radix-2 FFT and alternates analysis and synthesis every 64 frames.
Provisional costs [A128] are 800 basis points for VOCODER and SPECTRAL (two instances each),
50 for MID SIDE and TRANCE, and 200 for the other new studio effects (eight instances each).
Use `kern-engine --fx-bench` to measure the new slots as in [58](58-fx-budget.md). Signal tests are in `tests/test_machines_fxstudio.cpp` and
`tests/test_machines_tapestop.cpp`. Actual CPU headroom on the Force remains unmeasured.
