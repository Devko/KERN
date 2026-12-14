// NOISE: see noise.hpp for the design and docs/concept/53-pluck-super-noise.md for the knobs.
//
// Cost: per side and sample, a noise, three one-poles for the pink and one for the brown, a
// state-variable filter and the comb: about 45 flops, so 6,000 for a 64-frame block of both sides,
// while it sounds. A filter coefficient set (a tangent, a reciprocal) every 16 frames a side. The
// Force's figures are not measured (BACKLOG AU7).
#include "noise.hpp"

namespace kern::mach {

using namespace enaga::dsp;

namespace {
// Normalising gains: the RMS of unit white noise through each colour (measured, 2 million samples).
constexpr float kWhiteGain = 1.732f, kPinkGain = 0.581f, kBrownGain = 17.4f;
constexpr int kDriftEvery = 2048;   // samples between the cutoff drift's new targets
}  // namespace

float nz_attack_seconds(uint8_t value) { return sdk::curve(0.001f, 13.0f, value); }
float nz_decay_seconds(uint8_t value) { return sdk::curve(0.02f, 8.97f, value); }
float nz_release_seconds(uint8_t value) { return sdk::curve(0.005f, 10.97f, value); }
float nz_time_seconds(uint8_t value) { return sdk::curve(0.05f, 8.97f, value); }
float nz_cutoff_hz(uint8_t value) { return sdk::curve(35.0f, 8.4214f, value); }
float nz_sweep_octaves(uint8_t value) {
    return value == 64 ? 0.0f : (float(value) - 64.0f) * (value > 64 ? 7.0f / 63.0f : 7.0f / 64.0f);
}

NoiseSettings NoiseSettings::make(const TrackParams &p, float rate) {
    NoiseSettings s;
    s.rate = rate;
    s.inv_rate = reciprocal(rate);
    s.color = p.unit(kNzColor);
    s.dust = p.unit(kNzDust);
    s.tuned = p.unit(kNzTuned);
    s.spread = p.unit(kNzSpread);
    s.motion = p.unit(kNzMotion);
    s.cutoff_hz = nz_cutoff_hz(p.get(kNzCutoff));
    s.reso = p.unit(kNzReso) * 0.92f;
    s.mode = p.unit(kNzMode);
    s.keytrack = p.unit(kNzKeyTrack);
    s.sweep_oct = nz_sweep_octaves(p.get(kNzSweep));
    s.time_s = nz_time_seconds(p.get(kNzTime));
    const float lvl = p.unit(kNzLevel);
    s.level = 1.2f * lvl * lvl;
    s.sustain = p.unit(kNzSustain);
    s.amp_shape = EnvelopeShape::make(nz_attack_seconds(p.get(kNzAttack)), nz_decay_seconds(p.get(kNzDecay)),
                                      s.sustain, nz_release_seconds(p.get(kNzRelease)), rate);
    return s;
}

void NoiseMachine::init(float sample_rate) {
    rate_ = sample_rate > 1.0f ? sample_rate : 44100.0f;
    rng_[0] = 0x1234567u;   // the same notes after init() are the same samples (machine_api.hpp rule 6)
    rng_[1] = 0x7654321u;
    drift_rng_ = 0x2545F491u;
    drift_ = drift_target_ = 0.0f;
    drift_count_ = 0;
    sweep_ = 1.0f;
    kill_all();
    TrackParams defaults{};
    for (int i = 0; i < kTrackParams; i++) defaults.set(i, 64);
    prepare(defaults);
}

void NoiseMachine::prepare(const TrackParams &params) {
    settings_ = NoiseSettings::make(params, rate_);
    settings_.pitch_mod = pitch_mod_;
}

void NoiseMachine::trigger(const Trig &trig) {
    next_ = trig;
    wait_ = int(trig.frame > 65535u ? 65535u : trig.frame);
    pending_ = true;
    active_ = true;
}

void NoiseMachine::start() {
    const Trig t = next_;
    pending_ = false;
    note_ = float(t.note);
    velocity_ = float(t.velocity) * (1.0f / 127.0f);
    held_ = t.held;
    gate_left_ = t.gate_frames == 0 ? -1 : int(t.gate_frames > 14400000u ? 14400000u : t.gate_frames);
    sweep_ = 0.0f;
    sweep_step_ = settings_.inv_rate * float(kControl) * reciprocal(settings_.time_s);
    amp_.gate_on();
    on_ = true;
    // A trig with no gate and no release is a one-shot: with a sustain it lets go at once, as every
    // sustaining machine does, so a pad's tap is a hit and not a drone.
    if (gate_left_ < 0 && !held_ && settings_.sustain > 0.0f) amp_.gate_off();
    tail_ = 0;
}

void NoiseMachine::release(uint8_t note) {
    if (!on_ && !pending_) return;
    if (int(note) != int(note_) && !(pending_ && int(note) == int(next_.note))) return;
    if (pending_) {
        gate_left_ = 1;
        held_ = false;
        next_.gate_frames = 1;
    } else {
        amp_.gate_off();
    }
}

void NoiseMachine::release_all() {
    if (on_) amp_.gate_off();
    gate_left_ = -1;
}

void NoiseMachine::kill_all() {
    amp_.kill();
    svf_[0].reset();
    svf_[1].reset();
    for (int s = 0; s < 2; s++) {
        pink_[s][0] = pink_[s][1] = pink_[s][2] = 0.0f;
        brown_[s] = 0.0f;
        for (float &f : comb_[s]) f = 0.0f;
    }
    comb_w_ = 0;
    pending_ = false;
    on_ = false;
    active_ = false;
    gate_left_ = -1;
    tail_ = 0;
    wait_ = 0;
}

void NoiseMachine::render(float *l, float *r, int frames) {
    const NoiseSettings &s = settings_;
    const float follow = exp2((note_ - 60.0f) * s.keytrack * (1.0f / 12.0f));
    // COLOR: white at 0, pink at the middle, brown at 1.
    const float w_white = s.color < 0.5f ? 1.0f - 2.0f * s.color : 0.0f;
    const float w_pink = s.color < 0.5f ? 2.0f * s.color : 2.0f - 2.0f * s.color;
    const float w_brown = s.color > 0.5f ? 2.0f * s.color - 1.0f : 0.0f;
    // DUST: a tick when a draw lands in the top 2 p of -1 .. 1; the continuous noise fades as it comes in.
    const float dust_p = 0.00004f + 0.004f * s.dust * s.dust;
    const float tick_above = 1.0f - 2.0f * dust_p;
    const float noise_gain = 1.0f - 0.92f * s.dust, tick_gain = 17.0f * s.dust;
    // TUNED: a comb at the note after the filter; its resonant peaks are as loud as the dry noise
    // and a little louder, and TUNED crossfades to it.
    const float f0 = sdk::note_hz(note_ + s.pitch_mod);
    float dly = s.rate / (f0 > 20.0f ? f0 : 20.0f);
    dly = dly > float(kComb - 3) ? float(kComb - 3) : (dly < 2.0f ? 2.0f : dly);
    const float fb = 0.985f * sqrt(s.tuned);
    const float comb_wet = s.tuned * (1.0f - fb) * 3.0f, comb_dry = 1.0f - s.tuned;
    const int id = int(dly);
    const float fr = dly - float(id);
    const bool combed = s.tuned > 0.001f;
    const float vel_gain = 0.5f + 0.5f * velocity_;
    int done = 0;
    while (done < frames) {
        const int m = frames - done < kControl ? frames - done : kControl;
        amp_.render(amp_buf_, m, s.amp_shape);
        // The sweep is linear in octaves: it ends at CUTOFF going up and starts there going down.
        const float prog = sweep_ < 1.0f ? sweep_ : 1.0f;
        const float oct = s.sweep_oct >= 0.0f ? -s.sweep_oct * (1.0f - prog) : s.sweep_oct * prog;
        // Drift: a new target every kDriftEvery samples, the offset chasing it.
        if ((drift_count_ -= m) <= 0) {
            drift_count_ += kDriftEvery;
            drift_target_ = sdk::noise(drift_rng_);
        }
        drift_ += 0.02f * (drift_target_ - drift_);
        float cut = s.cutoff_hz * follow * exp2(oct + s.motion * 2.0f * drift_);
        cut = cut > 0.45f * s.rate ? 0.45f * s.rate : (cut < 20.0f ? 20.0f : cut);
        cut_now_ = cut;
        const SvfCoefficients c = SvfCoefficients::make(cut, s.reso, s.rate);
        for (int i = 0; i < m; i++) {
            float x[2];
            for (int side = 0; side < 2; side++) {
                const float w = sdk::noise(rng_[side]);
                float *pk = pink_[side];
                pk[0] = 0.99765f * pk[0] + w * 0.0990460f;
                pk[1] = 0.963f * pk[1] + w * 0.2965164f;
                pk[2] = 0.57f * pk[2] + w * 1.0526913f;
                const float pink = pk[0] + pk[1] + pk[2] + w * 0.1848f;
                brown_[side] = (brown_[side] + 0.02f * w) * (1.0f / 1.02f);
                float v = w_white * kWhiteGain * w + w_pink * kPinkGain * pink + w_brown * kBrownGain * brown_[side];
                v *= noise_gain;
                const float u = sdk::noise(rng_[side]);
                if (u > tick_above) v += tick_gain * ((rng_[side] & 1u) ? 1.0f : -1.0f);
                x[side] = v;
            }
            // SPREAD: the right side's source is mixed back toward the left's.
            x[1] = x[0] + s.spread * (x[1] - x[0]);
            float y[2];
            for (int side = 0; side < 2; side++) {
                const Svf::Out o = svf_[side].step(x[side], c);
                const float band = o.band * c.k;   // unit gain at the peak
                // MODE: low-pass, through band-pass at the middle, to high-pass.
                float f = s.mode < 0.5f ? o.low + 2.0f * s.mode * (band - o.low)
                                        : band + (2.0f * s.mode - 1.0f) * (o.high - band);
                if (combed) {
                    float *line = comb_[side];
                    const float a = line[(comb_w_ - id) & (kComb - 1)];
                    const float b = line[(comb_w_ - id - 1) & (kComb - 1)];
                    const float v = f + fb * (a + fr * (b - a));
                    line[comb_w_] = sdk::flush(v);
                    f = comb_dry * f + comb_wet * v;
                }
                y[side] = f;
            }
            if (combed) comb_w_ = (comb_w_ + 1) & (kComb - 1);
            const float g = s.level * vel_gain * amp_buf_[i];
            l[done + i] += g * y[0];
            r[done + i] += g * y[1];
        }
        sweep_ += sweep_step_;
        done += m;
    }
}

void NoiseMachine::render_add_stereo(float *left, float *right, int frames) {
    if (!active_) return;
    int at = 0;
    while (at < frames) {
        // Land a pending trig at its frame, and end a gate at its frame, on block slices of kControl.
        int n = frames - at;
        if (pending_ && wait_ <= 0) {
            start();
            continue;
        }
        if (pending_ && wait_ < n) n = wait_;
        if (!pending_ && on_ && gate_left_ > 0 && gate_left_ < n) n = gate_left_;
        if (on_) render(left + at, right + at, n);
        if (pending_) wait_ -= n;
        if (on_ && gate_left_ > 0) {
            gate_left_ -= n;
            if (gate_left_ <= 0) {
                amp_.gate_off();
                gate_left_ = -1;
            }
        }
        at += n;
        if (on_ && (!amp_.active() || (amp_.level() < 1e-5f && amp_.stage() != Envelope::attack))) {
            on_ = false;   // released and gone, or a decay that ended at a sustain of 0
            tail_ = 0;
        }
    }
    // The comb's ring goes on a moment after the envelope: the voice is over when both are silent.
    if (!on_ && !pending_) active_ = false;
}

void NoiseMachine::render_add(float *out, int frames) {
    if (!active_) return;
    float l[kControl * 4], r[kControl * 4];
    int at = 0;
    while (at < frames) {
        const int n = frames - at < kControl * 4 ? frames - at : kControl * 4;
        for (int i = 0; i < n; i++) l[i] = r[i] = 0.0f;
        render_add_stereo(l, r, n);
        for (int i = 0; i < n; i++) out[at + i] += 0.5f * (l[i] + r[i]);
        at += n;
    }
}

bool NoiseMachine::envelope_now(uint8_t &stage, float &level) const {
    if (!on_) return false;
    stage = uint8_t(amp_.stage());
    level = amp_.level();
    return true;
}

const char *NoiseMachine::param_name(int index) const {
    static const char *const names[kParams] = {
        "COL", "SWP", "DST", "TUN",   // SRC
        "---", "---", "---", "---",   // FLTR: the chain's tone, parked
        "DEC", "CUT", "RES", "LVL",   // AMP
        "---", "---", "---", "---",   // FX
    };
    return index >= 0 && index < kParams ? names[index] : "---";
}

}  // namespace kern::mach
