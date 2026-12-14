// The keys machines: see keys.hpp for the design and docs/concept/33-keys-acid.md for the knobs.
//
// --- what they cost ---------------------------------------------------------------------------
//
// E-PIANO: a sounding voice runs 4 (TINE) or 5 (REED) sin_turns, as many decay multiplies, a
// pickup multiply, a one-pole and the hammer's noise: about 70 flops a sample, 4,500 a voice a
// 64-frame block. ORGAN: up to 10 sin_turns a voice (nine drawbars and the percussion; a drawbar at
// 0 costs a compare), then one drive and one rotary speaker for the track: 6 sin_turns, two
// 128-tap-line reads and the crossover. STRINGS: three PolyBLEP saws and three one-poles a voice,
// then the ensemble (six sin_turns and six linear reads a sample for the track). The Force's
// figures are not measured (BACKLOG AU7); 04's budget lines for these are the FM4 line.
#include "keys.hpp"

#include <cmath>

namespace kern::mach {

using namespace enaga::dsp;

namespace {

constexpr float kChokeSeconds = 0.003f;

float curve(float lo, float octaves, uint8_t value) {
    return lo * exp2(octaves * float(value) * (1.0f / 127.0f));
}

// frac(x) for x >= 0.
inline float frac(float x) { return x - float(int(x)); }

}  // namespace

// ===================================================================================================
// E-PIANO

int ep_type(uint8_t value) { return (int(value) * kEpTypes) >> 7; }
float ep_decay_seconds(uint8_t value) { return curve(0.25f, 5.8f, value); }
float ep_release_seconds(uint8_t value) { return curve(0.010f, 8.2f, value); }
float ep_trem_hz(uint8_t value) { return curve(0.3f, 5.06f, value); }

EpSettings EpSettings::make(const TrackParams &p, float rate) {
    EpSettings s;
    s.rate = rate;
    s.inv_rate = reciprocal(rate);
    s.type = ep_type(p.get(kEpType));
    s.tone = p.unit(kEpTone);
    s.bark = p.unit(kEpBark);
    s.bell = p.unit(kEpBell);
    s.hammer = p.unit(kEpHammer);
    s.vel_tone = p.unit(kEpVelTone);
    s.keytrack = p.unit(kEpKeyTrack);
    s.decay_s = ep_decay_seconds(p.get(kEpDecay));
    s.release_s = ep_release_seconds(p.get(kEpRelease));
    s.rel_mul = keys::t60_mul(s.release_s, rate);
    const float lvl = p.unit(kEpLevel);
    s.level = 0.43f * lvl * lvl;
    s.trem_hz = ep_trem_hz(p.get(kEpTremRate));
    s.trem_depth = p.unit(kEpTremDepth);
    return s;
}

void EpVoice::reset() {
    kill();
    for (int k = 0; k < kEpPartials; k++) amp_[k] = dec_[k] = dt_[k] = ph_[k] = 0.0f;
    rel_gain_ = 1.0f;
    choke_gain_ = 1.0f;
    dc_x_ = dc_y_ = 0.0f;
    hammer_ = hammer_lp_ = 0.0f;
    released_ = false;
}

namespace {
// The partials' ratios to the note, and the type's own decay shape.
constexpr float kTineRatio[kEpPartials] = {1.0f, 6.267f, 17.55f, 2.0f, 0.0f};   // a cantilever's modes, and the pickup's 2nd
constexpr float kReedRatio[kEpPartials] = {1.0f, 2.0f, 3.0f, 4.0f, 5.02f};
}  // namespace

void EpVoice::start(const EpSettings &s, float note, float velocity, bool accent) {
    const bool fresh = !sounding() || choking_;
    if (fresh) {
        for (int k = 0; k < kEpPartials; k++) ph_[k] = 0.0f;
        dc_x_ = dc_y_ = 0.0f;
        rel_gain_ = 1.0f;
        hammer_lp_ = 0.0f;
        att_ = 0.0f;
    } else {
        att_ = att_ < 0.5f ? att_ : 0.5f;   // a restrike: the new amplitudes come in over a few ms
    }
    choking_ = false;
    choke_gain_ = 1.0f;
    released_ = false;
    live_ = true;
    stage_ = uint8_t(Envelope::decay);
    note_ = note;
    velocity_ = velocity;
    const float v = velocity;
    const bool reed = s.type == 1;
    // Brightness: TONE, struck harder, and the key (high notes darker, KEYTRACK).
    const float vt = (1.0f - s.vel_tone) + s.vel_tone * (0.25f + 0.75f * v);
    const float oct = (note - 60.0f) * (1.0f / 12.0f);
    const float key = s.keytrack > 0.0f ? exp2(-0.55f * s.keytrack * (oct < 0.0f ? 0.0f : (oct > 5.0f ? 5.0f : oct))) : 1.0f;
    float bright = (0.12f + 0.88f * s.tone) * vt * key;
    if (accent) bright *= 1.2f;
    bright = bright > 1.0f ? 1.0f : bright;
    float tau0 = s.decay_s * exp2(-(note - 60.0f) * (1.0f / 30.0f));
    tau0 = tau0 < 0.12f ? 0.12f : (tau0 > 24.0f ? 24.0f : tau0);
    if (reed) tau0 *= 0.6f;
    const float hz = 440.0f * semitones(note + s.pitch_mod - 69.0f);
    const float base = hz * s.inv_rate;
    float a[kEpPartials], tau[kEpPartials];
    const float b2 = bright * bright;
    if (!reed) {
        a[0] = 1.0f;
        a[1] = 0.62f * s.bell * b2 * (0.35f + v);
        a[2] = 0.22f * s.bell * b2 * (0.2f + v);
        a[3] = 0.10f + 0.34f * bright;
        a[4] = 0.0f;
        tau[0] = tau0;
        tau[1] = std::fmin(1.1f, std::fmax(0.09f, 0.10f * tau0));
        tau[2] = std::fmin(0.45f, std::fmax(0.05f, 0.035f * tau0));
        tau[3] = 0.45f * tau0;
        tau[4] = tau0;
    } else {
        a[0] = 1.0f;
        a[1] = 0.22f + 0.62f * bright;
        a[2] = (0.06f + 0.50f * bright) * bright;
        a[3] = 0.03f + 0.36f * b2;
        a[4] = 0.55f * s.bell * b2;
        tau[0] = tau0;
        tau[1] = 0.75f * tau0;
        tau[2] = 0.55f * tau0;
        tau[3] = 0.40f * tau0;
        tau[4] = 0.25f * tau0;
    }
    const float *ratio = reed ? kReedRatio : kTineRatio;
    for (int k = 0; k < kEpPartials; k++) {
        float d = base * ratio[k];
        if (d >= 0.45f || ratio[k] == 0.0f) {   // would fold: leave it out
            a[k] = 0.0f;
            d = 0.0f;
        }
        amp_[k] = a[k];
        dec_[k] = keys::t60_mul(tau[k], s.rate);
        ratio_[k] = ratio[k];
    }
    np_ = reed ? 5 : 4;
    // The pickup: x + k x^2, barking at the strike and clean as the note falls. A reed's is harder.
    bark_k_ = s.bark * (0.15f + 1.25f * v * v) * (reed ? 1.5f : 1.0f);
    gain_ = s.level * (0.28f + 0.72f * v * v) * (accent ? 1.25f : 1.0f) / (1.0f + 0.55f * bark_k_);
    hammer_ = s.hammer * v * (reed ? 0.20f : 0.30f);
    hammer_dec_ = keys::t60_mul(reed ? 0.030f : 0.016f, s.rate);
    hammer_k_ = keys::lp_coef(reed ? 2600.0f : 1100.0f, s.rate);
    float sum = 0.0f;
    for (int k = 0; k < kEpPartials; k++) sum += amp_[k] * (k == 0 ? 1.0f : 0.5f);
    level_ = sum;
}

void EpVoice::render_add(const EpSettings &s, float *out, int n) {
    if (!sounding() || n <= 0) return;
    const float hz = 440.0f * semitones(note_ + s.pitch_mod - 69.0f);
    const float base = hz * s.inv_rate;
    float dt[kEpPartials];
    for (int k = 0; k < kEpPartials; k++) {
        const float d = base * ratio_[k];
        dt[k] = d > 0.49f ? 0.49f : d;
    }
    const float choke_step = s.inv_rate * (1.0f / kChokeSeconds);
    const float att_step = s.inv_rate * (1.0f / 0.0012f);
    for (int i = 0; i < n; i++) {
        float x = 0.0f;
        for (int k = 0; k < np_; k++) {
            x += amp_[k] * sin_turns(ph_[k]);
            amp_[k] *= dec_[k];
            float p = ph_[k] + dt[k];
            ph_[k] = p - (p >= 1.0f ? 1.0f : 0.0f);
        }
        // The pickup, then its DC out (a squared signal has a mean).
        float y = x + bark_k_ * x * x;
        const float hp = y - dc_x_ + 0.9985f * dc_y_;
        dc_x_ = y;
        dc_y_ = hp;
        y = hp;
        if (hammer_ > 1e-5f) {
            hammer_lp_ += hammer_k_ * (keys::noise(noise_) - hammer_lp_);
            y += hammer_ * hammer_lp_ * 2.2f;
            hammer_ *= hammer_dec_;
        }
        if (released_) rel_gain_ *= s.rel_mul;
        if (choking_) choke_gain_ = choke_gain_ > choke_step ? choke_gain_ - choke_step : 0.0f;
        att_ = att_ + att_step < 1.0f ? att_ + att_step : 1.0f;
        out[i] += gain_ * y * att_ * rel_gain_ * choke_gain_;
    }
    float sum = 0.0f;
    for (int k = 0; k < kEpPartials; k++) sum += amp_[k] * (k == 0 ? 1.0f : 0.5f);
    level_ = sum * rel_gain_ * choke_gain_;
    if (choking_ && choke_gain_ <= 0.0f) kill();
}

void EPiano::init(float sample_rate) {
    rate_ = sample_rate > 1.0f ? sample_rate : 44100.0f;
    for (int i = 0; i < kVoices; i++) voice_at(i).reset();
    reset_slots();
    TrackParams defaults{};
    for (int i = 0; i < kTrackParams; i++) defaults.set(i, 64);
    prepare(defaults);
}

void EPiano::prepare(const TrackParams &params) {
    settings_ = EpSettings::make(params, rate_);
    settings_.pitch_mod = pitch_mod_;
}

void EPiano::begin(EpVoice &v, const Trig &t, int slot) {
    v.start(settings_, float(t.note) + slot_shift(slot), float(t.velocity) * (1.0f / 127.0f), t.accent);
}

void EPiano::tremolo(float *l, float *r, int n) {
    const EpSettings &s = settings_;
    const float d = s.trem_depth;
    trem_phase_ += s.trem_hz * s.inv_rate * float(n);
    trem_phase_ -= trem_phase_ >= 1.0f ? float(int(trem_phase_)) : 0.0f;
    const float sn = sin_turns(trem_phase_);
    const float comp = 1.0f + 0.25f * d;
    const float gl = comp * (1.0f - d * 0.5f * (1.0f + sn)), gr = comp * (1.0f - d * 0.5f * (1.0f - sn));
    const float inv = reciprocal(float(n));
    const float sl = (gl - gain_l_) * inv, sr = (gr - gain_r_) * inv;
    float cl = gain_l_, cr = gain_r_;
    for (int i = 0; i < n; i++) {
        cl += sl;
        cr += sr;
        l[i] *= cl;
        r[i] *= cr;
    }
    gain_l_ = gl;
    gain_r_ = gr;
}

void EPiano::render_add_stereo(float *left, float *right, int frames) {
    if (!PolyPool::active()) return;
    for (int at = 0; at < frames; at += kKeysBlock) {
        const int n = frames - at < kKeysBlock ? frames - at : kKeysBlock;
        for (int i = 0; i < n; i++) tl_[i] = tr_[i] = 0.0f;
        PolyPool::render_add_stereo(tl_, tr_, n);
        tremolo(tl_, tr_, n);
        for (int i = 0; i < n; i++) {
            left[at + i] += tl_[i];
            right[at + i] += tr_[i];
        }
    }
}

void EPiano::render_add(float *out, int frames) {
    if (!PolyPool::active()) return;
    for (int at = 0; at < frames; at += kKeysBlock) {
        const int n = frames - at < kKeysBlock ? frames - at : kKeysBlock;
        for (int i = 0; i < n; i++) tl_[i] = tr_[i] = 0.0f;
        PolyPool::render_add_stereo(tl_, tr_, n);
        tremolo(tl_, tr_, n);
        for (int i = 0; i < n; i++) out[at + i] += 0.5f * (tl_[i] + tr_[i]);
    }
}

bool EPiano::envelope_now(uint8_t &stage, float &level) const {
    int pick = -1;
    float best = 0.0f;
    for (int i = 0; i < kVoices; i++) {
        const EpVoice &v = voice(i);
        if (!v.sounding()) continue;
        if (pick < 0 || v.amp_level() > best) {
            pick = i;
            best = v.amp_level();
        }
    }
    if (pick < 0) return false;
    stage = voice(pick).stage();
    level = best > 1.0f ? 1.0f : best;
    return true;
}

const char *EPiano::param_name(int index) const {
    static const char *const names[kParams] = {
        "TYP", "TON", "BRK", "---",   // SRC
        "---", "---", "---", "---",   // FLTR: the insert chain's
        "DEC", "BEL", "HAM", "LVL",   // AMP
        "---", "---", "---", "---",   // FX
    };
    return index >= 0 && index < kParams ? names[index] : "---";
}

// ===================================================================================================
// ORGAN

// The nine drawbars' bytes, in 16' .. 1' order (kOrgBar*).
const uint8_t kOrgBarBytes[kOrgBars] = {kOrgBar16, kOrgBar513, kOrgBar8, kOrgBar4, kOrgBar223,
                                        kOrgBar2,  kOrgBar135, kOrgBar113, kOrgBar1};
namespace {
// Each drawbar's harmonic of the base phase (the 16' pitch): 16' 1, 5 1/3' 3, 8' 2, 4' 4, 2 2/3' 6, 2' 8,
// 1 3/5' 10, 1 1/3' 12, 1' 16.
constexpr int kOrgMul[kOrgBars] = {1, 3, 2, 4, 6, 8, 10, 12, 16};
}  // namespace

int org_perc_mode(uint8_t value) { return (int(value) * kOrgPercModes) >> 7; }
int org_leslie_mode(uint8_t value) { return (int(value) * kOrgLeslieModes) >> 7; }
float org_bar_gain(uint8_t value) {
    const float n = float(value) * (8.0f / 127.0f);   // 0 .. 8
    if (n <= 0.0f) return 0.0f;
    const float db = (n - 8.0f) * 3.0f;
    const float g = exp2(db * 0.166096405f);
    return n < 1.0f ? n * exp2(-21.0f * 0.166096405f) : g;
}
float org_release_seconds(uint8_t value) { return curve(0.005f, 8.2f, value); }
float org_attack_seconds(uint8_t value) { return curve(0.001f, 5.9f, value); }

OrgSettings OrgSettings::make(const TrackParams &p, float rate) {
    OrgSettings s;
    s.rate = rate;
    s.inv_rate = reciprocal(rate);
    float sq = 0.0f;
    for (int k = 0; k < kOrgBars; k++) {
        s.bar[k] = org_bar_gain(p.get(kOrgBarBytes[k]));
        sq += s.bar[k] * s.bar[k];
    }
    s.perc = org_perc_mode(p.get(kOrgPerc));
    s.perc_m = (s.perc == 3 || s.perc == 4) ? 6 : 4;
    s.perc_amp = s.perc == 0 ? 0.0f : 0.70f;
    const bool fast = s.perc == 1 || s.perc == 3;
    s.perc_dec_mul = keys::t60_mul(fast ? 0.20f : 0.75f, rate);
    s.click = p.unit(kOrgClick);
    const float dr = p.unit(kOrgDrive);
    s.drive = dr;
    // Equal loudness across registrations: the RMS of the sines (each a^2 / 2), floored.
    const float rms = std::sqrt(0.5f * sq);
    const float lvl = p.unit(kOrgLevel);
    s.level = 0.090f * lvl * lvl / (rms < 0.35f ? 0.35f : rms);
    s.att_mul = s.inv_rate * (1.0f / org_attack_seconds(p.get(kOrgAttack)));
    s.rel_mul = keys::t60_mul(org_release_seconds(p.get(kOrgRelease)), rate);
    s.leslie = org_leslie_mode(p.get(kOrgLeslie));
    s.leslie_depth = p.unit(kOrgLeslieDepth);
    return s;
}

void OrgVoice::reset() {
    kill();
    ph_ = 0.0f;
    perc_ = click_ = click_lp_ = 0.0f;
    choke_gain_ = 1.0f;
}

void OrgVoice::start(const OrgSettings &s, float note, float velocity, bool perc) {
    const bool fresh = !sounding() || choking_;
    if (fresh) {
        ph_ = 0.0f;
        env_ = 0.0f;
    }
    choking_ = false;
    choke_gain_ = 1.0f;
    live_ = true;
    gate_ = true;
    note_ = note;
    velocity_ = 0.85f + 0.15f * velocity;
    perc_on_ = perc && s.perc != 0;
    perc_ = perc_on_ ? 1.0f : 0.0f;
    click_ = s.click > 0.0f ? 1.0f : 0.0f;
    click_amp_ = s.click;
}

void OrgVoice::gate_off() {
    if (!gate_) return;
    gate_ = false;
    click_ = 0.5f;   // the contact opening: a smaller tick
}

void OrgVoice::render_add(const OrgSettings &s, float *out, int n) {
    if (!sounding() || n <= 0) return;
    const float hz = 220.0f * semitones(note_ + s.pitch_mod - 69.0f);   // the 16' pitch: half the note's
    float base = hz * s.inv_rate;
    base = base > 0.03f ? 0.03f : base;
    // A drawbar whose harmonic would fold is left out.
    float amp[kOrgBars];
    int active[kOrgBars], na = 0;
    for (int k = 0; k < kOrgBars; k++) {
        amp[k] = base * float(kOrgMul[k]) < 0.45f ? s.bar[k] : 0.0f;
        if (amp[k] > 0.0f) active[na++] = k;
    }
    const bool perc = perc_on_ && perc_ > 1e-4f;
    const float step = s.inv_rate * (1.0f / kChokeSeconds);
    for (int i = 0; i < n; i++) {
        float x = 0.0f;
        for (int j = 0; j < na; j++) {
            const int k = active[j];
            x += amp[k] * sin_turns(ph_ * float(kOrgMul[k]));
        }
        if (perc) {
            x += s.perc_amp * perc_ * sin_turns(ph_ * float(s.perc_m));
            perc_ *= s.perc_dec_mul;
        }
        ph_ += base;
        ph_ -= ph_ >= 1.0f ? 1.0f : 0.0f;
        if (gate_) {
            env_ += s.att_mul;
            env_ = env_ > 1.0f ? 1.0f : env_;
        } else {
            env_ *= s.rel_mul;
        }
        float y = x;
        if (click_ > 1e-4f) {   // a high-passed noise tick
            const float nz = keys::noise(noise_);
            click_lp_ += 0.25f * (nz - click_lp_);
            y += click_amp_ * click_ * 1.4f * (nz - click_lp_);
            click_ *= 0.89f;
        }
        if (choking_) choke_gain_ = choke_gain_ > step ? choke_gain_ - step : 0.0f;
        out[i] += s.level * velocity_ * env_ * y * choke_gain_;
    }
    if (choking_ && choke_gain_ <= 0.0f) kill();
}

void Organ::init(float sample_rate) {
    rate_ = sample_rate > 1.0f ? sample_rate : 44100.0f;
    for (int i = 0; i < kVoices; i++) voice_at(i).reset();
    reset_slots();
    for (float &f : horn_line_) f = 0.0f;
    horn_w_idx_ = 0;
    lo1_ = lo2_ = 0.0f;
    horn_ph_ = 0.0f;
    drum_ph_ = 0.25f;
    horn_w_ = drum_w_ = 0.0f;
    tail_ = 0;
    TrackParams defaults{};
    for (int i = 0; i < kTrackParams; i++) defaults.set(i, 64);
    prepare(defaults);
}

void Organ::prepare(const TrackParams &params) {
    settings_ = OrgSettings::make(params, rate_);
    settings_.pitch_mod = pitch_mod_;
}

void Organ::begin(OrgVoice &v, const Trig &t, int slot) {
    // Percussion sounds on the first note of a phrase only: no other key is down.
    bool other_held = false;
    for (int i = 0; i < kVoices; i++)
        if (&voice(i) != &v && voice(i).held()) other_held = true;
    v.start(settings_, float(t.note) + slot_shift(slot), float(t.velocity) * (1.0f / 127.0f), !other_held);
}

void Organ::post(const float *mono, float *l, float *r, int n) {
    const OrgSettings &s = settings_;
    // The preamp: pre-gain, a cubic soft clip (harmonics to the 3rd only: little to alias) and a
    // makeup that keeps the loudness about the same as it clips.
    const float pre = 1.0f + 9.0f * s.drive * s.drive;
    const float makeup = rsqrt(pre);
    const float depth = s.leslie_depth;
    const float horn_target = s.leslie == 2 ? 6.6f : (s.leslie == 1 ? 0.8f : 0.0f);
    const float drum_target = s.leslie == 2 ? 5.8f : (s.leslie == 1 ? 0.7f : 0.0f);
    const float kh = 1.0f / (0.7f * rate_), kd = 1.0f / (3.5f * rate_);
    const float kx = keys::lp_coef(800.0f, rate_);
    const float dmax = 0.0007f * rate_ * depth;   // the horn's reach, samples
    const float inv = s.inv_rate;
    for (int i = 0; i < n; i++) {
        float x = mono[i];
        if (pre > 1.0001f) {
            float u = x * pre;
            u = u > 1.0f ? 1.0f : (u < -1.0f ? -1.0f : u);
            // the cubic's value at |u| < 1 is u - u^3/3; the clipped region stays at +-2/3
            x = (u - u * u * u * (1.0f / 3.0f)) * 1.5f * makeup;
        }
        if (depth <= 0.0f) {
            l[i] += x;
            r[i] += x;
            continue;
        }
        horn_w_ += (horn_target - horn_w_) * kh;
        drum_w_ += (drum_target - drum_w_) * kd;
        horn_ph_ += horn_w_ * inv;
        horn_ph_ -= horn_ph_ >= 1.0f ? 1.0f : 0.0f;
        drum_ph_ += drum_w_ * inv;
        drum_ph_ -= drum_ph_ >= 1.0f ? 1.0f : 0.0f;
        lo1_ += kx * (x - lo1_);
        lo2_ += kx * (lo1_ - lo2_);
        const float low = lo2_, high = x - low;
        horn_line_[horn_w_idx_] = high;
        // Two microphones a quarter turn apart: each hears the horn's distance (a delay, so a
        // Doppler shift) and its level move.
        float hl, hr;
        {
            const float dl = 2.0f + dmax * (0.5f + 0.5f * sin_turns(horn_ph_));
            const float dr = 2.0f + dmax * (0.5f + 0.5f * sin_turns(horn_ph_ + 0.25f));
            const int il = int(dl), ir = int(dr);
            const float fl = dl - float(il), fr = dr - float(ir);
            const float a0 = horn_line_[(horn_w_idx_ - il) & (kHornLine - 1)];
            const float a1 = horn_line_[(horn_w_idx_ - il - 1) & (kHornLine - 1)];
            const float b0 = horn_line_[(horn_w_idx_ - ir) & (kHornLine - 1)];
            const float b1 = horn_line_[(horn_w_idx_ - ir - 1) & (kHornLine - 1)];
            hl = (a0 + fl * (a1 - a0)) * (1.0f + 0.45f * depth * cos_turns(horn_ph_));
            hr = (b0 + fr * (b1 - b0)) * (1.0f + 0.45f * depth * cos_turns(horn_ph_ + 0.25f));
        }
        horn_w_idx_ = (horn_w_idx_ + 1) & (kHornLine - 1);
        const float dl_g = 1.0f + 0.40f * depth * cos_turns(drum_ph_);
        const float dr_g = 1.0f + 0.40f * depth * cos_turns(drum_ph_ + 0.30f);
        l[i] += 0.8f * (hl + low * dl_g);
        r[i] += 0.8f * (hr + low * dr_g);
    }
}

void Organ::render_add_stereo(float *left, float *right, int frames) {
    const bool on = PolyPool::active();
    if (!on && tail_ <= 0) return;
    for (int at = 0; at < frames; at += kKeysBlock) {
        const int n = frames - at < kKeysBlock ? frames - at : kKeysBlock;
        for (int i = 0; i < n; i++) mono_[i] = 0.0f;
        if (PolyPool::active()) {
            PolyPool::render_add(mono_, n);
            tail_ = 512;
        } else {
            tail_ -= n;
        }
        post(mono_, left + at, right + at, n);
    }
}

void Organ::render_add(float *out, int frames) {
    const bool on = PolyPool::active();
    if (!on && tail_ <= 0) return;
    float tl[kKeysBlock], tr[kKeysBlock];
    for (int at = 0; at < frames; at += kKeysBlock) {
        const int n = frames - at < kKeysBlock ? frames - at : kKeysBlock;
        for (int i = 0; i < n; i++) mono_[i] = tl[i] = tr[i] = 0.0f;
        if (PolyPool::active()) {
            PolyPool::render_add(mono_, n);
            tail_ = 512;
        } else {
            tail_ -= n;
        }
        post(mono_, tl, tr, n);
        for (int i = 0; i < n; i++) out[at + i] += 0.5f * (tl[i] + tr[i]);
    }
}

bool Organ::envelope_now(uint8_t &stage, float &level) const {
    int pick = -1;
    float best = 0.0f;
    for (int i = 0; i < kVoices; i++) {
        const OrgVoice &v = voice(i);
        if (!v.sounding()) continue;
        if (pick < 0 || v.amp_level() > best) {
            pick = i;
            best = v.amp_level();
        }
    }
    if (pick < 0) return false;
    stage = voice(pick).stage();
    level = best;
    return true;
}

const char *Organ::param_name(int index) const {
    static const char *const names[kParams] = {
        "16'", "513", "8'", "4'",     // SRC: the first four drawbars
        "---", "---", "---", "---",   // FLTR
        "PRC", "CLK", "DRV", "LVL",   // AMP
        "---", "---", "---", "---",   // FX
    };
    return index >= 0 && index < kParams ? names[index] : "---";
}

// ===================================================================================================
// STRINGS

float str_attack_seconds(uint8_t value) { return curve(0.003f, 10.0f, value); }
float str_release_seconds(uint8_t value) { return curve(0.020f, 7.97f, value); }
float str_ens_rate_hz(uint8_t value) { return curve(0.1f, 4.9f, value); }
float str_detune_cents(uint8_t value) {
    const float u = float(value) * (1.0f / 127.0f);
    return 18.0f * u * u;
}

StrSettings StrSettings::make(const TrackParams &p, float rate) {
    StrSettings s;
    s.rate = rate;
    s.inv_rate = reciprocal(rate);
    s.violin = p.unit(kStrViolin);
    s.viola = p.unit(kStrViola);
    s.cello = p.unit(kStrCello);
    // BRIGHT moves the three registrations' corners together, an octave either way of their own.
    const float br = exp2((p.unit(kStrBright) - 0.5f) * 2.4f);
    s.k_body = keys::lp_coef(950.0f * br, rate);
    s.k_mid = keys::lp_coef(2300.0f * br, rate);
    s.k_low = keys::lp_coef(650.0f * br, rate);
    s.detune = semitones(str_detune_cents(p.get(kStrDetune)) * 0.01f);
    const float lvl = p.unit(kStrLevel);
    s.level = 0.55f * lvl * lvl;
    s.amp_shape = EnvelopeShape::make(str_attack_seconds(p.get(kStrAttack)), 0.05f, 1.0f,
                                      str_release_seconds(p.get(kStrRelease)), rate);
    s.ens = p.unit(kStrEns);
    s.ens_hz = str_ens_rate_hz(p.get(kStrEnsRate));
    s.ens_depth = p.unit(kStrEnsDepth);
    s.vib = p.unit(kStrVibrato);
    return s;
}

void StrVoice::reset() {
    amp_.kill();
    pa_ = 0.0f;
    pb_ = 0.37f;
    pc_ = 0.0f;
    lp_body_ = lp_mid_ = lp_low_ = 0.0f;
    choking_ = false;
    choke_gain_ = 1.0f;
}

void StrVoice::start(const StrSettings &s, float note, float velocity) {
    (void)s;
    if (!sounding() || choking_) {
        pa_ = 0.0f;
        pb_ = 0.37f;
        pc_ = 0.11f;
        lp_body_ = lp_mid_ = lp_low_ = 0.0f;
        if (choking_) amp_.kill();
    }
    choking_ = false;
    choke_gain_ = 1.0f;
    note_ = note;
    gain_ = 0.75f + 0.25f * velocity;
    amp_.gate_on();
}

namespace {
// A PolyBLEP saw at phase `p` (0..1), advanced by `dt`.
inline float blep_saw(float &p, float dt) {
    float y = 2.0f * p - 1.0f;
    if (p < dt) {
        const float t = p / dt;
        y -= t + t - t * t - 1.0f;
    } else if (p > 1.0f - dt) {
        const float t = (p - 1.0f) / dt;
        y -= t * t + t + t + 1.0f;
    }
    p += dt;
    p -= p >= 1.0f ? 1.0f : 0.0f;
    return y;
}
}  // namespace

void StrVoice::render_add(const StrSettings &s, float *out, int n) {
    if (!sounding() || n <= 0) return;
    const float hz = 440.0f * semitones(note_ + s.pitch_mod - 69.0f);
    float da = hz * s.inv_rate;
    da = da > 0.2f ? 0.2f : da;
    const float db = da * s.detune, dc = da * 0.5f;
    amp_.render(amp_buf_, n, s.amp_shape);
    const float step = s.inv_rate * (1.0f / kChokeSeconds);
    for (int i = 0; i < n; i++) {
        const float sa = blep_saw(pa_, da), sb = blep_saw(pb_, db), sc = blep_saw(pc_, dc);
        const float a = 0.5f * (sa + sb);
        lp_body_ += s.k_body * (a - lp_body_);
        lp_mid_ += s.k_mid * (a - lp_mid_);
        lp_low_ += s.k_low * (sc - lp_low_);
        const float y = s.violin * 1.5f * (a - lp_body_) + s.viola * lp_mid_ + s.cello * 1.4f * lp_low_;
        if (choking_) choke_gain_ = choke_gain_ > step ? choke_gain_ - step : 0.0f;
        out[i] += s.level * gain_ * amp_buf_[i] * y * choke_gain_;
    }
    if (choking_ && choke_gain_ <= 0.0f) kill();
}

void Strings::init(float sample_rate) {
    rate_ = sample_rate > 1.0f ? sample_rate : 44100.0f;
    for (int i = 0; i < kVoices; i++) voice_at(i).reset();
    reset_slots();
    for (float &f : line_) f = 0.0f;
    w_ = 0;
    tail_ = 0;
    TrackParams defaults{};
    for (int i = 0; i < kTrackParams; i++) defaults.set(i, 64);
    prepare(defaults);
}

void Strings::prepare(const TrackParams &params) {
    settings_ = StrSettings::make(params, rate_);
    settings_.pitch_mod = pitch_mod_;
}

void Strings::begin(StrVoice &v, const Trig &t, int slot) {
    v.start(settings_, float(t.note) + slot_shift(slot), float(t.velocity) * (1.0f / 127.0f));
}

void Strings::ensemble(const float *mono, float *l, float *r, int n) {
    const StrSettings &s = settings_;
    const float dry = 1.0f - 0.45f * s.ens, wet = 0.62f * s.ens;
    const float base = 0.0065f * rate_;
    const float slow_d = 0.0028f * rate_ * s.ens_depth;
    const float vib_d = 0.0005f * rate_ * s.vib;
    const float slow_step = s.ens_hz * s.inv_rate, fast_step = 5.4f * s.inv_rate;
    static constexpr float kWl[3] = {1.0f, 0.7f, 0.25f}, kWr[3] = {0.25f, 0.7f, 1.0f};
    for (int i = 0; i < n; i++) {
        line_[w_] = mono[i];
        float tl = 0.0f, tr = 0.0f;
        for (int k = 0; k < 3; k++) {
            const float d = base + slow_d * sin_turns(slow_[k]) + vib_d * sin_turns(fast_ + float(k) * (1.0f / 3.0f));
            const int id = int(d);
            const float f = d - float(id);
            const float a = line_[(w_ - id) & (kLine - 1)], b = line_[(w_ - id - 1) & (kLine - 1)];
            const float tap = a + f * (b - a);
            tl += kWl[k] * tap;
            tr += kWr[k] * tap;
            slow_[k] += slow_step;
            slow_[k] -= slow_[k] >= 1.0f ? 1.0f : 0.0f;
        }
        fast_ += fast_step;
        fast_ -= fast_ >= 1.0f ? 1.0f : 0.0f;
        w_ = (w_ + 1) & (kLine - 1);
        l[i] += dry * mono[i] + wet * tl;
        r[i] += dry * mono[i] + wet * tr;
    }
}

void Strings::render_add_stereo(float *left, float *right, int frames) {
    if (!PolyPool::active() && tail_ <= 0) return;
    for (int at = 0; at < frames; at += kKeysBlock) {
        const int n = frames - at < kKeysBlock ? frames - at : kKeysBlock;
        for (int i = 0; i < n; i++) mono_[i] = 0.0f;
        if (PolyPool::active()) {
            PolyPool::render_add(mono_, n);
            tail_ = 1024;
        } else {
            tail_ -= n;
        }
        ensemble(mono_, left + at, right + at, n);
    }
}

void Strings::render_add(float *out, int frames) {
    if (!PolyPool::active() && tail_ <= 0) return;
    float tl[kKeysBlock], tr[kKeysBlock];
    for (int at = 0; at < frames; at += kKeysBlock) {
        const int n = frames - at < kKeysBlock ? frames - at : kKeysBlock;
        for (int i = 0; i < n; i++) mono_[i] = tl[i] = tr[i] = 0.0f;
        if (PolyPool::active()) {
            PolyPool::render_add(mono_, n);
            tail_ = 1024;
        } else {
            tail_ -= n;
        }
        ensemble(mono_, tl, tr, n);
        for (int i = 0; i < n; i++) out[at + i] += 0.5f * (tl[i] + tr[i]);
    }
}

bool Strings::envelope_now(uint8_t &stage, float &level) const {
    int pick = -1;
    float best = 0.0f;
    for (int i = 0; i < kVoices; i++) {
        const StrVoice &v = voice(i);
        if (!v.sounding()) continue;
        if (pick < 0 || v.amp_level() > best) {
            pick = i;
            best = v.amp_level();
        }
    }
    if (pick < 0) return false;
    stage = voice(pick).stage();
    level = best;
    return true;
}

const char *Strings::param_name(int index) const {
    static const char *const names[kParams] = {
        "VLN", "VLA", "CEL", "---",   // SRC: the registrations
        "---", "---", "---", "---",   // FLTR
        "BRT", "---", "DET", "LVL",   // AMP
        "---", "---", "---", "---",   // FX
    };
    return index >= 0 && index < kParams ? names[index] : "---";
}

}  // namespace kern::mach
