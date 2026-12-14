# 10: Force workflow study: what KERN takes from the stock Force

Source: Akai Professional, *Force User Guide*, Manual Version 1.0 (undated, 259 pages), read 2026-12-12 as S14.
The current official guides (v3.3, v3.5, v3.9 on Akai's download CDN) could not be fetched from the research
session (network policy), so v1.0 was read through two copies of Akai's PDF: a retailer-hosted file (pages
1-66 legible) and ManualsLib's page-by-page copy (pages 72, 104-114, 118, 199, 203-205, 211). Later firmware
added features v1.0 does not describe, among them an arranger and knob assignments that drive several
parameters at once [V:S17]. That the v1.0 workflows cited here still hold on MPC OS 3.10.1 is an assumption
[A64]; re-read v3.9 before any decision rests on a detail here.

## 1. Purpose

KERN replaces the MPC software, not the panel. Force owners arrive with Akai's workflow in their hands, and
[ADR-0010](adr/0010-control-grammar.md) commits KERN to honouring the printed labels; since the owner's
amendment of 2026-12-12 the Force guide is the reference for what a printed function does, and deviations
need a written reason. This study reads Akai's
workflow area by area and gives each a verdict against [08](08-interaction-model.md), the grammar G1-G10
([08 §3](08-interaction-model.md#3-the-control-grammar)) and the built UI ([DESIGN.md](../../kern/ui/DESIGN.md)):
**ADOPT** (take as is), **IMPROVE** (take, changed as stated), **AVOID** (with the reason). The priority is
live performance with pads, buttons and Q-Links; the screen is optional for playing (ADR-0010).

## 2. Workflow areas

### 2.1 Clip launch and the matrix

**Force.** The 8 x 8 pads show clip slots: columns are tracks, rows are scenes; the cursors move the window
one row or column, SHIFT + cursors eight [V:S14 p.9, p.14, p.105]. A pad press launches its clip; a launch
while another clip of the track plays is queued to the launch quantization [V:S14 p.14]. Five clip states are
distinguished: stopped (transport stopped), stopped (transport running), queued to play (flashing), playing,
queued to stop (flashing) [V:S14 p.106]. Per clip: name, colour, launch quantization, and launch mode
"Toggle" (press starts and stops) or "Trigger" (press restarts) [V:S14 p.105]. Hold "Select" and press a pad
to select a clip without launching; hold "Select" and double-press an empty pad to create one [V:S14 p.43].
An option makes a tap on a clip select it for editing as well [V:S14 p.43].

**KERN.** ADOPT the orientation and per-clip settings; KERN CLIP already has them, and adds "gate" as a launch
mode ([30](30-clip-launch.md)). IMPROVE the state language: Akai flashes both queued-to-play
and queued-to-stop; [08 §6](08-interaction-model.md#6-pads) has one "slow pulse = queued". Make them distinct
without relying on hue: queued-to-play pulses between off/dim and full in the clip colour, queued-to-stop
pulses between full and dim; the screen shows a stop square on the cell. Selecting without launching is G7
already. AVOID the double-press to create a clip: KERN CLIP creates by tapping an empty slot on an armed track,
one press.

### 2.2 Scene launch

**Force.** The scene buttons launch their row [V:S14 p.9, p.105] and keep working whatever the pads show [V:S15].
Hold "Edit" + a scene button: insert a row, capture the playing clips as a new scene, or clear a row
[V:S14 p.9]. Duplicating a scene and launching it takes three presses [V:S15].

**KERN.** ADOPT scene buttons that work in every pad mode of CLIP and GEN (the launch column is not
repurposed by NOTE or STEP SEQ in CLIP). IMPROVE capture and duplicate with the grammar: COPY + LAUNCH n +
LAUNCH m duplicates a scene (G6); hold EDIT + LAUNCH n captures what is playing into scene n. One-press
"duplicate and launch" is a candidate for SHIFT + LAUNCH n in CLIP, once the SHIFT layer of the launch column
is settled ([30](30-clip-launch.md)).

### 2.3 NAVIGATE and overview

**Force.** NAVIGATE shows an overview of the project and picks which 8 x 8 block the pads address; cursors,
SHIFT + cursors, or a tap or drag on the screen move the block [V:S14 p.9, p.114]. In v1.0, SHIFT + NAVIGATE
opens XYFX [V:S14 p.9, p.111].

**KERN.** Already in [08 §4](08-interaction-model.md#4-global-assignments) (NAVIGATE: overview on screen and
pads, hold to peek) and in CLIP (each pad one 8 x 8 block). IMPROVE with peek (G3): hold NAVIGATE, tap a
block, release, and the pads are back in the previous mode at the new window. AVOID Akai's one-row scrolling
as the default: KERN's arrows move whole banks, so a pad always means the same track or scene within a bank,
and the bank overview on PERFORM shows where the window is (DESIGN.md "Motion"); 08 §4 records this as a
deviation with its reason. The Force has no XYFX button [V:S18]; that the panel prints XYFX as NAVIGATE's
SHIFT label is [A61]. 08 §4 binds SHIFT + NAVIGATE to XYFX, as the guide does.

### 2.4 Track rows: mute, solo, rec arm, clip stop

**Force.** Four assign-mode buttons ("Mute", "Solo", "Rec Arm", "Clip Stop") set what the row of track
buttons does; Clip Stop + a track button stops that track's clip; "Stop All Clips" stops every clip at its
end [V:S14 p.9, p.14]. SHIFT + Mute or Solo opens a mixer configuration where Solo can be set to cue a track
to the headphones or outputs 3/4, with a cue-mix knob [V:S14 p.9, p.32]. Holding an empty track select
button creates a track [V:S14 p.50-58]. "Assign A" / "Assign B" + a track button put the track on a crossfader
side; SHIFT + Assign clears the side [V:S14 p.9, p.16].

**KERN.** ADOPT the four functions and their printed buttons; KERN adds peek (G3) and quantized mute and solo
(DESIGN.md "Touch": QueueMute / QueueSolo). ADOPT solo-as-cue as a project setting: cueing a track into the
headphones before unmuting it is a live tool; 08 §4 puts it on SHIFT + MUTE / SOLO, as Akai does. Assign A / B
are now in the inventory in [08 §2](08-interaction-model.md#2-the-control-inventory) and bound in 08 §4 as
Akai does, following [A62]; the surface sends 0x7B and 0x7C for buttons S10 calls ASSIGN A / B [V:S18] (the owner
confirmed which is which [V:S18]). In CLIP they do what they say, in STEP (crossfader = scene morph) they could pick
which scene the fader's ends hold (open). ADOPT hold-empty-track-select
= new track in CLIP.

### 2.5 Launch quantization

**Force.** Global launch quantization is set with SHIFT + a track select button, whose secondary labels
print the values (none, 8, 4, 2, 1 bars, 1/4, 1/8, 1/16), or in the project window opened by tapping the
tempo field [V:S14 p.9, p.43, p.106]. That the owner's panel prints them is [A63].
Each clip can override it [V:S14 p.105].

**KERN.** Decided by the owner on 2026-12-12 (ADR-0010 rule 2, amended): the printed values win over the
earlier "track settings on the screen". SHIFT + track select sets the project quantization (patterns,
scenes, mutes, solos); track settings move to hold EDIT + track select (Akai also edits a track with "Edit"
held + a track select [V:S14 p.9]). [08 §4](08-interaction-model.md#4-global-assignments) carries both. The
header shows the current quantization next to the tempo; DESIGN.md's header does not yet.

### 2.6 Q-Links

**Force.** "Knobs" cycles up to two banks of the current mode; holding it shows a chooser (volume, pan,
sends 1-4, project, track, screen); SHIFT + Knobs opens the assignment editor [V:S14 p.10, p.203]. "Screen"
follows the current view; "Project" holds 16 parameters from anywhere in the project; "Track" holds 16 of
one track [V:S14 p.203-205]. The display above each knob names its target [V:S14 p.10]. A reviewer found
the large encoder, which edits whatever was touched on the screen, the most used control, and recommends a
custom bank for live use [V:S15].

**KERN.** KERN already has more: four banks per page, touch to show (G9), held targets (G1), fine turn (G10),
OLEDs mirrored on the screen ([08 §5](08-interaction-model.md#5-q-links-and-oleds)). ADOPT the chooser on
hold KNOBS (DESIGN.md has the bank overview; make it selectable by touching a Q-Link while KNOBS is held).
ADOPT a project-wide PERFORM bank (Akai's "Project"): eight parameters from any track or the master, the
same in every mode. Filling it is the Q-Link assignment, which 08 §4 puts on SHIFT + KNOBS as Akai does (it
was proposed here as hold KNOBS + touch, which collides with the chooser).
ADOPT the jog as editor of the focused on-screen parameter ([08 §4](08-interaction-model.md#4-global-assignments)
already moves the focus with it).

### 2.7 Mixer

**Force.** Eight strips at once with volume, pan, mute, solo and A/B buttons; tap or track select selects;
cursors or a drag scroll; a quick left swipe reaches returns and master; a settings icon holds solo and
crossfader-curve options (linear, exponential, logarithmic) [V:S14 p.30, p.211]. On drum tracks SHIFT +
Mixer opens a per-pad mixer [V:S14 p.9].

**KERN.** The MIXER page and KNOBS rows (level, pan, send A, send B) match. ADOPT the crossfader curve
setting. AVOID the swipe to the master: it is a hidden gesture, and MASTER has its own button
([08 §1](08-interaction-model.md#1-goals), goal 5). A per-voice mixer belongs to KERN DRUM, not STEP.

### 2.8 Step sequencer

**Force.** STEP SEQ cycles three pad layouts: drum (rows 1-4 steps, lower-left 4 x 4 picks the sound,
lower-right 4 x 4 the velocity of new steps), melodic (rows 1-4 steps, rows 5-8 scale notes) and lanes
(columns steps, rows sounds or notes) [V:S14 p.35, p.48]. Holding STEP SEQ turns the top rows into page
select and the bottom row into step size, its last pad triplets; SHIFT + STEP SEQ opens velocity and step
size settings [V:S14 p.10, p.48]. Velocity can come from how hard the step pad is hit [V:S15]. Melodic mode
is monophonic and lanes are awkward past eight steps [V:S15].

**KERN.** STEP SEQ (rows 1-4 steps, 5-8 keys, hold step + key = note lock, [03 §3](03-personalities.md#3-kern-step))
already matches the melodic layout. IMPROVE:

- **Hold STEP SEQ** shows on the pads: step pages (top rows, lit by content), track length (a step of the
  page row) and step speed (bottom row). That frees LAUNCH 1-2, which today select pages and set length.
- **Velocity from the strike** for a new step, with a fixed-velocity option in SHIFT + STEP SEQ settings.
- **Drum tracks**: when the selected track is a drum machine, rows 5-8 lose their purpose as keys; use the
  left 4 x 4 as track select for 16 tracks (sounding) and the right 4 x 4 as velocity or condition for new
  steps, as Akai does.
- **Chords on a step** (hold step, press several keys): a step holds one note today (03 §3), so this is a data
  model change for the owner to weigh.

AVOID Akai's lanes as the multi-track view: KERN MATRIX (8 tracks x 8 steps, arrows page) keeps one step per
pad column; offer 4 tracks x 16 steps (two pad rows per track) as an alternative to test in task tests
([08 §10](08-interaction-model.md#10-testing-usability)).

### 2.9 Note, keyboard and chord modes

**Force.** SHIFT + NOTE opens a layout window: types chromatic, scales, "Harmonize" (one pad plays a chord
in the scale), "Chords", "Progressions", "Tonnetz", guitar, bass, piano; row offset (continuous, or rows
starting on root, 2nd ... 5th); base note, octave, scale; velocity as played or fixed; the root pad is lit
apart [V:S14 p.44-47]. Holding NOTE picks the type quickly; on drum tracks it picks a note-repeat rate
[V:S14 p.10].

**KERN.** [08 §6](08-interaction-model.md#6-pads) has scale-locked fourths or chromatic, root in the track
colour; DESIGN.md shows scale, root and octave on the knobs while NOTE is held. ADOPT fixed velocity and
Harmonize (a diatonic triad or seventh per pad, rows still in key): the strongest live addition for a
player who does not play keys. ADOPT hold NOTE = type chooser on the pads (G3 peek with the pads as menu).
Progressions and Tonnetz: later, as GEN or DRONE layouts. Note repeat: KERN STEP has beat repeat on
LAUNCH 6-8; a note repeat on held keys is a separate, cheap addition for DRUM.

### 2.10 XYFX

**Force.** An XY field on the touchscreen drives two parameters of an XYFX insert on a track or an output
pair; a "Latch" button keeps the position after lifting; tempo-synced effects show their beat divisions as
columns; synced and free effects are colour-coded [V:S14 p.111-112].

**KERN.** KERN's XYFX field is on the pads as well (held = momentary, tapped = latched,
[03 §3](03-personalities.md#3-kern-step)), so it works with the screen covered. ADOPT the division columns on
the screen and on the pads (a column of the pad grid per division when X is a synced parameter). Latch
belongs on a hardware control too: SHIFT + XY pad = latch.

### 2.11 Arpeggiator

**Force.** ARP turns it on; SHIFT + ARP opens settings: type (arp, note repeat, rhythm, pattern), rate 1/1
to 1/64 with triplets, note length 1-100 %, velocity mode (as played, first note, accented, fixed levels),
swing 50-75 % [V:S14 p.10, p.72].

**KERN.** ADOPT the parameter set as one Q-Link bank (rate, gate, velocity mode, swing, octaves, mode, latch,
hold) on hold ARP ([03 §3](03-personalities.md#3-kern-step)). The ARP LED should show latch distinctly
(full = on, pulse = latched notes held).

### 2.12 Touchscreen

**Force.** Tap selects or launches; double-tap enters an item, creates a clip in an empty slot or opens
track settings; a hold of about a second on a value opens numeric entry; drag moves values and scrolls;
pinch and spread zoom; the upper-left corner goes back; tapping the tempo field opens the project window
[V:S14 p.11-34, p.106]. A reviewer reports missed taps and pinches [V:S16], assumed to be MPC's software, not
the touch controller [A65].

**KERN.** DESIGN.md "Touch" uses tap, drag and long press (context menu), no double-tap. AVOID double-tap:
it delays every single tap's meaning and is invisible. ADOPT a tap on the header tempo = tempo, swing and
quantization card. ADOPT numeric entry as an item in a value's long-press menu (naming and exact tempo
are screen-only tasks, [08 §7](08-interaction-model.md#7-the-touchscreen)). AVOID the corner-as-back: header
tabs and MENU already lead home.

### 2.13 SHIFT functions

**Force.** Printed secondary functions throughout: SHIFT + "Rec" record settings, + "Undo" redo, + "Tap
Tempo" tempo window, + "Clip" track edit, + "Knobs" assignment editor, + NOTE / STEP SEQ / ARP / Launch
their settings, + cursors eight steps, + jog fine; STOP pressed twice stops all sound [V:S14 p.9-10].
Holding a pad-mode button switches to it while held [V:S14 p.10].

**KERN.** G3 and G4 already match; Akai confirms the hold-to-peek habit. ADOPT the regularity as a rule:
SHIFT + a mode button = that mode's settings (Q-Links first, screen second). ADOPT STOP twice = all notes
off and playhead to the top, beside SHIFT + STOP ([08 §4](08-interaction-model.md#4-global-assignments)):
a panic must not need two hands. Both are in 08 §4 now (rule 2).

### 2.14 Recording, overdub, capture

**Force.** REC ARM + track button arms; "Record Mode" sets whether recording starts on a pad, on REC or a
pad, or on REC then a pad (the default); fixed length in bars; "Record To" overdub or play after recording;
optional automation writing; SHIFT + a track button sets the default clip length [V:S14 p.33-34, p.106].
Launching a quantized scene ends a recording cleanly; v1.0 could not overdub into an existing clip
[V:S15].

**KERN.** CLIP (REC into armed tracks, REC into playing clips overdubs, tap an empty armed slot) and STEP (REC
with keys, Q-Link moves become locks) cover it. ADOPT fixed length and "after recording: loop or keep
overdubbing" as record settings (SHIFT + REC). ADOPT scene launch as the end of a recording. IMPROVE with
capture: v1.0 has no retrospective record; KERN keeps the last bars of key and pad input in a buffer, and
a control still to be chosen writes them into the current pattern or clip, quantized (it was SHIFT + OVERDUB;
the Force has no OVERDUB button [V:S18]).

### 2.15 Samples and loops

**Force.** The Looper is reached from the menu; on-screen buttons arm it (start on an input threshold or on
"Play"), overdub layers per cycle, export the loop as a sample, clear it [V:S14 p.199]. Audio tracks have
input monitoring off, on or auto [V:S14 p.50-58].

**KERN.** ADOPT threshold start and export-to-clip for the LOOP machine ([17](17-loop.md)). AVOID a
looper driven from screen buttons: LOOP puts record / overdub / play on LAUNCH n, as the sketch says.

## 3. Top 10 changes for KERN

1. **Decided** (owner, 2026-12-12; [ADR-0010](adr/0010-control-grammar.md) rule 2, amended). Track rows, header: SHIFT + track select sets launch/mute quantization per the printed values; track settings move to hold EDIT + track select; the header shows the quantization. In [08 §4](08-interaction-model.md#4-global-assignments).
2. Pads, PERFORM: queued-to-play and queued-to-stop get distinct pulses (and a stop mark on screen cells).
3. STEP, pads: hold STEP SEQ shows step pages, track length and step speed on the pads; LAUNCH 1-2 freed.
4. STEP, pads: a new step takes the velocity of the pad strike; fixed velocity in SHIFT + STEP SEQ settings.
5. All pages, strip: SHIFT + a mode button opens that mode's settings on the Q-Links (a G4 rule in 08 §3).
6. Strip, Q-Links: a project-wide PERFORM bank of eight parameters, filled by holding KNOBS and touching a Q-Link.
7. CLIP launch column: COPY + LAUNCH + LAUNCH duplicates a scene; hold EDIT + LAUNCH captures the playing clips.
8. Header, transport: STOP pressed twice = all notes off and playhead to the top.
9. Pads, NOTE: Harmonize chord layout and fixed velocity; hold NOTE = layout chooser on the pads. (LV31, 2026-12-12: the drum layout is chosen on Q-Link 8 LAYOUT of the note settings, which both SHIFT + NOTE and a held NOTE show, rather than on the pads; [08 §6](08-interaction-model.md#6-pads).)
10. MIXER, track rows: solo-as-cue setting, crossfader curve, Assign A / B added to the 08 §2 inventory.

The amended rule 2 also takes into 08 §2-§4 the printed or guide-defined parts of items 5, 8 and 10 (SHIFT + a
mode button = its settings, STOP twice, Assign A / B and solo-as-cue on SHIFT + MUTE / SOLO), and the SHIFT
functions of NAVIGATE (XYFX [A61]), KNOBS, CLIP, MIXER and STOP ALL. What each mode's settings contain, the
crossfader curve and the other items remain proposals.

## 4. Pain points reported for the stock workflow

From reviews of the launch firmware (2019); later firmware may have fixed some, and the arranger at least
was added in 3.0.5 [V:S17].

- Duplicating and launching a scene takes three presses [V:S15]. Addressed by change 7.
- COPY, DELETE, EDIT and SELECT did not act on clips touched on the screen [V:S15]. KERN: a screen target is
  a held pad (DESIGN.md "Touch"), so the modifiers apply.
- The lanes view is awkward past eight steps; melodic step mode is monophonic [V:S15]. See 2.8.
- No overdub into an existing clip [V:S15]. KERN CLIP overdubs with REC into playing clips.
- The touchscreen misses taps and pinches compared with a tablet; piano-roll editing is fiddly [V:S16].
  KERN: no gesture is performance-critical, and touch latency belongs in [08 §8](08-interaction-model.md#8-feedback-and-latency-targets).
- No song mode at launch; the Force felt like a sketchpad [V:S16]. KERN STEP has a chain, CLIP an
  arrangement record.
- A long learning curve even for Push or Maschine users [V:S16]. KERN's answer is G1-G10 and the SHIFT
  overlay (G4).
