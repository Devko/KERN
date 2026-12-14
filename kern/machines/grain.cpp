// KERN: GRAIN (machines/grain.hpp, docs/concept/18-grain.md).
#include "grain.hpp"

#include <cmath>

namespace kern::mach {

namespace {

constexpr float kEnvFloor = 1e-4f;      // -80 dB: a release this low has ended
constexpr float kLn1000 = 6.907755f;    // a release reaches -60 dB in its time
constexpr int kWaitMax = 65535;
constexpr int kGateMax = 14400000;
constexpr int kWin = 1024;              // window tables: kWin + 1 points over a grain
constexpr int kMinGrain = 16;           // frames: a grain shorter than this is not started
constexpr double kMaxRatio = 16.0;      // a grain reads at most 4 octaves up or down

const char* const kNames[12] = {"TUNE", "POSITION", "SPRAY", "SIZE", "", "", "", "",
                                "DENSITY", "SCAN", "PITCH RND", "SPREAD"};

// The three windows, and each one's mean power over Hann's (3/8): what a dense cloud of it adds
// up to, so the level can be kept even across windows as well as across SIZE and DENSITY.
float g_win[kGrainWindows][kWin + 1];
float g_power[kGrainWindows];

double sin2(double x) {   // sin^2(pi/2 x), 0 at 0, 1 at 1
    const double s = std::sin(1.57079632679489661923 * x);
    return s * s;
}

void window_tables() {   // init, before audio: the same values every time
    for (int i = 0; i <= kWin; i++) {
        const double x = double(i) / double(kWin);
        // SMOOTH: Hann, sin^2 over the grain.
        g_win[0][i] = float(sin2(2.0 * x));
        // PERC: up over the first 1/16, then down as (1 - t)^2: a struck, decaying grain.
        constexpr double kRise = 1.0 / 16.0;
        if (x < kRise) {
            g_win[1][i] = float(sin2(x / kRise));
        } else {
            const double t = (x - kRise) / (1.0 - kRise);
            g_win[1][i] = float((1.0 - t) * (1.0 - t));
        }
        // FLAT: Tukey, 1/8 of the grain to come in and 1/8 to go out, full level between.
        constexpr double kEdge = 0.125;
        if (x < kEdge) g_win[2][i] = float(sin2(x / kEdge));
        else if (x > 1.0 - kEdge) g_win[2][i] = float(sin2((1.0 - x) / kEdge));
        else g_win[2][i] = 1.0f;
    }
    for (int w = 0; w < kGrainWindows; w++) {
        double p = 0.0;
        for (int i = 0; i < kWin; i++) p += double(g_win[w][i]) * double(g_win[w][i]);
        g_power[w] = float(p / double(kWin) / 0.375);
    }
}

inline float window_at(const float* t, float w) {
    const int i = int(w);
    if (i >= kWin) return 0.0f;
    const float f = w - float(i);
    return t[i] + f * (t[i + 1] - t[i]);
}

float unit(uint8_t b) { return float(b) * (1.0f / 127.0f); }

int index_of(uint8_t b, int count) { return b < count ? int(b) : count - 1; }

float coef_for_ms(float ms, float rate) {
    const float n = ms * 0.001f * rate;
    return n < 1.0f ? 0.0f : std::exp(-kLn1000 / n);
}

// 4-point, 3rd-order Hermite at frame i + f; the caller keeps i - 1 .. i + 2 inside the file.
inline float hermite(const float* d, int64_t i, float f, int ch, int c) {
    const float xm = d[(i - 1) * ch + c], x0 = d[i * ch + c];
    const float x1 = d[(i + 1) * ch + c], x2 = d[(i + 2) * ch + c];
    const float c1 = 0.5f * (x1 - xm);
    const float c2 = xm - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}

double wrap(double x, double n) {
    if (x >= n || x < 0.0) x -= std::floor(x / n) * n;
    return x >= n ? 0.0 : x;
}

}  // namespace

void Grain::init(float sample_rate) {
    rate_ = sample_rate > 1000.0f ? sample_rate : 44100.0f;
    fade_step_ = 1.0f / (0.002f * rate_);
    window_tables();
    kill_all();
    started_ = skipped_ = 0;
    outside_ = false;
    TrackParams p{};
    p.v[0] = 64; p.v[2] = 25; p.v[3] = 72; p.v[8] = 78; p.v[9] = 64; p.v[11] = 64; p.v[24] = 50; p.v[25] = 75;
    prepare(p);
}

void Grain::seed(uint32_t s) { rng_ = s != 0 ? s : 0x6A09E667u; }

float Grain::rnd() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return float(int32_t(rng_)) * (1.0f / 2147483648.0f);
}

