// TEMPLATE: see template_machine.hpp. Cost: a sounding voice is one PolyBLEP saw, a one-pole and a
// multiply a sample, about 20 flops, 1,300 a voice a 64-frame block. (SDK: say what yours costs, as every
// built-in machine's .cpp does in its header comment; the Force bench replaces the count with a number.)
#include "template_machine.hpp"

namespace kern::mach {

using namespace enaga::dsp;

namespace {
constexpr float kChokeSeconds = 0.003f;   // a stolen voice fades out in this long
}

float tm_cutoff_hz(uint8_t value) { return sdk::curve(80.0f, 7.2f, value); }

TemplateSettings TemplateSettings::make(const TrackParams &p, float rate) {
    TemplateSettings s;
    s.rate = rate;
    s.inv_rate = reciprocal(rate);
    s.k_tone = sdk::lp_coef(tm_cutoff_hz(p.get(kTmTone)), rate);
    s.wave = p.unit(kTmWave);
    const float lvl = p.unit(kTmLevel);
    s.level = 0.5f * lvl * lvl;   // a square law: the byte is a fader
    s.sustain = p.unit(kTmSustain);
    s.amp_shape = EnvelopeShape::make(sdk::curve(0.001f, 10.0f, p.get(kTmAttack)),
                                      sdk::curve(0.02f, 8.0f, p.get(kTmDecay)), s.sustain,
                                      sdk::curve(0.005f, 10.0f, p.get(kTmRelease)), rate);
    return s;
}

void TemplateVoice::reset() {
    amp_.kill();
    phase_ = lp_ = 0.0f;
    choking_ = false;
    choke_gain_ = 1.0f;
}

void TemplateVoice::start(const TemplateSettings &s, float note, float velocity) {
    (void)s;
    if (!sounding() || choking_) {   // a voice that is silent starts from rest; one still sounding keeps its phase
        phase_ = 0.0f;
        lp_ = 0.0f;
        if (choking_) amp_.kill();
    }
    choking_ = false;
    choke_gain_ = 1.0f;
    note_ = note;
    gain_ = 0.5f + 0.5f * velocity;
    amp_.gate_on();
}

void TemplateVoice::render_add(const TemplateSettings &s, float *out, int n) {
    if (!sounding() || n <= 0) return;
    float dt = sdk::note_hz(note_ + s.pitch_mod) * s.inv_rate;
    dt = dt > 0.2f ? 0.2f : dt;   // keep the phase step below 0.5, where PolyBLEP is defined
    amp_.render(amp_buf_, n, s.amp_shape);
    const float choke_step = s.inv_rate * (1.0f / kChokeSeconds);
    for (int i = 0; i < n; i++) {
        float y = sdk::blep_saw(phase_, dt);
        y += s.wave * (2.0f * (y < 0.0f ? -y : y) - 1.0f - y);   // fold toward a triangle
        lp_ += s.k_tone * (y - lp_);
        if (choking_) choke_gain_ = choke_gain_ > choke_step ? choke_gain_ - choke_step : 0.0f;
        out[i] += s.level * gain_ * amp_buf_[i] * lp_ * choke_gain_;
    }
    if (choking_ && choke_gain_ <= 0.0f) kill();
}

void TemplateMachine::init(float sample_rate) {
    rate_ = sample_rate > 1.0f ? sample_rate : 44100.0f;
    for (int i = 0; i < kVoices; i++) voice_at(i).reset();
    reset_slots();
    TrackParams defaults{};
    for (int i = 0; i < kTrackParams; i++) defaults.set(i, 64);
    prepare(defaults);
}

void TemplateMachine::prepare(const TrackParams &params) {
    settings_ = TemplateSettings::make(params, rate_);
    settings_.pitch_mod = pitch_mod_;
}

void TemplateMachine::begin(TemplateVoice &v, const Trig &t, int slot) {
    // slot_shift: unison's tuning of this slot, semitones, on top of the note.
    v.start(settings_, float(t.note) + slot_shift(slot), float(t.velocity) * (1.0f / 127.0f));
}

bool TemplateMachine::envelope_now(uint8_t &stage, float &level) const {
    int pick = -1;
    float best = 0.0f;
    for (int i = 0; i < kVoices; i++) {
        const TemplateVoice &v = voice(i);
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

const char *TemplateMachine::param_name(int index) const {
    // Three characters a knob, "---" for one the machine does not use; upper case and digits only.
    static const char *const names[kParams] = {
        "TON", "WAV", "---", "---",   // SRC (CHORD is not a byte)
        "---", "---", "---", "---",   // FLTR: the insert chain's
        "DEC", "---", "---", "LVL",   // AMP
        "---", "---", "---", "---",   // FX: the insert chain's
    };
    return index >= 0 && index < kParams ? names[index] : "---";
}

}  // namespace kern::mach
