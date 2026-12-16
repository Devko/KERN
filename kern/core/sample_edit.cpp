// KERN: sample editing (core/sample_edit.hpp).
#include "sample_edit.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "params.hpp"
#include "sample_zones.hpp"

namespace kern {

SampleTrimStatus sample_trim_status(MachineId machine, int zones, float mode, bool loaded) {
    if (machine != MachineId::Sampler) return kSampleTrimMachine;
    if (zones > 1) return kSampleTrimZones;
    if (zones == 0 || !loaded) return kSampleTrimNoSample;
    const ParamDef& def = param_def(machine, kSampleTrimModeParam);
    return param_byte(def, mode) * 3 / 128 == 1 ? kSampleTrimSlice : kSampleTrimReady;
}

namespace {

constexpr float kPi = 3.14159265f;

const char* const kOpNames[kSampleEditOps] = {"TRIM", "NORMALISE", "REVERSE", "FADE IN", "FADE OUT", "CHOP", "FIND BPM"};
const char* const kChopNames[kChopModes] = {"TRANSIENT", "THRESHOLD", "BEATS", "EQUAL"};
const char* const kSensNames[kChopSensSteps] = {"LOW", "LOW-MED", "MEDIUM", "MED-HIGH", "HIGH"};

// The mono high-passed energy of one hop in dB, as sample_onsets measures it.
struct HopMeter {
    int channels;
    float prev = 0.0f;
    explicit HopMeter(int ch) : channels(ch) {}
    float db(const float* d, uint32_t from, int hop) {
        double e = 0.0;
        for (int i = 0; i < hop; i++) {
            const size_t k = (size_t(from) + size_t(i)) * size_t(channels);
            float x = d[k];
            if (channels == 2) x = 0.5f * (x + d[k + 1]);
            const float diff = x - prev;
            prev = x;
            e += double(diff) * double(diff) + 0.05 * double(x) * double(x);
        }
        return 10.0f * std::log10(float(e / hop) + 1e-12f);
    }
};

void sort_unique(uint32_t* v, int& n) {
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && v[j - 1] > v[j]; j--) {
            const uint32_t t = v[j];
            v[j] = v[j - 1];
            v[j - 1] = t;
        }
    int k = 0;
    for (int i = 0; i < n; i++)
        if (k == 0 || v[i] != v[k - 1]) v[k++] = v[i];
    n = k;
}

}  // namespace

const char* sample_edit_op_name(SampleEditOp op) {
    const int i = int(op);
    return i >= 0 && i < kSampleEditOps ? kOpNames[i] : "";
}

const char* sample_chop_mode_name(ChopMode m) {
    const int i = int(m);
    return i >= 0 && i < kChopModes ? kChopNames[i] : "";
}

int sample_edit_amount_steps(SampleEditOp op, ChopMode chop) {
    switch (op) {
        case SampleEditOp::Normalise: return kNormSteps;
        case SampleEditOp::FadeIn:
        case SampleEditOp::FadeOut: return kFadeSteps;
        case SampleEditOp::Chop:
            switch (chop) {
                case ChopMode::Transient: return kChopSensSteps;
                case ChopMode::Threshold: return kChopThreshSteps;
                case ChopMode::Beats: return kChopBeatSteps;
                case ChopMode::Equal: return kChopEqualSteps;
            }
            return 0;
        default: return 0;
    }
}

int sample_edit_amount_default(SampleEditOp op, ChopMode chop) {
    switch (op) {
        case SampleEditOp::Normalise: return kNormDefault;
        case SampleEditOp::FadeIn:
        case SampleEditOp::FadeOut: return 2;   // 10 ms
        case SampleEditOp::Chop:
            switch (chop) {
                case ChopMode::Transient: return 2;
                case ChopMode::Threshold: return 3;   // 24 dB under the peak
                case ChopMode::Beats: return 3;       // 1/8
                case ChopMode::Equal: return 4;       // 16
            }
            return 0;
        default: return 0;
    }
}