void Grain::prepare(const TrackParams& p) {
    tune_ = float(int(p.v[0]) * 49 / 128 - 24);
    position_ = unit(p.v[1]);
    const float spray = unit(p.v[2]);
    spray_ = 0.5f * spray * spray;
    size_frames_ = kGrainSizeMinMs * 0.001f * std::exp2(kGrainSizeOct * unit(p.v[3])) * rate_;
    density_ = std::exp2(kGrainDensityOct * unit(p.v[8]));
    const int sc = int(p.v[9] > 127 ? 127 : p.v[9]) - 64;
    scan_ = sc >= 0 ? float(sc) / 63.0f : float(sc) / 64.0f;   // byte 64 is exactly 0
    const float pr = unit(p.v[10]);
    pitch_rnd_ = kGrainPitchRndSemis * pr * pr;
    spread_ = unit(p.v[11]);
    const float atk_frames = p.v[24] == 0 ? 0.0f : 0.001f * std::exp2(11.0f * unit(p.v[24])) * rate_;
    // 0: 1 ms (a retrig puts a sounding stream back into attack: a one-frame jump to 1 clicked),
    // else 1 ms to 2 s
    const float atk_min = 0.001f * rate_;
    atk_step_ = 1.0f / (atk_frames < atk_min ? atk_min : atk_frames);
    rel_coef_ = coef_for_ms(5.0f * std::exp2(10.0f * unit(p.v[25])), rate_);
    play_ = GrainPlay(index_of(p.v[26], kGrainPlays));
    window_ = GrainWindow(index_of(p.v[27], kGrainWindows));
}

const char* Grain::param_name(int index) const {
    return index >= 0 && index < 12 ? kNames[index] : "";
}

int Grain::take_stream(int note) {
    (void)note;
    int live = 0;
    for (const Stream& s : st_) live += s.stage != idle && !s.dying ? 1 : 0;
    if (live >= kStreams) {
        // Steal: a stream in its release, the quietest first; else the oldest.
        int victim = -1;
        float low = 2.0f;
        for (int i = 0; i < kStreamSlots; i++) {
            const Stream& s = st_[i];
            if (s.stage == release_ && !s.dying && s.env < low) {
                low = s.env;
                victim = i;
            }
        }
        if (victim < 0) {
            uint32_t oldest = 0xFFFFFFFFu;
            for (int i = 0; i < kStreamSlots; i++) {
                const Stream& s = st_[i];
                if (s.stage != idle && !s.dying && s.age < oldest) {
                    oldest = s.age;
                    victim = i;
                }
            }
        }
        if (victim >= 0) {
            st_[victim].dying = true;
            st_[victim].cut = 1.0f;
        }
    }
    for (int i = 0; i < kStreamSlots; i++)
        if (st_[i].stage == idle) return i;
    // Every slot busy (three steals inside one 2 ms fade): the fade furthest gone is cut short.
    int pick = 0;
    float low = 2.0f;
    for (int i = 0; i < kStreamSlots; i++)
        if (st_[i].dying && st_[i].cut < low) {
            low = st_[i].cut;
            pick = i;
        }
    for (G& g : g_)
        if (g.stream == pick) {
            g.stream = -1;
            ngrains_--;
        }
    st_[pick] = Stream{};
    return pick;
}

