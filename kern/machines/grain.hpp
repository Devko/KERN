// KERN: GRAIN (docs/concept/18-grain.md). Granular playback of zone 1 of the track's sample map (the
// SAMPLER's sample layer, core/sample_data.hpp): short windowed grains read from a place in the
// file, many at once, so a sample becomes a cloud, a frozen moment, a slow stretch or a buzz.
//
// A note starts a stream. A stream launches grains DENSITY times a second; each reads SIZE of the
// file from POSITION plus the stream's SCAN offset, moved at random by up to SPRAY, at the note's
// pitch (C3 = the zone's root plays the file's pitch, + TUNE, + a random PITCH RND), through a
// window (WINDOW), panned at random by up to SPREAD. SCAN moves the stream's place through the file
// at up to the file's own speed either way, so the sound can be held still (0), stretched (a
// little) or followed in time (+100 %), its pitch untouched. Four streams play at once, so a chord
// is four clouds; 32 grains in all, shared by the streams. A grain that finds no free place is
// skipped: it would only have been one more among many, and a skip makes no click.
//
// The level stays even across SIZE and DENSITY: each grain is scaled by 1 / sqrt(overlap), the
// grains sounding at once on average (SIZE x DENSITY), weighted by the window's power, so a dense
// cloud of uncorrelated grains sounds about as loud as a sparse one.
//
// No clicks: every grain is windowed, a grain never reads past the file's ends (it is moved
// inwards to fit, or shortened when the file is shorter than it), a stream's level is an
// ATTACK / RELEASE envelope, and a stream stolen by a fifth note fades out over 2 ms.
//
// TrackParams bytes (core/params.cpp kGrain). Discrete knobs send their index as the byte:
//   0 TUNE (byte * 49 / 128) - 24 semitones      1 POSITION 0-100 % of the file
//   2 SPRAY a grain's place moved at random by up to +-u^2 x half the file
//   3 SIZE 5 ms x 2^(7.644 u), 5 ms-1 s           8 DENSITY 2^(7 u) grains a second, 1-128
//   9 SCAN -100 % .. +100 % of the file's own speed, 0 at byte 64
//  10 PITCH RND a grain's pitch moved at random by up to +-12 u^2 semitones
//  11 SPREAD a grain's pan moved at random by up to +-u
//  24 ATTACK 0, else 1 ms x 2^(11 u)   25 RELEASE 5 ms x 2^(10 u)
//  26 PLAY GATE HOLD GATE REV HOLD REV   27 WINDOW SMOOTH PERC FLAT
// The insert chain reads 4-7 and 12-15 as on every track (CUTOFF, RESO, F.MODE, pan, sends).
//
// GATE streams end with the note (its length, or the key coming up; a trig with neither plays its
// attack, then its release); HOLD streams run until STOP or until a fifth note takes their place,
// and a HOLD trig of a note already playing changes nothing, so a C3 on every bar keeps one
// cloud going. REV reads every grain backwards (SCAN keeps its direction). VariSpeed
// (set_pitch_mod) moves every grain's pitch.
//
// A PolyMachine only for the engine's stereo path (engine.cpp wide_of): it takes no voices from
// VA POLY's budget.
#pragma once
#include <cstdint>

#include "../core/sample_data.hpp"
#include "polypool.hpp"

namespace kern::mach {

enum class GrainPlay : uint8_t { gate = 0, hold = 1, gate_rev = 2, hold_rev = 3 };
enum class GrainWindow : uint8_t { smooth = 0, perc = 1, flat = 2 };
constexpr int kGrainPlays = 4, kGrainWindows = 3;

// The knobs' curves, shared with the tests and the display (core/params.cpp).
constexpr float kGrainSizeMinMs = 5.0f, kGrainSizeOct = 7.6439f;    // 5 ms .. 1 s
constexpr float kGrainDensityOct = 7.0f;                            // 1 .. 128 a second
constexpr float kGrainPitchRndSemis = 12.0f;

class Grain : public PolyMachine {
public:
    static constexpr int kStreams = 4;                 // notes at once
    static constexpr int kStreamSlots = kStreams + 2;  // and streams fading out after a steal
    static constexpr int kGrains = 32;                 // grains at once, all streams together
    static constexpr int kPending = 8;                 // trigs waiting for their frame in a block

