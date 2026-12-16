// KERN: pad pressure (the Force's polyphonic aftertouch) as a performance control.
//
// Measured on the device (surface/force_map.hpp, spike run 1): aftertouch starts ~72 ms after the
// Note On and then follows the finger in 10 ms steps of up to ~40 units [V:S18]. Used raw, that is a
// staircase: a filter cutoff jumping 40/127 of its range every 10 ms zips. So the engine shapes and
// smooths it here, per track, once per block (64 frames, 1.45 ms):
//   - a dead zone (kDeadZone of full scale): a finger resting on a key, or the first light values
//     after the ~72 ms gap, moves nothing; above it the range is rescaled to 0..1, so full pressure
//     still reaches the whole amount. The size is a starting value, to be tuned by playing (D3);
//   - two one-poles in series on the modulation itself (amount x pressure): the first rises faster
//     than it falls (a squeeze should bite, a release should breathe out), the second rounds the
//     corners, so neither a 40-unit step nor an amount change on the Q-Link gives an edge;
//   - release (b = 1), STOP, a project load, and a track's last key going up (NoteOff with no key
//     of that track down: a safety net for a lost release) all return the target to 0, and the
//     value glides back to the knob's own;
// and the beat-repeat level ramps per sample.
//
// Two routes, chosen by the control map (personalities/step):
//   track  - a key pad's pressure (NOTE, the STEP keys rows) moves the track's pressure
//            destination: the machine's CUTOFF, by a per-track amount (-1..1 of the knob's range,
//            default kAmountDefault). The modulated value goes through resolve like an LFO, so the
//            screen's and OLEDs' effective value rides with the finger.
//   MIDI   - the mod wheel and channel pressure of a keyboard (a = 2): the same destination, kept
//            apart from the pads' so a key-up or STOP does not drop a wheel that is still held.
//   repeat - while a beat repeat is held, a held pad's pressure sets how much of the loop is
//            heard against the live master (0 live .. 1 loop). No pad pressing: 1, the full loop.
// Step pads ignore pressure (the map never sends it).
//
// Amounts are live state for now: not stored in the project file (the engine agent may add a
// chunk). Audio thread only after init(); no allocation, no locks.
//
// Owner: surface agent (the surface-map role), hooked into engine.cpp at command() and
// resolve_track() and around the beat repeat.
#pragma once
#include <cstdint>
#include "../core/params.hpp"
#include "../ipc/commands.hpp"

namespace kern {

class PadPressure {
public:
    static constexpr float kAmountDefault = 0.4f;   // 0.4 of CUTOFF's knob: ~4 octaves on the drums
    static constexpr float kDeadZone = 10.0f / 127.0f;   // pressure under this is no pressure
    static constexpr float kRiseMs = 10.0f;         // first pole: a 10 ms AT step is smoothed over
    static constexpr float kFallMs = 40.0f;         // about one step up, four down
    static constexpr float kRoundMs = 6.0f;         // second pole: no corner at a step's start
    static constexpr int kMaxBlock = 64;

    // The dead zone and rescale (0..1 in, 0..1 out).
    static float shape(float pressure);

    // Not real-time: coefficients and the CUTOFF parameter of every machine.
    void init(float rate, int block);

    // Audio thread. True when the command was a pressure command (the engine then ignores it).
    bool command(const Command& c);
    // Once per block per track while resolving: advances the track's smoothing and adds the
    // modulation to v (the track's resolved parameters, 0..1).
    void apply(int t, MachineId m, float* v, bool route_pressure = false, bool route_wheel = false);
    // Around the beat repeat: pre() keeps the dry block while a repeat is heard at less than
    // full level, post() mixes it back. Both advance the repeat level once per block.
    void repeat_pre(const float* out, int frames, bool repeat_active);
    void repeat_post(float* out, int frames);
    // STOP, a project load: every target back to rest (the value glides there).
    void reset();
    // One track's target back to rest (its last key went up).
    void release(int t);
    // A MIDI controller's pressure (mod wheel, channel pressure; Cmd::PadPressure a = 2) is held
    // apart: it stays where the hand left the wheel through key-ups, STOP and patterns, and the
    // larger of it and the pads' pressure moves the destination. Back to rest: MIDI IN changed.
    void clear_ext() {
        for (int i = 0; i < kMaxTracks; ++i)
            ext_[i] = after_[i] = wheel_[i] = key_after_[i] = key_wheel_[i] = 0.f;
    }
    float aftertouch(int t) const { return after_[t]; }
    float wheel(int t) const { return wheel_[t]; }
    float key_after(int t) const { return key_after_[t]; }
    float key_wheel(int t) const { return key_wheel_[t]; }
    float ext(int t) const { return (t >= 0 && t < kMaxTracks) ? ext_[t] : 0.0f; }

    float amount(int t) const { return (t >= 0 && t < kMaxTracks) ? amount_[t] : 0.0f; }
    // The smoothed modulation the track's destination gets, in knob units (-1..1).
    float value(int t) const { return (t >= 0 && t < kMaxTracks) ? value_[t] : 0.0f; }
    float target(int t) const { return (t >= 0 && t < kMaxTracks) ? target_[t] : 0.0f; }
    float repeat_level() const { return rep_value_; }
    int cutoff_param(MachineId m) const { return cutoff_[int(m) % kMachineCount]; }

private:
    float step(float& v, float target) const;

    float after_[kMaxTracks]{}, wheel_[kMaxTracks]{};
    float key_after_[kMaxTracks]{}, key_wheel_[kMaxTracks]{};
    float ext_[kMaxTracks] = {};      // a MIDI controller's shaped pressure 0..1 (see clear_ext)
    float target_[kMaxTracks] = {};   // shaped pressure 0..1
    float stage_[kMaxTracks] = {};    // first pole's output (modulation, knob units)
    float value_[kMaxTracks] = {};    // second pole's output: what apply() adds
    float amount_[kMaxTracks] = {};
    int8_t cutoff_[kMachineCount] = {};
    float rise_ = 1.0f, fall_ = 1.0f, round_ = 1.0f;
    float rep_target_ = 1.0f, rep_value_ = 1.0f, rep_from_ = 1.0f;
    bool dry_valid_ = false;
    float dry_[2 * kMaxBlock] = {};
};

}  // namespace kern