namespace {
constexpr float kLevelGlide = 0.0113f;   // a one-pole of ~2 ms at 44.1 kHz (as LOOP's level)
}

void Grain::start(const Pending& p) {
    if (table_ == nullptr || map_.nzones == 0) return;
    const SampleZone& z = map_.zones[0];
    const SampleData* s = table_->get(z.slot);
    if (s == nullptr || s->data == nullptr || s->frames < 64) return;
    if (z.serial != 0 && s->serial != z.serial) return;   // the slot was reloaded since

    const bool hold_mode = play_ == GrainPlay::hold || play_ == GrainPlay::hold_rev;
    const int dir = play_ == GrainPlay::gate_rev || play_ == GrainPlay::hold_rev ? -1 : 1;
    const float vel = float(p.velocity) * (1.0f / 127.0f);
    const float level = (0.5f + 0.5f * vel * vel) * (p.accent ? 1.25f : 1.0f);
    const int root = z.root == kZoneFileRoot ? (s->root >= 0 ? s->root : 60) : int(z.root);
    const int gate = p.gate == 0 ? -1 : int(p.gate > uint32_t(kGateMax) ? kGateMax : p.gate);

    // The same note already playing: HOLD leaves it alone (back from its release if it was in
    // one); GATE plays it again from POSITION with the new length, its level not dropping first.
    for (Stream& st : st_) {
        if (st.stage == idle || st.dying || st.note != int(p.note)) continue;
        if (hold_mode && st.held) {
            if (st.stage == release_) st.stage = attack;
            return;
        }
        st.stage = attack;
        st.held = hold_mode;
        st.gate = hold_mode ? -1 : gate;
        st.burst = !hold_mode && gate < 0 && !p.held;
        st.s = s;
        st.slot = z.slot;
        st.semis = float(int(p.note) - root);
        st.dir = dir;
        st.scan = 0.0;
        st.next = 0.0;
        st.level_to = level;   // sounding grains: the new velocity glides in (render)
        st.age = ++age_;
        return;
    }

    Stream& st = st_[take_stream(int(p.note))];
    st = Stream{};
    st.stage = attack;
    st.s = s;
    st.slot = z.slot;
    st.note = int(p.note);
    st.semis = float(int(p.note) - root);
    st.dir = dir;
    st.held = hold_mode;
    st.gate = hold_mode ? -1 : gate;
    st.burst = !hold_mode && gate < 0 && !p.held;
    st.level = st.level_to = level;   // a new stream: its grains' windows start at 0
    st.age = ++age_;
    active_ = true;
}

