// KERN: SAMPLER (docs/concept/15-sampler.md §2, SP3). Plays samples from the bank's SampleTable
// (core/sample_data.hpp), 8 voices, stereo: a stereo sample keeps its image, a mono one sits in the
// middle and the insert chain's PAN places it. Three modes (MODE): ONE plays zone 1 pitched from
// its root, SLICE plays slice (note - 60) of zone 1 at its own pitch, MULTI the zone whose keys and
// velocities hold the note. Four ways to play (PLAY): ONE SHOT to the end, GATE until the note's
// length, LOOP until the note ends, REVERSE. Hermite at or below unity, band-limited reads above, ADSR and 2 ms
// fades where a voice starts or ends inside the audio, or is cut.
//
// TrackParams bytes (the SOUND and FILTER banks, core/params.cpp kSampler):
// MULTI also does round robin (zones of identical keys and velocities take turns, one a note) and
// crossfades velocity layers over core/sample_data.hpp kLayerXfade (docs/concept/15-sampler.md §2a).
//   0 TUNE  (byte * 49 / 128) - 24 semitones     1 FINE  +-50 cents, 0 at 64
//   2 MODE  byte * 3 / 128: ONE SLICE MULTI       3 SLICES byte * 10 / 128: AUTO 2 4 8 12 16 24 32 48 64
//   8 START  where in the region (slice in SLICE) the note starts, 0-100 %
//   9 LENGTH how much of the rest it plays, 1-100 %
//  10 PLAY  byte * 4 / 128: ONE SHOT GATE LOOP REVERSE
//  11 VEL>LEVEL how much velocity sets the level
//  24 ATTACK 0.5 ms x 2^(12 u)   25 DECAY 5 ms x 2^(10 u)   26 SUSTAIN   27 RELEASE 5 ms x 2^(10 u)
// The insert chain reads 4-7 and 12-15 as on every track (CUTOFF, RESO, F.MODE, pan, sends).
#pragma once
#include <cstdint>

#include "../core/sample_data.hpp"
#include "polypool.hpp"

namespace kern::mach {

enum class SamplerMode : uint8_t { one = 0, slice = 1, multi = 2 };
enum class SamplerPlay : uint8_t { one_shot = 0, gate = 1, loop = 2, reverse = 3 };
constexpr int kSamplerModes = 3, kSamplerPlays = 4, kSamplerGrids = 10;
constexpr int kSamplerGrid[kSamplerGrids] = {0, 2, 4, 8, 12, 16, 24, 32, 48, 64};   // 0: AUTO

class Sampler : public PolyMachine {
public:
    // Four more for voices fading out when cut: three or more steals inside one 2 ms fade (a chord
    // under note repeat) find a free slot before a fade is cut short (review AU-11).
    static constexpr int kSlots = kVoices + 4;
    static constexpr float kSeamMs = 10.0f;      // LOOP's seam crossfade (review AU-10)
    static constexpr float kDeclickMs = 1.0f;    // a seam with no audio either side: the step decays

    void init(float sample_rate) override;
    void key_performance(const KeyPerformance* p) { performance_ = p; }
    const KeyPerformance* key_performance() const { return performance_; }
    void key_controls(float pressure, float wheel) { pressure_ = pressure; wheel_ = wheel; }
    void kit_shapes(const XpadShape* shapes) { shapes_ = shapes; }
    const float* kit_send() const { return send_live_ ? send_ : nullptr; }
    void kit_swaps(const KitSwap* swaps) { kit_swaps_ = swaps; }
    void kit_pads(const PadVoice* pads) { kit_pads_ = pads; }
    void kit_trim(float linear) { kit_trim_ = linear; }
    void set_table(const SampleTable* table) { table_ = table; }
    void set_map(const SampleMap& map) { map_ = map; }   // the audio thread (a command)
    // The drum rack (docs/concept/55-drum-rack.md): every zone is a pad that answers the note equal to its
    // root, at its own pitch, with the pad's tune, level, pan, decay, play mode, start and choke group.
    // MODE, SLICES, START, LENGTH and PLAY of the SAMPLER's table mean nothing to it.
    void set_rack(bool rack) { rack_ = rack; }
    bool rack() const { return rack_; }
    const SampleMap& map() const { return map_; }

    void prepare(const TrackParams& params) override;
    void trigger(const Trig& trig) override;
    void audition_region(const Trig& trig, uint32_t first, uint32_t end);
    void release(uint8_t note) override;
    void release_all() override;
    void kill_all() override;
    void render_add(float* out, int frames) override;
    void render_add_stereo(float* left, float* right, int frames) override;
    bool active() const override { return active_; }
    int used_params() const override { return 12; }
    const char* param_name(int index) const override;

    int budget_voices() const override;
    bool would_add_voice(uint8_t note) const override;
    int quietest_voice(float& level) const override;
    void choke(int slot) override;

    // The bank slots this track's voices hold (engine: SampleStore::publish_use).
    void add_use(SampleUse& use) const;
    int sounding_voices() const;

