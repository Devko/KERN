// PLUCK: see pluck.hpp for the design and docs/concept/53-pluck-super-noise.md for the knobs.
//
// Cost: a sounding voice runs one line read, a two-tap loop filter, two all-passes and a gain a
// sample, about 14 flops, 900 a voice a 64-frame block, plus BODY's sine while it lasts. A note
// start fills the line once (at most kLine samples, about 12 flops each): the one place a voice
// is not flat, and it stays under 20 microseconds on the Force's clock. The Force's figures are
// not measured (BACKLOG AU7).
#include "pluck.hpp"

namespace kern::mach {

using namespace enaga::dsp;

namespace {
constexpr float kChokeSeconds = 0.003f;
constexpr int kDeclick = 96;           // samples a restarted voice takes to fade in over the old one
}  // namespace

float pk_decay_seconds(uint8_t value) { return sdk::curve(0.05f, 9.2f, value); }
float pk_release_seconds(uint8_t value) { return sdk::curve(0.02f, 7.0f, value); }
float pk_damp_coef(uint8_t value) { return 0.48f * float(value) * (1.0f / 127.0f); }
float pk_stretch_coef(uint8_t value) {
    const float u = float(value) * (1.0f / 127.0f);
    return -0.75f * u * u;   // negative: the all-pass's delay falls with frequency, so the upper partials go sharp
}
float pk_tune_semitones(uint8_t value) {
    return value == 64 ? 0.0f : (float(value) - 64.0f) * (value > 64 ? 12.0f / 63.0f : 12.0f / 64.0f);
}

PluckSettings PluckSettings::make(const TrackParams &p, float rate) {
    PluckSettings s;
    s.rate = rate;
    s.inv_rate = reciprocal(rate);
    s.excite = p.unit(kPkExcite);
    s.tone = p.unit(kPkTone);
    s.pick = p.unit(kPkPick);
    s.vel_tone = p.unit(kPkVelTone);
    s.decay_s = pk_decay_seconds(p.get(kPkDecay));
    s.release_s = pk_release_seconds(p.get(kPkRelease));
    s.keytrack = p.unit(kPkKeyTrack);
    s.damp = pk_damp_coef(p.get(kPkDamp));
    s.stretch = pk_stretch_coef(p.get(kPkStretch));
    s.body = p.unit(kPkBody);
    s.tune = pk_tune_semitones(p.get(kPkTune));
    const float lvl = p.unit(kPkLevel);
    s.level = 1.2f * lvl * lvl;
    return s;
}

void PluckVoice::reset() {
    kill();
    for (float &f : line_) f = 0.0f;
    p_ = 0;
    len_ = 2;
    ap_x_ = ap_y_ = ds_x_ = ds_y_ = prev_ = last_ = 0.0f;
    xf_ = 0.0f;
    released_ = false;
    choke_gain_ = 1.0f;
}

void PluckVoice::gate_off() {
    if (!on_) return;
    released_ = true;
}

void PluckVoice::start(const PluckSettings &s, float note, float velocity, uint32_t seed) {
    // What the old note leaves, so a retrigger or a steal does not click: its last sample fades out
    // while the new string fades in.
    xf_ = on_ && !choking_ ? 1.0f : 0.0f;
    if (!on_ || choking_) last_ = 0.0f;
    rng_ = seed * 2654435761u + 0x9E3779B9u;
    if (rng_ == 0) rng_ = 1;

    const float vel = velocity < 0.0f ? 0.0f : (velocity > 1.0f ? 1.0f : velocity);
    const float semis = note + s.tune + s.pitch_mod;
    float f = sdk::note_hz(semis);
    const float f_min = s.rate * (1.0f / float(kLine - 4));
    f = f < f_min ? f_min : f;
    f = f > 0.45f * s.rate ? 0.45f * s.rate : f;

    // The loop: delay D = rate / f split into the line, the loop filter's delay at low
    // frequencies (b), the dispersion all-pass's ((1 - c) / (1 + c)) and the fractional all-pass's
    // d, which is kept in [0.5, 1.5) where a first-order all-pass is well behaved.
    damp_b_ = s.damp;
    ds_c_ = s.stretch;
    float d_disp = (1.0f - ds_c_) / (1.0f + ds_c_);
    const float period = s.rate / f;
    if (d_disp > 1.0f && d_disp > 0.4f * period) {   // a high note has no room for a long all-pass: STRETCH gives way
        d_disp = 0.4f * period > 1.0f ? 0.4f * period : 1.0f;
        ds_c_ = (1.0f - d_disp) / (1.0f + d_disp);
    }
    const float total = period - damp_b_ - d_disp;
    int len = int(total - 0.5f);
    len = len < 2 ? 2 : (len > kLine ? kLine : len);
    len_ = len;
    float d = total - float(len);
    d = d < 0.5f ? 0.5f : (d > 1.5f ? 1.5f : d);   // a first-order all-pass is stable for 0.5 .. 1.5 (a note near Nyquist plays a little flat)
    ap_a_ = (1.0f - d) / (1.0f + d);
    ap_x_ = ap_y_ = ds_x_ = ds_y_ = prev_ = 0.0f;

    // Loop gain: -60 dB in `decay` seconds, a trip round taking 1 / f seconds. KEYTRACK shortens
    // the decay of high notes by up to half an octave's worth of time per octave.
    const float kt = s.keytrack * (note - 60.0f) * (1.0f / 24.0f);
    float t = s.decay_s * exp2(-kt);
    t = t < 0.01f ? 0.01f : t;
    float tr = s.release_s;
    tr = tr < 0.01f ? 0.01f : tr;
    g_ = exp2(-9.9658f / (t * f));
    g_rel_ = exp2(-9.9658f / (tr * f));
    g_ = g_ > 0.99995f ? 0.99995f : g_;
    g_rel_ = g_rel_ > g_ ? g_ : g_rel_;

    // The excitation: noise and a ramp (a saw one period long), low-passed by TONE (opened by
    // velocity), then PICK's comb, DC and level taken out. RMS is normalised, so TONE, PICK and
    // EXCITE change the colour and not the loudness.
    const float tone = sdk::clamp01(s.tone + s.vel_tone * (vel - 0.5f));
    const float hz = 300.0f * exp2(5.4f * tone);
    const float k = sdk::lp_coef(hz, s.rate);
    const float inv_len = reciprocal(float(len));
    float lp = 0.0f;
    for (int i = 0; i < len; i++) {
        const float n = sdk::noise(rng_);
        const float ramp = 2.0f * float(i) * inv_len - 1.0f;
        const float e = n + s.excite * (ramp * 1.4f - n);
        lp += k * (e - lp);
        line_[i] = lp;
    }
    // A comb at the pick position: the string held still where the pick lands. In place:
    // line[i] -= line[i - kp] with the wrap, so the last kp values are kept before they change.
    const int kp = int(s.pick * 0.5f * float(len));
    if (kp > 0) {
        float tail[kLine / 2 + 1];
        for (int j = 0; j < kp; j++) tail[j] = line_[len - kp + j];
        for (int i = len - 1; i >= kp; i--) line_[i] -= line_[i - kp];
        for (int i = 0; i < kp; i++) line_[i] -= tail[i];
    }
    float mean = 0.0f;
    for (int i = 0; i < len; i++) mean += line_[i];
    mean *= inv_len;
    float e2 = 0.0f;
    for (int i = 0; i < len; i++) {
        line_[i] -= mean;
        e2 += line_[i] * line_[i];
    }
    e2 *= inv_len;
    const float norm = e2 > 1e-12f ? 0.30f * rsqrt(e2) : 0.0f;
    for (int i = 0; i < len; i++) line_[i] *= norm;
    p_ = 0;

    gain_ = 0.45f + 0.55f * vel;
    env_ = 0.3f * s.level * gain_;
    pk_ = 0.0f;
    released_ = false;
    choking_ = false;
    choke_gain_ = 1.0f;
    on_ = true;

    // BODY: a sine that dies in 70 ms, on a resonance of its own (a box has one pitch, not the note's):
    // 80 Hz plus a fifth of the note, so it never sits on the fundamental and cancels it by phase.
    body_ph_ = 0.0f;
    body_dt_ = (80.0f + 0.2f * f) * s.inv_rate;
    body_amp_ = s.body * 1.0f;
    body_mul_ = sdk::t60_mul(0.07f, s.rate);
}

void PluckVoice::render_add(const PluckSettings &s, float *out, int n) {
    if (!on_ || n <= 0) return;
    const float step = s.inv_rate * (1.0f / kChokeSeconds);
    const float g = released_ ? g_rel_ : g_;
    const float b = damp_b_, ob = 1.0f - damp_b_;
    const float a = ap_a_, c = ds_c_;
    const float xf_step = 1.0f / float(kDeclick);
    int p = p_;
    const int len = len_;
    float prev = prev_, apx = ap_x_, apy = ap_y_, dsx = ds_x_, dsy = ds_y_;
    const float lg = s.level * gain_;
    float env = env_, pk = pk_, last = last_, xf = xf_, body_amp = body_amp_, body_ph = body_ph_;
    for (int i = 0; i < n; i++) {
        const float y = line_[p];
        const float lp = ob * y + b * prev;
        prev = y;
        const float ds = c * (lp - dsy) + dsx;
        dsx = lp;
        dsy = ds;
        const float ap = a * (ds - apy) + apx;
        apx = ds;
        apy = ap;
        line_[p] = sdk::flush(ap * g);
        const float ay = y < 0.0f ? -y : y;
        pk = ay > pk ? ay : pk;
        if (++p >= len) {   // a trip round: the level is the loudest sample of the last one
            p = 0;
            env = pk * lg;
            pk = 0.0f;
        }
        float o = y;
        if (body_amp > 1e-5f) {
            o += body_amp * sin_turns(body_ph);
            body_ph += body_dt_;
            body_ph -= body_ph >= 1.0f ? 1.0f : 0.0f;
            body_amp *= body_mul_;
        }
        o *= s.level * gain_;
        if (xf > 0.0f) {            // the old note's last sample, fading out under the new
            o = o * (1.0f - xf) + last * xf;
            xf -= xf_step;
            xf = xf < 0.0f ? 0.0f : xf;
        }
        if (choking_) choke_gain_ = choke_gain_ > step ? choke_gain_ - step : 0.0f;
        o *= choke_gain_;
        last = o;
        out[i] += o;
    }
    p_ = p;
    prev_ = prev;
    ap_x_ = apx;
    ap_y_ = apy;
    ds_x_ = dsx;
    ds_y_ = dsy;
    env_ = env;
    pk_ = pk;
    last_ = last;
    xf_ = xf;
    body_amp_ = body_amp;
    body_ph_ = body_ph;
    if ((choking_ && choke_gain_ <= 0.0f) || env < kSilent) kill();
}

void Pluck::init(float sample_rate) {
    rate_ = sample_rate > 1.0f ? sample_rate : 44100.0f;
    for (int i = 0; i < kVoices; i++) voice_at(i).reset();
    reset_slots();
    serial_ = 1;
    TrackParams defaults{};
    for (int i = 0; i < kTrackParams; i++) defaults.set(i, 64);
    prepare(defaults);
}

void Pluck::prepare(const TrackParams &params) {
    settings_ = PluckSettings::make(params, rate_);
    settings_.pitch_mod = pitch_mod_;
}

void Pluck::begin(PluckVoice &v, const Trig &t, int slot) {
    v.start(settings_, float(t.note) + slot_shift(slot), float(t.velocity) * (1.0f / 127.0f), serial_++);
}

bool Pluck::envelope_now(uint8_t &stage, float &level) const {
    int pick = -1;
    float best = 0.0f;
    for (int i = 0; i < kVoices; i++) {
        const PluckVoice &v = voice(i);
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

const char *Pluck::param_name(int index) const {
    static const char *const names[kParams] = {
        "EXC", "TON", "PCK", "---",   // SRC: the excitation (CHORD is not a byte)
        "---", "---", "---", "---",   // FLTR: the chain's
        "DEC", "DMP", "BDY", "LVL",   // AMP
        "---", "---", "---", "---",   // FX
    };
    return index >= 0 && index < kParams ? names[index] : "---";
}

}  // namespace kern::mach
