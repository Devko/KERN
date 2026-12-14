// ACID: see acid.hpp for the design and docs/concept/33-keys-acid.md §5 for the knobs.
//
// --- what it costs ----------------------------------------------------------------------------
//
// Per output sample, at twice the rate: one or two PolyBLEP oscillators, a four-pole ladder (five
// rational tanh, eight multiply-adds) and, with DRIVE up, one more shaper; then the decimator and
// the VCA. About 140 flops a sample, 9,000 a 64-frame block; per 16-frame slice two exp2 and the
// envelopes. One voice: a mono machine costs that while it sounds and a test while it does not.
// The Force's figure is not measured (BACKLOG AU7).
#include "acid.hpp"

#include <cmath>

#include "keys.hpp"

namespace kern::mach {

using namespace enaga::dsp;

namespace {

float curve(float lo, float octaves, uint8_t value) {
    return lo * exp2(octaves * float(value) * (1.0f / 127.0f));
}

// A rational tanh: within 2 % for |x| < 3, bounded at +-1 beyond.
inline float soft(float x) {
    x = x > 3.0f ? 3.0f : (x < -3.0f ? -3.0f : x);
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// PolyBLEP corrections at phase t with increment dt.
inline float blep(float t, float dt) {
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

constexpr float kRestSilent = 2e-4f;

}  // namespace

float acid_cutoff_hz(uint8_t value) { return curve(40.0f, 7.49f, value); }
float acid_env_octaves(uint8_t value) { return 4.5f * float(value) * (1.0f / 127.0f); }
float acid_decay_seconds(uint8_t value) { return curve(0.2f, 3.46f, value); }
float acid_slide_seconds(uint8_t value) { return curve(0.020f, 3.64f, value); }
float acid_attack_seconds(uint8_t value) { return curve(0.0005f, 5.9f, value); }
float acid_release_seconds(uint8_t value) { return curve(0.005f, 6.9f, value); }
float acid_tune_semitones(uint8_t value) {
    return value == 64 ? 0.0f : (float(value) - 64.0f) * (value > 64 ? 12.0f / 63.0f : 12.0f / 64.0f);
}

AcidSettings AcidSettings::make(const TrackParams &p, float rate) {
    AcidSettings s;
    s.rate = rate;
    s.inv_rate = reciprocal(rate);
    s.wave = p.unit(kAcWave);
    s.cutoff_hz = acid_cutoff_hz(p.get(kAcCut));
    const float r = p.unit(kAcRes);
    s.res = r;
    s.env_oct = acid_env_octaves(p.get(kAcEnv));
    s.decay_s = acid_decay_seconds(p.get(kAcDecay));
    s.accent = p.unit(kAcAccent);
    s.slide_s = acid_slide_seconds(p.get(kAcSlide));
    s.sub = p.unit(kAcSub);
    s.drive = p.unit(kAcDrive);
    s.tune = acid_tune_semitones(p.get(kAcTune));
    s.sweep = p.unit(kAcSweep);
    s.keytrack = p.unit(kAcKeyTrack);
    s.attack_s = acid_attack_seconds(p.get(kAcAttack));
    s.release_s = acid_release_seconds(p.get(kAcRelease));
    const float lvl = p.unit(kAcLevel);
    s.level = 0.585f * lvl * lvl;
    return s;
}

void Acid::init(float sample_rate) {
    rate_ = sample_rate > 1.0f ? sample_rate : 44100.0f;
    kill_all();
    TrackParams defaults{};
    for (int i = 0; i < kTrackParams; i++) defaults.set(i, 64);
    prepare(defaults);
    cut_now_ = settings_.cutoff_hz;
}

void Acid::prepare(const TrackParams &params) {
    settings_ = AcidSettings::make(params, rate_);
    settings_.pitch_mod = pitch_mod_;
}

void Acid::trigger(const Trig &trig) {
    next_ = trig;
    wait_ = int(trig.frame);
    pending_ = true;
    active_ = true;
    // A slid note is the last one carrying on: its gate must not end the tie before the slide.
    if (trig.slide) gate_left_ = -1;
}

void Acid::release(uint8_t note) {
    if (next_.note != note) return;
    if (pending_) {
        next_.gate_frames = 1;   // let go a frame after it starts
        next_.held = false;
    } else {
        gate_ = false;
    }
    gate_left_ = -1;
    one_shot_ = false;
}

void Acid::release_all() {
    gate_ = false;
    gate_left_ = -1;
    one_shot_ = false;
}

void Acid::kill_all() {
    pending_ = false;
    wait_ = 0;
    active_ = false;
    gate_ = false;
    gate_left_ = -1;
    one_shot_ = false;
    amp_ = 0.0f;
    menv_ = 0.0f;
    acap_ = 0.0f;
    for (int i = 0; i < 4; i++) y_[i] = th_[i] = 0.0f;
    fb_prev_ = dec_prev_ = dec_prev2_ = 0.0f;
    drive_dc_x_ = drive_dc_y_ = 0.0f;
    first_ = true;
}

void Acid::start() {
    const Trig t = next_;
    pending_ = false;
    wait_ = 0;
    const AcidSettings &s = settings_;
    const bool sounding = gate_ || amp_ > kRestSilent;
    const float note = float(t.note);
    velocity_ = float(t.velocity) * (1.0f / 127.0f);
    accented_ = t.accent;
    if (t.accent) acap_ += (1.0f - acap_) * 0.45f;
    const bool slide = t.slide && sounding && gate_;
    gate_left_ = t.gate_frames > 0 ? int(t.gate_frames > 14400000u ? 14400000u : t.gate_frames) : -1;
    one_shot_ = gate_left_ < 0 && !t.held;
    if (slide) {
        // Legato: glide to the pitch, keep both envelopes and the phase.
        target_ = note;
        return;
    }
    target_ = note;
    pitch_ = note;
    if (!sounding) {
        ph_ = 0.0f;
        ph_sub_ = 0.0f;
    }
    // The filter envelope restarts at its peak; the accented step takes the short decay.
    const float short_d = s.decay_s < 0.22f ? s.decay_s : 0.22f;
    const float decay = accented_ ? s.decay_s + (short_d - s.decay_s) * s.accent : s.decay_s;
    const float d = decay < 0.05f ? 0.05f : decay;
    menv_ = 1.0f;
    menv_mul_ = keys::t60_mul(d, rate_);
    gate_ = true;
    if (first_) {
        cut_now_ = s.cutoff_hz;
        first_ = false;
    }
}

void Acid::step_slice(float *out, int n) {
    const AcidSettings &s = settings_;
    // --- control rate: the cutoff, the glide, the capacitor ---
    cut_now_ += 0.35f * (s.cutoff_hz - cut_now_);
    const float eff_oct = s.env_oct * (1.0f + (accented_ ? 0.5f * s.accent : 0.0f));
    const float key = s.keytrack > 0.0f ? s.keytrack * (pitch_ - 48.0f) * (1.0f / 12.0f) : 0.0f;
    const float oct = eff_oct * menv_ + 2.0f * s.sweep * acap_ + key;
    const float fc0 = cut_now_ * exp2(oct);
    const float fc = fc0 < 20.0f ? 20.0f : (fc0 > 14000.0f ? 14000.0f : fc0);
    const float g = 1.0f - exp2(-9.0647f * fc * s.inv_rate * 0.5f);   // at twice the rate
    const float k = 4.2f * s.res * s.res * (2.0f - s.res) ;           // 0 .. 4.2, most of the travel above half
    const float makeup = 1.0f + 0.25f * k;
    pitch_ += (target_ - pitch_) * (target_ == pitch_ ? 0.0f : (1.0f - exp2(-float(n) * s.inv_rate * (1.0f / (s.slide_s * 0.3f)) * 1.4427f)));
    const float hz = 440.0f * semitones(pitch_ + s.tune + s.pitch_mod - 69.0f);
    float dt = hz * s.inv_rate * 0.5f;   // per oversampled step
    dt = dt > 0.2f ? 0.2f : dt;
    const float pre = 1.0f + 7.0f * s.drive * s.drive;
    const float post = 1.0f / (pre > 1.0f ? std::sqrt(pre) : 1.0f);
    const float att = 1.0f - exp2(-9.9658f / (s.attack_s * s.rate > 1.0f ? s.attack_s * s.rate : 1.0f)) ;
    const float rel = keys::t60_mul(s.release_s, rate_);
    const float vca = s.level * (0.55f + 0.45f * velocity_) * (1.0f + (accented_ ? 0.6f * s.accent : 0.0f) + 0.25f * s.sweep * acap_);
    const float w = s.wave;
    for (int i = 0; i < n; i++) {
        float z[2];
        for (int o = 0; o < 2; o++) {
            // Oscillator: saw -> square.
            float saw = 2.0f * ph_ - 1.0f - blep(ph_, dt);
            float sq = ph_ < 0.5f ? 1.0f : -1.0f;
            sq += blep(ph_, dt);
            float p2 = ph_ + 0.5f;
            p2 -= p2 >= 1.0f ? 1.0f : 0.0f;
            sq -= blep(p2, dt);
            float x = saw + w * (sq * 0.9f - saw);
            if (s.sub > 0.0f) {
                float sub = ph_sub_ < 0.5f ? 1.0f : -1.0f;
                sub += blep(ph_sub_, dt * 0.5f);
                float q = ph_sub_ + 0.5f;
                q -= q >= 1.0f ? 1.0f : 0.0f;
                sub -= blep(q, dt * 0.5f);
                x += s.sub * 0.8f * sub;
                ph_sub_ += dt * 0.5f;
                ph_sub_ -= ph_sub_ >= 1.0f ? 1.0f : 0.0f;
            }
            ph_ += dt;
            ph_ -= ph_ >= 1.0f ? 1.0f : 0.0f;
            // The ladder.
            const float in = x * 0.9f - k * y_[3];
            const float t0 = soft(in);
            y_[0] += g * (t0 - th_[0]);
            th_[0] = soft(y_[0]);
            y_[1] += g * (th_[0] - th_[1]);
            th_[1] = soft(y_[1]);
            y_[2] += g * (th_[1] - th_[2]);
            th_[2] = soft(y_[2]);
            y_[3] += g * (th_[2] - th_[3]);
            th_[3] = soft(y_[3]);
            float f = 0.5f * (y_[2] + y_[3]) * makeup;
            if (pre > 1.0001f) f = soft(f * pre) * post;
            z[o] = f;
        }
        const float y = 0.25f * dec_prev_ + 0.5f * z[0] + 0.25f * z[1];
        dec_prev_ = z[1];
        // The VCA's envelope: up at ATTACK while the gate is high, down at RELEASE after.
        if (gate_) {
            amp_ += att * (1.05f - amp_);
            amp_ = amp_ > 1.0f ? 1.0f : amp_;
        } else {
            amp_ *= rel;
        }
        menv_ *= menv_mul_;
        out[i] += vca * amp_ * y;
    }
    acap_ *= exp2(-float(n) * s.inv_rate * (1.0f / 0.9f) * 1.4427f);
    menv_ = menv_ < 1e-5f ? 0.0f : menv_;
}

void Acid::render_add(float *out, int frames) {
    if (!active_) return;
    int i = 0;
    while (i < frames) {
        if (pending_ && wait_ <= 0) {
            start();
            continue;
        }
        int n = frames - i;
        if (n > kControl) n = kControl;
        if (pending_ && wait_ < n) n = wait_;
        if (gate_left_ > 0 && gate_left_ < n) n = gate_left_;
        // A one-shot with no gate (no length, no key-up to come): let go after 0.2 s.
        if (one_shot_ && gate_) {
            gate_left_ = int(0.2f * rate_);
            one_shot_ = false;
        }
        step_slice(out + i, n);
        if (pending_) wait_ -= n;
        if (gate_left_ > 0) {
            gate_left_ -= n;
            if (gate_left_ <= 0) {
                gate_ = false;
                gate_left_ = -1;
            }
        }
        i += n;
    }
    if (!pending_ && !gate_ && amp_ < kRestSilent) {
        amp_ = 0.0f;
        for (int k = 0; k < 4; k++) y_[k] = th_[k] = 0.0f;
        dec_prev_ = 0.0f;
        active_ = false;
    }
    if (!(y_[3] - y_[3] == 0.0f)) kill_all();   // a NaN in the ladder: start clean
}

bool Acid::envelope_now(uint8_t &stage, float &level) const {
    if (!active_) return false;
    stage = gate_ ? uint8_t(Envelope::sustain) : uint8_t(Envelope::release);
    level = amp_;
    return true;
}

const char *Acid::param_name(int index) const {
    static const char *const names[kParams] = {
        "WAV", "CUT", "RES", "ENV",   // SRC
        "---", "---", "---", "---",   // FLTR: the chain's, in tone mode
        "DEC", "ACC", "SLD", "LVL",   // AMP
        "---", "---", "---", "---",   // FX
    };
    return index >= 0 && index < kParams ? names[index] : "---";
}

}  // namespace kern::mach
