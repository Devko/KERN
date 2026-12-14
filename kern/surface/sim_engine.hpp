// KERN: a stand-in for kern-engine's model, enough to drive the STEP control map without audio:
// applies Commands to an EngineView and advances a playhead. Used by the surface tests (scripted
// gestures against a known view) and by `kern-vsurface --demo` (the panel plays on its own, so the
// control map can be tried and screenshotted before the engine is integrated).
//
// Not the engine: no sound, no undo history beyond a counter, scenes and locks only as flags.
//
// Owner: surface agent.
#pragma once
#include <cstdint>
#include "../ipc/commands.hpp"
#include "../ipc/views.hpp"

namespace kern {

class SimEngine {
public:
    SimEngine();
    void apply(const Command& c);
    void advance(double seconds);        // moves the playhead when playing
    // The view, with the v22 fields (SQ3) mirrored from the older ones: the sim keeps 32 steps and
    // 16 patterns, so a test may set either through view_mut().
    const EngineView& view() const { sync_v22(); return v_; }
    EngineView& view_mut() { return v_; }
    // A demo pattern on the first tracks (four on the floor, offbeat hats, a bass line).
    void load_demo();
    uint32_t applied() const { return applied_; }

private:
    void refresh_track(int t);
    void refresh_params();
    void on_sixteenth();
    void sync_v22() const;
    mutable EngineView v_;
    uint32_t trigs_[kPatterns][kMaxTracks] = {};
    uint8_t lengths_[kMaxTracks] = {};
    float params_[kMaxTracks][kTrackParams] = {};
    float master_[8] = {};
    float warmth_ = 0.3f;   // PERF: the master page's bank 2 (Master2Nudge / Master2Set)
    uint32_t locks_[kMaxTracks] = {};
    uint8_t lock_param_[kMaxTracks][kMaxSteps] = {};   // last locked param + 1, for the detail view
    float lock_val_[kMaxTracks][kMaxSteps] = {};
    double acc_ = 0;
    uint32_t applied_ = 0;
    int bank_xf_ = 0;
    double taps_[5] = {};
    int ntaps_ = 0;
    // performance depth: step fields (per track, all patterns alike), arp settings, the chain
    uint8_t fields_[kMaxTracks][kMaxSteps][int(StepField::Count)] = {};
    uint8_t arp_[kMaxTracks][int(ArpField::Count) + 1] = {};   // + on
};

}  // namespace kern