    SamplerMode mode() const { return mode_; }
    SamplerPlay play() const { return play_; }

private:
    enum Stage : uint8_t { idle = 0, attack, decay, sustain, release_ };
    struct Voice {
        const SampleData* s = nullptr;
        int slot = -1;               // the bank slot, for add_use
        int note = -1;
        bool pending = false;        // waiting `wait` frames into the block
        int wait = 0;
        int gate = -1;               // frames until the note ends; -1 none
        bool gated = false;          // GATE and LOOP end on the note's end; ONE SHOT, REVERSE play out
        bool loop_once = false;      // LOOP with no end coming: once round the loop, then release
        double pos = 0.0;
        double ratio = 1.0;          // file rate / engine rate x the note's pitch
        int dir = 1;
        uint32_t start = 0, end = 0; // the region, [start, end)
        bool loop = false;
        uint32_t lstart = 0, lend = 0;
        // The loop's seam (review AU-10): 1 after each wrap, the audio past the loop end fades
        // into the loop start; 2 before each wrap, the loop end fades into the audio before the
        // loop start (which goes on into it); 3 neither exists (a loop over the whole file): the
        // step at the wrap decays over kDeclickMs. xf: the crossfade in file frames.
        uint8_t seam = 0;
        bool wrapped = false;            // once round the loop (seam 1 starts after the first)
        bool stepped = false;            // seam 3: the wrap was this frame's
        double xf = 0.0;
        float jump[2] = {0.0f, 0.0f};    // seam 3: the step left to decay
        float prev[2] = {0.0f, 0.0f};    // seam 3: the last frame read
        bool edge_in = false, edge_out = false;   // fades where the region starts / ends inside the audio
        bool keygroup = false;
        float attack_step = 1.f, decay_coef = 0.f, sustain_level = 1.f, release_coef = 0.f;
        float send = 0.f, filter = 0.f, lp_l = 0.f, lp_r = 0.f;
        float dark_l = 0.f, dark_r = 0.f;
        bool pitched = false;
        uint32_t age = 0;
        int glide_left = 0;
        float velocity = 1.f;
        double glide_ratio = 1., glide_mul = 1.;
        float gain = 1.0f;
        Stage stage = idle;
        float env = 0.0f;
        float in = 1.0f;             // the start fade
        float cut = 1.0f;            // the cut fade
        bool choking = false;
        // RACK pad (zero cost for the SAMPLER: gains 1, no decay, group 0).
        float pgl = 1.0f, pgr = 1.0f;    // the pad's pan, constant power, 1 and 1 in the middle
        bool pdec = false;               // the pad's own amp decay is running
        float pad_env = 1.0f, pad_coef = 0.0f;
        uint8_t choke_group = 0;         // 1..8: another pad of the group cuts this one
        bool busy() const { return pending || stage != idle; }
    };

    uint32_t preview_first_ = 0, preview_end_ = 0;
    bool setup(Voice& v, const Trig& t, int zone, float zone_gain, const SampleKitLayer* layer = nullptr, bool keys = false);
    // Mono priority resolves a simultaneous chord to one key. Trig.frame is
    // inside this block, so even one strike per frame fits without taking voices.
    struct Strike {
        uint32_t serial, gate;
        uint16_t frame;
        uint8_t slot, note, velocity, mode, glide;
        bool accent : 1, held : 1;
    };
    Strike strikes_[KERN_BLOCK_FRAMES];
    int scheduled_ = 0;
    void schedule(const Trig& t, const SampleData& parent, const KeyPerformance& kp);
    void activate(const Strike& strike);
    void trigger_kit(const Trig& t, const SampleKit& kit, const KeyPerformance* kp);
    void render(float* l, float* r, int frames);
    void make_room(const Trig& t, int voices, int steal = 0);
    void note_off(Voice& v);
    void render_voice(Voice& v, float* l, float* r, int frames, bool stereo, int offset);
    int pick_slot(int avoid = -1);   // avoid: a slot just taken this trigger, never picked again

    const KeyPerformance* performance_ = nullptr;
    float pressure_ = 0.f, wheel_ = 0.f, vibrato_phase_ = 0.f;
    uint32_t note_age_ = 0;
    const XpadShape* shapes_ = nullptr;
    float send_[KERN_BLOCK_FRAMES]{};
    bool send_live_ = false;
    int send_frames_ = 0;
    uint32_t turns_[128]{}, random_ = 0xb94f3a55u;
    const KitSwap* kit_swaps_ = nullptr;
    const PadVoice* kit_pads_ = nullptr;
    float kit_trim_ = 1.f;
    const SampleTable* table_ = nullptr;
    SampleMap map_{};   // no zones: silent
    float rate_ = 44100.0f;
    float fade_step_ = 1.0f / 88.0f;   // 2 ms
    float declick_ = 0.0f;              // seam 3's decay a frame

    // From prepare.
    float tune_ = 0.0f;                // semitones, TUNE + FINE
    SamplerMode mode_ = SamplerMode::one;
    SamplerPlay play_ = SamplerPlay::one_shot;
    int grid_ = 0;
    float start_ = 0.0f, length_ = 1.0f, vel_amt_ = 0.5f;
    float atk_step_ = 1.0f, dec_coef_ = 0.0f, sus_ = 1.0f, rel_coef_ = 0.0f;

    Voice v_[kSlots];
    bool active_ = false;
    bool rack_ = false;
    uint32_t rr_[kSampleZones] = {};   // MULTI: each round-robin group's turn (by its first zone)
};

}  // namespace kern::mach