void sample_edit_amount_text(SampleEditOp op, ChopMode chop, int step, char* out, int n) {
    if (n <= 0) return;
    out[0] = 0;
    const int steps = sample_edit_amount_steps(op, chop);
    if (steps == 0) {
        std::snprintf(out, size_t(n), "-");
        return;
    }
    step = step < 0 ? 0 : (step >= steps ? steps - 1 : step);
    switch (op) {
        case SampleEditOp::Normalise:
            if (kNormDb[step] == 0.0f) std::snprintf(out, size_t(n), "0dB");
            else std::snprintf(out, size_t(n), "%.1fdB", double(kNormDb[step]));
            return;
        case SampleEditOp::FadeIn:
        case SampleEditOp::FadeOut:
            if (kFadeMs[step] >= 1000.0f) std::snprintf(out, size_t(n), "%.0fs", double(kFadeMs[step] / 1000.0f));
            else std::snprintf(out, size_t(n), "%.0fms", double(kFadeMs[step]));
            return;
        case SampleEditOp::Chop:
            switch (chop) {
                case ChopMode::Transient: std::snprintf(out, size_t(n), "%s", kSensNames[step]); return;
                case ChopMode::Threshold: std::snprintf(out, size_t(n), "-%ddB", 6 * (step + 1)); return;
                case ChopMode::Beats:
                    if (kChopBeatDiv[step] == 1) std::snprintf(out, size_t(n), "1 BAR");
                    else std::snprintf(out, size_t(n), "1/%d", kChopBeatDiv[step]);
                    return;
                case ChopMode::Equal: std::snprintf(out, size_t(n), "%d", kChopEqual[step]); return;
            }
            return;
        default: return;
    }
}

float sample_peak(const float* d, uint32_t start, uint32_t end, int channels) {
    float pk = 0.0f;
    for (size_t i = size_t(start) * size_t(channels); i < size_t(end) * size_t(channels); i++) {
        const float a = std::fabs(d[i]);
        if (a > pk) pk = a;
    }
    return pk;
}

uint32_t sample_edit_render(const SampleData& s, const SampleEditSpec& spec, float* out) {
    if (s.data == nullptr || out == nullptr || s.frames == 0) return 0;
    const int ch = s.channels;
    uint32_t a = spec.start, b = spec.end == 0 ? s.frames : spec.end;
    if (b > s.frames) b = s.frames;
    if (a >= b) return 0;
    const uint32_t len = b - a;
    const float* src = s.data + size_t(a) * size_t(ch);
    const size_t total = size_t(len) * size_t(ch);
    switch (spec.op) {
        case SampleEditOp::Reverse:
            for (uint32_t i = 0; i < len; i++)
                for (int c = 0; c < ch; c++) out[size_t(len - 1 - i) * size_t(ch) + size_t(c)] = src[size_t(i) * size_t(ch) + size_t(c)];
            break;
        case SampleEditOp::Normalise: {
            const float pk = sample_peak(s.data, a, b, ch);
            const int st = spec.amount < 0 ? 0 : (spec.amount >= kNormSteps ? kNormSteps - 1 : spec.amount);
            const float g = pk > 1e-6f ? std::pow(10.0f, kNormDb[st] / 20.0f) / pk : 1.0f;
            for (size_t i = 0; i < total; i++) out[i] = src[i] * g;
            break;
        }
        case SampleEditOp::FadeIn:
        case SampleEditOp::FadeOut: {
            std::memcpy(out, src, total * sizeof(float));
            const int st = spec.amount < 0 ? 0 : (spec.amount >= kFadeSteps ? kFadeSteps - 1 : spec.amount);
            uint32_t n = uint32_t(kFadeMs[st] * 0.001f * float(s.rate));
            if (n < 1) n = 1;
            if (n > len) n = len;
            for (uint32_t k = 0; k < n; k++) {
                const float g = 0.5f * (1.0f - std::cos(kPi * float(k) / float(n)));   // 0 .. ~1
                const uint32_t at = spec.op == SampleEditOp::FadeIn ? k : len - 1 - k;
                for (int c = 0; c < ch; c++) out[size_t(at) * size_t(ch) + size_t(c)] *= g;
            }
            break;
        }
        default: std::memcpy(out, src, total * sizeof(float)); break;
    }
    return len;
}

int sample_edit_cues(const SampleData& s, const SampleEditSpec& spec, uint32_t* out, int max) {
    if (spec.op == SampleEditOp::Chop || s.cues_found) return 0;   // onsets AUTO found are not the file's
    uint32_t a = spec.start, b = spec.end == 0 ? s.frames : spec.end;
    if (b > s.frames) b = s.frames;
    if (a >= b) return 0;
    const uint32_t len = b - a;
    int n = 0;
    for (int i = 0; i < s.ncues && n < max; i++) {
        const uint32_t c = s.cues[i];
        if (c <= a || c >= b) continue;   // a cue at the region's first frame is no slice point
        uint32_t p = c - a;
        if (spec.op == SampleEditOp::Reverse) p = len - p;
        if (p > 0 && p < len) out[n++] = p;
    }
    sort_unique(out, n);
    return n;
}

