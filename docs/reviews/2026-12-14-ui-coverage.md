# UI coverage audit 2026-12-14: does every feature have a screen, and every pad a word on the pad map?

The owner, 2026-12-14: "I want a cross check that every feature we have has proper UI representation and
every pad option has a display overlay that shows what it does." Today's merges added a lot on the panel
and in the engine; this note checks the touchscreen, the pad map ([UI22](../BACKLOG.md), `ui/app/pad_map.cpp`)
and the Q-Link strip against what the control map really does. Source: `main` at `638df1e` (PR 67, the touch
screens, is in; PR 68, the effects backlog, is not: its rows are marked *recheck*).

**What counts.** A feature is *represented* when the screen shows its state and, where the panel has a
control for it, names what the control does; the eight OLEDs are a second display, not a substitute for the
screen. A pad function is *on the pad map* when some state of the map names it: its cell in the plain state,
its fine print under a held layer (SHIFT, DELETE, COPY, SELECT, EDIT), or its entry in the foot under a hold
(a track's select button, a scene button, LAUNCH 1 / 2, a step).

**Method.** Three mechanical passes, then reading code for what a pass cannot see.
1. Every pad binding of `personalities/step/bindings.cpp` (68 rows) in every mode and modifier or hold
   it works in, against `build_pad_map`.
2. Every `KnobPage` (18 values) against `knob_target` / `knob_info`: the strip names what the eight Q-Links turn.
3. Every `EngineView` and `SurfaceView` field against `ui/`: a field no screen code reads is state the screen
   cannot show (settings rows read through `core/settings.hpp`; per-step detail through the 64-step arrays).

Passes 1 and 2 are now a test: `tests/test_ui_coverage.cpp` fails when a pad binding has no entry on the pad
map, when a pad hold has no state in the map, or when a Q-Link page has no strip target. Pass 3 is this
note. Every gap below has a row in [BACKLOG.md](../BACKLOG.md) (UI26 and following).

## 1. Pad map

| Pad function (control map) | State | On the map before | Now |
|---|---|---|---|
| Launch one track's clip (`ClipLaunch`, LV37) | a track's select button held, CLIP columns 1-2 | **No.** No cell, no word | Cells say `CLIP ON <track>`; foot: `HOLD TRACK + PAD  LAUNCH ITS CLIP` |
| Play stored scene 1-8 (`ScenePick`) | a scene button (LAUNCH 4 / 5, ASSIGN A / B) held, pads 1-8 | **No** | Cells `SCENE 1` .. `SCENE 8`, side A or B, the queued one amber; foot `HOLD SCENE A / B + PAD` |
| Track length (`SetLength`, MATRIX's length hold) | LAUNCH 1 / 2 held, step pads | **No** | Cells `LENGTH n`; MATRIX: the table's label; foot `HOLD LAUNCH 1 / 2 + PAD` |
| Note of the held steps (`StepNote`) | a step held, the key pads | **No** | `KEYS` field with the table's label; foot `HOLD A STEP + PAD` |
| MATRIX SELECT (hold a step without toggling) | SELECT held | Foot said `STEP`: the same word as the plain press | The table's label: `HOLD STEP WITHOUT TOGGLING` |
| 16 LEVELS (`VEL`, `TUNE`, `CUT`, `DECAY`), PROG, TONNETZ, CHORDS (LV39, LV40) | NOTE layouts 2-8 | One `KEYS` field and a one-line note; CHORDS had no note | Every pad says what it plays: the level's value (`VEL 8` .. `VEL 127`, `-8 ST` .. `+7 ST`, `CUT 5%` ..), the chord numeral (`I`, `V`, `vi7` ..), the Tonnetz note (`C3`); CHORDS has its note |
| Every other pad binding (plain presses, SHIFT, DELETE, COPY, SELECT, EDIT, the drum layout, RESAMPLE's page) | every mode | Yes | Yes (unchanged; now tested) |
| Effect type picker (`FxPick`), machine browser (`BrowsePad`), visualizer (`VizLeave`) | their holds or states | Not on the map | By design: each owns the main area while it is up (`fx_view.cpp`, `preset_sheet.cpp`, `viz_view.cpp`) and draws its own pads; the test lists them with the file |

The foot of the map was one line cut at the edge; it is two lines now (`layout.padmap.foot_h` 32 to 56)
and lists the layers and the holds together, the held one in ink.

**Done (UIC1, owner: "yes", 2026-12-14).** A track's select button (CLIP), LAUNCH 1 / 2 (STEP, MATRIX: a
length) or LAUNCH 4 / 5 (a scene's side) held for `motion.padmap.hold` (0.5 s) brings the map up until the
button is let go (`pad_hold_active`, `test_ui_status_chips`). Not for a held step (the step's own card is the
page), KNOBS, or a modifier: SHIFT, DELETE, COPY, SELECT and EDIT have the held-modifier overlay, which
already shows the pads of that layer.

## 2. Q-Link strip

The strip names what Q1-Q8 turn. `knob_target` fell through to the track's own bank for five pages the
control map has, so on those pages the strip showed the wrong names and values.

| Page | Panel | OLED | Strip before | Now |
|---|---|---|---|---|
| 4 Tempo | Q1 TEMPO, Q2 RAMP TO, Q3 OVER, Q4 VARISPEED | all four | Q1 only | all four (`SurfaceView` v61 carries RAMP TO and OVER) |
| 11 Resample (SHIFT + MASTER) | SOURCE, LENGTH, START, INPUT, input looper LENGTH / MONITOR / LEVEL, TAKE or LOOPER | yes | the track's names | `KnobTarget::Resample` (the capture page of PR 67 draws the main area; the strip was wrong under it) |
| 13 Perf FX (an effect pad held) | Q1 DEPTH, Q2 TIME | yes | the track's names | `KnobTarget::PerfFx` |
| 15 Sample edit (SHIFT + EDIT) | EDIT, AMOUNT, CHOP BY, RESULT, APPLY | yes | the track's names | `KnobTarget::SampleEdit` |
| 16 MOD (SHIFT + MIXER) | two LFOs: shape, free, retrig, rate, depth, destination | yes | the MIXER's names | `KnobTarget::Mod` (`core/mod.cpp` now links into kern-ui) |
| 17 Seq (EUCLID / LIVE RND held, COPY RANGE made) | HITS, ROTATE, STEPS; N; TRANSPOSE, NUDGE | yes | the track's names | `KnobTarget::Seq` (`SurfaceView` v61: `seq_held`, `eu_*`, `copy_*`) |

Each new page also drags like its Q-Link (`touch.cpp knob_drag`), so a finger on a strip cell turns it.

## 3. Features and state with no, or too little, screen

Panel and OLED are given for comparison. **Fixed** means this PR; the rest are open rows.

| # | Feature | Panel / OLED | Screen today | Gap | Row |
|---|---|---|---|---|---|
| UIC2 (**done**, 2nd pass) | Track crossfader and cue (LV38, LV22, AU9) | Track row LEDs: A / B, the cue hue; SOLO flashes | Nothing: `xf_side`, `cue_mask`, `solo_cue`, `cue_avail` are read by no screen code | A / B chips on the track strips, the crossfader showing the tracks it moves, a CUE state; XF CURVE and CUE OUT are only settings rows | LV41 (already **Idea**) |
| UIC3 (**done**, 2nd pass) | MUTE STATES (SQ9: 8 stored mute / solo sets) | MIXER row 1 pads; OLED card | Nothing: `mute_state_set`, `mute_state_now` unread | Which of the 8 states are stored, which one the mutes match now | UI26 |
| UIC4 (**done**, 2nd pass) | TEMPO RAMP running, VARISPEED (LV24, SQ9) | OLED tempo page `RUNNING`, `PUSH: STOP` | The header's tempo moves, nothing says it is a ramp, to what, how long; VARISPEED nowhere off the tempo page | A tempo chip: `-> 128 BPM, 12 BARS`, and a `VARI +1.2` chip | UI27 |
| UIC5 (**done**, 2nd pass) | LOCK, LIVE RND (SQ9a, SQ9) | Pads lit; OLED card | Pad map cell state only (`lock_on`, `live_rnd`) | A chip on the track strip for LIVE RND tracks; LOCK on the live row | UI27 |
| UIC6 (**done**, 2nd pass) | EXPORT (SM26) | SETTINGS rows, engine toast | Progress and result only on the SETTINGS rows (`EXP STATE`); on any other page nothing says a job runs (`ex_state`, `ex_percent`, `ex_err`) | A job chip in the header while it runs, the result as a toast with the folder | UI28 |
| UIC7 (**done**, 2nd pass) | MIDI learn (SM20) | OLED `LEARN` chip; engine toast | Nothing: `learn_state`, `learn_pick`, `learn_maps` unread | `LEARN` state in the header or strip (waiting for a knob, waiting for a controller), a mark on mapped Q-Links, the count | UI29 |
| UIC8 (**screen done**, 3rd pass: the QUANT key on STEP) | QUANTIZE, HUMANIZE (SQ17) | SELECT + REC, EDIT + REC, fixed amounts | A toast | Grid, strength, amounts, range: panel and screen controls (SQ17b) | SQ17b |
| UIC9 | Chords on a step (SQ16) | Pads; OLED | The grid shows `+n`; the **piano roll draws one note per step** and ignores `step_chord64` | The roll draws every note of a chord | UI30 |
| UIC10 | USB stick, audio, gadget MIDI, CV / Gate (SM15-17, SM23, [38](../concept/38-usb-and-connections.md)) | Log only | No view field; no screen; no settings row | Chip and a safe-to-remove state (doc 38 UC4); a device list waits for A115 | doc 38 UC4, UC8 |
| UIC11 | Touch parity of the panel-only gestures: TEMPO RAMP's start (jog push), EUCLID's release, COPY RANGE's destination | Panel | The strip shows the values and a finger turns them; starting a ramp, writing a EUCLID or choosing the destination is panel-only | Buttons on the sheets | UI31 |
| UIC12 | Effects backlog (PR 68, FX4b FX6 FX7 FX9 SN10 SN11): 13 types, MASTERING, SIDECHAIN, choke | Panel and OLED | *Recheck after the merge.* The type picker and FX sheet read the engine's catalogue, so new types appear; MASTERING's view fields, the sidechain source and choke groups need a look | Run `test_ui_coverage` and read the diff of `fx_view.cpp` | UI32 |

Covered and left alone: groups (FX11), the clip matrix and follow actions (CL3), song automation lines
(SQ14a), the capture page and input looper (RS3, IL3), the sample edit sheet (ED3), the piano roll (SQ15),
settings (every row of `core/settings.hpp` shows through `settings.cpp`, MIDI IN, MIDI CH, delay, offset,
export, XF CURVE, CUE OUT included), the visualizer, the set list, FIND.

### Second pass (the same day): the status chips

`ui/app/status_chips.{hpp,cpp}` draws a row of ruled chips at the top right of the main area (a second row
when many are up; no touch, a finger goes to the page): EXPORT with its percent and, afterwards, DONE or
FAILED for a few seconds (UIC6); LEARN waiting for a Q-Link or a controller with the number mapped (UIC7);
RAMP with its target and bars left, VARI (UIC4); LOCK and RND n (UIC5); CUE n and XF A n B n (UIC2); on
MIXER the stored MUTES (UIC3). The MIXER strips carry A / B and CUE tags on the machine's line. What is
still missing: which stored mute state the mutes match now (the stored sets are not published, only that
they exist) and a mark on the mapped Q-Links (only the count is published). QUANTIZE / HUMANIZE
(UIC8, SQ17b) got a sheet in a third pass: the QUANT key under ROLL on STEP (`ui/app/quant_sheet.cpp`); the
panel still has only the fixed values, and the range and every-track are open.
Demo: `kern-ui --demo --page chips`.

## 4. Keeping it current

- A new pad binding needs a word in `pad_act_word` and, if it works under a hold the map does not know,
  a state in `pad_mods` (`pad_map.cpp`). `test_ui_coverage` says which.
- A new `KnobPage` needs a `KnobTarget`, a `knob_info` branch and a band line in `strip.cpp`. Keep
  `step::kKnobPages` equal to the last page plus one.
- A new field of `EngineView` or `SurfaceView` that is state a player should see needs a screen: add it
  to §3 or draw it.
