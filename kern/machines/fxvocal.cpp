// FX12's vocal effects (docs/concept/34-sounds-effects.md): DOUBLER, TUNE, HARMONY. KERN's own code on
// enaga's math. The Force has Vocal Tuner, AIR Doubler and AIR Harmonizer [V:S30]; KERN builds them
// from a pitch tracker and a delay-line pitch shifter, with nothing of Akai's.
//
//   DOUBLER  DELAY DETUNE SMEAR WIDTH TONE      two short drifting copies, one a side
//   TUNE     KEY SCALE SPEED AMOUNT             pitch correction to a key (processor)
//   HARMONY  KEY SCALE V1 V2 WIDTH GLIDE        two voices at scale intervals above (or below) the input
//
// TUNE and HARMONY listen to one voice: they find its pitch (PitchTracker: a normalised
// autocorrelation of the signal at a quarter of the rate, every 512 input samples, over 70 Hz to
// 1.1 kHz), and move it with a shifter (Shifter: two heads falling behind the input, crossfaded, whose
// window is an even number of the voice's periods while it is voiced, so the two heads add in phase).
// Both are for one note at a time: a chord, or a mix, gives them nothing to hold. KEY PROJ follows the
// project's key (FxEngine::key), set from the Mixer once a block.
//
// Real time: lines from the heap in init(); the tracker's arrays are members.
#include <new>
#include <cmath>
#include <cstring>

#include "../core/scales.hpp"
#include "fxdsp.hpp"

