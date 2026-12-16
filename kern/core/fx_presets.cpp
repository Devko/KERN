// KERN: the factory effect presets (core/fx_presets.hpp, docs/concept/25-effects.md §9). Voiced by the
// byte tables of machines/fx.cpp (the probe of each knob's text); a value is a byte 0..127.
#include "fx_presets.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace kern {
namespace {

using mach::FxType;

constexpr FxPreset k_digital[] = {
    {"SLAPBACK", 40, {6, 12, 70, 0, 0, 0}},
    {"EIGHTH", 64, {57, 54, 70, 0, 0, 0}},
    {"DOTTED PING-PONG", 64, {70, 60, 64, 127, 0, 0}},
    {"QUARTER WASH", 56, {83, 72, 50, 127, 0, 0}},
    {"DARK EIGHTH", 64, {57, 66, 30, 0, 0, 0}},
};
constexpr FxPreset k_tape[] = {
    {"WARM EIGHTH", 64, {57, 60, 64, 40, 50, 30}},
    {"DOTTED DUB", 64, {70, 75, 50, 60, 70, 50}},
    {"OLD TAPE", 64, {83, 70, 40, 90, 80, 90}},
    {"CLEAN QUARTER", 64, {83, 50, 90, 10, 20, 0}},
};
constexpr FxPreset k_long[] = {
    {"LONG DOTTED", 64, {70, 75, 56, 32, 40, 64}},
    {"AMBIENT LOOP", 56, {121, 90, 40, 64, 60, 100}},
    {"SLOW ECHO", 64, {109, 80, 50, 32, 50, 80}},
};
constexpr FxPreset k_multitap[] = {
    {"EVEN FOUR", 64, {57, 20, 70, 48, 0, 40}},
    {"RHYTHMIC", 64, {83, 40, 60, 64, 16, 80}},
    {"ACCEL", 64, {83, 30, 60, 80, 64, 80}},
    {"RANDOM CLOUD", 56, {96, 50, 50, 112, 120, 100}},
};
constexpr FxPreset k_dub[] = {
    {"DUB ECHO", 64, {57, 85, 45, 50, 40, 30}},
    {"DUB DOTTED", 64, {70, 80, 40, 60, 50, 40}},
    {"TIGHT SPRING", 64, {32, 60, 60, 30, 20, 90}},
    {"SELF-OSCILLATE", 56, {83, 110, 50, 80, 60, 20}},
};
constexpr FxPreset k_reverse[] = {
    {"SWELL", 64, {83, 20, 90, 85, 0, 0}},
    {"SHORT REVERSE", 64, {45, 10, 100, 75, 0, 0}},
    {"LONG REVERSE", 64, {109, 40, 70, 110, 0, 0}},
};
constexpr FxPreset k_hall[] = {
    {"SMALL HALL", 48, {60, 10, 90, 40, 45, 0}},
    {"CONCERT", 48, {69, 20, 77, 57, 54, 0}},
    {"CATHEDRAL", 44, {112, 50, 55, 64, 110, 0}},
    {"SHIMMER HALL", 44, {80, 30, 80, 70, 64, 70}},
    {"DARK HALL", 48, {72, 15, 40, 50, 60, 0}},
};
constexpr FxPreset k_plate[] = {
    {"SHORT PLATE", 48, {48, 0, 110, 50, 110, 85}},
    {"BIG PLATE", 48, {80, 36, 102, 64, 110, 100}},
    {"VOCAL PLATE", 48, {64, 36, 102, 64, 110, 85}},
    {"BRIGHT PLATE", 44, {70, 20, 127, 40, 120, 100}},
    {"DARK PLATE", 48, {70, 30, 70, 64, 100, 85}},
};
constexpr FxPreset k_space[] = {
    {"VAST", 48, {80, 51, 82, 80, 0, 0}},
    {"SHIMMER SPACE", 44, {70, 40, 90, 90, 90, 0}},
    {"ENDLESS", 40, {127, 60, 70, 80, 40, 0}},
    {"DRONE BED", 40, {100, 80, 50, 100, 60, 0}},
};
constexpr FxPreset k_room[] = {
    {"BOOTH", 40, {30, 0, 70, 20, 40, 60}},
    {"LIVE ROOM", 48, {40, 10, 90, 50, 60, 85}},
    {"TILED", 44, {50, 5, 120, 45, 90, 100}},
    {"BIG ROOM", 48, {60, 15, 90, 80, 70, 110}},
};
constexpr FxPreset k_spring[] = {
    {"DUB SPRING", 48, {60, 70, 50, 90, 85, 0}},
    {"SURF", 48, {55, 100, 70, 110, 100, 0}},
    {"SHORT TWANG", 44, {40, 90, 80, 70, 60, 0}},
    {"DARK TANK", 48, {70, 50, 30, 50, 85, 0}},
};
constexpr FxPreset k_gated[] = {
    {"80S SNARE", 48, {95, 30, 50, 60, 90, 85}},
    {"TIGHT GATE", 48, {60, 15, 60, 40, 90, 70}},
    {"BIG GATE", 48, {120, 45, 40, 90, 100, 110}},
};
constexpr FxPreset k_chorus[] = {
    {"SUBTLE", 64, {48, 30, 0, 0, 0, 0}},
    {"LUSH", 64, {64, 70, 0, 0, 0, 0}},
    {"WIDE SLOW", 64, {32, 90, 0, 0, 0, 0}},
    {"FAST", 64, {100, 50, 0, 0, 0, 0}},
};
constexpr FxPreset k_ensemble[] = {
    {"STRING ENSEMBLE", 64, {64, 70, 127, 100, 0, 0}},
    {"SLOW SWIRL", 64, {40, 90, 127, 90, 0, 0}},
    {"TWO VOICES", 64, {64, 60, 64, 110, 0, 0}},
    {"BRIGHT", 64, {80, 70, 127, 127, 0, 0}},
};
constexpr FxPreset k_flanger[] = {
    {"JET", 64, {32, 100, 110, 40, 0, 0}},
    {"SLOW SWEEP", 64, {24, 80, 100, 50, 0, 0}},
    {"METALLIC", 64, {70, 60, 120, 70, 0, 0}},
    {"SUBTLE", 48, {40, 50, 76, 60, 0, 0}},
};
constexpr FxPreset k_phaser[] = {
    {"SLOW PHASE", 64, {32, 90, 60, 40, 0, 0}},
    {"SWIRL", 64, {64, 100, 90, 80, 0, 0}},
    {"FAST", 64, {100, 80, 50, 40, 0, 0}},
    {"DEEP TWELVE", 64, {48, 100, 80, 127, 0, 0}},
};
constexpr FxPreset k_tremolo[] = {
    {"EIGHTH CHOP", 127, {57, 100, 0, 0, 0, 0}},
    {"SIXTEENTH CHOP", 127, {32, 100, 0, 0, 0, 0}},
    {"AUTO-PAN", 127, {83, 80, 0, 127, 0, 0}},
    {"SOFT", 127, {96, 50, 0, 0, 0, 0}},
};
constexpr FxPreset k_doubler[] = {
    {"VOCAL DOUBLE", 64, {40, 50, 60, 85, 110, 0}},
    {"TIGHT", 64, {20, 30, 40, 64, 127, 0}},
    {"WIDE", 64, {70, 64, 80, 127, 100, 0}},
    {"THICK", 64, {100, 70, 90, 100, 90, 0}},
};
constexpr FxPreset k_drive[] = {
    {"WARM", 127, {30, 100, 30, 64, 0, 0}},
    {"CRUNCH", 127, {60, 110, 50, 70, 0, 0}},
    {"HOT", 127, {90, 110, 70, 64, 0, 0}},
    {"SOFT SATURATION", 127, {20, 90, 20, 64, 0, 0}},
};
constexpr FxPreset k_distort[] = {
    {"FUZZ", 127, {90, 90, 0, 0, 0, 0}},
    {"CLIP", 127, {70, 100, 40, 0, 0, 0}},
    {"FOLDER", 127, {70, 110, 70, 0, 0, 0}},
    {"RECTIFIER", 127, {80, 90, 100, 20, 0, 0}},
};
constexpr FxPreset k_crush[] = {
    {"8-BIT", 127, {66, 60, 0, 127, 0, 0}},
    {"LO-FI", 127, {40, 50, 20, 100, 0, 0}},
    {"TELEPHONE", 127, {48, 70, 0, 60, 0, 0}},
    {"GRIT", 127, {30, 20, 40, 127, 0, 0}},
    {"DESTROY", 127, {100, 100, 60, 127, 0, 0}},
};
constexpr FxPreset k_amp[] = {
    {"CLEAN", 127, {20, 64, 64, 70, 40, 30}},
    {"CRUNCH", 127, {50, 64, 70, 70, 48, 50}},
    {"LEAD", 127, {80, 60, 90, 80, 48, 70}},
    {"BASS AMP", 127, {50, 80, 60, 50, 100, 40}},
    {"FUZZ BOX", 127, {100, 64, 50, 90, 20, 100}},
};
constexpr FxPreset k_tapesat[] = {
    {"GLUE", 127, {30, 110, 50, 10, 0, 0}},
    {"WARM", 127, {50, 100, 40, 20, 0, 0}},
    {"HOT TAPE", 127, {80, 90, 70, 40, 0, 0}},
    {"WORN", 127, {60, 80, 50, 80, 0, 0}},
};
constexpr FxPreset k_eq[] = {
    {"LOW CUT", 127, {64, 64, 64, 64, 70, 127}},
    {"AIR", 127, {64, 64, 64, 100, 0, 127}},
    {"WARM", 127, {80, 64, 64, 50, 0, 110}},
    {"TELEPHONE", 127, {40, 90, 80, 40, 60, 85}},
    {"SMILE", 127, {90, 50, 64, 90, 0, 127}},
};
constexpr FxPreset k_autofilt[] = {
    {"SLOW LP SWEEP", 127, {60, 50, 0, 121, 64, 100}},
    {"BAND WAH", 127, {70, 80, 64, 83, 64, 90}},
    {"HP RISER", 127, {40, 40, 120, 121, 64, 100}},
    {"ENVELOPE", 127, {50, 60, 0, 83, 110, 0}},
};
constexpr FxPreset k_comb[] = {
    {"ROBOT", 100, {45, 96, 110, 20, 0, 0}},
    {"RESONATOR", 100, {60, 110, 100, 40, 0, 0}},
    {"FLANGEY", 100, {80, 90, 120, 10, 0, 0}},
    {"DEEP", 100, {20, 100, 90, 30, 0, 0}},
};
constexpr FxPreset k_comp[] = {
    {"GLUE", 127, {79, 59, 85, 65, 0, 0}},
    {"PUNCH", 127, {70, 70, 70, 60, 20, 0}},
    {"SQUASH", 127, {40, 110, 50, 50, 40, 0}},
    {"GENTLE", 127, {85, 40, 90, 80, 0, 0}},
};
constexpr FxPreset k_gate[] = {
    {"TRANCE A", 127, {60, 40, 16, 32, 127, 10}},
    {"TRANCE B", 127, {60, 40, 48, 32, 127, 10}},
    {"SIXTEENTHS", 127, {60, 40, 64, 32, 100, 5}},
    {"NOISE GATE", 127, {50, 55, 0, 60, 127, 20}},
};
constexpr FxPreset k_transient[] = {
    {"PUNCH", 127, {100, 64, 60, 64, 0, 0}},
    {"TIGHTEN", 127, {64, 30, 60, 64, 0, 0}},
    {"SUSTAIN UP", 127, {64, 100, 80, 64, 0, 0}},
    {"SOFTEN", 127, {30, 64, 60, 64, 0, 0}},
};
constexpr FxPreset k_half[] = {
    {"HALF TIME", 127, {21, 70, 100, 30, 0, 0}},
    {"QUARTER", 127, {50, 70, 90, 50, 0, 0}},
    {"OCTAVE WASH", 127, {21, 90, 80, 60, 60, 0}},
    {"SLOW MOTION", 127, {100, 109, 70, 70, 20, 0}},
};
constexpr FxPreset k_vinyl[] = {
    {"CLEAN CRATE", 127, {30, 20, 20, 20, 20, 30}},
    {"OLD RECORD", 127, {70, 60, 50, 60, 50, 70}},
    {"DUSTY", 127, {90, 30, 40, 30, 20, 50}},
    {"WARPED", 127, {40, 40, 30, 110, 60, 60}},
};
constexpr FxPreset k_tune[] = {
    {"HARD TUNE", 127, {127, 7, 0, 127, 0, 0}},
    {"NATURAL", 127, {127, 7, 40, 70, 0, 0}},
    {"SLOW GLIDE", 127, {127, 7, 100, 127, 0, 0}},
    {"MINOR", 127, {127, 16, 5, 127, 0, 0}},
};
constexpr FxPreset k_harmony[] = {
    {"THIRD + FIFTH", 64, {127, 7, 81, 98, 85, 30}},
    {"THIRD ABOVE", 64, {127, 7, 81, 64, 85, 30}},
    {"LOW HARMONY", 64, {127, 7, 48, 32, 85, 30}},
    {"WIDE CHOIR", 64, {127, 7, 81, 98, 127, 60}},
};
constexpr FxPreset k_ring[] = {
    {"BELL", 100, {100, 0, 110, 10, 0, 0}},
    {"ROBOT", 100, {60, 0, 110, 10, 0, 0}},
    {"METALLIC", 100, {120, 64, 110, 30, 0, 0}},
    {"SLOW AM", 100, {20, 0, 100, 0, 0, 0}},
};
constexpr FxPreset k_shift[] = {
    {"UP 130 HZ", 100, {80, 0, 110, 0, 0, 0}},
    {"DOWN 125 HZ", 100, {48, 0, 110, 0, 0, 0}},
    {"BARBER POLE", 100, {70, 70, 110, 40, 0, 0}},
    {"METAL", 100, {90, 40, 100, 30, 0, 0}},
};
constexpr FxPreset k_stutter[] = {
    {"TRIPLET ROLL", 127, {45, 64, 110, 40, 64, 0}},
    {"FAST ROLL", 127, {19, 80, 110, 60, 64, 0}},
    {"PITCH DOWN", 127, {45, 64, 100, 40, 40, 0}},
    {"PITCH UP", 127, {32, 64, 100, 50, 80, 0}},
};
constexpr FxPreset k_grain[] = {
    {"CLOUD", 64, {60, 70, 64, 40, 60, 20}},
    {"FROZEN", 64, {100, 90, 64, 80, 57, 60}},
    {"OCTAVE UP", 64, {50, 70, 96, 50, 60, 30}},
    {"SCATTER", 64, {30, 40, 64, 100, 83, 40}},
};

constexpr FxPreset k_huge[] = {
    {"OPEN SKY", 48, {80, 34, 30, 65, 0, 85}},
    {"DARK ORBIT", 48, {108, 57, 91, 83, 0, 106}},
    {"TWO MINUTES", 40, {127, 0, 8, 24, 0, 97}},
};
constexpr FxPreset k_shimmer[] = {
    {"OCTAVE", 48, {65, 127, 22, 74, 0, 40}},
    {"FIFTH", 48, {78, 0, 38, 105, 0, 28}},
    {"ICE CHOIR", 48, {104, 127, 13, 118, 0, 85}},
};
constexpr FxPreset k_night[] = {
    {"SLOW STEPS", 48, {67, 109, 52, 0, 0, 90}},
    {"DRIFT", 48, {93, 121, 61, 127, 0, 76}},
    {"STAIRCASE", 48, {58, 57, 35, 0, 0, 123}},
};
constexpr FxPreset k_mosaic[] = {
    {"TILES", 64, {74, 89, 80, 64, 65, 24}},
    {"MICRO LOOP", 64, {32, 0, 48, 64, 0, 0}},
    {"BROKEN CLOCK", 64, {127, 38, 96, 64, 72, 18}},
    {"REWIND", 64, {127, 64, 127, 64, 20, 0}},
    {"SILVER CLOUD", 64, {74, 127, 93, 95, 107, 38}},
};

constexpr FxPreset k_rotary[] = {
    {"CHORALE", 127, {64, 87, 64, 96, 23, 0}},
    {"FAST CAB", 127, {127, 105, 72, 105, 42, 0}},
    {"BRAKE", 127, {0, 72, 80, 85, 58, 0}},
};
constexpr FxPreset k_folder[] = {
    {"BASS FOLD", 110, {41, 64, 88, 0, 0, 0}},
    {"ODD LEAD", 110, {65, 64, 110, 15, 0, 0}},
    {"BENT METAL", 110, {83, 89, 101, 93, 0, 0}},
};
constexpr FxPreset k_cassette[] = {
    {"WALKMAN", 127, {38, 29, 22, 25, 48, 40}},
    {"CHEWED", 127, {109, 85, 105, 53, 95, 72}},
    {"HOME DEMO", 127, {58, 64, 43, 60, 65, 57}},
};
constexpr FxPreset k_resonator[] = {
    {"ROOT TRIAD", 68, {64, 0, 85, 111, 85, 0}},
    {"LONG SEVENTH", 68, {64, 64, 117, 105, 111, 0}},
    {"FIFTH NINTH", 68, {98, 127, 99, 93, 119, 0}},
};
constexpr FxPreset k_vocoder[] = {
    {"ROBOT", 127, {26, 52, 64, 15, 80, 0}},
    {"WHISPER", 127, {51, 70, 88, 95, 115, 0}},
    {"DEEP VOICE", 127, {13, 45, 43, 8, 66, 0}},
};
constexpr FxPreset k_vowel[] = {
    {"TALK", 106, {0, 85, 109, 91, 0, 0}},
    {"OPEN A", 106, {0, 94, 83, 0, 0, 0}},
    {"SING E", 106, {32, 62, 121, 15, 0, 0}},
};
constexpr FxPreset k_barber[] = {
    {"RISING", 127, {92, 104, 53, 58, 0, 0}},
    {"FALLING", 127, {35, 104, 53, 58, 0, 0}},
    {"SPIRAL", 127, {121, 122, 84, 108, 0, 0}},
};
constexpr FxPreset k_spectral[] = {
    {"CLOUD PAD", 100, {75, 40, 25, 100, 0, 0}},
    {"GLASS", 100, {40, 5, 0, 85, 0, 0}},
    {"DEEP HAZE", 100, {116, 102, 77, 122, 0, 0}},
};
constexpr FxPreset k_squash[] = {
    {"LIFT", 127, {40, 0, 0, 0, 0, 0}},
    {"PUNCH", 127, {78, 0, 0, 0, 0, 0}},
    {"CRUSH", 127, {123, 0, 0, 0, 0, 0}},
};
constexpr FxPreset k_trance[] = {
    {"PULSE", 127, {8, 32, 115, 62, 18, 0}},
    {"TRIPLETS", 127, {40, 19, 108, 86, 13, 0}},
    {"FILTER CHOP", 127, {88, 32, 0, 120, 31, 0}},
};
constexpr FxPreset k_midside[] = {
    {"WIDE PADS", 127, {110, 61, 127, 64, 64, 0}},
    {"TIGHT BASS", 127, {85, 65, 127, 64, 64, 0}},
    {"SIDE LIFT", 127, {85, 48, 105, 60, 75, 0}},
};

struct Set { const char* key; const FxPreset* items; int n; };
constexpr Set kFactory[] = {
    {"rotary", k_rotary, int(sizeof k_rotary / sizeof k_rotary[0])},
    {"folder", k_folder, int(sizeof k_folder / sizeof k_folder[0])},
    {"cassette", k_cassette, int(sizeof k_cassette / sizeof k_cassette[0])},
    {"resonator", k_resonator, int(sizeof k_resonator / sizeof k_resonator[0])},
    {"vocoder", k_vocoder, int(sizeof k_vocoder / sizeof k_vocoder[0])},
    {"vowel", k_vowel, int(sizeof k_vowel / sizeof k_vowel[0])},
    {"barber", k_barber, int(sizeof k_barber / sizeof k_barber[0])},
    {"spectral", k_spectral, int(sizeof k_spectral / sizeof k_spectral[0])},
    {"squash", k_squash, int(sizeof k_squash / sizeof k_squash[0])},
    {"trance", k_trance, int(sizeof k_trance / sizeof k_trance[0])},
    {"midside", k_midside, int(sizeof k_midside / sizeof k_midside[0])},
    {"huge", k_huge, int(sizeof k_huge / sizeof k_huge[0])},
    {"shimmer", k_shimmer, int(sizeof k_shimmer / sizeof k_shimmer[0])},
    {"night", k_night, int(sizeof k_night / sizeof k_night[0])},
    {"mosaic", k_mosaic, int(sizeof k_mosaic / sizeof k_mosaic[0])},
    {"digital", k_digital, int(sizeof k_digital / sizeof k_digital[0])},
    {"tape", k_tape, int(sizeof k_tape / sizeof k_tape[0])},
    {"long", k_long, int(sizeof k_long / sizeof k_long[0])},
    {"multitap", k_multitap, int(sizeof k_multitap / sizeof k_multitap[0])},
    {"dub", k_dub, int(sizeof k_dub / sizeof k_dub[0])},
    {"reverse", k_reverse, int(sizeof k_reverse / sizeof k_reverse[0])},
    {"hall", k_hall, int(sizeof k_hall / sizeof k_hall[0])},
    {"plate", k_plate, int(sizeof k_plate / sizeof k_plate[0])},
    {"space", k_space, int(sizeof k_space / sizeof k_space[0])},
    {"room", k_room, int(sizeof k_room / sizeof k_room[0])},
    {"spring", k_spring, int(sizeof k_spring / sizeof k_spring[0])},
    {"gated", k_gated, int(sizeof k_gated / sizeof k_gated[0])},
    {"chorus", k_chorus, int(sizeof k_chorus / sizeof k_chorus[0])},
    {"ensemble", k_ensemble, int(sizeof k_ensemble / sizeof k_ensemble[0])},
    {"flanger", k_flanger, int(sizeof k_flanger / sizeof k_flanger[0])},
    {"phaser", k_phaser, int(sizeof k_phaser / sizeof k_phaser[0])},
    {"tremolo", k_tremolo, int(sizeof k_tremolo / sizeof k_tremolo[0])},
    {"doubler", k_doubler, int(sizeof k_doubler / sizeof k_doubler[0])},
    {"drive", k_drive, int(sizeof k_drive / sizeof k_drive[0])},
    {"distort", k_distort, int(sizeof k_distort / sizeof k_distort[0])},
    {"crush", k_crush, int(sizeof k_crush / sizeof k_crush[0])},
    {"amp", k_amp, int(sizeof k_amp / sizeof k_amp[0])},
    {"tapesat", k_tapesat, int(sizeof k_tapesat / sizeof k_tapesat[0])},
    {"eq", k_eq, int(sizeof k_eq / sizeof k_eq[0])},
    {"autofilt", k_autofilt, int(sizeof k_autofilt / sizeof k_autofilt[0])},
    {"comb", k_comb, int(sizeof k_comb / sizeof k_comb[0])},
    {"comp", k_comp, int(sizeof k_comp / sizeof k_comp[0])},
    {"gate", k_gate, int(sizeof k_gate / sizeof k_gate[0])},
    {"transient", k_transient, int(sizeof k_transient / sizeof k_transient[0])},
    {"half", k_half, int(sizeof k_half / sizeof k_half[0])},
    {"vinyl", k_vinyl, int(sizeof k_vinyl / sizeof k_vinyl[0])},
    {"tune", k_tune, int(sizeof k_tune / sizeof k_tune[0])},
    {"harmony", k_harmony, int(sizeof k_harmony / sizeof k_harmony[0])},
    {"ring", k_ring, int(sizeof k_ring / sizeof k_ring[0])},
    {"shift", k_shift, int(sizeof k_shift / sizeof k_shift[0])},
    {"stutter", k_stutter, int(sizeof k_stutter / sizeof k_stutter[0])},
    {"grain", k_grain, int(sizeof k_grain / sizeof k_grain[0])},
};

const Set* set_of(FxType type) {
    if (type == FxType::off || int(type) >= mach::kFxTypes) return nullptr;
    const char* key = mach::fx_desc(type).key;
    for (const Set& s : kFactory)
        if (std::strcmp(s.key, key) == 0) return &s;
    return nullptr;
}

}  // namespace

