// KERN: LOOP (docs/concept/17-loop.md). Plays zone 1 of the track's sample map (the SAMPLER's
// sample layer, core/sample_data.hpp) as a loop that follows KERN's tempo. One loop a track,
// stereo: a stereo file keeps its image, a mono one sits in the middle for the chain's PAN.
//
// The loop runs on a timeline counted in the file's own frames along the play direction (u, 0 at
// the region's start). u moves at the tempo: (file frames a beat) / (engine frames a beat) a
// frame, so a loop of 4 beats takes 4 beats at any tempo. What is heard follows the timeline in
// one of three ways (SYNC):
//   REPITCH  one read head at the timeline's speed: pitch moves with the tempo, as a turntable.
//   BEATS    a grain at every GRAIN division of the timeline (1/16 by default), each read at the
//            file's own pitch (+ TUNE) from where its division starts and faded out where the
//            division ends: transients stay where they were, the pitch stays, a slow tempo leaves
//            short gaps after each division.
//   SMOOTH   overlapping Hann grains, two at a time, launched every half grain from the timeline:
//            no gaps, softer transients; pads, textures, vocals.
// A trig jumps the timeline to a slice: note 60 (C3) plays slice 1, the loop's start, as on the
// pads of NOTE; the region holds SLICES equal slices along the play direction, and notes past
// them wrap round. A trig that lands within 10 ms of where the loop already is leaves it alone, so
// a C3 on the first step of every bar keeps a playing loop seamless. No clicks: a head that stops
// fades out over 2 ms; one that starts fades in over 1 ms, and where the start is known ahead
// (the next BEATS division, the loop coming round) it starts 1 ms early so the division's
// transient is heard whole. The file's own first frame (last, reversed) starts at full level.
//
// TrackParams bytes (core/params.cpp kLoop). Discrete knobs send their index as the byte:
//   0 TUNE  (byte * 49 / 128) - 24 semitones; BEATS and SMOOTH only (REPITCH's pitch is the tempo)
//   1 FINE  +-50 cents, 0 at 64
//   2 SYNC  REPITCH BEATS SMOOTH          3 BEATS  the file's length: AUTO 1 2 3 4 6 8 12 16 24 32 48 64
//   8 START in sixteenths of the file's beat, 0-127   9 LENGTH ALL 1/4 1/2 1 2 3 4 6 8 12 16 24 32 48 64 beats
//  10 SLICES 2 4 8 16 32 64              11 PLAY   LOOP, LOOP REV, GATE, GATE REV
//  24 ATTACK 0, else 1 ms x 2^(11 u)   25 RELEASE 5 ms x 2^(10 u)   26 VEL>LEVEL   27 GRAIN 1/32 1/16 1/8 1/4
// The insert chain reads 4-7 and 12-15 as on every track (CUTOFF, RESO, F.MODE, pan, sends).
//
// LOOP modes run until STOP (release_all) or the next trig; GATE modes end with the note (its
// length, or the key coming up) and RELEASE. VariSpeed (set_pitch_mod) moves the pitch of BEATS
// and SMOOTH; REPITCH ignores it, since its pitch is its speed and the loop would leave the beat.
//
// A PolyMachine only for the engine's stereo path (engine.cpp wide_of): it takes no voices from
// VA POLY's budget.
#pragma once
#include <cstdint>

#include "../core/sample_data.hpp"
#include "polypool.hpp"

namespace kern::mach {

enum class LoopSync : uint8_t { repitch = 0, beats = 1, smooth = 2 };
enum class LoopPlay : uint8_t { loop = 0, loop_rev = 1, gate = 2, gate_rev = 3 };
constexpr int kLoopSyncs = 3, kLoopBeatChoices = 13, kLoopLengths = 15, kLoopSliceChoices = 6;
constexpr int kLoopPlays = 4, kLoopGrains = 4, kLoopStarts = 128;
constexpr float kLoopBeats[kLoopBeatChoices] = {0, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64};   // 0: AUTO
constexpr float kLoopLength[kLoopLengths] = {0, 0.25f, 0.5f, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64};   // 0: ALL
constexpr int kLoopSlices[kLoopSliceChoices] = {2, 4, 8, 16, 32, 64};
constexpr float kLoopGrain[kLoopGrains] = {0.125f, 0.25f, 0.5f, 1.0f};   // beats: 1/32 1/16 1/8 1/4

// AUTO's guess at a file's length in beats: the power of two that puts its tempo in [88, 176) BPM.
float loop_auto_beats(uint32_t frames, int rate);

class Loop : public PolyMachine {
public:
    static constexpr int kHeads = 8;     // read heads: playing, grains, and those fading out
    static constexpr int kPending = 4;   // trigs waiting for their frame in a block

    void init(float sample_rate) override;
    void set_table(const SampleTable* table) { table_ = table; }
    void set_map(const SampleMap& map) { map_ = map; }   // the audio thread (engine apply)
    const SampleMap& map() const { return map_; }

