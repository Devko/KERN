// FM4: see fm4.hpp for the design and docs/concept/19-fm4-wave.md for the knobs.
//
// --- what it costs ----------------------------------------------------------------------------
//
// Per sample a sounding voice runs four sin_turns, four phase adds and wraps, the routing's
// multiply-adds (at most four), an amplitude multiply and the add into the bus: about 40 flops,
// so roughly 2,600 a voice a 64-frame block. Per 16-frame slice it adds one `semitones`, four
// increment multiplies and one control-rate envelope step, and the chain's index cap (a 16-step
// bisection) when the note or a knob moved. That sits inside 04-performance.md's "FM 4-operator
// voice" line (12 us NEON-shaped, 30 scalar) by derivation, not by measurement: the Force bench
// (BACKLOG AU7) has the real figure.
// A voice that is not sounding costs one busy test.
#include "fm4.hpp"

namespace kern::mach {

using namespace enaga::dsp;

namespace {

constexpr float kAttackLowS = 0.001f, kAttackOctaves = 12.2877f;     // 1 ms to 5 s
constexpr float kDecayLowS = 0.010f, kDecayOctaves = 9.6439f;        // 10 ms to 8 s
constexpr float kReleaseLowS = 0.005f, kReleaseOctaves = 10.6439f;   // 5 ms to 8 s
constexpr float kModDecayLowS = 0.005f, kModDecayOctaves = 9.9658f;  // 5 ms to 5 s
constexpr float kModAttackLowS = 0.001f, kModAttackOctaves = 10.9658f;   // 1 ms to 2 s
constexpr float kDetuneMaxCents = 20.0f;
constexpr float kChokeSeconds = 0.003f;
// Level: LVL squared times this, then the carriers' share. Set by measurement so the INIT
// patch at LVL's default sits with VA POLY's INIT on the same phrase (tests/test_machines_fm4).
constexpr float kHeadroom = 0.62f;
constexpr float kInvTwoPi = 0.15915494f;
// The highest sideband allowed: 0.45 of the sample rate (19.8 kHz at 44.1 kHz).
constexpr float kNyquistShare = 0.45f;

// Carriers each algorithm sums, as a bit per operator (bit 0 = operator 1).
constexpr uint8_t kCarrierMask[kFm4Algorithms] = {0x1, 0x1, 0x1, 0x1, 0x5, 0x7, 0x7, 0xF};
// Equal-loudness share of n carriers: about 1/sqrt(n), a little under, since carriers at
// different ratios add more than their RMS on peaks.
constexpr float kCarrierMix[5] = {0.0f, 1.0f, 0.62f, 0.5f, 0.42f};

float curve(float lo_s, float octaves, uint8_t value) {
    return lo_s * exp2(octaves * float(value) * (1.0f / 127.0f));
}

// One slice of one voice. A is the algorithm (fm4.hpp's table); `ph` the four phases in turns,
// `dt` their increments, `ix`/`dix` each operator's index (turns) and its per-sample ramp.
// Operator 4 is always computed first: in every algorithm it is either the top modulator or,
// in algorithm 7, a carrier.
template <int A>
void run(float *out, const float *amp, int n, float gain, float (&ph)[4], const float (&dt)[4],
         float (&ix)[4], const float (&dix)[4], float (&fb)[2], float fbk) {
    float p0 = ph[0], p1 = ph[1], p2 = ph[2], p3 = ph[3];
    float i1 = ix[1], i2 = ix[2], i3 = ix[3];
    float f0 = fb[0], f1 = fb[1];
    for (int s = 0; s < n; s++) {
        const float o3 = sin_turns(p3 + fbk * 0.5f * (f0 + f1));
        f1 = f0;
        f0 = o3;
        float o0 = 0.0f, o1 = 0.0f, o2 = 0.0f, y = 0.0f;
        if constexpr (A == 0) {          // 4>3>2>1
            o2 = sin_turns(p2 + i3 * o3);
            o1 = sin_turns(p1 + i2 * o2);
            o0 = sin_turns(p0 + i1 * o1);
            y = o0;
        } else if constexpr (A == 1) {   // 3+4>2>1
            o2 = sin_turns(p2);
            o1 = sin_turns(p1 + i2 * o2 + i3 * o3);
            o0 = sin_turns(p0 + i1 * o1);
            y = o0;
        } else if constexpr (A == 2) {   // 3>2+4>1
            o2 = sin_turns(p2);
            o1 = sin_turns(p1 + i2 * o2);
            o0 = sin_turns(p0 + i1 * o1 + i3 * o3);
            y = o0;
        } else if constexpr (A == 3) {   // 4>3+2>1
            o2 = sin_turns(p2 + i3 * o3);
            o1 = sin_turns(p1);
            o0 = sin_turns(p0 + i1 * o1 + i2 * o2);
            y = o0;
        } else if constexpr (A == 4) {   // 4>3, 2>1
            o2 = sin_turns(p2 + i3 * o3);
            o1 = sin_turns(p1);
            o0 = sin_turns(p0 + i1 * o1);
            y = o0 + o2;
        } else if constexpr (A == 5) {   // 4>1,2,3
            const float m = i3 * o3;
            o0 = sin_turns(p0 + m);
            o1 = sin_turns(p1 + m);
            o2 = sin_turns(p2 + m);
            y = o0 + o1 + o2;
        } else if constexpr (A == 6) {   // 4>3, 1, 2
            o2 = sin_turns(p2 + i3 * o3);
            o1 = sin_turns(p1);
            o0 = sin_turns(p0);
            y = o0 + o1 + o2;
        } else {                         // 1+2+3+4
            o2 = sin_turns(p2);
            o1 = sin_turns(p1);
            o0 = sin_turns(p0);
            y = o0 + o1 + o2 + o3;
        }
        out[s] += gain * amp[s] * y;
        p0 += dt[0];
        p0 -= p0 >= 1.0f ? 1.0f : 0.0f;
        p1 += dt[1];
        p1 -= p1 >= 1.0f ? 1.0f : 0.0f;
        p2 += dt[2];
        p2 -= p2 >= 1.0f ? 1.0f : 0.0f;
        p3 += dt[3];
        p3 -= p3 >= 1.0f ? 1.0f : 0.0f;
        i1 += dix[1];
        i2 += dix[2];
        i3 += dix[3];
    }
    ph[0] = p0;
    ph[1] = p1;
    ph[2] = p2;
    ph[3] = p3;
    ix[1] = i1;
    ix[2] = i2;
    ix[3] = i3;
    fb[0] = f0;
    fb[1] = f1;
}

using RunFn = void (*)(float *, const float *, int, float, float (&)[4], const float (&)[4], float (&)[4],
                       const float (&)[4], float (&)[2], float);
constexpr RunFn kRun[kFm4Algorithms] = {run<0>, run<1>, run<2>, run<3>, run<4>, run<5>, run<6>, run<7>};

}  // namespace

const float kFm4RatioTable[kFm4Ratios] = {
    0.25f, 0.5f, 0.75f, 1.0f, 1.41421356f, 1.5f, 2.0f, 2.5f, 2.76f, 3.0f, 3.5f, 4.0f,
    4.5f, 5.0f, 5.41f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 14.0f, 16.0f,
};

int fm4_ratio_index(uint8_t value) { return (int(value) * kFm4Ratios) >> 7; }
int fm4_algorithm(uint8_t value) { return (int(value) * kFm4Algorithms) >> 7; }
float fm4_index_turns(uint8_t value) {
    const float u = float(value) * (1.0f / 127.0f);
    return kFm4IndexMax * u * u;
}
float fm4_decay_seconds(uint8_t value) { return curve(kDecayLowS, kDecayOctaves, value); }
float fm4_mod_decay_seconds(uint8_t value) { return curve(kModDecayLowS, kModDecayOctaves, value); }
float fm4_attack_seconds(uint8_t value) { return curve(kAttackLowS, kAttackOctaves, value); }
float fm4_release_seconds(uint8_t value) { return curve(kReleaseLowS, kReleaseOctaves, value); }
float fm4_mod_attack_seconds(uint8_t value) { return curve(kModAttackLowS, kModAttackOctaves, value); }
float fm4_detune_cents(uint8_t value) {
    const float u = float(value) * (1.0f / 127.0f);
    return kDetuneMaxCents * u * u;
}
float fm4_feedback_turns(uint8_t value) { return kFm4FeedbackMax * float(value) * (1.0f / 127.0f); }

float fm4_index_ceiling(float dt) {
    if (dt <= 1e-6f) return kFm4IndexMax;
    const float beta = kNyquistShare * reciprocal(dt) - 1.0f;   // radians
    const float turns = beta * kInvTwoPi;
    return turns < 0.0f ? 0.0f : (turns > kFm4IndexMax ? kFm4IndexMax : turns);
}

namespace {

// Which operator modulates which, per algorithm (the routing run<A> plays): mJI is 1 when
// operator J modulates operator I.
struct Links {
    uint8_t m12, m13, m14, m23, m24, m34;
};
constexpr Links kLinks[kFm4Algorithms] = {
    {1, 0, 0, 1, 0, 1},   // 4>3>2>1
    {1, 0, 0, 1, 1, 0},   // 3+4>2>1
    {1, 0, 1, 1, 0, 0},   // 3>2+4>1
    {1, 1, 0, 0, 0, 1},   // 4>3+2>1
    {1, 0, 0, 0, 0, 1},   // 4>3, 2>1
    {0, 0, 1, 0, 1, 1},   // 4>1,2,3
    {0, 0, 0, 0, 0, 1},   // 4>3, 1, 2
    {0, 0, 0, 0, 0, 0},   // 1+2+3+4
};

// Carson's (I + 1) for a link of index `turns`, the +1 fading in from I = 0.
inline float carson(float turns) {
    const float rad = 6.2831853f * turns;
    return rad + (rad < 1.0f ? rad : 1.0f);
}

// The highest frequency (cycles a sample) a carrier of algorithm `a` reaches at peak `peak`.
float fm4_band(int a, const float dt[4], float b4, float peak, float tilt) {
    const Links &l = kLinks[a];
    const float q2 = carson(peak), q34 = carson(peak * tilt);
    const float b3 = dt[2] + (l.m34 ? q34 * b4 : 0.0f);
    const float b2 = dt[1] + (l.m23 ? q34 * b3 : 0.0f) + (l.m24 ? q34 * b4 : 0.0f);
    const float b1 = dt[0] + (l.m12 ? q2 * b2 : 0.0f) + (l.m13 ? q34 * b3 : 0.0f) + (l.m14 ? q34 * b4 : 0.0f);
    float top = b1;
    const uint8_t c = kCarrierMask[a];
    if ((c & 2) && b2 > top) top = b2;
    if ((c & 4) && b3 > top) top = b3;
    if ((c & 8) && b4 > top) top = b4;
    return top;
}

}  // namespace

float fm4_index_cap(int a, const float dt[4], float tilt, float feedback, float limit) {
    a = a < 0 ? 0 : (a >= kFm4Algorithms ? kFm4Algorithms - 1 : a);
    const Links &l = kLinks[a];
    // Operator 4's own band with its feedback, which is self-modulation.
    const float b4 = dt[3] * (1.0f + carson(feedback));
    // A modulator past Nyquist cannot be played at all (its increment is clamped, so it would
    // sound at the wrong frequency): no index.
    const bool deep34 = tilt > 0.0f;
    if ((l.m12 && dt[1] >= 0.45f) || (deep34 && (l.m13 | l.m23) && dt[2] >= 0.45f) ||
        (deep34 && (l.m14 | l.m24 | l.m34) && dt[3] >= 0.45f))
        return 0.0f;
    if (fm4_band(a, dt, b4, kFm4IndexMax, tilt) <= limit) return kFm4IndexMax;
    if (fm4_band(a, dt, b4, 0.0f, tilt) >= limit) return 0.0f;
    float lo = 0.0f, hi = kFm4IndexMax;
    for (int i = 0; i < 16; i++) {
        const float mid = 0.5f * (lo + hi);
        if (fm4_band(a, dt, b4, mid, tilt) <= limit) lo = mid;
        else hi = mid;
    }
    return lo;
}

int fm4_carriers(int a) {
    const uint8_t m = kCarrierMask[a < 0 ? 0 : (a >= kFm4Algorithms ? kFm4Algorithms - 1 : a)];
    return (m & 1) + ((m >> 1) & 1) + ((m >> 2) & 1) + ((m >> 3) & 1);
}

bool fm4_is_carrier(int a, int op) {
    if (a < 0 || a >= kFm4Algorithms || op < 0 || op > 3) return false;
    return ((kCarrierMask[a] >> op) & 1u) != 0;
}

Fm4Settings Fm4Settings::make(const TrackParams &p, float rate) {
    Fm4Settings s;
    s.inv_rate = reciprocal(rate);
    s.algorithm = fm4_algorithm(p.get(kFm4Alg));
    const float det = fm4_detune_cents(p.get(kFm4Detune)) * 0.01f;   // semitones
    s.ratio[0] = 1.0f;
    s.ratio[1] = kFm4RatioTable[fm4_ratio_index(p.get(kFm4RatioA))] * (det > 0.0f ? semitones(det) : 1.0f);
    s.ratio[2] = kFm4RatioTable[fm4_ratio_index(p.get(kFm4RatioB))] * (det > 0.0f ? semitones(-det) : 1.0f);
    s.ratio[3] = kFm4RatioTable[fm4_ratio_index(p.get(kFm4RatioC))] * (det > 0.0f ? semitones(0.5f * det) : 1.0f);
    s.index = fm4_index_turns(p.get(kFm4Index));
    s.tilt = p.get(kFm4Tilt) * (2.0f / 128.0f);
    s.keytrack = p.unit(kFm4KeyTrack);
    s.feedback = fm4_feedback_turns(p.get(kFm4Feedback));
    s.vel_index = p.unit(kFm4VelIndex);
    const float level = p.unit(kFm4Level);
    s.out_gain = kHeadroom * level * level * kCarrierMix[fm4_carriers(s.algorithm)];
    s.sustain = p.unit(kFm4Sustain);
    const float release = fm4_release_seconds(p.get(kFm4Release));
    s.amp_shape = EnvelopeShape::make(fm4_attack_seconds(p.get(kFm4Attack)), fm4_decay_seconds(p.get(kFm4Decay)),
                                      s.sustain, release, rate);
    s.mod_shape = EnvelopeShape::make(fm4_mod_attack_seconds(p.get(kFm4ModAttack)),
                                      fm4_mod_decay_seconds(p.get(kFm4ModDecay)), p.unit(kFm4ModSustain), release,
                                      rate * (1.0f / float(Fm4Voice::kControl)));
    return s;
}

// --- the voice --------------------------------------------------------------------------------

void Fm4Voice::reset() {
    amp_.kill();
    mod_.kill();
    for (int k = 0; k < 4; k++) {
        phase_[k] = 0.0f;
        index_now_[k] = 0.0f;
    }
    fb_[0] = fb_[1] = 0.0f;
    choking_ = false;
    choke_gain_ = 1.0f;
    started_ = false;
}

void Fm4Voice::start(const Fm4Settings &s, float note, float velocity, bool accent) {
    (void)s;
    // A voice taken while sounding keeps its phases and goes on from its envelopes' levels: a
    // reset under a sounding note is a step in the output.
    if (!sounding() || choking_) {
        for (int k = 0; k < 4; k++) {
            phase_[k] = 0.0f;
            index_now_[k] = 0.0f;
        }
        fb_[0] = fb_[1] = 0.0f;
        if (choking_) amp_.kill();
        mod_.kill();
        started_ = true;   // the first slice sets the index where it is, with no ramp from 0
    }
    choking_ = false;
    choke_gain_ = 1.0f;
    note_ = note;
    velocity_ = velocity;
    gain_ = (0.3f + 0.7f * velocity * velocity) * (accent ? 1.3f : 1.0f);
    index_scale_ = accent ? 1.3f : 1.0f;
    amp_.gate_on();
    mod_.gate_on();
}

void Fm4Voice::render_add(const Fm4Settings &s, float *out, int n) {
    if (!sounding() || n <= 0) return;
    // Pitch: once a slice, the LFO and VariSpeed included.
    const float hz = 440.0f * semitones(note_ + s.pitch_mod - 69.0f);
    const float base = hz * s.inv_rate;
    float dt[4];
    for (int k = 0; k < 4; k++) {
        float d = base * s.ratio[k];
        dt[k] = d > 0.49f ? 0.49f : d;
    }
    // The index envelope, one step a slice; each modulator ramps to its new depth.
    const float env = mod_.step(s.mod_shape);
    const float vel = (1.0f - s.vel_index) + s.vel_index * velocity_;
    float peak = s.index * vel * index_scale_ * env;
    // KTR: the index falls with the key above middle C, so high notes do not turn to glass.
    if (s.keytrack > 0.0f) {
        const float oct = (note_ - 60.0f) * (1.0f / 12.0f);
        peak *= exp2(-s.keytrack * (oct < 0.0f ? 0.0f : (oct > 6.0f ? 6.0f : oct)));
    }
    // One cap for the whole chain (fm4_index_cap): every link scales together, so the algorithm
    // keeps its balance and only its brightness falls. Recomputed when the note or a knob moves.
    const float key[7] = {base, s.ratio[1], s.ratio[2], s.ratio[3], s.tilt, s.feedback, float(s.algorithm)};
    bool same = true;
    for (int k = 0; k < 7; k++) same = same && key[k] == cap_key_[k];
    if (!same) {
        for (int k = 0; k < 7; k++) cap_key_[k] = key[k];
        cap_ = fm4_index_cap(s.algorithm, dt, s.tilt, s.feedback, kFm4BandLimit);
    }
    peak = peak > cap_ ? cap_ : peak;
    float dix[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    const float inv_n = reciprocal(float(n));
    for (int k = 1; k < 4; k++) {
        const float target = k == 1 ? peak : peak * s.tilt;
        if (!started_) index_now_[k] = target;
        dix[k] = (target - index_now_[k]) * inv_n;
    }
    started_ = false;
    // Feedback is held to the same ceiling's quarter on operator 4: above it, noise.
    float fbk = s.feedback;
    const float fb_ceiling = 0.25f * fm4_index_ceiling(dt[3]);
    fbk = fbk > fb_ceiling ? fb_ceiling : fbk;

    amp_.render(amp_buf_, n, s.amp_shape);
    if (choking_) {
        const float step = s.inv_rate * (1.0f / kChokeSeconds);
        for (int i = 0; i < n; i++) {
            choke_gain_ = choke_gain_ > step ? choke_gain_ - step : 0.0f;
            amp_buf_[i] *= choke_gain_;
        }
    }
    kRun[s.algorithm](out, amp_buf_, n, s.out_gain * gain_, phase_, dt, index_now_, dix, fb_, fbk);
    if (choking_ && choke_gain_ <= 0.0f) kill();
}

// --- the machine ------------------------------------------------------------------------------

void Fm4::init(float sample_rate) {
    rate_ = sample_rate > 1.0f ? sample_rate : 44100.0f;
    for (int i = 0; i < kVoices; i++) voice_at(i).reset();
    reset_slots();
    TrackParams defaults{};
    for (int i = 0; i < kTrackParams; i++) defaults.set(i, 64);
    defaults.set(kFm4Sustain, 0);
    prepare(defaults);
}

void Fm4::prepare(const TrackParams &params) {
    settings_ = Fm4Settings::make(params, rate_);
    settings_.pitch_mod = pitch_mod_;
}

void Fm4::begin(Fm4Voice &v, const Trig &t, int slot) {
    const float note = float(t.note) + slot_shift(slot);
    v.start(settings_, note, float(t.velocity) * (1.0f / 127.0f), t.accent);
}

bool Fm4::envelope_now(uint8_t &stage, float &level) const {
    int pick = -1;
    float best = 0.0f;
    for (int i = 0; i < kVoices; i++) {
        const Fm4Voice &v = voice(i);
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

const char *Fm4::param_name(int index) const {
    static const char *const names[kParams] = {
        "ALG", "RTA", "RTB", "IDX",   // SRC: the operators
        "---", "---", "---", "---",   // FLTR: the insert chain's
        "DEC", "MDC", "FBK", "LVL",   // AMP: the envelopes, feedback and level
        "---", "---", "---", "---",   // FX: the insert chain's
    };
    return index >= 0 && index < kParams ? names[index] : "---";
}

}  // namespace kern::mach