int sample_chop(const SampleData& s, ChopMode mode, int amount, float bpm, uint32_t* out, int max) {
    if (s.data == nullptr || s.frames < 2 || max <= 0) return 0;
    const int ch = s.channels, rate = s.rate;
    int n = 0;
    switch (mode) {
        case ChopMode::Transient: {
            const int st = amount < 0 ? 0 : (amount >= kChopSensSteps ? kChopSensSteps - 1 : amount);
            n = sample_onsets(s.data, s.frames, ch, rate, out, max, kChopRiseDb[st]);
            // The audio before the first onset is the first slice already: no point at the start,
            // or within 20 ms of it (a kick's first samples are quiet).
            if (n > 0 && out[0] < uint32_t(rate / 50)) {
                for (int i = 1; i < n; i++) out[i - 1] = out[i];
                n--;
            }
            break;
        }
        case ChopMode::Threshold: {
            const int below = 6 * ((amount < 0 ? 0 : (amount >= kChopThreshSteps ? kChopThreshSteps - 1 : amount)) + 1);
            const int hop = rate >= 88200 ? 512 : 256;
            const uint32_t hops = s.frames / uint32_t(hop);
            if (hops < 2) return 0;
            // The level, not the rise: the RMS of each hop in dB (a threshold is about loudness).
            std::vector<float> db(hops);
            float peak = -200.0f;
            for (uint32_t h = 0; h < hops; h++) {
                double e = 0.0;
                for (int i = 0; i < hop; i++) {
                    const size_t k = (size_t(h) * size_t(hop) + size_t(i)) * size_t(ch);
                    float x = s.data[k];
                    if (ch == 2) x = 0.5f * (x + s.data[k + 1]);
                    e += double(x) * double(x);
                }
                db[h] = 10.0f * std::log10(float(e / hop) + 1e-12f);
                if (db[h] > peak) peak = db[h];
            }
            if (peak < -80.0f) return 0;   // silence
            const float thr = peak - float(below);
            const int hold = int(0.020f * float(rate) / float(hop)) + 1;   // 20 ms under the threshold re-arms
            const int gap = int(0.060f * float(rate) / float(hop)) + 1;    // 60 ms between points
            bool armed = true;
            int quiet = 0, last = -gap;
            for (uint32_t h = 0; h < hops && n < max; h++) {
                if (db[h] >= thr) {
                    quiet = 0;
                    if (armed && int(h) - last >= gap) {
                        // Where the rise begins inside the hop: back from its peak to a quiet sample.
                        const uint32_t from = h * uint32_t(hop);
                        uint32_t at = from;
                        float pk = 0.0f;
                        for (uint32_t i = from; i < from + uint32_t(hop); i++) {
                            const float v = std::fabs(s.data[size_t(i) * size_t(ch)]);
                            if (v > pk) { pk = v; at = i; }
                        }
                        const uint32_t floor_i = from >= uint32_t(hop) ? from - uint32_t(hop) : 0;
                        while (at > floor_i && std::fabs(s.data[size_t(at - 1) * size_t(ch)]) > 0.1f * pk) at--;
                        if (at >= uint32_t(rate / 50) && (n == 0 || at > out[n - 1])) out[n++] = at;
                        last = int(h);
                    }
                    armed = false;
                } else if (db[h] < thr - 6.0f && ++quiet >= hold) {
                    armed = true;
                }
            }
            break;
        }
        case ChopMode::Beats: {
            const int st = amount < 0 ? 0 : (amount >= kChopBeatSteps ? kChopBeatSteps - 1 : amount);
            if (bpm < 30.0f || bpm > 400.0f) return 0;
            const double per = double(rate) * 240.0 / double(bpm) / double(kChopBeatDiv[st]);
            if (per < 64.0) return 0;
            // The grid starts at the first transient when that is within half a slice of the start.
            uint32_t on[1];
            double origin = 0.0;
            if (sample_onsets(s.data, s.frames, ch, rate, on, 1) > 0 && on[0] >= uint32_t(rate / 50) && double(on[0]) < 0.5 * per)
                origin = double(on[0]);
            for (int k = origin > 0.0 ? 0 : 1; n < max; k++) {
                const double at = origin + double(k) * per;
                if (at >= double(s.frames) - 32.0) break;
                if (at >= 1.0) out[n++] = uint32_t(at + 0.5);
            }
            break;
        }
        case ChopMode::Equal: {
            const int cnt = kChopEqual[amount < 0 ? 0 : (amount >= kChopEqualSteps ? kChopEqualSteps - 1 : amount)];
            for (int k = 1; k < cnt && n < max; k++) out[n++] = uint32_t(uint64_t(s.frames) * uint64_t(k) / uint64_t(cnt));
            break;
        }
    }
    sort_unique(out, n);
    return n;
}