    void prepare(const TrackParams& params) override;
    void set_tick_frames(float frames) override;
    void trigger(const Trig& trig) override;
    void release(uint8_t note) override;
    void release_all() override;
    void kill_all() override;
    void render_add(float* out, int frames) override;
    void render_add_stereo(float* left, float* right, int frames) override;
    bool active() const override { return active_; }
    int used_params() const override { return 12; }
    const char* param_name(int index) const override;

    // No voices from the poly budget: one loop a track.
    int budget_voices() const override { return 0; }
    bool would_add_voice(uint8_t) const override { return true; }
    int quietest_voice(float& level) const override { level = 0.0f; return -1; }
    void choke(int) override {}

    // The bank slot the loop holds (engine: SampleStore::publish_use).
    void add_use(SampleUse& use) const;

    // For tests and the view: where the loop is.
    bool playing() const { return run_; }
    double timeline() const { return u_; }            // file frames from the region's start
    double region_frames() const { return len_; }
    double speed() const { return speed_; }           // file frames a frame
    float file_beats() const { return float(beats_); }
    int heads_on() const;
    LoopSync sync() const { return sync_; }

private:
    enum Kind : uint8_t { off = 0, tape, grain };
    struct Head {
        Kind kind = off;
        const SampleData* s = nullptr;   // a head fading out keeps the sample it started on
        int slot = -1;
        double pos = 0.0;      // file frame
        double rate = 0.0;     // file frames a frame, signed
        float gain = 0.0f;     // the fade
        float in = 0.0f;       // fade-in step a frame, 0 when in
        bool out = false;      // fading out
        int win = 0;           // SMOOTH: the Hann window's length in frames; 0 none
        int wpos = 0;
        bool limited = false;  // BEATS: fade out before `limit` (the division's end)
        double limit = 0.0;
        int delay = 0;         // frames before it starts (a file edge reached a little ahead)
    };
    struct Pending {
        int wait = 0;
        uint8_t note = 60, velocity = 100;
        bool accent = false, held = false;
        uint32_t gate = 0;
        uint32_t late = 0;      // a live jump just after a sixteenth line: frames it is late
        uint32_t step = 0;      // a live jump waiting for its line: the sixteenth's length
    };

    bool resolve();                      // the sample and its beats, region and speed
    void region();                       // rs_, len_, speed_ from the knobs and the sample
    double src(double u) const;          // the timeline's file frame
    void start(const Pending& p);        // a trig at this frame
    void jump(double u);                 // fade the heads out, start the timeline at u
    // A head of the mode at timeline u. `ahead` > 0: u is reached that many frames from now, and
    // the head fades in over them so it is fully in where u starts (a transient keeps its attack);
    // at a file edge it waits instead and starts there at full level.
    void launch(double u, bool mid, double ahead);
    bool edge(double u) const;
    double next_division(double u) const;
    double align(double target, const Head& ref) const;   // SMOOTH's WSOLA search   // BEATS: the next division after u, at most the loop's end           // u is the file's first frame (last, reversed)
    void fade_out_all();
    int free_head();
    void render(float* l, float* r, int frames, bool stereo);

    const SampleTable* table_ = nullptr;
    SampleMap map_{};
    float rate_ = 44100.0f;
    float fade_step_ = 1.0f / 88.2f;     // 2 ms
    int pre_ = 44;                       // 1 ms: how far ahead a division or the loop's start is met
    bool pre_done_ = false;              // the next division's head is already started
    double beat_frames_ = 22050.0;       // engine frames a beat (96 ticks)

    // From prepare.
    float tune_ = 0.0f;
    LoopSync sync_ = LoopSync::beats;
    int beats_idx_ = 0, start16_ = 0, length_idx_ = 0, slices_ = 16, grain_idx_ = 1;
    LoopPlay play_ = LoopPlay::loop;
    float atk_step_ = 1.0f, rel_coef_ = 0.0f, vel_amt_ = 0.5f;

    // The loop.
    const SampleData* s_ = nullptr;
    int slot_ = -1;
    bool run_ = false;                   // the timeline moves
    int dir_ = 1;
    LoopSync run_sync_ = LoopSync::beats;
    double beats_ = 4.0;                 // the file's length in beats
    double rs_ = 0.0, len_ = 1.0;        // the region: its first frame and length, file frames
    double speed_ = 1.0;
    double u_ = 0.0;                     // the timeline
    double seg_next_ = 0.0;              // BEATS: the next division on the timeline
    double grain_u_ = 0.0;               // BEATS / SMOOTH: the division length on the timeline
    int grain_out_ = 0;                  // SMOOTH: grain length in frames
    int launch_in_ = 0;                  // SMOOTH: frames to the next grain
    double pitch_ = 1.0;                 // BEATS / SMOOTH read rate before the direction

    // The level: ATTACK / RELEASE, the trig's velocity.
    enum Env : uint8_t { env_off = 0, env_attack, env_hold, env_release };
    Env env_stage_ = env_off;
    float env_ = 0.0f;
    float level_ = 1.0f, level_to_ = 1.0f;
    int gate_ = -1;
    bool gated_ = false;
    int note_ = -1;

    Pending pend_[kPending];
    int npend_ = 0;
    Head h_[kHeads];
    bool active_ = false;
};

}  // namespace kern::mach
