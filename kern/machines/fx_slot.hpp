// The effect slots' data and registry (docs/concept/25-effects.md): what a project stores for a
// slot and what each type is. No DSP here, so core/ and the UI can include it; the engines are in
// fx.hpp.
#pragma once

#include <cstddef>
#include <cstdint>

namespace kern::mach {

// --- the registry -------------------------------------------------------------------------------

// Numbers are this build's only: files name a type by its KEY (FxDesc::key), so types may be
// added anywhere and reordered (14 MR2 did the same for machines). OFF is 0, so a zeroed slot is off.
// The order is TYPE's on the knob: by category, as 25 §3 lists them.
// On RETURN A-C, OFF is STOCK: the mixer's own delay, reverb and chorus, set from MASTER as before
// FX2 (Mixer::set_return), so a project from before the slots renders as it did.
enum class FxType : uint8_t {
    off = 0,
    digital, tape, long_delay, multitap, dub, reverse_delay, mosaic, // DELAY
    hall, plate, space, room, spring, gated, huge, shimmer,    // REVERB
    chorus, ensemble, flanger, phaser, tremolo,                // MOD
    doubler, night, rotary,                                    // MOD
    drive, distort, crush, amp, tape_sat, folder, cassette,    // DRIVE
    eq, autofilt, comb, resonator, vocoder, vowel, barber, spectral, // FILTER
    comp, gate, transient, squash, trance, midside,            // DYNAMICS
    half, vinyl, tune, harmony,                                // SPECIAL (FX12, FX13)
    ring, shifter, stutter, grain,                             // SPECIAL (FX9)
    count
};
constexpr int kFxTypes = int(FxType::count);
constexpr int kFxParams = 6;

constexpr bool fx_network_reverb(FxType type) {
    return type == FxType::huge || type == FxType::shimmer || type == FxType::night;
}
constexpr bool fx_has_hold(FxType type) {
    return fx_network_reverb(type) || type == FxType::spectral;   // Q6
}

// Where a type may go (25 §3).
enum : uint8_t { kFxInsert = 1, kFxReturn = 2, kFxMaster = 4 };

struct FxDesc {
    const char *key;        // stable, in files: "digital"
    const char *name;       // on the screen: "DIGITAL"
    const char *category;   // "DELAY", "REVERB", "MOD"
    uint8_t where;          // kFxInsert | kFxReturn | kFxMaster
    uint16_t cost;          // the Force's mean cost of one slot at its dearest setting, hundredths of a percent of the block (58 §3, A128)
    bool heavy;             // from the pool of 4 (25 §4): reverbs and the long delay
    uint8_t nparams;        // 0..kFxParams
    const char *param[kFxParams];      // "TIME", "FDBK" ...: the standard places within a category
    uint8_t field[kFxParams];          // what each byte means: a SendField (buses.hpp) or an FxCurve
    uint8_t def[kFxParams];            // a new slot's bytes
    uint8_t mix_def;                   // MIX on an insert (64: dry and wet both full), LEVEL on a return
    // A processor (EQ, COMP, DRIVE ...): its wet is the whole signal changed, not an echo added, so
    // MIX crossfades (0 dry, 127 the effect alone) instead of adding the wet to a full dry.
    bool processor = false;
};

// What a parameter byte means where no SendField fits (fx.cpp fx_param_value). Numbered past
// SendField's so one byte names either.
enum class FxCurve : uint8_t {
    unit = 0x80,     // 0..1
    pre_ms,          // reverb PRE: 0 to 250 ms, square law (fine at the short end)
    tone_hz,         // a low-pass: 500 Hz to 18 kHz, exponential
    space_decay_s,   // SPACE: 2 s to 60 s, exponential
    voices,          // ENSEMBLE: 1, 2 or 3
    width,           // 0 (mono) to 1.5, 1 at 85
    tape_feedback,   // TAPE: 0 to 1.05, past 1 the saturation holds it (self-oscillation)
    on_off,          // a switch: the upper half is on
    // FX3's
    gain_db,         // -15 dB to +15 dB, 64 exactly 0
    mid_hz,          // a bell: 100 Hz to 10 kHz, exponential
    low_cut_hz,      // 0 off, then 20 Hz to 1 kHz
    high_cut_hz,     // 127 off, else 1 kHz to 20 kHz
    cutoff_hz,       // a filter's: 30 Hz to 18 kHz, exponential
    mode3,           // LP, BP, HP: a third of the travel each
    stages,          // a phaser's: 4, 6, 8, 10, 12
    drive_gain,      // 0 dB to +48 dB, as a gain
    bits,            // 16 down to 1
    crush_rate_hz,   // 0 the rate as it is, down to 300 Hz at 127
    bipolar,         // -1 to 1, 64 exactly 0
    thresh_db,       // -48 dB to 0 dB
    ratio,           // 1:1 to 20:1, exponential
    attack_s,        // 0.1 ms to 100 ms, exponential
    release_s,       // 20 ms to 1 s, exponential
    makeup_db,       // 0 dB to +24 dB
    mode4,           // DISTORT's CHAR: FUZZ, CLIP, FOLD, RECT, a quarter each
    flange_s,        // a flanger's MANUAL: 0.2 ms to 8 ms, exponential
    // FX12 / FX13's
    key13,           // KEY: C to B, then PROJECT (follow the project's key and scale)
    scale_sel,       // SCALE: core/scales.hpp kScales
    interval15,      // HARMONY: -7 to +7 scale steps, 0 off
    taps,            // MULTITAP: 2 to 8 taps
    pattern4,        // MULTITAP: EVEN, RIT, ACCEL, RANDOM
    cab4,            // AMP: OFF, 1X12, 4X12, BASS
    speed3,          // HALF: 1/2, 1/4, 1/8
    double_s,        // DOUBLER: 8 ms to 60 ms, exponential
    retune_s,        // TUNE: 1 ms (hard) to 400 ms (natural), exponential
    // FX9's
    ring_hz,         // RING: 20 Hz to 5 kHz, exponential
    shift_hz,        // SHIFT: -2 kHz to +2 kHz, quadratic, 64 exactly 0
    grain_s,         // GRAIN: 15 ms to 400 ms, exponential
    pitch_st,        // GRAIN, STUTTER: -24 to +24 semitones, whole steps, 64 exactly 0
    gate_pat,        // GATE: 0 level gate, 1-8 trance patterns
    wave4,           // RING: SINE, TRI, SQR, SAW
    note61,          // COMB: a MIDI note C2 to C7
    huge_decay_s,    // 4 to 120 seconds
    lift,            // SHIMMER: +7 or +12 semitones
    motion,          // NIGHT: eight steps or random
    slices,          // MOSAIC: loop, glitch, reverse, mosaic, cloud
    slice_s,         // 1/64 to 1/8, seconds at the current tempo
    trance_pat,      // 1..8, the patterns shared with GATE
    vowel,           // continuous A E I O U sweep
    rotor,           // brake, chorale, tremolo
    chord_size,      // 3..5 notes
    degree,          // -7..+7, zero is the project root
};
// How many values a stepped curve has (mode3 3, ...); 0 for a knob.
int fx_curve_steps(uint8_t field);
constexpr uint8_t kFxCurveFirst = 0x80;

const FxDesc &fx_desc(FxType type);
inline const FxDesc &fx_desc(uint8_t type) { return fx_desc(type < kFxTypes ? FxType(type) : FxType::off); }
// The type a file's key names; FxType::count for a key this build does not know.
FxType fx_type_from_key(const char *key, std::size_t len);
// The next type on from `type` that may go `where` (Q1 TYPE turned, 25 §5), wrapping through OFF.
FxType fx_type_step(FxType type, int delta, uint8_t where);

// --- a slot, as the project stores it -----------------------------------------------------------

struct FxSlot {
    uint8_t type;      // FxType; 0 off
    uint8_t bypass;    // 1: the slot passes its input, its settings kept
    uint8_t mix;       // 0..127: MIX on an insert, LEVEL on a return or master slot
    uint8_t feed;      // RETURN A-C: 0..127 of the wet into the next return's bus (FEED, 25 §2)
    uint8_t p[kFxParams];   // 0..127 each, meaning fx_desc(type).field[i]
    bool operator==(const FxSlot &) const = default;
};
static_assert(sizeof(FxSlot) == 10);

// A slot set to `type` with that type's defaults (mix too); bypass off.
void fx_slot_set_type(FxSlot &slot, FxType type);
inline bool fx_slot_on(const FxSlot &s) { return s.type != 0 && s.type < kFxTypes && s.bypass == 0; }
// A parameter byte's value in its unit (seconds, Hz, 0..1 ...), beat for tempo-synced times.
float fx_param_value(uint8_t field, uint8_t byte, float beat_seconds);

// The fields Cmd::FxSet addresses (ipc/commands.hpp): TYPE sets the defaults with it.
enum class FxField : uint8_t { type = 0, bypass, mix, p0, feed = p0 + kFxParams, count };
// One field's byte moved by `delta` (b = 1 on the command) or set (`absolute`): TYPE steps through
// the types `where` allows, BYPASS is a switch, the parameters step as their SendField does
// (a TIME a division a unit). False when the field is out of range.
bool fx_slot_edit(FxSlot &slot, int field, int value, bool absolute, uint8_t where);

// FX4 (the panel): a Q-Link's turn of `detents`, `size` its share of the travel (0..1, the knob's
// acceleration). A knob moves size x 127 counts, at least one a turn; a stepped field (TIME's
// divisions, a switch, a mode; TYPE) a step a detent. False when the field is out of range.
bool fx_slot_turn(FxSlot &slot, int field, int detents, float size, uint8_t where);
// Whether a parameter byte is a choice (a division, a switch, a mode) rather than a knob.
bool fx_field_stepped(uint8_t field);
// A parameter byte as the OLED shows it, <= 10 characters: "1/8D", "2.4s", "38%", "-6.0dB", "LP".
void fx_param_text(uint8_t field, uint8_t byte, float beat_seconds, char *out, int n);
// A type's category as the picker's row: 0 DELAY, 1 REVERB, 2 MOD, 3 DRIVE, 4 FILTER, 5 DYNAMICS,
// 6 SPECIAL; -1 for OFF.
int fx_category_index(FxType type);
// Whether a parameter reads from the centre (EQ gains, a bipolar amount).
bool fx_field_bipolar(uint8_t field);

}  // namespace kern::mach