namespace kern::mach {

namespace ed = enaga::dsp;
using namespace fxdsp;

namespace {

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float param(FxType t, const uint8_t *b, int i, float beat_s) {
    return fx_param_value(fx_desc(t).field[i], b[i], beat_s);
}
float pole_for(float hz, float rate) { return ed::exp2(-9.0647f * hz / rate); }
bool ok(float x) { return x - x == 0.0f; }
int floor_div(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

// The key a slot works in: its own KEY and SCALE bytes, or the project's while KEY is PROJ.
struct KeySel {
    int root = 0, scale = 0;
    void resolve(const uint8_t *key, int key_param, int scale_param) {
        if (key_param >= 12 && key != nullptr) {
            root = key[0] % 12;
            scale = key[1] < kScaleCount ? key[1] : 0;
        } else {
            root = key_param >= 12 ? 0 : key_param;
            scale = scale_param < 0 ? 0 : (scale_param >= kScaleCount ? kScaleCount - 1 : scale_param);
        }
    }
};

// The scale note nearest `note` (a fractional MIDI number): its MIDI number, its step index and octave.
struct Near {
    int note = 60, index = 0, octave = 0;
};
Near nearest_in_key(int root, int scale, float note) {
    const Scale &s = scale_of(scale);
    const int base = int(std::floor(note));
    Near best;
    float best_d = 1e9f;
    for (int oc = floor_div(base - root, 12) - 1; oc <= floor_div(base - root, 12) + 1; oc++) {
        for (int i = 0; i < s.n; i++) {
            const int m = root + 12 * oc + s.steps[i];
            const float d = std::fabs(float(m) - note);
            if (d < best_d) {
                best_d = d;
                best = {m, i, oc};
            }
        }
    }
    return best;
}
// The semitones from a scale note to the one `degrees` steps of the scale away.
int scale_shift(int root, int scale, const Near &from, int degrees) {
    const Scale &s = scale_of(scale);
    const int D = from.octave * s.n + from.index + degrees;
    const int oc = floor_div(D, s.n);
    const int i = D - oc * s.n;
    return (root + 12 * oc + s.steps[i]) - from.note;
}

// --- the pitch tracker ----------------------------------------------------------------------------
class PitchTracker {
public:
    static constexpr int kDec = 4, kWin = 384, kMinLag = 10, kMaxLag = 160, kHop = 128;
    static constexpr int kPhaseStep = int(KERN_BLOCK_FRAMES) / kDec;   // a block, in decimated samples
    static constexpr int kSpan = kWin + kMaxLag + 2;
    void reset() {
        std::memset(buf_, 0, sizeof buf_);
        w_ = 0;
        acc_ = 0.0f;
        accn_ = 0;
        since_ = phase_;
        voiced_ = false;
        fresh_ = false;
        quiet_hops_ = 99;
        note_ = 60.0f;
        period_ = 0.0f;
        for (float &h : hist_) h = 60.0f;
    }
    void push(float x) {
        acc_ += x;
        if (++accn_ < kDec) return;
        buf_[w_ & (kBuf - 1)] = acc_ * (1.0f / float(kDec));
        w_++;
        acc_ = 0.0f;
        accn_ = 0;
        if (++since_ >= kHop) {
            since_ = 0;
            analyse();
        }
    }
    bool voiced() const { return voiced_; }
    // A new reading since the last call.
    bool take_fresh() {
        const bool f = fresh_;
        fresh_ = false;
        return f;
    }
    float note() const { return note_; }               // MIDI, fractional
    float period() const { return period_; }           // input samples
    float quiet_seconds(float rate) const { return float(quiet_hops_) * float(kHop * kDec) / rate; }
    bool finite() const { return ok(acc_) && ok(note_) && ok(period_); }
    void set_rate(float rate) { rate_ = rate; }
    // Where in its hop of kHop decimated samples this tracker starts, a multiple of a block (16), taken
    // from a count of the trackers made: the analyses of the eight trackers of a pool fall in eight
    // different blocks of a hop instead of all in one (a spike of 8 x 58k multiply-adds).
    void stagger() {
        static int made = 0;
        phase_ = ((made++) % (kHop / kPhaseStep)) * kPhaseStep;
        since_ = phase_;
    }
    int phase() const { return phase_; }

private:
    static constexpr int kBuf = 1024;
    void analyse() {
        if (w_ < uint32_t(kSpan)) return;
        float x[kSpan], cum[kSpan + 1];
        const uint32_t start = w_ - uint32_t(kSpan);
        cum[0] = 0.0f;
        for (int i = 0; i < kSpan; i++) {
            x[i] = buf_[(start + uint32_t(i)) & (kBuf - 1)];
            cum[i + 1] = cum[i] + x[i] * x[i];
        }
        if (cum[kSpan] < 1e-5f * float(kSpan)) {   // under about -50 dBFS RMS: nothing to follow
            voiced_ = false;
            quiet_hops_++;
            fresh_ = true;
            return;
        }
        float nsdf[kMaxLag + 2];
        for (int tau = kMinLag - 1; tau <= kMaxLag + 1; tau++) {
            float acf = 0.0f;
            for (int i = 0; i < kWin; i++) acf += x[i] * x[i + tau];
            const float m = (cum[kWin] - cum[0]) + (cum[kWin + tau] - cum[tau]);
            nsdf[tau] = m > 1e-12f ? 2.0f * acf / m : 0.0f;
        }
        // McLeod's key maxima: the highest point of each positive lobe after the first dip; the first
        // that is within 0.9 of the largest is the period.
        int tau = kMinLag;
        while (tau < kMaxLag && nsdf[tau] > 0.0f) tau++;   // out of the first lobe
        int peaks[16], npeaks = 0;
        float biggest = 0.0f;
        while (tau < kMaxLag && npeaks < 16) {
            while (tau < kMaxLag && nsdf[tau] <= 0.0f) tau++;
            int at = tau;
            while (tau < kMaxLag && nsdf[tau] > 0.0f) {
                if (nsdf[tau] > nsdf[at]) at = tau;
                tau++;
            }
            if (at > kMinLag && at < kMaxLag && nsdf[at] > nsdf[at - 1] && nsdf[at] >= nsdf[at + 1]) {
                peaks[npeaks++] = at;
                if (nsdf[at] > biggest) biggest = nsdf[at];
            }
        }
        int pick = -1;
        for (int k = 0; k < npeaks; k++) {
            if (nsdf[peaks[k]] >= 0.9f * biggest) {
                pick = peaks[k];
                break;
            }
        }
        fresh_ = true;
        if (pick < 0 || biggest < 0.7f) {
            voiced_ = false;
            quiet_hops_++;
            return;
        }
        // A parabola through the three points around the peak.
        const float a = nsdf[pick - 1], b = nsdf[pick], c = nsdf[pick + 1];
        const float den = a - 2.0f * b + c;
        const float shift = den < -1e-9f ? clampf(0.5f * (a - c) / den, -0.5f, 0.5f) : 0.0f;
        const float lag = (float(pick) + shift) * float(kDec);   // input samples
        const float hz = rate_ / lag;
        float n = 69.0f + 12.0f * ed::log2(hz * (1.0f / 440.0f));
        // A median of the last three keeps one bad octave out.
        hist_[0] = hist_[1];
        hist_[1] = hist_[2];
        hist_[2] = n;
        const float lo = std::fmin(hist_[0], hist_[1]), hi = std::fmax(hist_[0], hist_[1]);
        note_ = hist_[2] < lo ? lo : (hist_[2] > hi ? hi : hist_[2]);
        period_ = lag;
        voiced_ = true;
        quiet_hops_ = 0;
    }

    float buf_[kBuf] = {};
    uint32_t w_ = 0;
    float acc_ = 0.0f, rate_ = 44100.0f;
    int accn_ = 0, since_ = 0, phase_ = 0, quiet_hops_ = 99;
    bool voiced_ = false, fresh_ = false;
    float note_ = 60.0f, period_ = 0.0f, hist_[3] = {60.0f, 60.0f, 60.0f};
};

// --- the shifter ------------------------------------------------------------------------------------
//
// Two heads read the input ring at a delay each; every sample both delays move by (1 - ratio), so the
// signal is replayed at `ratio` of its speed. A head's weight is a raised cosine of where it is in its
// window (0 at either end, 1 in the middle), the other's is half a window further on, so the two weights
// add to 1. A head that reaches an end jumps to the other side while its weight is 0, and there it takes
// the window the tracker says is right now, and the place exactly half that window from the other head:
// while the window is an even number of the voice's periods, that puts the two heads in phase.
class Shifter {
public:
    static constexpr uint32_t kLine = 4096;
    void attach(Arena &a) { line_.attach(a, kLine - 8); }
    void reset() {
        win_[0] = win_[1] = 1400.0f;
        d_[0] = 0.0f;
        d_[1] = 700.0f;
    }
    // One sample in, one out; `ratio` the pitch factor, `window` the next window length in samples.
    float tick(float x, float ratio, float window) {
        const float step = 1.0f - ratio;
        float y = 0.0f, wsum = 0.0f;
        for (int h = 0; h < 2; h++) {
            d_[h] += step;
            if (step < 0.0f && d_[h] < 0.0f) jump(h, window, +0.5f);
            else if (step > 0.0f && d_[h] > win_[h]) jump(h, window, -0.5f);
        }
        for (int h = 0; h < 2; h++) {
            const float w = 0.5f - 0.5f * ed::cos_turns(d_[h] / win_[h]);
            y += w * line_.hermite(2.0f + d_[h]);
            wsum += w;
        }
        line_.push(x);
        return y * ed::reciprocal(wsum < 0.25f ? 0.25f : wsum);
    }
    bool finite() const { return ok(d_[0]) && ok(d_[1]); }

private:
    void jump(int h, float window, float side) {
        win_[h] = window;
        d_[h] = clampf(d_[1 - h] + side * window, 0.0f, window);
    }
    Line line_;
    float win_[2] = {1400.0f, 1400.0f}, d_[2] = {0.0f, 700.0f};
};

// A window of an even number of periods near 1400 samples while a voice is followed.
float window_for(const PitchTracker &t, float rate) {
    const float base = 0.032f * rate;
    if (!t.voiced() || t.period() < 20.0f) return base;
    // The heads are half a window apart, so the half must be whole periods too: they add in phase, and
    // a window of an odd number of periods would put them in anti-phase at the crossover.
    const float p = t.period();
    float half = std::floor(0.5f * base / p + 0.5f);
    if (half < 1.0f) half = 1.0f;
    const float w = 2.0f * half * p;
    return w > 3000.0f ? 3000.0f : w;
}

// --- DOUBLER ----------------------------------------------------------------------------------------
class DoublerFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        if (!arena_.reserve(2 * Line::floats_for(4096))) return false;
        for (Line &l : line_) l.attach(arena_, 4096);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::doubler;
        base_ = param(t, b, 0, beat_s) * rate_;
        depth_ = clampf(param(t, b, 1, beat_s), 0.0f, 1.0f) * 0.0028f * rate_;
        const float smear = clampf(param(t, b, 2, beat_s), 0.0f, 1.0f);
        speed_ = 0.6f + 0.8f * smear;
        width_ = clampf(param(t, b, 3, beat_s), 0.0f, 1.5f);
        const float hz = clampf(param(t, b, 4, beat_s), 1000.0f, 0.45f * rate_);
        lp_[0].pole = lp_[1].pole = pole_for(hz, rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *in[2] = {in_l, in_r};
        const float top = float(line_[0].mask) - 6.0f;
        for (int i = 0; i < n; i++) {
            static constexpr float kHz[3] = {0.37f, 0.91f, 1.63f};
            static constexpr float kAmp[3] = {0.55f, 0.32f, 0.13f};
            float wet[2];
            for (int c = 0; c < 2; c++) {
                float m = 0.0f;
                for (int j = 0; j < 3; j++) m += kAmp[j] * ed::sin_turns(ph_[c][j]);
                const float d = clampf((c == 0 ? 0.92f : 1.08f) * base_ + depth_ * m, 2.0f, top);
                wet[c] = line_[c].hermite(d);
                line_[c].push(in[c][i]);
                for (int j = 0; j < 3; j++) {
                    ph_[c][j] += kHz[j] * speed_ / rate_;
                    if (ph_[c][j] >= 1.0f) ph_[c][j] -= 1.0f;
                }
                wet[c] = lp_[c].z += (1.0f - lp_[c].pole) * (wet[c] - lp_[c].z);
            }
            const float mid = 0.5f * (wet[0] + wet[1]), side = 0.5f * (wet[0] - wet[1]) * width_;
            out_l[i] += level * (mid + side);
            out_r[i] += level * (mid - side);
        }
    }
    int tail_blocks() const override { return int((base_ + depth_) / float(KERN_BLOCK_FRAMES)) + 2; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        lp_[0].z = lp_[1].z = 0.0f;
        static constexpr float kStart[2][3] = {{0.0f, 0.31f, 0.67f}, {0.5f, 0.82f, 0.19f}};
        std::memcpy(ph_, kStart, sizeof ph_);
    }
    bool finite() const override { return arena_.finite() && ok(lp_[0].z) && ok(lp_[1].z); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    struct Lp {
        float pole = 0.0f, z = 0.0f;
    };
    Arena arena_;
    Line line_[2];
    Lp lp_[2];
    float ph_[2][3] = {};
    float rate_ = 44100.0f, base_ = 1760.0f, depth_ = 60.0f, speed_ = 1.0f, width_ = 1.0f;
};

// --- TUNE -------------------------------------------------------------------------------------------
class TuneFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        if (!arena_.reserve(2 * Line::floats_for(Shifter::kLine))) return false;
        for (Shifter &s : sh_) s.attach(arena_);
        trk_.set_rate(rate);
        trk_.stagger();
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::tune;
        key_param_ = int(param(t, b, 0, beat_s));
        scale_param_ = int(param(t, b, 1, beat_s));
        const float tc = clampf(param(t, b, 2, beat_s), 0.001f, 0.4f);
        k_ = 1.0f - ed::exp2(-1.4427f / (tc * rate_));
        amount_ = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        KeySel ks;
        ks.resolve(key, key_param_, scale_param_);
        for (int i = 0; i < n; i++) trk_.push(0.5f * (in_l[i] + in_r[i]));
        if (trk_.take_fresh()) {
            if (trk_.voiced()) {
                const float f = trk_.note();
                Near q = nearest_in_key(ks.root, ks.scale, f);
                // Hysteresis: stay on the held note until another is clearly nearer.
                if (held_ >= 0 && std::fabs(float(held_) - f) < std::fabs(float(q.note) - f) + 0.2f &&
                    std::fabs(float(held_) - f) < 1.5f)
                    q.note = held_;
                held_ = q.note;
                target_ = clampf(amount_ * (float(q.note) - f), -2.0f, 2.0f);
            } else if (trk_.quiet_seconds(rate_) > 0.12f) {
                target_ = 0.0f;
                held_ = -1;
            }
        }
        const float w = window_for(trk_, rate_);
        for (int i = 0; i < n; i++) {
            corr_ += k_ * (target_ - corr_);
            const float ratio = ed::exp2(corr_ * (1.0f / 12.0f));
            for (int c = 0; c < 2; c++) out[c][i] += level * sh_[c].tick(in[c][i], ratio, w);
        }
    }
    int tail_blocks() const override { return int(Shifter::kLine) / int(KERN_BLOCK_FRAMES) + 2; }
    int phase() const { return trk_.phase(); }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        trk_.reset();
        for (Shifter &s : sh_) s.reset();
        corr_ = target_ = 0.0f;
        held_ = -1;
    }
    bool finite() const override { return arena_.finite() && trk_.finite() && ok(corr_) && sh_[0].finite() && sh_[1].finite(); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    Arena arena_;
    Shifter sh_[2];
    PitchTracker trk_;
    float rate_ = 44100.0f, k_ = 0.01f, amount_ = 1.0f, corr_ = 0.0f, target_ = 0.0f;
    int key_param_ = 12, scale_param_ = 0, held_ = -1;
};

// --- HARMONY ----------------------------------------------------------------------------------------
class HarmonyFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        if (!arena_.reserve(2 * Line::floats_for(Shifter::kLine))) return false;
        for (Shifter &s : sh_) s.attach(arena_);
        trk_.set_rate(rate);
        trk_.stagger();
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::harmony;
        key_param_ = int(param(t, b, 0, beat_s));
        scale_param_ = int(param(t, b, 1, beat_s));
        iv_[0] = int(param(t, b, 2, beat_s));
        iv_[1] = int(param(t, b, 3, beat_s));
        const float wd = clampf(param(t, b, 4, beat_s), 0.0f, 1.5f);
        const float wide = wd > 1.0f ? 1.0f : wd;
        gl_[0] = 0.5f + 0.5f * wide;
        gr_[0] = 1.0f - gl_[0];
        gl_[1] = gr_[0];
        gr_[1] = gl_[0];
        const float tc = clampf(param(t, b, 5, beat_s), 0.001f, 0.4f);
        k_ = 1.0f - ed::exp2(-1.4427f / (tc * rate_));
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        KeySel ks;
        ks.resolve(key, key_param_, scale_param_);
        for (int i = 0; i < n; i++) trk_.push(0.5f * (in_l[i] + in_r[i]));
        if (trk_.take_fresh() && trk_.voiced()) {
            const Near q = nearest_in_key(ks.root, ks.scale, trk_.note());
            for (int v = 0; v < 2; v++) target_[v] = float(iv_[v] == 0 ? 0 : scale_shift(ks.root, ks.scale, q, iv_[v]));
        }
        const float w = window_for(trk_, rate_);
        for (int i = 0; i < n; i++) {
            const float x = 0.5f * (in_l[i] + in_r[i]);
            for (int v = 0; v < 2; v++) {
                semis_[v] += k_ * (target_[v] - semis_[v]);
                const float y = iv_[v] == 0 ? 0.0f : sh_[v].tick(x, ed::exp2(semis_[v] * (1.0f / 12.0f)), w);
                out_l[i] += level * gl_[v] * y;
                out_r[i] += level * gr_[v] * y;
            }
        }
    }
    int tail_blocks() const override { return int(Shifter::kLine) / int(KERN_BLOCK_FRAMES) + 2; }
    int phase() const { return trk_.phase(); }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        trk_.reset();
        for (Shifter &s : sh_) s.reset();
        semis_[0] = semis_[1] = target_[0] = target_[1] = 0.0f;
    }
    bool finite() const override { return arena_.finite() && trk_.finite() && ok(semis_[0]) && ok(semis_[1]); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    Arena arena_;
    Shifter sh_[2];
    PitchTracker trk_;
    float rate_ = 44100.0f, k_ = 0.01f;
    int key_param_ = 12, scale_param_ = 0, iv_[2] = {2, 4};
    float gl_[2] = {1.0f, 0.0f}, gr_[2] = {0.0f, 1.0f};
    float semis_[2] = {}, target_[2] = {};
};

}  // namespace

int vocal_tracker_phase(const FxEngine *e) {
    if (e == nullptr) return -1;
    if (e->type == FxType::tune) return static_cast<const TuneFx *>(e)->phase();
    if (e->type == FxType::harmony) return static_cast<const HarmonyFx *>(e)->phase();
    return -1;
}

FxEngine *make_vocal_fx(FxType type) {
    switch (type) {
        case FxType::doubler: return new (std::nothrow) DoublerFx;
        case FxType::tune:    return new (std::nothrow) TuneFx;
        case FxType::harmony: return new (std::nothrow) HarmonyFx;
        default:              return new (std::nothrow) DoublerFx;   // not reached: FxPool asks for these only
    }
}

}  // namespace kern::mach