void Grain::launch(Stream& st, int index) {
    if (ngrains_ >= kGrains) {   // the pool is full: one grain fewer in a dense cloud, no click
        skipped_++;
        return;
    }
    const SampleData& s = *st.s;
    const double frames = double(s.frames);
    double semis = double(st.semis) + double(tune_);
    if (pitch_rnd_ > 0.0f) semis += double(rnd() * pitch_rnd_);
    double ratio = double(s.rate) / double(rate_) * std::exp2(semis * (1.0 / 12.0)) * double(pitch_mod_ratio());
    ratio = ratio < 1.0 / kMaxRatio ? 1.0 / kMaxRatio : (ratio > kMaxRatio ? kMaxRatio : ratio);

    // The grain fits inside the file: shortened when the file is shorter, moved inwards at an end.
    double len = double(size_frames_);
    double span = len * ratio;
    const double avail = frames - 4.0;
    if (span > avail) {
        len = avail / ratio;
        span = avail;
    }
    if (len < double(kMinGrain)) {
        skipped_++;
        return;
    }
    double at = double(position_) * (frames - 1.0) + st.scan;   // 100 %: the file's last frame
    if (spray_ > 0.0f) at += double(rnd() * spray_) * frames;
    at = wrap(at, frames);
    if (st.dir > 0) {
        const double hi = frames - 3.0 - span;
        at = at < 1.0 ? 1.0 : (at > hi ? hi : at);
    } else {
        const double lo = span + 1.0;
        at = at < lo ? lo : (at > frames - 3.0 ? frames - 3.0 : at);
    }

    G* g = nullptr;
    for (G& c : g_)
        if (c.stream < 0) {
            g = &c;
            break;
        }
    if (g == nullptr) {   // never: ngrains_ counts them
        skipped_++;
        return;
    }
    g->stream = index;
    g->s = st.s;
    g->slot = st.slot;
    g->pos = at;
    g->rate = ratio * double(st.dir);
    g->w = 0.0f;
    g->wstep = float(double(kWin) / len);
    g->window = uint8_t(window_);
    // Even level: 1 / sqrt of the grains sounding at once on average, weighted by the window.
    const float overlap = float(len) / rate_ * density_ * g_power[int(window_)];
    const float norm = overlap > 1.0f ? 1.0f / std::sqrt(overlap) : 1.0f;
    float gl = 1.0f, gr = 1.0f;
    if (spread_ > 0.0f) width_gains(rnd() * spread_, gl, gr);
    g->gl = gl * norm;
    g->gr = gr * norm;
    ngrains_++;
    started_++;
}

void Grain::trigger(const Trig& t) {
    Pending p;
    p.wait = int(t.frame > uint32_t(kWaitMax) ? uint32_t(kWaitMax) : t.frame);
    p.note = t.note;
    p.velocity = t.velocity;
    p.accent = t.accent;
    p.held = t.held;
    p.gate = t.gate_frames;
    if (npend_ == kPending) {   // a burst: the latest wins the last place
        pend_[kPending - 1] = p;
    } else {
        pend_[npend_++] = p;
    }
    active_ = true;
}

void Grain::release(uint8_t note) {
    for (int i = 0; i < npend_; i++)
        if (pend_[i].note == note && pend_[i].held) pend_[i].gate = 1;   // let go a frame after it starts
    for (Stream& st : st_)
        if (st.stage != idle && st.stage != release_ && !st.held && st.note == int(note)) st.stage = release_;
}

void Grain::release_all() {
    npend_ = 0;
    for (Stream& st : st_)
        if (st.stage != idle) st.stage = release_;
}

void Grain::kill_all() {
    for (Stream& st : st_) st = Stream{};
    for (G& g : g_) g = G{};
    npend_ = 0;
    ngrains_ = 0;
    active_ = false;
}

int Grain::streams_on() const {
    int n = 0;
    for (const Stream& st : st_) n += st.stage != idle && !st.dying ? 1 : 0;
    return n;
}

int Grain::grains_on() const { return ngrains_; }

double Grain::place(int note) const {
    for (const Stream& st : st_) {
        if (st.stage == idle || st.dying || st.note != note || st.s == nullptr) continue;
        const double frames = double(st.s->frames);
        return wrap(double(position_) * (frames - 1.0) + st.scan, frames) / frames;
    }
    return -1.0;
}

void Grain::add_use(SampleUse& use) const {
    for (const Stream& st : st_)
        if (st.stage != idle && st.s != nullptr) use.set(st.slot);
    for (const G& g : g_)
        if (g.stream >= 0 && g.s != nullptr) use.set(g.slot);
}

void Grain::render_add(float* out, int frames) {
    if (!active_) return;
    render(out, nullptr, frames, false);
}

void Grain::render_add_stereo(float* left, float* right, int frames) {
    if (!active_) return;
    render(left, right, frames, true);
}

