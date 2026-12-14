# 34: Vocal and colour effects (FX12, FX13)

Read after [25](25-effects.md). The Force has Vocal Tuner, AIR Doubler and AIR Harmonizer since 3.1 [V:S30], AIR Amp
Sim [V:S31], Multitap [V:S32] and Half Speed [V:S30] (the [gap list](../reviews/2026-12-14-force-gap-list.md#5-sound-effects-and-mixing),
BACKLOG FX12, FX13). On 2026-12-14 the owner asked for the missing sounds; seven effect types came through the
registry of [25 §3](25-effects.md#3-the-effects): KERN's own code, nothing of Akai's, no outside source. Paths
without a folder are relative to `kern/`.

## 1. The types

| Type | Key | Category | Where | Cost | Knobs (the six bytes, as the panel shows them) |
|---|---|---|---|---|---|
| MULTITAP | `multitap` | DELAY | insert, return, master | M | TIME, FDBK, TONE, TAPS, PATTERN, SPREAD |
| DOUBLER | `doubler` | MOD | insert, return | S | DELAY, DETUNE, SMEAR, WIDTH, TONE |
| AMP | `amp` | DRIVE | insert, master | M | GAIN, BASS, MID, TREB, CAB, CHAR |
| HALF | `half` | SPECIAL | insert, return, master | M | SPEED, SIZE, TONE, WOW, FDBK |
| VINYL | `vinyl` | SPECIAL | insert, master | S | DUST, POPS, HISS, WOW, RUMBLE, AGE |
| TUNE | `tune` | SPECIAL | insert | M | KEY, SCALE, SPEED, AMOUNT |
| HARMONY | `harmony` | SPECIAL | insert, return | M | KEY, SCALE, V1, V2, WIDTH, GLIDE |

AMP, HALF, VINYL and TUNE are processors (their wet is the whole signal changed; MIX crossfades; defaults at 127).
MULTITAP, DOUBLER and HARMONY add a wet to the dry (MIX 64: both full). The new types sit in the registry at the
end of their categories; files name a type by its key, so the order is free. The SPECIAL row of the picker (the
staircase icon) was there from FX4 and had no members until now. Seven new types and the 18 of FX3 make 25 of
`kFxTypesMax` (32).

New stepped curves (`FxCurve`, `machines/fx_slot.hpp`): KEY (C to B, then PROJ), SCALE (the project's
`kScales`), INTERVAL (-7 to +7 scale steps, 0 off, centred like a bipolar), TAPS (2 to 8), PATTERN (EVEN, RIT,
ACCEL, RANDOM), CAB (OFF, 1X12, 4X12, BASS), SPEED (1/2, 1/4, 1/8), and the continuous DOUBLE (8 ms to 60 ms) and
RETUNE (1 ms to 400 ms).

## 2. MULTITAP

Two Hermite-read lines (stereo, 2 s each), up to eight taps at fractions of TIME: EVEN, RIT (the taps bunch early,
`u^1.7`), ACCEL (late), RANDOM (a fixed shuffle: the same every time, which a loop wants). Each tap is 1.2 dB
quieter than the last and panned out from the centre, alternating sides, by SPREAD (constant power, centred at 0).
The last tap, at TIME, goes back into the lines through TONE's low-pass and a soft clip at FDBK (to 0.95). A new
TIME glides over about 45 ms. TIME is a division of the beat, as DIGITAL's. FDBK is the second knob, as for the other
delays, so the throw's feedback ride and the freeze of the first return (`fx_return_heard`) need no change for it
(they name DIGITAL, TAPE and LONG only, so MULTITAP does not take part: FX13c).

## 3. DOUBLER

A part played twice. Two voices, one a side, each a delayed copy (DELAY 8 ms to 60 ms, the left at 0.92 and the
right at 1.08 of it) whose delay is moved by three LFOs at 0.37, 0.91 and 1.63 Hz of fixed phases and weights 0.55,
0.32, 0.13 (SMEAR changes their speeds by 0.6 to 1.4): a deterministic drift, no random numbers, so a render
repeats. DETUNE is the depth, to 2.8 ms, which at these rates is about +-27 cents at the top. The wet goes through
TONE's low-pass, then WIDTH is the side's gain (0 gives the mid alone, 1 at byte 85, to 1.5).

## 4. AMP

The amp and the cabinet as a chain: a 70 Hz high-pass, GAIN (to +48 dB), a first stage asymmetric by a bias that
CHAR raises (even harmonics), a 5.5 kHz low-pass between the stages, a second stage whose gain CHAR adds as GAIN
drives into it (a low GAIN stays clean at any CHAR), a power stage; all at twice the rate on the band-limited path
DISTORT uses. After it a tone stack (low shelf 110 Hz, bell 650 Hz, high shelf 3.2 kHz, +-15 dB each) and the cabinet,
five biquads each: **1X12** (an open-back 12": body at 110 Hz, bite at 2.5 kHz, nothing past 5 kHz), **4X12** (closed,
lower, a dip at 4 kHz where the speakers beat), **BASS** (to 38 Hz, a scooped middle, a brighter top), OFF (only the
fizz at 9 kHz taken). The makeup falls from unity (clean) to an eighth (driven) because a saturated output stops
growing: a sine of -17 dBFS comes out between +2 and +4 dB at every GAIN (`test_machines_fx4` prints them). The cabinets are voiced by ear and by
numbers, not from a measured speaker; KERN has no impulse response and takes none from outside.

## 5. HALF

The signal replayed at 1/2, 1/4 or 1/8 of its speed, an octave down each time. The delay-line pitch shifter: two heads
fall behind the input by (1 - speed) a sample, SIZE (a division of the beat, 40 ms to 1.9 s) apart in window, crossfaded
by sin^2 so the weights add to 1. WOW moves the heads by up to 1.2 ms at 0.7 Hz, FDBK feeds the output (soft-clipped,
to 0.8) back into the lines, TONE is the low-pass a tape has. It is for material that is not a single pitch: on a
steady tone the two heads beat with a window-sized phase, which is why 1/2 speed of the test tone is quieter than
1/4 (`test_machines_fx4`). A window that follows the input's pitch (as §7's) is FX13b.

## 6. VINYL

A record at 33 1/3 rpm (0.556 Hz, one turn in 1.8 s). WOW moves a short delay with the turn (the fundamental and its
second harmonic, up to 1.1 ms: +-0.4 % of pitch). DUST: ticks, a few hundred a second at the top (the square of
the knob), most small and a few loud, as impulses differentiated through a 0.62 decay: a few samples of high
frequency. POPS: random pops at up to 1.5 a second, and **one scratch that returns every turn** at the same place
in the groove (moved every sixteenth turn), a thump and a tick. HISS is a noise through a one-pole low-pass, RUMBLE
the motor noise under 38 Hz. AGE takes the record's band off: the top (16 kHz down to 3.5 kHz), the sides' low end
(a groove carries its bass in the middle: 20 Hz to 170 Hz high-pass on the side channel) and a little saturation.
The noises are added after the processing and are not scaled by the input; as a processor, MIX 0 is the dry
signal and no noise. An insert on a track that is idle stops with the track, as every insert does (the engine runs
only while it is fed or ringing): on the master it runs always.

## 7. TUNE and HARMONY

Both listen to one voice and need KEY and SCALE. KEY PROJ (the default, byte 127) follows the project's key and scale
(WM1: `Project::key_root`, `key_scale`); `Engine::render` sets it on the mixer once a block (`Mixer::set_key`), the
pool holds it, each engine reads it at process time through `FxEngine::key`. A fixed KEY and SCALE (C to B, the nine
`kScales`) ignore the project.

**The tracker** (`PitchTracker`, `machines/fxvocal.cpp`): the input as mono, decimated by 4 (about 11 kHz at 44.1),
a window of 384 and lags 10 to 160 (70 Hz to 1.1 kHz), the normalised autocorrelation every 128 decimated samples
(512 input samples, about 11.6 ms), McLeod's key maxima (the first lobe's peak within 0.9 of the highest; voiced
above 0.7), a parabola through the peak, a median of the last three. About 110 multiply-adds a sample: 5 M a
second. Below about -50 dBFS RMS it reports unvoiced.

