// KERN: the track's MOD slots (docs/concept/41-sequencer-extras.md, SQ6). Slot 0 is the FX bank's LFO
// (RATE, DEPTH and DEST stay knobs: they morph, lock and learn as any parameter) with three settings
// the knobs have no room for: the SHAPE, a FREE rate in Hz and RETRIG. Slot 1 is a second LFO whose
// every setting lives here. Zeroed memory is slot 0 as it always was (a triangle on the bar, FREE
// off, RETRIG off) and slot 1 off, so a project from before MOD plays to the bit.
//
// No DSP: core stays free of machines. The engine reads the slots in resolve_track.
#pragma once
#include <cstdint>
#include "../ipc/commands.hpp"

namespace kern {

enum : uint8_t { kModTri = 0, kModSine, kModRampUp, kModRampDown, kModSquare, kModSampleHold, kModShapes };
enum : uint8_t { kModFree = 1u << 0, kModRetrig = 1u << 1 };

struct Mod {
    uint8_t shape;   // kMod*; 0 is the triangle the LFO always was (+1 at its start)
    uint8_t mode;    // kModFree: RATE is Hz, not bars; kModRetrig: every trig restarts the cycle
    uint8_t rate;    // 0..127: FREE 0.05..20 Hz (exponential); else a kLfoRates index (slot 1) -- slot 0's
                     // synced rate is the FX bank's RATE knob
    int8_t depth;    // slot 1: -64..63, 0 none, the sign inverts. Slot 0's depth is the DEPTH knob
    uint8_t dest;    // slot 1: 0 off, else kLfoDests-1 parameters 0..15 + 1
    uint8_t pad_[3];
    bool operator==(const Mod&) const = default;
};
static_assert(sizeof(Mod) == 8);
inline bool mod_default(const Mod& m) { return m == Mod{}; }

// Rate in Hz of a FREE rate byte: 0.05 * 2^(rate * 8.64 / 127), 0.05 .. 20 Hz.
float mod_free_hz(uint8_t rate);
// The wave at `phase` (0..1 through the cycle), -1..1. `cycle` counts whole cycles (S+H draws
// once per cycle, from it and `seed`, a hash: the same draw every time for a given cycle).
float mod_wave(int shape, double phase, uint32_t cycle, uint32_t seed);
// Slot 1's depth byte as the factor the wave is scaled by, -1..1 (63.5 counts either side).
inline float mod_depth(int8_t d) { return float(d) * (1.0f / 63.5f); }

// ModField as integers (Cmd::ModSet). Slot 0 has no DEPTH or DEST here (they are knobs).
int mod_field_min(int slot, ModField f);
int mod_field_max(int slot, ModField f);
bool mod_field_exists(int slot, ModField f);
int mod_field_value(const Mod& m, ModField f);
void mod_field_assign(Mod& m, ModField f, int v);   // clamped
const char* mod_shape_name(int shape);              // "TRI" "SINE" "RAMP+" "RAMP-" "SQR" "S+H"
const char* mod_field_name(ModField f);             // "SHAPE" "FREE" "RETRIG" "RATE" "DEPTH" "DEST"

}  // namespace kern
