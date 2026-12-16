// KERN: the engine's machine instances (docs/concept/14-machines.md §5, MR3). TrackRt holds a
// pointer to the machine it plays and nothing of the machines themselves; every instance lives
// here, made in Engine::init before audio starts, never on the audio thread.
//
// A machine whose descriptor has pool 0 (core/machines.hpp) has one instance per track, and track
// t always plays instance t: a machine change is a pointer swap and never fails, and the sound is
// exactly what it was when TrackRt held the instances. POLYWERK and SUBWERK keep a small adapter
// per track and lend it a synth from their pool (12 §3); the engine takes and gives back those
// synths (Engine::apply_machine, werk_idle, werk_retry).
//
// Adding a machine: its instance array (or pool) here, a case in instance(), its init in init().
// Internal to engine/.
#pragma once
#include <cstdint>

#include "../core/params.hpp"
#include "samples.hpp"
#include "../machines/grain.hpp"
#include "../machines/acid.hpp"
#include "../machines/fm4.hpp"
#include "../machines/keys.hpp"
#include "../machines/hat.hpp"
#include "../machines/kick.hpp"
#include "../machines/loop.hpp"
#include "../machines/noise.hpp"
#include "../machines/pluck.hpp"
#include "../machines/supersaw.hpp"
#include "../machines/midi.hpp"
#include "../machines/perc.hpp"
#include "../machines/sampler.hpp"
#include "../machines/snare.hpp"
#include "../machines/va.hpp"
#include "../machines/vapoly.hpp"
#include "../machines/werk/polywerk.hpp"
#include "../machines/werk/subwerk.hpp"

namespace kern {

// One track's instances of the machines that take one per track, and its Werk adapters.
struct TrackMachines {
    mach::Kick kick;
    mach::Snare snare;
    mach::Hat hat;
    mach::Perc perc;
    mach::VaMono va;
    mach::VaPoly poly;
    mach::PolyWerk werk;             // holds a synth from PolyWerkPool while it is the machine
    mach::SubWerk sub;               // holds a synth from SubWerkPool while it is the machine
    mach::Sampler sampler;           // reads the bank's SampleStore (engine/samples.hpp)
    mach::MidiOut midi;              // sends through the engine's MidiSink (Engine::midi_out)
    mach::Loop loop;                 // a loop from the bank's SampleStore (17)
    mach::Grain grain;               // grains of a sample from the bank's SampleStore (18)
    mach::VaMono wave;               // WAVE MONO: VA MONO's voice on the wavetables (19 §2)
    mach::VaPoly wpoly;              // WAVE POLY
    mach::Fm4 fm4;                   // FM4 (19 §3)
    mach::EPiano epiano;             // E-PIANO (33 §2)
    mach::Organ organ;               // ORGAN (33 §3)
    mach::Strings strings;           // STRINGS (33 §4)
    mach::Acid acid;                 // ACID (28)
    mach::Pluck pluck;               // PLUCK (53 §2)
    mach::SuperSaw super;            // SUPER (53 §3)
    mach::NoiseMachine noise;        // NOISE (53 §4)
    mach::Sampler rack;              // RACK (55): the SAMPLER's voice with set_rack(true), a pad a zone
};

class MachineBank {
public:
    MachineBank() = default;
    MachineBank(const MachineBank&) = delete;
    MachineBank& operator=(const MachineBank&) = delete;
    ~MachineBank();

    // Start-up: allocates every instance and the pools. `midi`: where the MIDI machines send (the
    // engine's ring for the surface thread); null sends nothing.
    void init(float rate, int tracks, mach::MidiSink* midi = nullptr);

    // The instance track t plays for machine m; no allocation. An id this build does not have:
    // KICK, as before the registry (a project file maps unknown keys before this, core/projfile).
    mach::Machine* instance(MachineId m, int t);

    TrackMachines& track(int t) { return per_track_[t]; }
    // The poly synth track t plays for machine m when it draws on the engine's shared voice
    // budget (Engine::kPolyCost, doc 56 section 8: VA POLY, WAVE POLY, FM4, E-PIANO, ORGAN, STRINGS, PLUCK, SUPER), else null. Chords go through it too.
    mach::PolyMachine* budget_poly(MachineId m, int t);
    mach::PolyWerkPool& werk_pool() { return *werk_pool_; }
    mach::SubWerkPool& sub_pool() { return *sub_pool_; }
    SampleStore& samples() { return *samples_; }   // the SAMPLERs' sample data (15 §1)

    // The audio thread, once a block: the sample slots the first `tracks` tracks' SAMPLERs,
    // LOOPs and GRAINs hold (and the audition's).
    void publish_sample_use(int tracks);

    // Track t's sample map, as bank slots, for machine m when it plays one (kMachSampleMap).
    void set_sample_map(MachineId m, int t, const SampleMap& map);

    // The audition (15 SP6): one SAMPLER voice of its own, at the knobs' defaults (ONE, ONE SHOT,
    // the whole file at its own pitch), heard before a file is assigned. The audio thread.
    void audition_play(uint8_t slot, uint32_t serial, uint32_t first = 0, uint32_t end = 0);
    void audition_stop();                      // a 2 ms fade
    bool audition_active() const;
    // Adds the audition into interleaved L R `out` at `gain`; frames <= kAuditionFrames.
    void audition_render(float* out, int frames, float gain);
    static constexpr int kAuditionFrames = 64;

private:
    TrackMachines* per_track_ = nullptr;
    mach::PolyWerkPool* werk_pool_ = nullptr;
    mach::SubWerkPool* sub_pool_ = nullptr;
    SampleStore* samples_ = nullptr;
    mach::Sampler* audition_ = nullptr;
    float aud_l_[kAuditionFrames] = {}, aud_r_[kAuditionFrames] = {};
    int tracks_ = 0;
};

}  // namespace kern
