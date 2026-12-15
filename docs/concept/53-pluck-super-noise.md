# 53: PLUCK, SUPERSAW and NOISE (SN12)

Three machines written against the [machine SDK](52-machine-sdk.md), chosen for melodic techno and live use: a plucked
string for stabs, arps and bells, a supersaw for chords, leads and basses that need width, and a noise machine for
risers, impacts and texture. All three are in the registry ([14](14-machines.md)) and play through the same chain,
sends and inserts as every machine. Code paths are relative to `kern/`. Nothing here was run on the Force.

| Machine | Id | Key | Category | Voices | Code |
|---|---|---|---|---|---|
| PLUCK | 19 | `PLUCK` | POLY | 8 a track, shares the poly voice budget, CHORD, WID spread | `machines/pluck.{hpp,cpp}` |
| SUPERSAW | 20 | `SUPER` | POLY | the same | `machines/supersaw.{hpp,cpp}` |
| NOISE | 21 | `NOISE` | TEXTURE | one stereo voice a track, outside the budget | `machines/noise.{hpp,cpp}` |

Why these three: the STRINGS and keys machines ([33](33-keys-acid.md)) cover sustained pads and keys; plucks and stabs
were the gap for a techno set, and a supersaw is the sound melodic techno and trance are built on. NOISE fills the
gap the stock Force has no answer for between the drum kit and the synths. Not chosen: a bowed string (STRINGS is
close), a vocal or formant machine (needs the input channel, SM3), and a drum-synth variant (the kit has four).

## 1. PLUCK

A Karplus-Strong string: a delay line the length of the note's period, a loop filter that darkens each trip, an
all-pass for the fractional delay (so pitch is exact: 0.74 cents worst over eleven notes in the test), and a second
all-pass that makes upper partials sharp (stiffness). The excitation is noise to a saw, shaped by TONE and PICK.

| Byte | Knob | Does |
|---|---|---|
| 0 | EXCITE | what hits the string: noise at 0, a saw at 127 |
| 1 | TONE | the excitation's brightness; VEL>TONE opens it with velocity |
| 2 | PICK | pick position: a comb on the excitation, hollow at 127 |
| 8 | DECAY | how long the string rings, 50 ms to about 29 s |
| 9 | DAMP | how fast the highs die (the loop filter) |
| 10 | BODY | a short sine thump under the attack, 80 Hz plus a fifth of the note, 70 ms |
| 11 | LVL | level (voice byte, not a knob) |
| 25 | KEYTRACK | how much shorter high notes ring |
| 26 | RELEASE | how fast the string stops when the note ends |
| 29 | TUNE | fine tune |
| 30 | STRETCH | stiffness: sharpens the upper partials; a bell, a kalimba, a marimba |
| 31 | VEL>TONE | velocity into TONE |

STRETCH is a physical effect of high frequencies. It shows on high notes (the second partial of C5 moves 11.6 cents
at full) and as shimmer at the top of a low note; at C3 it does little. The panel names the knobs; the byte map is
above for the project file.

Level and cost: output `1.2 x lvl^2`. Memory about 48 KB a track (8 voices x 1536 floats): the line is long enough
for a note down to 29 Hz at 44.1 kHz. The note's pitch applies at its start (VariSpeed and the LFO's pitch move a
sounding string only on the next note).

## 2. SUPERSAW

Seven PolyBLEP saws, the centre one and three pairs at fixed fractions of the spread (the classic proportions, 60
cents at full DETUNE on a curve that is slow at the start), a sub sine an octave down, its own TPT state-variable
low-pass with a filter envelope and drive, and an ADSR.

