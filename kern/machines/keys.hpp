// The keys machines: E-PIANO (a tine and a reed electric piano), ORGAN (nine drawbars, percussion,
// key click, tube drive and a rotary speaker) and STRINGS (a divide-down string machine with a
// three-tap ensemble). KERN's own code (2026-12-14, BACKLOG SN24, docs/concept/33-keys-acid.md); the
// Force has Electric, Stage Piano / Organ and Solina sounds, KERN builds them from sines, saws and
// delay lines, with no sample and nothing of Akai's.
//
// All three are polyphonic and share the engine's voice budget (Engine::kPolyBudget) and CHORD
// (param 3) with VA POLY, WAVE POLY and FM4. All three render stereo through the engine's wide path
// (`wide_of`): the tremolo's pan, the rotary speaker's two microphones and the ensemble's taps are
// what makes them keys instead of tones. E-PIANO keeps the track's WID (voice spread); ORGAN and
// STRINGS sum their voices first and make their own image, so WID has no effect on them.
//
// A voice is the part that needs one a note; everything that is one a track (tremolo, drive, rotary,
// ensemble) is a post stage after the pool's render.
#pragma once

#include <cstdint>

#include <enaga/dsp.hpp>

#include "polypool.hpp"
#include "track.hpp"

namespace kern::mach {

// --- shared -----------------------------------------------------------------------------------

namespace keys {
// One-pole low-pass coefficient for a corner in Hz: y += k (x - y).
inline float lp_coef(float hz, float rate) {
    const float c = 1.0f - enaga::dsp::exp2(-9.0647f * hz / rate);   // 1 - e^(-2 pi fc / fs)
    return c < 0.0f ? 0.0f : (c > 1.0f ? 1.0f : c);
}
// A fast white noise, -1 .. 1 (xorshift32 on a voice's own state).
inline float noise(uint32_t &s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return float(int32_t(s)) * (1.0f / 2147483648.0f);
}
inline float clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
// 1 - e^(-1 / (seconds * rate)) as a per-sample multiplier of a decaying amplitude: e^(-6.9078 / (t * rate)),
// the -60 dB point at t.
inline float t60_mul(float seconds, float rate) {
    const float n = seconds * rate;
    return n < 1.0f ? 0.0f : enaga::dsp::exp2(-9.9658f / n);
}
}  // namespace keys

// Every keys machine post-stage runs on the pool's mono or stereo sum in blocks of this size.
constexpr int kKeysBlock = int(KERN_BLOCK_FRAMES);

// --- E-PIANO ----------------------------------------------------------------------------------
//
//   TYPE   TINE: a Rhodes-like tine, the beam's modes at 1, 6.27 and 17.55 times the note (a
//          cantilever's, which is where a tine's bell comes from), a pickup that is not linear
//          REED: a Wurlitzer-like reed, harmonics 1-4 and a sharp fifth, a harder pickup
//   TONE, BARK (the pickup's nonlinearity: harder velocity barks, and the bark dies as the note
//   decays, as a real one does), DECAY, BELL (the upper modes' level), HAMMER (the strike's thud),
//   RELEASE (the damper), KEYTRACK (high notes darker), VEL>TONE, TREM RATE / TREM DEPTH (the
//   suitcase's auto-pan).
//
//  bytes: 0 TYP, 1 TON, 2 BRK, 8 DEC, 9 BEL, 10 HAM, 11 LVL (voice), 26 REL, 28 TRR, 29 TRD,
//         31 VTN, 40 KTK. FLTR 4-7 and FX 12-15 are the insert chain's.
enum : uint8_t {
    kEpType = 0, kEpTone = 1, kEpBark = 2, kEpDecay = 8, kEpBell = 9, kEpHammer = 10, kEpLevel = 11,
    kEpRelease = 26, kEpTremRate = 28, kEpTremDepth = 29, kEpVelTone = 31, kEpKeyTrack = 40,
};
constexpr int kEpTypes = 2;
constexpr int kEpPartials = 5;
int ep_type(uint8_t value);                     // byte * 2 / 128
float ep_decay_seconds(uint8_t value);          // 0.25 s .. 14 s
float ep_release_seconds(uint8_t value);        // 10 ms .. 3 s
float ep_trem_hz(uint8_t value);                // 0.3 Hz .. 10 Hz

struct EpSettings {
    int type = 0;
    float tone = 0.5f, bark = 0.3f, bell = 0.5f, hammer = 0.4f, vel_tone = 0.6f, keytrack = 0.3f;
    float decay_s = 3.0f, release_s = 0.25f;
    float level = 0.5f;
    float pitch_mod = 0.0f;
    float rate = 44100.0f, inv_rate = 1.0f / 44100.0f;
    float rel_mul = 0.999f;     // per sample while released
    float trem_hz = 3.0f, trem_depth = 0.0f;

