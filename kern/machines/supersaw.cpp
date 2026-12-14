// SUPER: see supersaw.hpp for the design and docs/concept/53-pluck-super-noise.md for the knobs.
//
// Cost: a sounding voice runs seven PolyBLEP saws (about 12 flops each), a sine, a state-variable
// filter and a soft clip a sample, about 120 flops, 7,700 a voice a 64-frame block, plus a filter
// coefficient set (a tangent and a reciprocal) every 16 frames. Eight voices are 0.1 % of an A7 at
// 1 GHz by that count; the Force's figures are not measured (BACKLOG AU7).
#include "supersaw.hpp"

namespace kern::mach {

using namespace enaga::dsp;

namespace {
constexpr float kChokeSeconds = 0.003f;
// The outer saws' offsets as fractions of the full spread: the classic supersaw's proportions.
constexpr float kOffset[kSuperSaws] = {-1.0f, -0.5714f, -0.1818f, 0.0f, 0.1818f, 0.5586f, 1.0f};
// Where each saw starts in its cycle: fixed, spread by the golden ratio, so a note is the same every time.
constexpr float kPhase0[kSuperSaws] = {0.00f, 0.62f, 0.24f, 0.86f, 0.48f, 0.10f, 0.72f};
}  // namespace

float ss_detune_cents(uint8_t value) {
    const float u = float(value) * (1.0f / 127.0f);
    return 60.0f * u * sqrt(u);
}
float ss_attack_seconds(uint8_t value) { return sdk::curve(0.0005f, 12.0f, value); }
float ss_decay_seconds(uint8_t value) { return sdk::curve(0.02f, 7.97f, value); }
float ss_release_seconds(uint8_t value) { return sdk::curve(0.005f, 9.97f, value); }
float ss_filter_decay_seconds(uint8_t value) { return sdk::curve(0.02f, 7.2f, value); }
float ss_cutoff_hz(uint8_t value) { return sdk::curve(35.0f, 8.4214f, value); }
float ss_env_octaves(uint8_t value) {
    return value == 64 ? 0.0f : (float(value) - 64.0f) * (value > 64 ? 6.0f / 63.0f : 6.0f / 64.0f);
}

SuperSettings SuperSettings::make(const TrackParams &p, float rate) {
    SuperSettings s;
    s.rate = rate;
    s.inv_rate = reciprocal(rate);
    const float cents = ss_detune_cents(p.get(kSsDetune));
    const float mix = p.unit(kSsMix);
    // The side saws' level from MIX, the centre's from what is left (the hardware's curves).
    const float side = -0.73764f * mix * mix + 1.2841f * mix + 0.044372f;
    const float centre = 1.0f - 0.55366f * mix;
    for (int k = 0; k < kSuperSaws; k++) {
        s.ratio[k] = semitones(kOffset[k] * cents * 0.01f);
        s.gain[k] = k == 3 ? centre : side;
    }
    // Normalise to equal loudness. Detuned saws are uncorrelated and add in power; at DETUNE 0 they
    // are the same frequency and add by their fixed phases (a saw's autocorrelation at a phase
    // offset d is 1 - 6d + 6d^2), which is quieter. Blend the two over the first 25 cents.
    float uncorrelated = 0.0f, coherent = 0.0f;
    for (int j = 0; j < kSuperSaws; j++) {
        uncorrelated += s.gain[j] * s.gain[j];
        for (int k = 0; k < kSuperSaws; k++) {
            float d = kPhase0[j] - kPhase0[k];
            d = d < 0.0f ? -d : d;
            coherent += s.gain[j] * s.gain[k] * (1.0f - 6.0f * d + 6.0f * d * d);
        }
    }
    const float t = cents >= 25.0f ? 1.0f : cents * (1.0f / 25.0f);
    const float power = coherent + (uncorrelated - coherent) * t;
    const float norm = rsqrt(power > 0.05f * uncorrelated ? power : 0.05f * uncorrelated);
    for (float &g : s.gain) g *= norm;
    s.sub = p.unit(kSsSub);
    s.drive = p.unit(kSsDrive);
    const float lvl = p.unit(kSsLevel);
    s.level = 0.9f * lvl * lvl;
    s.cutoff_hz = ss_cutoff_hz(p.get(kSsCutoff));
    s.reso = p.unit(kSsReso) * 0.92f;
    s.env_oct = ss_env_octaves(p.get(kSsEnv));
    s.keytrack = p.unit(kSsKeyTrack);
    s.vel_filter = p.unit(kSsVelFilter);
    s.sustain = p.unit(kSsSustain);
    // The filter envelope falls 60 dB in FDECAY; a control step is kControl samples of it.
    s.fdec_mul = exp2(-9.9658f * float(SuperVoice::kControl) / (ss_filter_decay_seconds(p.get(kSsFilterDecay)) * rate));
    s.amp_shape = EnvelopeShape::make(ss_attack_seconds(p.get(kSsAttack)), ss_decay_seconds(p.get(kSsDecay)),
                                      s.sustain, ss_release_seconds(p.get(kSsRelease)), rate);
    return s;
}

void SuperVoice::reset() {
    amp_.kill();
    svf_.reset();
    for (int k = 0; k < kSuperSaws; k++) ph_[k] = kPhase0[k];
    sub_ph_ = 0.0f;
    choking_ = false;
    choke_gain_ = 1.0f;
    fenv_ = 1.0f;
}

void SuperVoice::start(const SuperSettings &s, float note, float velocity, uint32_t seed) {
    (void)s;
    if (!sounding() || choking_) {
        svf_.reset();
        if (choking_) amp_.kill();
    }
    // The same phases every note, shifted a little by the voice's serial so a repeated note does
    // not restart every saw on the same sample (a comb on the attack): deterministic, not random.
    const float shift = float(seed & 7u) * 0.0173f;
    for (int k = 0; k < kSuperSaws; k++) {
        float p = kPhase0[k] + shift;
        p -= p >= 1.0f ? 1.0f : 0.0f;
        ph_[k] = p;
    }
    sub_ph_ = 0.0f;
    choking_ = false;
    choke_gain_ = 1.0f;
    note_ = note;
    vel_ = velocity;
    gain_ = 0.7f + 0.3f * velocity;
    fenv_ = 1.0f;
    amp_.gate_on();
}

void SuperVoice::render_add(const SuperSettings &s, float *out, int n) {
    if (!sounding() || n <= 0) return;
    const float base = sdk::note_hz(note_ + s.pitch_mod) * s.inv_rate;
    const float choke_step = s.inv_rate * (1.0f / kChokeSeconds);
    // Cutoff: the knob, the note (a keytrack of 1 follows it) and the velocity, then the envelope.
    const float follow = exp2((note_ - 60.0f) * s.keytrack * (1.0f / 12.0f) + (vel_ - 0.5f) * s.vel_filter * 3.0f);
    const float cut_base = s.cutoff_hz * follow;
    const float drive_gain = 1.0f + 5.0f * s.drive;
    const float drive_make = 1.0f / (1.0f + 1.2f * s.drive);
    int done = 0;
    while (done < n) {
        const int m = n - done < kControl ? n - done : kControl;
        amp_.render(amp_buf_, m, s.amp_shape);
        float cut = cut_base * exp2(s.env_oct * fenv_);
        cut = cut > 0.45f * s.rate ? 0.45f * s.rate : (cut < 20.0f ? 20.0f : cut);
        const SvfCoefficients c = SvfCoefficients::make(cut, s.reso, s.rate);
        float dt[kSuperSaws];
        for (int k = 0; k < kSuperSaws; k++) {
            const float d = base * s.ratio[k];
            dt[k] = d > 0.2f ? 0.2f : d;
        }
        const float sub_dt = base * 0.5f > 0.2f ? 0.2f : base * 0.5f;
        for (int i = 0; i < m; i++) {
            float y = 0.0f;
            for (int k = 0; k < kSuperSaws; k++) y += s.gain[k] * sdk::blep_saw(ph_[k], dt[k]);
            if (s.sub > 0.0f) {
                y += s.sub * 0.6f * sin_turns(sub_ph_);
                sub_ph_ += sub_dt;
                sub_ph_ -= sub_ph_ >= 1.0f ? 1.0f : 0.0f;
            }
            float f = svf_.low(y, c);
            if (s.drive > 0.0f) f = soft_clip(f * drive_gain) * drive_make;
            if (choking_) choke_gain_ = choke_gain_ > choke_step ? choke_gain_ - choke_step : 0.0f;
            out[done + i] += s.level * gain_ * amp_buf_[i] * f * choke_gain_;
        }
        fenv_ *= s.fdec_mul;
        done += m;
    }
    if (choking_ && choke_gain_ <= 0.0f) kill();
}

void SuperSaw::init(float sample_rate) {
    rate_ = sample_rate > 1.0f ? sample_rate : 44100.0f;
    for (int i = 0; i < kVoices; i++) voice_at(i).reset();
    reset_slots();
    serial_ = 1;
    TrackParams defaults{};
    for (int i = 0; i < kTrackParams; i++) defaults.set(i, 64);
    prepare(defaults);
}

void SuperSaw::prepare(const TrackParams &params) {
    settings_ = SuperSettings::make(params, rate_);
    settings_.pitch_mod = pitch_mod_;
}

void SuperSaw::begin(SuperVoice &v, const Trig &t, int slot) {
    v.start(settings_, float(t.note) + slot_shift(slot), float(t.velocity) * (1.0f / 127.0f), serial_++);
}

bool SuperSaw::envelope_now(uint8_t &stage, float &level) const {
    int pick = -1;
    float best = 0.0f;
    for (int i = 0; i < kVoices; i++) {
        const SuperVoice &v = voice(i);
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

const char *SuperSaw::param_name(int index) const {
    static const char *const names[kParams] = {
        "DET", "MIX", "SUB", "---",   // SRC (CHORD is not a byte)
        "---", "---", "---", "---",   // FLTR: the chain's tone, parked
        "DEC", "CUT", "RES", "LVL",   // AMP
        "---", "---", "---", "---",   // FX
    };
    return index >= 0 && index < kParams ? names[index] : "---";
}

}  // namespace kern::mach