int fx_preset_count(FxType type) {
    const Set* s = set_of(type);
    return s != nullptr ? s->n : 0;
}

const FxPreset* fx_preset(FxType type, int index) {
    const Set* s = set_of(type);
    return s != nullptr && index >= 0 && index < s->n ? &s->items[index] : nullptr;
}

bool fx_preset_apply(mach::FxSlot& slot, int index, bool with_mix) {
    const FxPreset* p = fx_preset(FxType(slot.type), index);
    if (p == nullptr) return false;
    const int n = mach::fx_desc(slot.type).nparams;
    for (int i = 0; i < mach::kFxParams; i++) slot.p[i] = i < n ? p->p[i] : 0;
    if (with_mix) slot.mix = p->mix;
    return true;
}

int fx_preset_match(const mach::FxSlot& slot) {
    const int n = mach::fx_desc(slot.type).nparams;
    const int count = fx_preset_count(FxType(slot.type));
    for (int k = 0; k < count; k++) {
        const FxPreset* p = fx_preset(FxType(slot.type), k);
        bool same = true;
        for (int i = 0; i < n && same; i++) same = slot.p[i] == p->p[i];
        if (same) return k;
    }
    return -1;
}

size_t fx_preset_write(const mach::FxSlot& slot, const char* name, char* out, size_t n) {
    if (n == 0) return 0;
    const mach::FxDesc& d = mach::fx_desc(slot.type);
    char nm[kFxPresetNameLen];
    size_t k = 0;
    for (; name != nullptr && name[k] != 0 && k + 1 < sizeof nm; k++) nm[k] = name[k] == '\n' || name[k] == '\r' ? ' ' : name[k];
    nm[k] = 0;
    size_t len = 0;
    int w = std::snprintf(out, n, "KERN-FX 1\ntype=%s\nname=%s\nmix=%d\n", d.key, nm, int(slot.mix));
    if (w < 0 || size_t(w) >= n) return 0;
    len = size_t(w);
    for (int i = 0; i < d.nparams; i++) {
        w = std::snprintf(out + len, n - len, "p%d=%d\n", i, int(slot.p[i]));
        if (w < 0 || size_t(w) >= n - len) return 0;
        len += size_t(w);
    }
    return len;
}