    static EpSettings make(const TrackParams &params, float rate);
};

class EpVoice {
public:
    static constexpr int kControl = 16;
    static constexpr float kSilent = 2e-4f;

    void reset();
    void start(const EpSettings &s, float note, float velocity, bool accent);
    void render_add(const EpSettings &s, float *out, int n);   // n <= kControl, ADDED
    void gate_off() {
        if (live_ && !released_) {
            released_ = true;
            stage_ = uint8_t(enaga::dsp::Envelope::release);
        }
    }
    void kill() {
        live_ = false;
        level_ = 0.0f;
        choking_ = false;
        stage_ = 0;
    }
    void choke() {
        if (sounding()) choking_ = true;
    }
    bool choking() const { return choking_; }
    bool sounding() const { return live_ && level_ > kSilent; }
    float amp_level() const { return level_; }
    uint8_t stage() const { return stage_; }

private:
    float amp_[kEpPartials] = {};     // each partial's amplitude, falling by dec_ a sample
    float dec_[kEpPartials] = {};
    float dt_[kEpPartials] = {};
    float ph_[kEpPartials] = {};
    float note_ = 60.0f, velocity_ = 0.8f, gain_ = 0.5f, bark_k_ = 0.0f;
    float hammer_ = 0.0f, hammer_dec_ = 0.0f, hammer_lp_ = 0.0f, hammer_k_ = 0.3f;
    float rel_gain_ = 1.0f, level_ = 0.0f, choke_gain_ = 1.0f;
    float dc_x_ = 0.0f, dc_y_ = 0.0f;
    uint32_t noise_ = 0x9E3779B9u;
    bool live_ = false, released_ = false, choking_ = false;
    uint8_t stage_ = 0;
    float ratio_[kEpPartials] = {};
    float att_ = 1.0f;
    int np_ = 4;
};

class EPiano final : public PolyPool<EPiano, EpVoice> {
public:
    void init(float sample_rate) override;
    void prepare(const TrackParams &params) override;
    void render_add(float *out, int frames) override;
    void render_add_stereo(float *left, float *right, int frames) override;
    const char *param_name(int index) const override;
    void set_pitch_mod(float semis) override {
        pitch_mod_ = semis;
        settings_.pitch_mod = semis;
    }
    bool envelope_now(uint8_t &stage, float &level) const override;
    const EpSettings &settings() const { return settings_; }

    // PolyPool's hooks.
    void begin(EpVoice &v, const Trig &t, int slot);
    void step(EpVoice &v, float *out, int n) { v.render_add(settings_, out, n); }
    bool sustains() const { return false; }   // a piano rings out; a gate is the damper

private:
    void tremolo(float *l, float *r, int n);
    EpSettings settings_;
    float rate_ = 44100.0f, pitch_mod_ = 0.0f;
    float trem_phase_ = 0.0f, gain_l_ = 1.0f, gain_r_ = 1.0f;
    float tl_[kKeysBlock] = {}, tr_[kKeysBlock] = {};
};

// --- ORGAN ------------------------------------------------------------------------------------
//
// Nine drawbars at 16', 5 1/3', 8', 4', 2 2/3', 2', 1 3/5', 1 1/3' and 1': sines on one phase, as
// a tonewheel organ's are geared, each 0-8 in 3 dB steps (as the real drawbar's). PERC adds the
// 2nd or the 3rd harmonic, fast or slow, on the first note of a phrase only. CLICK is the key
// contact. DRIVE is the preamp (a cubic soft clip). LESLIE spins a horn and a drum (STOP, SLOW,
// FAST: the horn takes a second to speed up, the drum five), two microphones; LES DEPTH is how
// far it moves the sound.
//
//  bytes: 0 16', 1 5 1/3', 2 8', 3 4', 40 2 2/3', 41 2', 42 1 3/5', 43 1 1/3', 30 1' | 8 PRC, 9 CLK,
//         10 DRV, 11 LVL (voice), 24 ATK, 26 REL, 27 LES, 28 LSD
enum : uint8_t {
    kOrgBar16 = 0, kOrgBar513 = 1, kOrgBar8 = 2, kOrgBar4 = 3, kOrgBar223 = 40, kOrgBar2 = 41,
    kOrgBar135 = 42, kOrgBar113 = 43, kOrgBar1 = 30,
    kOrgPerc = 8, kOrgClick = 9, kOrgDrive = 10, kOrgLevel = 11, kOrgAttack = 24, kOrgRelease = 26,
    kOrgLeslie = 27, kOrgLeslieDepth = 28,
};
constexpr int kOrgBars = 9;
constexpr int kOrgPercModes = 5;   // OFF, 2ND FAST, 2ND SLOW, 3RD FAST, 3RD SLOW
constexpr int kOrgLeslieModes = 3;  // STOP, SLOW, FAST
extern const uint8_t kOrgBarBytes[kOrgBars];
int org_perc_mode(uint8_t value);               // byte * 5 / 128
int org_leslie_mode(uint8_t value);             // byte * 3 / 128
float org_bar_gain(uint8_t value);              // 0 .. 8 in 3 dB steps, 0 at 0
float org_release_seconds(uint8_t value);       // 5 ms .. 1.5 s
float org_attack_seconds(uint8_t value);        // 1 ms .. 60 ms

struct OrgSettings {
    float bar[kOrgBars] = {};   // linear amplitudes
    int perc = 0;
    float perc_amp = 0.0f, perc_dec_mul = 0.999f;
    int perc_m = 4;             // the harmonic of the 8' drawbar: 4 (2nd of 8' at 4') or 6 (3rd)
    float click = 0.2f, drive = 0.0f, level = 0.5f;
    float att_mul = 0.5f, rel_mul = 0.999f;   // the key's envelope: a one-pole up and down
    float pitch_mod = 0.0f;
    float rate = 44100.0f, inv_rate = 1.0f / 44100.0f;
    int leslie = 2;
    float leslie_depth = 0.7f;