    void init(float sample_rate) override;
    void set_table(const SampleTable* table) { table_ = table; }
    void set_map(const SampleMap& map) { map_ = map; }   // the audio thread (engine apply)
    const SampleMap& map() const { return map_; }
    void seed(uint32_t s);   // the random stream (the bank gives each track its own)

    void prepare(const TrackParams& params) override;
    void trigger(const Trig& trig) override;
    void release(uint8_t note) override;
    void release_all() override;
    void kill_all() override;
    void render_add(float* out, int frames) override;
    void render_add_stereo(float* left, float* right, int frames) override;
    bool active() const override { return active_; }
    int used_params() const override { return 12; }
    const char* param_name(int index) const override;

    // No voices from the poly budget.
    int budget_voices() const override { return 0; }
    bool would_add_voice(uint8_t) const override { return true; }
    int quietest_voice(float& level) const override { level = 0.0f; return -1; }
    void choke(int) override {}

    // The bank slots the streams and grains hold (engine: SampleStore::publish_use).
    void add_use(SampleUse& use) const;

    // For tests and the view.
    int streams_on() const;          // streams playing, not counting those fading out after a steal
    int grains_on() const;
    uint32_t grains_started() const { return started_; }
    uint32_t grains_skipped() const { return skipped_; }
    bool read_outside() const { return outside_; }   // a grain read past the file's ends (never)
    double place(int note) const;    // the stream of `note`: its place in the file, 0-1; -1 none

private:
    enum Stage : uint8_t { idle = 0, attack, hold, release_ };
    struct Stream {
        Stage stage = idle;
        bool dying = false;          // stolen: fades out over 2 ms
        float cut = 1.0f;
        const SampleData* s = nullptr;
        int slot = -1;
        int note = -1;
        float semis = 0.0f;          // note - root
        int dir = 1;
        bool held = false;           // HOLD: ignores the note's end
        bool burst = false;          // GATE with no length and no release coming: attack, then release
        int gate = -1;               // frames until the note ends; -1 none
        double scan = 0.0;           // SCAN's offset from POSITION, file frames
        double next = 0.0;           // frames to the next grain
        float env = 0.0f;
        float level = 1.0f;          // heard; glides to level_to (~1 ms) so a GATE retrig's new velocity does not step
        float level_to = 1.0f;
        uint32_t age = 0;
    };
    struct G {
        int stream = -1;             // -1: free
        const SampleData* s = nullptr;
        int slot = -1;
        double pos = 0.0;            // file frame
        double rate = 0.0;           // file frames a frame, signed
        float w = 0.0f, wstep = 0.0f;   // place in the window table and its step a frame
        float gl = 1.0f, gr = 1.0f;  // pan and level
        uint8_t window = 0;
    };
    struct Pending {
        int wait = 0;
        uint8_t note = 60, velocity = 100;
        bool accent = false, held = false;
        uint32_t gate = 0;
    };

    void start(const Pending& p);
    void launch(Stream& st, int index);
    int take_stream(int note);
    float rnd();                     // [-1, 1)
    void render(float* l, float* r, int frames, bool stereo);

    const SampleTable* table_ = nullptr;
    SampleMap map_{};
    float rate_ = 44100.0f;
    float fade_step_ = 1.0f / 88.2f;   // 2 ms
    uint32_t rng_ = 0x6A09E667u;
    uint32_t age_ = 0;

    // From prepare.
    float tune_ = 0.0f, position_ = 0.0f, spray_ = 0.0f;
    float size_frames_ = 4410.0f, density_ = 20.0f, scan_ = 0.0f;
    float pitch_rnd_ = 0.0f, spread_ = 0.0f;
    float atk_step_ = 1.0f, rel_coef_ = 0.0f;
    GrainPlay play_ = GrainPlay::gate;
    GrainWindow window_ = GrainWindow::smooth;

    Stream st_[kStreamSlots];
    G g_[kGrains];
    Pending pend_[kPending];
    int npend_ = 0;
    int ngrains_ = 0;
    uint32_t started_ = 0, skipped_ = 0;
    bool outside_ = false;
    bool active_ = false;
};

}  // namespace kern::mach