void Grain::render(float* l, float* r, int frames, bool stereo) {
    // The block's trigs, in frame order.
    Pending due[kPending];
    int ndue = 0, keep = 0;
    for (int i = 0; i < npend_; i++) {
        if (pend_[i].wait < frames) {
            int j = ndue++;
            while (j > 0 && due[j - 1].wait > pend_[i].wait) {
                due[j] = due[j - 1];
                j--;
            }
            due[j] = pend_[i];
        } else {
            pend_[i].wait -= frames;
            pend_[keep++] = pend_[i];
        }
    }
    npend_ = keep;

    const double interval = double(rate_) / double(density_);
    const double jitter = 0.5 * double(spray_ * 2.0f);   // SPRAY also loosens the timing: 0 is even
    float gain[kStreamSlots];
    int next = 0;
    for (int i = 0; i < frames; i++) {
        while (next < ndue && due[next].wait <= i) start(due[next++]);

        for (int k = 0; k < kStreamSlots; k++) {
            Stream& st = st_[k];
            gain[k] = 0.0f;
            if (st.stage == idle) continue;
            if (st.gate >= 0) {
                if (st.gate == 0) {
                    if (st.stage != release_) st.stage = release_;
                    st.gate = -1;
                } else {
                    st.gate--;
                }
            }
            bool end = false;
            switch (st.stage) {
                case attack:
                    st.env += atk_step_;
                    if (st.env >= 1.0f) {
                        st.env = 1.0f;
                        st.stage = st.burst ? release_ : hold;
                    }
                    break;
                case release_:
                    st.env *= rel_coef_;
                    end = st.env < kEnvFloor;
                    break;
                case hold: case idle: break;
            }
            if (st.dying) {
                st.cut -= fade_step_;
                end = end || st.cut <= 0.0f;
            }
            if (end) {
                for (G& g : g_)
                    if (g.stream == k) {
                        g.stream = -1;
                        ngrains_--;
                    }
                st = Stream{};
                continue;
            }
            if (st.next <= 0.0) {
                launch(st, k);
                st.next += interval * (1.0 + jitter * double(rnd()));
            }
            st.next -= 1.0;
            const double frames_f = double(st.s->frames);
            st.scan += double(scan_) * double(st.s->rate) / double(rate_);
            if (st.scan >= frames_f || st.scan < 0.0) st.scan = wrap(st.scan, frames_f);
            st.level += kLevelGlide * (st.level_to - st.level);
            gain[k] = st.env * st.level * (st.dying ? st.cut : 1.0f);
        }

        float sl = 0.0f, sr = 0.0f;
        if (ngrains_ > 0) {
            for (G& g : g_) {
                if (g.stream < 0) continue;
                const SampleData& s = *g.s;
                const double fl = std::floor(g.pos);
                int64_t k = int64_t(fl);
                const float f = float(g.pos - fl);
                const int64_t last = int64_t(s.frames) - 1;
                if (k < 1 || k + 2 > last) {   // never (launch fits the grain): read safely anyway
                    outside_ = true;
                    k = k < 1 ? 1 : (k + 2 > last ? last - 2 : k);
                }
                const float w = window_at(g_win[g.window], g.w) * gain[g.stream];
                const float a = hermite(s.data, k, f, s.channels, 0);
                const float b = s.channels == 2 ? hermite(s.data, k, f, s.channels, 1) : a;
                sl += w * g.gl * a;
                sr += w * g.gr * b;
                g.pos += g.rate;
                g.w += g.wstep;
                if (g.w >= float(kWin)) {
                    g.stream = -1;
                    ngrains_--;
                }
            }
        }
        if (stereo) {
            l[i] += sl;
            r[i] += sr;
        } else {
            l[i] += 0.5f * (sl + sr);
        }
    }
    while (next < ndue) start(due[next++]);   // never: every due trig is inside the block

    bool busy = npend_ > 0 || ngrains_ > 0;
    for (const Stream& st : st_) busy = busy || st.stage != idle;
    active_ = busy;
}

}  // namespace kern::mach