    static OrgSettings make(const TrackParams &params, float rate);
};

class OrgVoice {
public:
    static constexpr int kControl = 16;
    static constexpr float kSilent = 2e-4f;

    void reset();
    void start(const OrgSettings &s, float note, float velocity, bool perc);
    void render_add(const OrgSettings &s, float *out, int n);
    void gate_off();
    void kill() {
        env_ = 0.0f;
        gate_ = false;
        choking_ = false;
        live_ = false;
    }
    void choke() {
        if (sounding()) choking_ = true;
    }
    bool choking() const { return choking_; }
    bool sounding() const { return live_ && (gate_ || env_ > kSilent); }
    float amp_level() const { return env_; }
    uint8_t stage() const { return !live_ ? 0 : (gate_ ? uint8_t(enaga::dsp::Envelope::sustain) : uint8_t(enaga::dsp::Envelope::release)); }
    bool held() const { return live_ && gate_; }

private:
    float ph_ = 0.0f, env_ = 0.0f, perc_ = 0.0f, click_ = 0.0f, click_lp_ = 0.0f, choke_gain_ = 1.0f;
    float note_ = 60.0f, velocity_ = 1.0f;
    float click_amp_ = 0.0f;
    uint32_t noise_ = 0x2545F491u;
    bool live_ = false, gate_ = false, choking_ = false, perc_on_ = false;
};

class Organ final : public PolyPool<Organ, OrgVoice> {
public:
    void init(float sample_rate) override;
    void prepare(const TrackParams &params) override;
    void render_add(float *out, int frames) override;
    void render_add_stereo(float *left, float *right, int frames) override;
    bool active() const override { return PolyPool::active() || tail_ > 0; }
    const char *param_name(int index) const override;
    void set_pitch_mod(float semis) override {
        pitch_mod_ = semis;
        settings_.pitch_mod = semis;
    }
    bool envelope_now(uint8_t &stage, float &level) const override;
    const OrgSettings &settings() const { return settings_; }

    void begin(OrgVoice &v, const Trig &t, int slot);
    void step(OrgVoice &v, float *out, int n) { v.render_add(settings_, out, n); }
    bool sustains() const { return true; }   // an organ note lasts as long as its key