bool sample_detect_bpm(const SampleData& s, float& bpm, float& confidence) {
    bpm = 0.0f;
    confidence = 0.0f;
    if (s.data == nullptr || s.channels < 1 || s.rate < 8000 || s.frames < uint32_t(s.rate) * 3 / 2) return false;
    const int rate = s.rate, ch = s.channels;
    const uint32_t n = s.frames < uint32_t(rate) * 90 ? s.frames : uint32_t(rate) * 90;   // the first 90 s
    const int hop = rate / 172 < 32 ? 32 : rate / 172;                                      // ~5.8 ms
    const int E = int(n / uint32_t(hop));
    if (E < 200) return false;
    // Onset strength: the rise of the high-passed energy in dB, less its local mean.
    std::vector<float> f(size_t(E), 0.0f), flux(size_t(E), 0.0f);
    {
        HopMeter m(ch);
        float prev = -120.0f;
        for (int h = 0; h < E; h++) {
            const float db = m.db(s.data, uint32_t(h) * uint32_t(hop), hop);
            const float rise = db - prev;
            flux[size_t(h)] = db > -70.0f && rise > 0.0f ? (rise > 24.0f ? 24.0f : rise) : 0.0f;
            prev = db;
        }
        const int w = 43;   // +- 250 ms
        std::vector<double> pre(size_t(E) + 1, 0.0);
        for (int h = 0; h < E; h++) pre[size_t(h) + 1] = pre[size_t(h)] + double(flux[size_t(h)]);
        for (int h = 0; h < E; h++) {
            const int lo = h - w < 0 ? 0 : h - w, hi = h + w >= E ? E - 1 : h + w;
            const float mean = float((pre[size_t(hi) + 1] - pre[size_t(lo)]) / double(hi - lo + 1));
            f[size_t(h)] = flux[size_t(h)] > mean ? flux[size_t(h)] - mean : 0.0f;
        }
    }
    {   // A spike of one hop is blurred over five, or a beat period that falls between two hops
        // would miss itself at every whole lag.
        std::vector<float> g(size_t(E), 0.0f);
        for (int h = 0; h < E; h++) {
            float a = 3.0f * f[size_t(h)];
            if (h >= 1) a += 2.0f * f[size_t(h - 1)];
            if (h >= 2) a += f[size_t(h - 2)];
            if (h + 1 < E) a += 2.0f * f[size_t(h + 1)];
            if (h + 2 < E) a += f[size_t(h + 2)];
            g[size_t(h)] = a * (1.0f / 9.0f);
        }
        f.swap(g);
    }
    double r0 = 0.0;
    for (int i = 0; i < E; i++) r0 += double(f[size_t(i)]) * double(f[size_t(i)]);
    r0 /= double(E);
    if (r0 < 1e-6) return false;
    const double hops_per_s = double(rate) / double(hop);
    const int lmin = int(std::floor(hops_per_s * 60.0 / 200.0)), lmax = int(std::ceil(hops_per_s * 60.0 / 55.0));
    int lcap = 4 * lmax + 2;
    if (lcap > E - 8) lcap = E - 8;
    if (lcap < lmax + 2) return false;
    std::vector<double> r(size_t(lcap) + 1, 0.0);
    for (int l = lmin - 1; l <= lcap; l++) {
        double a = 0.0;
        for (int i = 0; i + l < E; i++) a += double(f[size_t(i)]) * double(f[size_t(i + l)]);
        r[size_t(l)] = a / double(E - l);
    }
    auto score = [&](int l) {
        double sc = r[size_t(l)];
        if (2 * l <= lcap) sc += 0.5 * r[size_t(2 * l)];
        if (4 * l <= lcap) sc += 0.25 * r[size_t(4 * l)];
        const double b = 60.0 * hops_per_s / double(l);
        const double o = std::log2(b / 120.0) / 0.9;   // a mild preference for the tempi music uses
        return sc * std::exp(-0.5 * o * o);
    };
    int best = lmin;
    double bests = -1.0;
    for (int l = lmin; l <= lmax; l++) {
        const double sc = score(l);
        if (sc > bests) { bests = sc; best = l; }
    }
    if (bests <= 0.0) return false;
    // The pulse's own strength (not the prior's): how much of the signal repeats at that lag.
    const double strength = r[size_t(best)] / r0;
    // Fine search around the best lag: the comb of lag, 2 lag and 4 lag read between the hops.
    auto at = [&](double x) {
        if (x < 0.0 || x >= double(E - 1)) return 0.0;
        const int i = int(x);
        const double fr = x - double(i);
        return double(f[size_t(i)]) * (1.0 - fr) + double(f[size_t(i + 1)]) * fr;
    };
    const int span = E < 5200 ? E : 5200;
    double bestL = double(best), bestC = -1.0;
    for (double L = double(best) * 0.96; L <= double(best) * 1.04; L += 0.02) {
        double c = 0.0;
        for (int i = 0; i < span; i++) {
            const double fi = double(f[size_t(i)]);
            if (fi <= 0.0) continue;
            c += fi * (at(double(i) + L) + 0.5 * at(double(i) + 2.0 * L) + 0.25 * at(double(i) + 4.0 * L));
        }
        if (c > bestC) { bestC = c; bestL = L; }
    }
    double b = 60.0 * hops_per_s / bestL;
    if (strength < 0.25) return false;   // noise gives 0.15 at the best of its lags
    // A sample that is a whole number of beats long within 1.5 % is that tempo exactly.
    const double secs = double(s.frames) / double(rate);
    const double beats = b * secs / 60.0;
    const double nb = std::floor(beats + 0.5);
    if (nb >= 2.0 && std::fabs(nb - beats) / beats < 0.015) {
        const double snapped = nb * 60.0 / secs;
        if (snapped >= 55.0 && snapped <= 200.0) b = snapped;
    }
    bpm = float(b);
    confidence = float(strength > 1.0 ? 1.0 : strength);
    return true;
}