**The shifter** (`Shifter`): two heads in a 4096-sample ring, falling behind by (1 - ratio) a sample, weighted by a
raised cosine of their place in the window and half a window apart. While the voice is followed the window is an
**even number of its periods** near 32 ms, and a head that reaches an end jumps while its weight is 0 and takes
the place exactly half a window from the other head: the two heads add in phase. (The first version let the two
drift apart and put a pure tone in anti-phase at the crossover, with the carrier missing and two sidebands at
the grain rate; `test_machines_fx4` measures the line.)

**TUNE**: the nearest scale note to the tracked pitch (a hysteresis of 0.2 semitone holds the note), AMOUNT of the
distance, limited to +-2 semitones, smoothed with SPEED (1 ms hard, the robot, to 400 ms, natural), one shifter a
channel. It holds the last correction while unvoiced and relaxes to zero after 0.12 s. As a processor its wet is
the whole shifted signal, with the shifter's delay (about 16 ms): use MIX at 127; at a part mix a comb results.

**HARMONY**: two voices, V1 and V2, each a number of **scale steps** (default +2 and +4: a third and a fifth, in
key), shifted by the distance in semitones between the nearest scale note and the note `V` steps from it, so the
voices follow the key's quality (a major third over C, a minor over D). WIDTH pans V1 left and V2 right (85 puts
each hard to its side), GLIDE smooths changes of note. One voice at a time: a chord in gives them nothing to hold.

## 8. Pool and CPU

| Type | Engines | Memory each |
|---|---|---|
| MULTITAP | 4 | 1 MiB (two lines of 131072 floats) |
| AMP | 8 | none (biquad state) |
| HALF | 4 | 1 MiB (two lines of 131072 floats) |
| VINYL | 4 | 4 KiB |
| DOUBLER | 8 | 32 KiB |
| TUNE | 4 | 32 KiB, and the tracker's 4 KiB in the object |
| HARMONY | 4 | 32 KiB, and the tracker's 4 KiB in the object |

The new engines add about 8.5 MiB to the pool (`FxPool::bytes()`; FX2's was about 27 MiB). Costs are by counting, not measured on the Force (**FX8** measures them with the
others): AMP at twice the rate is DISTORT plus nine biquads a channel; the tracker is 5 M multiply-adds a second and
the shifters two Hermite reads a sample. A hall is still the heavy one.

## 9. Open items

| # | Item | State |
|---|---|---|
| FX12a | Pitch tracking of a sung vowel against the tracker: the sine and the four-harmonic voice in `test_machines_fx4` pass; a real voice, with vibrato and consonants, is not tried | **Open**, needs a recording of the owner's; the input as a channel (SM3) is how it will be used |
| FX12b | A vocal preset row: each type's defaults are the only presets (no effect has presets in 25) | **Idea** |
| FX13a | Bench on the Force (FX8) for the seven | **Open** |
| FX13b | HALF on a tonal input beats (§5); a window that follows the pitch when the input is one | **Idea** |
| FX13c | MULTITAP in the delay throw / freeze (§2) | **Idea** |