| Byte | Knob | Does |
|---|---|---|
| 0 | DETUNE | the spread of the side saws, 0 to 60 cents |
| 1 | MIX | centre against sides (the hardware's curves) |
| 2 | SUB | the octave-down sine |
| 8 | DECAY | amp decay |
| 9 | CUTOFF | filter |
| 10 | RESO | resonance |
| 11 | LVL | level (voice byte) |
| 24-26 | ATTACK, SUSTAIN, RELEASE | amp ADSR |
| 27 | ENV AMT | filter envelope, +-6 octaves; 64 is none |
| 28 | F.DECAY | the filter envelope's fall |
| 30 | DRIVE | soft clip after the filter |
| 31 | VEL>FLT | velocity into the cutoff |
| 40 | KEYTRACK | cutoff follows the note |

The voice is normalised for equal loudness: detuned saws add in power, and at DETUNE 0 they add by their fixed phases,
which is quieter by up to 8 dB, so the gains are blended between the two over the first 25 cents (measured: the level
over DETUNE x MIX stays within 3.7 dB at a held note; mid DETUNE beats slowly inside any window). A note is the same
every time: the starting phases are fixed, shifted by the voice's serial.

## 3. NOISE

One stereo voice a track. A source (white, pink, brown by COLOR; DUST adds random ticks), a state-variable filter per
side with a sweep, optionally a tuned comb, an amp ADSR.

| Byte | Knob | Does |
|---|---|---|
| 0 | COLOR | white, pink, brown (normalised to the same loudness) |
| 1 | SWEEP | filter sweep over TIME in octaves, +-84 semitones: up ends at CUTOFF, down starts there |
| 2 | DUST | sparse ticks added to (or in place of) the noise |
| 3 | TUNED | a comb at the note's pitch: noise that has a pitch (wind, breath, a whistle) |
| 8 | DECAY | amp decay |
| 9 | CUTOFF | filter |
| 10 | RESO | resonance |
| 11 | LVL | level (voice byte) |
| 24-26 | ATTACK, SUSTAIN, RELEASE | amp ADSR |
| 27 | MODE | low-pass, through band-pass, to high-pass |
| 28 | TIME | the sweep's length, 50 ms to about 25 s |
| 30 | SPREAD | stereo width: the right side's source is mixed from the left's; 127 is two noises (L/R correlation -0.07 over a second) |
| 31 | MOTION | a slow random drift of the cutoff |
| 40 | KEYTRACK | cutoff follows the note |

## 4. Presets

14 PLUCK (GUITAR, NYLON, HARP, TECHNO PLUCK, ARP PLUCK, STAB MIN7, DEEP STAB, PLUCK PAD, GLASS BELL, MARIMBA, PIANO
STRING, SUB PLUCK, KALIMBA, DRONE STRING), 14 SUPERSAW (TRANCE STAB, MELODIC STAB, SUPER LEAD, ANTHEM, SAW PAD, SWELL,
SAW PLUCK, DREAM CHORDS, REESE, ROLLING SAW, POWER FIFTHS, HOOVER, PLUCK CHORD, WIDE SUB) and 13 NOISE (RISER, FALL,
WIND, IMPACT, RAIN, VINYL, BREATH, WHISTLE, WAVES, STEAM, TAPE HISS, SUB DROP, NOISE DRONE), each plus an INIT. The
probe levels them to -19 LUFS: every preset is within 0.6 dB of it (INIT rows within 0.8). The raw peak of a PLUCK
phrase before the track chain reaches 3.5 (a short burst, three notes); after the chain and the master limiter the
probe's peaks stay under -1.5 dBFS.

Presets are written for the machines alone: no inserts. The "Add track inserts to presets" work (13 §8) can add
rows for them in `core/presets_inserts.cpp` once it lands.

## 5. Tests

| File | What |
|---|---|
| `tests/test_machine_template.cpp` | the SDK harness on the template |
| `tests/test_machine_contract.cpp` | the harness on every machine, 29,000 checks |
| `tests/test_machines_pluck_super_noise.cpp` | registry; pitch, DECAY, DAMP, KEYTRACK, EXCITE, STRETCH, BODY, RELEASE and retrigger of PLUCK; level, DETUNE, SUB, filter envelope, ADSR and chord of SUPER; COLOR, SWEEP, DUST, TUNED, SPREAD and envelope of NOISE; every preset finite, audible and bounded; the engine path: a PLUCK chord takes 4 voices, SUPER and PLUCK share the 16-voice budget, no allocation |
| `tests/test_machines_registry.cpp` | the new keys frozen; descriptor checks for the machines after the registry |

## 6. Open

| # | What |
|---|---|
| NS1 | The Force bench: PLUCK, SUPER and NOISE cost fields are 0 until MR4 measures them [A72]. The host numbers (2.5, 7.5, 1.2 microseconds a block with 8 notes) say SUPER is the one to look at: 8 voices of seven saws and a filter |
| NS2 | Listening pass: voicing was done by numbers (pitch, level, spectrum), not by ear, and the preset names are descriptions, not a promise |
| NS3 | Shared voice pool for PLUCK's line (MR3): about 48 KB a track is paid on all 64 tracks |
| NS4 | Insert rows for the three machines in `core/presets_inserts.cpp` once the inserts PR has landed |
| NS5 | PLUCK's pitch modulation (VariSpeed, LFO) applies at the note's start only; a sounding string would need a resampled line |
| NS6 | NOISE does not take a sample or the input: noise through the chain's filter and inserts is what it offers; a vocoded or gated input is SM3's |