size_t wav_build_float(const float* data, uint32_t frames, int channels, int rate, int root,
                       const uint32_t* cues, int ncues, uint8_t* out) {
    if (ncues < 0 || cues == nullptr) ncues = 0;
    if (ncues > kSampleMaxCues) ncues = kSampleMaxCues;
    const size_t bytes = size_t(frames) * size_t(channels) * sizeof(float);
    const size_t smpl = root >= 0 ? 8 + 36 : 0;
    const size_t cue = ncues > 0 ? 8 + 4 + 24 * size_t(ncues) : 0;
    const size_t total = 12 + 8 + 16 + smpl + cue + 8 + bytes + (bytes & 1u);
    if (out == nullptr) return total;
    size_t at = 0;
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) out[at++] = uint8_t(v >> (8 * i)); };
    auto u16 = [&](uint32_t v) { out[at++] = uint8_t(v); out[at++] = uint8_t(v >> 8); };
    auto id = [&](const char* t) { std::memcpy(out + at, t, 4); at += 4; };
    id("RIFF"); u32(uint32_t(total - 8)); id("WAVE");
    id("fmt "); u32(16); u16(3); u16(uint32_t(channels)); u32(uint32_t(rate));
    u32(uint32_t(rate) * uint32_t(channels) * 4); u16(uint32_t(channels) * 4); u16(32);
    if (root >= 0) {
        id("smpl"); u32(36);
        u32(0); u32(0); u32(uint32_t(1000000000ull / uint64_t(rate)));
        u32(uint32_t(root)); u32(0); u32(0); u32(0); u32(0); u32(0);
    }
    if (ncues > 0) {
        id("cue "); u32(4 + 24 * uint32_t(ncues)); u32(uint32_t(ncues));
        for (int i = 0; i < ncues; i++) {
            u32(uint32_t(i + 1)); u32(cues[i]); id("data"); u32(0); u32(0); u32(cues[i]);
        }
    }
    id("data"); u32(uint32_t(bytes));
    for (size_t i = 0; i < size_t(frames) * size_t(channels); i++) {
        uint32_t u;
        std::memcpy(&u, &data[i], 4);
        u32(u);
    }
    if (bytes & 1u) out[at++] = 0;
    return at;
}

}  // namespace kern
