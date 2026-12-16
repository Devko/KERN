// KERN: the engine's per-track run-time state (engine.cpp, perform.cpp). Internal to engine/.
#pragma once
#include <cstdint>

#include "../machines/buses.hpp"
#include "../machines/click.hpp"
#include "../machines/repeat.hpp"
#include "../machines/track.hpp"

#include "engine.hpp"

namespace kern {

// Everything one track needs at run time. The machine it plays is an instance of Engine's
// MachineBank (engine/machine_bank.hpp, docs/concept/14 MR3), made at start-up, so a machine
// change on stage is a pointer swap, never an allocation.
struct TrackRt {
    mach::Machine* m = nullptr;
    MachineId machine = MachineId::Kick;
    // A machine cut while it sounds (a machine change, STOP twice) is faded over kCutFrames
    // first and killed at the end of the fade (Engine::cut). `fading` may be `m` itself (STOP
    // twice: the track's own voices fade) or the machine the track just left.
    mach::Machine* fading = nullptr;
    float fade_gain = 0.0f;
    // Back to the machine still fading (the crossfader across 50 % and back inside the fade): it
    // rises from where its fade got instead of jumping to full (review AU-4). 1 = not rising.
    float rise_gain = 1.0f;

    mach::TrackParams bytes{};       // this block's machine bytes
    mach::TrackParams prepared{};    // what the machine was last prepared with
    bool prepared_valid = false;
    mach::ChainMix mix{};
    mach::TrackParams chain_bytes{};
    mach::ChainMix chain_mix{};
    bool chain_valid = false;

    uint64_t lock_mask = 0;          // the locks of the last trig, held until the next one (bit = address, core/fx_addr.hpp)
    float lock_val[kAddrs] = {};   // written only with rc.valid = false (or a lock_mask change)
    float eff[kTrackParams] = {};    // resolved values, for the view
    // SQ5 LOCK GLIDE: the params gliding to their lock (bit set), from `glide_from`, started at
    // engine frame `glide_t0` and reached `glide_len` frames later (Engine::glide_start).
    // SQ6 RETRIG: where the track last trigged, for a MOD slot's cycle (Engine::mod_value).
    uint64_t mod_trig_frame = 0;
    double mod_trig_ticks = 0.0;
    float pitch_mod = 0.0f;          // SQ9 VARISPEED: the semitones last given to `m` (pitch_mod_m)
    const void* pitch_mod_m = nullptr;
    uint64_t glide_mask = 0;
    float glide_from[kAddrs] = {};
    // FX4b: the inserts' parameters as heard this block (resolve_track): bytes, and the bits (address - kFxAddrBase)
    // where they differ from the slot's own. The slot goes to the mixer with them (Engine::fx_heard_insert).
    uint8_t fx_byte[kFxAddrs] = {};
    uint16_t fx_over = 0;
    uint64_t glide_t0 = 0;
    double glide_len = 1.0;

    // The track's parameters as resolved before the LFO and pad pressure (Engine::resolve_track):
    // the scene morph, the locks, the macros, quantized and turned into machine bytes. Made again
    // only when an input changed. The key: Engine::resolve_gen_ (bumped by every command but the
    // performance moves that cannot reach these inputs, and by every project, preset or pattern
    // swap off the command path), the machine heard, the crossfader, the lock mask, the macro
    // learning. A trig's new lock values clear `valid` (perform.cpp).
    struct Resolved {
        bool valid = false;
        int8_t learn = -1;
        int8_t lfo_dest = 0;         // 0 none, else the LFO's destination param + 1
        MachineId machine = MachineId::Kick;
        uint32_t gen = 0;
        uint32_t xfade_bits = 0;
        uint64_t lock_mask = 0;
        float lfo_bars = 0.0f;
        float xy_send_d = 0.f;
        float v[kAddrs] = {};            // the values before the LFO and pressure (machine params, then the inserts' FX4b)
        float eff[kTrackParams] = {};    // param_quantize of v
        uint8_t byte[kTrackParams] = {};     // param_byte of v (knobs with a byte target)
        uint8_t target[kTrackParams] = {};   // param_def(machine, i).target
        mach::TrackParams bytes{};       // hidden bytes, then every knob's byte in param order
    } rc;
    int hat_group = 0;

    float meter = 0.0f;
    uint32_t last_trig_frame = 0;
    float voice_centre = -1.f;   // VOICING CLOSE: the last chord's upper notes' mean pitch (-1 none)
    uint8_t playing_step = 255;
    int skip_step = -1;              // a live-recorded step not to fire again this pass
    bool clip_stopped = false;       // CLIP STOP: silent until the next pattern starts
    float steps_acc = 0.0f;

    // performance depth
    bool pre = false;                // the last condition result (PRE / NOT PRE)
    int early_pat = -1;              // a negative-micro trig decided ahead: its pattern and cycle step
    uint32_t early_cs = 0;
    float field_acc = 0.0f;          // accumulates fine knob moves on step fields
    // ARP: keys physically down, the latched chord, the walk
    uint8_t down[kArpMaxInput] = {};
    uint8_t ndown = 0;
    uint8_t latched[kArpMaxInput] = {};
    uint8_t nlatched = 0;
    bool fresh = true;               // every key was up: the next key starts a new latched chord
    uint8_t arp_vel = 100;
    uint32_t arp_hit = 0;
    double arp_next = -1.0;          // arp clock tick of the next hit, < 0 idle
    uint8_t arp_last = 255;
};

}  // namespace kern