    // The rotary speaker's two rotors, as angles in turns and speeds in Hz now (tests).
    float horn_hz() const { return horn_w_; }
    float drum_hz() const { return drum_w_; }

private:
    void post(const float *mono, float *l, float *r, int n);
    OrgSettings settings_;
    float rate_ = 44100.0f, pitch_mod_ = 0.0f;
    // The rotary speaker.
    static constexpr int kHornLine = 128;   // 2.9 ms at 44.1 kHz: the horn's Doppler reach, with room
    float horn_ph_ = 0.0f, drum_ph_ = 0.25f, horn_w_ = 0.0f, drum_w_ = 0.0f;
    float lo1_ = 0.0f, lo2_ = 0.0f;         // the crossover's two poles
    float horn_line_[kHornLine] = {};
    int horn_w_idx_ = 0;
    int tail_ = 0;
    float mono_[kKeysBlock] = {};
};

// --- STRINGS ----------------------------------------------------------------------------------
//
// Two PolyBLEP saws a few cents apart, a third an octave down, through three registrations as a
// Solina has them: VIOLIN (the saw with its body taken out: thin, bright), VIOLA (a gentle low-pass)
// and CELLO (the octave down, dark). Their levels are the first three knobs. The ensemble is the
// sound: three delay taps swept by three slow sines a third of a turn apart, plus a faster vibrato,
// panned across the field.
//
//  bytes: 0 VLN, 1 VLA, 2 CEL, 8 BRT, 10 DET, 11 LVL (voice), 24 ATK, 26 REL, 28 ENS, 29 ERT, 30 EDP,
//         31 VIB
enum : uint8_t {
    kStrViolin = 0, kStrViola = 1, kStrCello = 2, kStrBright = 8, kStrDetune = 10, kStrLevel = 11,
    kStrAttack = 24, kStrRelease = 26, kStrEns = 28, kStrEnsRate = 29, kStrEnsDepth = 30, kStrVibrato = 31,
};
float str_attack_seconds(uint8_t value);        // 3 ms .. 3 s
float str_release_seconds(uint8_t value);       // 20 ms .. 5 s
float str_ens_rate_hz(uint8_t value);           // 0.1 Hz .. 3 Hz
float str_detune_cents(uint8_t value);          // 0 .. 18 cents

struct StrSettings {
    float violin = 0.7f, viola = 0.4f, cello = 0.3f;
    float k_body = 0.1f, k_mid = 0.2f, k_low = 0.1f;   // the registrations' one-pole coefficients
    float detune = 1.003f;
    float level = 0.5f;
    float pitch_mod = 0.0f;
    float rate = 44100.0f, inv_rate = 1.0f / 44100.0f;
    enaga::dsp::EnvelopeShape amp_shape{};
    float ens = 0.7f, ens_hz = 0.6f, ens_depth = 0.6f, vib = 0.2f;

    static StrSettings make(const TrackParams &params, float rate);
};

class StrVoice {
public:
    static constexpr int kControl = 16;
    static constexpr float kSilent = 1e-4f;

    void reset();
    void start(const StrSettings &s, float note, float velocity);
    void render_add(const StrSettings &s, float *out, int n);
    void gate_off() { amp_.gate_off(); }
    void kill() {
        amp_.kill();
        choking_ = false;
    }
    void choke() {
        if (sounding()) choking_ = true;
    }
    bool choking() const { return choking_; }
    bool sounding() const {
        return amp_.active() && !(amp_.level() < kSilent && amp_.stage() != enaga::dsp::Envelope::attack);
    }
    float amp_level() const { return amp_.level(); }
    uint8_t stage() const { return uint8_t(amp_.stage()); }

private:
    enaga::dsp::Envelope amp_;
    float pa_ = 0.0f, pb_ = 0.0f, pc_ = 0.0f;
    float lp_body_ = 0.0f, lp_mid_ = 0.0f, lp_low_ = 0.0f;
    float note_ = 60.0f, gain_ = 0.7f, choke_gain_ = 1.0f;
    float amp_buf_[kControl] = {};
    bool choking_ = false;
};

class Strings final : public PolyPool<Strings, StrVoice> {
public:
    void init(float sample_rate) override;
    void prepare(const TrackParams &params) override;
    void render_add(float *out, int frames) override;
    void render_add_stereo(float *left, float *right, int frames) override;
    bool active() const override { return PolyPool::active() || tail_ > 0; }
    const char *param_name(int index) const override;
    void set_pitch_mod(float semis) override {
        pitch_mod_ = semis;
        settings_.pitch_mod = semis;
    }
    bool envelope_now(uint8_t &stage, float &level) const override;
    const StrSettings &settings() const { return settings_; }

    void begin(StrVoice &v, const Trig &t, int slot);
    void step(StrVoice &v, float *out, int n) { v.render_add(settings_, out, n); }
    bool sustains() const { return true; }

private:
    void ensemble(const float *mono, float *l, float *r, int n);
    StrSettings settings_;
    float rate_ = 44100.0f, pitch_mod_ = 0.0f;
    static constexpr int kLine = 1024;   // 23 ms: the longest tap with its sweep is 14 ms
    float line_[kLine] = {};
    int w_ = 0;
    float slow_[3] = {0.0f, 1.0f / 3.0f, 2.0f / 3.0f};
    float fast_ = 0.0f;
    int tail_ = 0;
    float mono_[kKeysBlock] = {};
};

}  // namespace kern::mach