bool fx_preset_parse(const char* text, size_t len, mach::FxSlot& slot, char* name) {
    static const char kHead[] = "KERN-FX 1";
    if (text == nullptr || len < sizeof kHead - 1 || std::strncmp(text, kHead, sizeof kHead - 1) != 0) return false;
    mach::FxSlot out{};
    out.type = 0;
    name[0] = 0;
    int mix = -1, p[mach::kFxParams];
    for (int& v : p) v = -1;
    bool have_type = false;
    size_t pos = sizeof kHead - 1;
    while (pos < len) {
        while (pos < len && (text[pos] == '\n' || text[pos] == '\r')) pos++;
        size_t end = pos;
        while (end < len && text[end] != '\n' && text[end] != '\r') end++;
        const char* line = text + pos;
        const size_t ll = end - pos;
        pos = end;
        const char* eq = static_cast<const char*>(std::memchr(line, '=', ll));
        if (eq == nullptr) continue;
        const size_t kl = size_t(eq - line);
        const char* val = eq + 1;
        const size_t vl = ll - kl - 1;
        const auto num = [&](int& dst) {
            char buf[8];
            if (vl == 0 || vl >= sizeof buf) return false;
            std::memcpy(buf, val, vl);
            buf[vl] = 0;
            char* e = nullptr;
            const long v = std::strtol(buf, &e, 10);
            if (*e != 0 || v < 0 || v > 127) return false;
            dst = int(v);
            return true;
        };
        if (kl == 4 && std::strncmp(line, "type", 4) == 0) {
            const FxType t = mach::fx_type_from_key(val, vl);
            if (t == FxType::count || t == FxType::off) return false;
            out.type = uint8_t(t);
            have_type = true;
        } else if (kl == 4 && std::strncmp(line, "name", 4) == 0) {
            size_t i = 0;
            for (; i < vl && i + 1 < size_t(kFxPresetNameLen); i++) name[i] = val[i];
            name[i] = 0;
        } else if (kl == 3 && std::strncmp(line, "mix", 3) == 0) {
            if (!num(mix)) return false;
        } else if (kl == 2 && line[0] == 'p' && line[1] >= '0' && line[1] < char('0' + mach::kFxParams)) {
            if (!num(p[line[1] - '0'])) return false;
        }
    }
    if (!have_type) return false;
    mach::fx_slot_set_type(out, FxType(out.type));
    if (mix >= 0) out.mix = uint8_t(mix);
    for (int i = 0; i < mach::fx_desc(out.type).nparams; i++)
        if (p[i] >= 0) out.p[i] = uint8_t(p[i]);
    slot = out;
    return true;
}

}  // namespace kern
