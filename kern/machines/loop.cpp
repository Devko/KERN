// KERN: LOOP (machines/loop.hpp, docs/concept/17-loop.md).
#include "loop.hpp"

#include <cmath>

namespace kern::mach {

namespace {

constexpr float kEnvFloor = 1e-4f;      // -80 dB: a release this low has ended
constexpr float kLn1000 = 6.907755f;    // a release reaches -60 dB in its time
constexpr double kSameMs = 10.0;        // a trig this close to where the loop is leaves it alone
constexpr float kLateMs = 20.0f;        // a live jump this late for a sixteenth line still takes it
constexpr int kWaitMax = 65535;
constexpr int kGateMax = 14400000;
constexpr int kHann = 1024;             // the SMOOTH window's table, sin^2 over [0, pi]

const char* const kNames[12] = {"TUNE", "FINE", "SYNC", "BEATS", "", "", "", "",
                                "START", "LENGTH", "SLICES", "PLAY"};

float g_hann[kHann + 1];

void hann_table() {   // init, before audio: the same values every time
    for (int i = 0; i <= kHann; i++) {
        const double s = std::sin(3.14159265358979323846 * double(i) / double(kHann));
        g_hann[i] = float(s * s);
    }
}

inline float hann(int wpos, int win) {
    const float x = float(wpos) * (float(kHann) / float(win));
    int i = int(x);
    if (i >= kHann) return 0.0f;
    const float f = x - float(i);
    return g_hann[i] + f * (g_hann[i + 1] - g_hann[i]);
}

float unit(uint8_t b) { return float(b) * (1.0f / 127.0f); }

int index_of(uint8_t b, int count) { return b < count ? int(b) : count - 1; }

float coef_for_ms(float ms, float rate) {
    const float n = ms * 0.001f * rate;
    return n < 1.0f ? 0.0f : std::exp(-kLn1000 / n);
}

inline float at(const float* d, int64_t k, int64_t last, int ch, int c) {
    k = k < 0 ? 0 : (k > last ? last : k);
    return d[k * ch + c];
}

// 4-point, 3rd-order Hermite at frame i + f (as machines/sampler.cpp).
inline float hermite(const float* d, int64_t i, float f, int64_t last, int ch, int c) {
    const float xm = at(d, i - 1, last, ch, c), x0 = at(d, i, last, ch, c);
    const float x1 = at(d, i + 1, last, ch, c), x2 = at(d, i + 2, last, ch, c);
    const float c1 = 0.5f * (x1 - xm);
    const float c2 = xm - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}

}  // namespace

float loop_auto_beats(uint32_t frames, int rate) {
    if (frames == 0 || rate <= 0) return 4.0f;
    const double sec = double(frames) / double(rate);
    float b = 1.0f;
    while (double(b) * 60.0 / sec < 88.0 && b < 64.0f) b *= 2.0f;
    return b;
}

void Loop::init(float sample_rate) {
    rate_ = sample_rate > 1000.0f ? sample_rate : 44100.0f;
    fade_step_ = 1.0f / (0.002f * rate_);
    pre_ = int(0.001f * rate_ + 0.5f);
    beat_frames_ = double(rate_) * 0.5;   // 120 BPM until the engine says
    hann_table();
    kill_all();
    TrackParams p{};
    p.v[0] = 64; p.v[1] = 64; p.v[2] = 1; p.v[10] = 3; p.v[25] = 30; p.v[26] = 64; p.v[27] = 1;
    prepare(p);
}

void Loop::prepare(const TrackParams& p) {
    tune_ = float(int(p.v[0]) * 49 / 128 - 24) + (float(p.v[1]) - 64.0f) * (0.5f / 64.0f);
    sync_ = LoopSync(index_of(p.v[2], kLoopSyncs));
    beats_idx_ = index_of(p.v[3], kLoopBeatChoices);
    start16_ = index_of(p.v[8], kLoopStarts);
    length_idx_ = index_of(p.v[9], kLoopLengths);
    slices_ = kLoopSlices[index_of(p.v[10], kLoopSliceChoices)];
    play_ = LoopPlay(index_of(p.v[11], kLoopPlays));
    const float atk_frames = p.v[24] == 0 ? 0.0f : 0.001f * std::exp2(11.0f * unit(p.v[24])) * rate_;
    atk_step_ = atk_frames < 1.0f ? 1.0f : 1.0f / atk_frames;   // 0: none, else 1 ms to 2 s
    rel_coef_ = coef_for_ms(5.0f * std::exp2(10.0f * unit(p.v[25])), rate_);
    vel_amt_ = unit(p.v[26]);
    grain_idx_ = index_of(p.v[27], kLoopGrains);
}

void Loop::set_tick_frames(float frames) {
    if (frames > 0.0f) beat_frames_ = 96.0 * double(frames);
}

const char* Loop::param_name(int index) const {
    return index >= 0 && index < 12 ? kNames[index] : "";
}

double Loop::src(double u) const {
    return dir_ > 0 ? rs_ + u : rs_ + len_ - 1.0 - u;
}

void Loop::region() {
    const SampleData& s = *s_;
    const double frames = double(s.frames);
    beats_ = beats_idx_ == 0 ? double(loop_auto_beats(s.frames, s.rate)) : double(kLoopBeats[beats_idx_]);
    const double fpb = frames / beats_;   // file frames a beat
    double rs = double(start16_) * fpb * 0.25;
    if (rs > frames - 32.0) rs = 0.0;
    double len = length_idx_ == 0 ? frames - rs : double(kLoopLength[length_idx_]) * fpb;
    if (len > frames - rs) len = frames - rs;
    if (len < 32.0) len = frames - rs < 32.0 ? frames - rs : 32.0;
    rs_ = std::floor(rs);
    len_ = len < 1.0 ? 1.0 : len;
    double sp = fpb / beat_frames_;
    speed_ = sp < 1.0 / 64.0 ? 1.0 / 64.0 : (sp > 64.0 ? 64.0 : sp);
    pitch_ = double(s.rate) / double(rate_) * double(std::exp2(tune_ * (1.0f / 12.0f)) * pitch_mod_ratio());
    const double g = double(kLoopGrain[grain_idx_]);
    grain_u_ = g * fpb < 16.0 ? 16.0 : g * fpb;
    const double go = g * beat_frames_;
    int gi = int(go < 512.0 ? 512.0 : (go > 65536.0 ? 65536.0 : go));
    grain_out_ = gi & ~1;
}

int Loop::free_head() {
    int pick = 0;
    float low = 3.0f;
    for (int i = 0; i < kHeads; i++) {
        if (h_[i].kind == off) return i;
        const float g = h_[i].gain + (h_[i].out ? 0.0f : 1.0f);   // a fading head goes first
        if (g < low) {
            low = g;
            pick = i;
        }
    }
    return pick;
}

void Loop::fade_out_all() {
    for (Head& h : h_)
        if (h.kind != off) h.out = true;
}

bool Loop::edge(double u) const {
    if (u >= 1.0) return false;
    return dir_ > 0 ? rs_ < 0.5 : rs_ + len_ >= double(s_->frames) - 0.5;
}

// SMOOTH: where near `target` a grain should start so it continues `ref` (the grain playing at its
// peak) in phase, as WSOLA does: the file around the target is compared with what `ref` plays
// next, 64 points 4 frames apart, over +-5 ms in steps of 2 frames (14 k multiplies a grain, every
// 30-250 ms). Without it two grains of a steady tone meet out of phase and the level dips where
// their windows cross.
double Loop::align(double target, const Head& ref) const {
    constexpr int kPts = 64, kHop = 4, kStep = 2;
    const SampleData& s = *s_;
    const int ch = s.channels;
    const int64_t last = int64_t(s.frames) - 1;
    const double lo = rs_, hi = rs_ + len_;
    auto read = [&](double x) {   // round the loop, as the grains read
        while (x >= hi) x -= len_;
        while (x < lo) x += len_;
        int64_t k = int64_t(x);
        k = k < 0 ? 0 : (k > last ? last : k);
        return s.data[k * ch];
    };
    float want[kPts];
    for (int k = 0; k < kPts; k++) want[k] = read(ref.pos + double(k * kHop) * ref.rate);
    const int range = int(0.005f * rate_);
    double best = target;
    float score = -1e30f;
    for (int o = -range; o <= range; o += kStep) {
        const double c = target + double(o);
        float dot = 0.0f, en = 1e-9f;
        for (int k = 0; k < kPts; k++) {
            const float v = read(c + double(k * kHop) * ref.rate);
            dot += v * want[k];
            en += v * v;
        }
        const float sc = dot / std::sqrt(en);
        if (sc > score) {
            score = sc;
            best = c;
        }
    }
    return best;
}

void Loop::launch(double u, bool mid, double ahead) {
    const Head* ref = nullptr;   // SMOOTH: the grain launched last, still sounding
    if (run_sync_ == LoopSync::smooth && !mid)
        for (const Head& g : h_)
            if (g.kind == grain && !g.out && g.win > 0 && g.s == s_ && (ref == nullptr || g.wpos < ref->wpos)) ref = &g;
    const double aligned = ref != nullptr ? align(src(u), *ref) : src(u);
    Head& h = h_[free_head()];
    h = Head{};
    h.s = s_;
    h.slot = slot_;
    h.pos = src(u);
    const bool at_edge = edge(u);
    // `ahead` counts from this frame; the head's first frame is the next one.
    const double lead = ahead > 1.0 ? ahead - 1.0 : 0.0;
    if (at_edge) {
        h.gain = 1.0f;
        h.delay = int(lead + 0.5);
    } else {
        h.gain = 0.0f;
        h.in = ahead > 0.0 ? 1.0f / float(lead + 1.0) : 1.0f / float(pre_);
    }
    switch (run_sync_) {
        case LoopSync::repitch:
            h.kind = tape;
            h.rate = speed_ * double(dir_);
            break;
        case LoopSync::beats: {
            h.kind = grain;
            h.rate = pitch_ * double(dir_);
            double next = (std::floor(u / grain_u_) + 1.0) * grain_u_;
            if (next > len_) next = len_;
            h.limited = true;
            h.limit = dir_ > 0 ? rs_ + next : rs_ + len_ - next;
            break;
        }
        case LoopSync::smooth:
            h.kind = grain;
            h.rate = pitch_ * double(dir_);
            h.win = grain_out_;
            h.wpos = mid ? grain_out_ / 2 : 0;
            h.pos = aligned;
            h.gain = mid ? h.gain : 1.0f;   // a SMOOTH grain's window is its fade
            h.in = mid ? h.in : 0.0f;
            break;
    }
    if (ahead > 0.0 && !at_edge) h.pos -= h.rate * lead;   // so it is at u when u comes
}

void Loop::jump(double u) {
    fade_out_all();
    u_ = u;
    seg_next_ = next_division(u);
    pre_done_ = false;
    launch(u, true, 0.0);
    if (run_sync_ == LoopSync::smooth) launch(u, false, 0.0);   // the next grain rises as this one falls
    launch_in_ = grain_out_ / 2;
}

double Loop::next_division(double u) const {
    const double n = (std::floor(u / grain_u_) + 1.0) * grain_u_;
    return n < len_ ? n : len_;
}

bool Loop::resolve() {
    if (table_ == nullptr || map_.nzones == 0) return false;
    const SampleZone& z = map_.zones[0];
    const SampleData* s = table_->get(z.slot);
    if (s == nullptr || s->data == nullptr || s->frames < 64) return false;
    if (z.serial != 0 && s->serial != z.serial) return false;   // the slot was reloaded since
    s_ = s;
    slot_ = z.slot;
    return true;
}

void Loop::start(const Pending& p) {
    const SampleData* was = s_;
    const int was_dir = dir_;
    if (!resolve()) {
        s_ = was;
        return;
    }
    dir_ = play_ == LoopPlay::loop_rev || play_ == LoopPlay::gate_rev ? -1 : 1;
    gated_ = play_ == LoopPlay::gate || play_ == LoopPlay::gate_rev;
    gate_ = p.gate == 0 ? -1 : int(p.gate > uint32_t(kGateMax) ? kGateMax : p.gate);
    note_ = int(p.note);
    const float vel = float(p.velocity) * (1.0f / 127.0f);
    level_to_ = (1.0f - vel_amt_ + vel_amt_ * vel * vel) * (p.accent ? 1.25f : 1.0f);
    region();
    int k = (int(p.note) - 60) % slices_;
    if (k < 0) k += slices_;
    double target = len_ * double(k) / double(slices_);
    if (p.late > 0) target = std::fmod(target + double(p.late) * speed_, len_);   // as if on the line
    const bool same = run_ && was == s_ && was_dir == dir_ && run_sync_ == sync_;
    if (same) {
        double d = std::fabs(u_ - target);
        if (len_ - d < d) d = len_ - d;
        if (d < speed_ * kSameMs * 0.001 * double(rate_)) {   // already there: no jump
            if (env_stage_ == env_release) env_stage_ = env_attack;
            return;
        }
    }
    if (!run_) {
        level_ = level_to_;
        env_ = 0.0f;
    }
    env_stage_ = env_attack;
    run_ = true;
    run_sync_ = sync_;
    // The file's very first frame (or last, reversed) starts as it is: a loop's downbeat keeps
    // its attack. Anywhere else fades in over 1 ms (launch).
    jump(target);
}

void Loop::trigger(const Trig& t) {
    Pending p;
    p.wait = int(t.frame > uint32_t(kWaitMax) ? uint32_t(kWaitMax) : t.frame);
    p.note = t.note;
    p.velocity = t.velocity;
    p.accent = t.accent;
    p.held = t.held;
    p.gate = t.gate_frames;
    // A live jump while the transport runs goes on the sixteenth grid, so the loop stays on the
    // beat: up to 20 ms after a line it plays at once from where the slice would be had it come on
    // the line; later, the loop plays on and jumps at the next line.
    if (t.since_line > 0 || t.to_line > 0) {
        if (float(t.since_line) <= kLateMs * 0.001f * rate_) {
            p.late = t.since_line;
        } else {
            const uint32_t w = t.frame + t.to_line;
            p.wait = int(w > uint32_t(kWaitMax) ? uint32_t(kWaitMax) : w);
            p.step = t.since_line + t.to_line;
        }
    }
    if (npend_ == kPending) {   // a burst: the latest wins the last place
        pend_[kPending - 1] = p;
    } else {
        pend_[npend_++] = p;
    }
    active_ = true;
}

void Loop::release(uint8_t note) {
    for (int i = 0; i < npend_; i++)
        if (pend_[i].note == note && pend_[i].held)   // let go before it started: a sixteenth (a live
            pend_[i].gate = pend_[i].step > 0 ? pend_[i].step : 1;   // jump on its line), else a frame
    if (gated_ && note_ == int(note) && run_ && env_stage_ != env_release) env_stage_ = env_release;
}

void Loop::release_all() {
    npend_ = 0;
    if (run_) env_stage_ = env_release;
}

void Loop::kill_all() {
    for (Head& h : h_) h = Head{};
    npend_ = 0;
    run_ = false;
    env_stage_ = env_off;
    env_ = 0.0f;
    gate_ = -1;
    s_ = nullptr;
    slot_ = -1;
    active_ = false;
}

int Loop::heads_on() const {
    int n = 0;
    for (const Head& h : h_) n += h.kind != off ? 1 : 0;
    return n;
}

void Loop::add_use(SampleUse& use) const {
    if (run_ && s_ != nullptr) use.set(slot_);
    for (const Head& h : h_)
        if (h.kind != off && h.s != nullptr) use.set(h.slot);
}

void Loop::render(float* l, float* r, int frames, bool stereo) {
    if (!active_) return;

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

    // The knobs and the tempo, once a block.
    if (run_ && s_ != nullptr) {
        const double was_len = len_;
        const int want_dir = play_ == LoopPlay::loop_rev || play_ == LoopPlay::gate_rev ? -1 : 1;
        gated_ = play_ == LoopPlay::gate || play_ == LoopPlay::gate_rev;
        if (want_dir != dir_ || sync_ != run_sync_) {   // turned round or another SYNC: same place
            const double at = src(u_);
            dir_ = want_dir;
            run_sync_ = sync_;
            region();
            double u = dir_ > 0 ? at - rs_ : rs_ + len_ - 1.0 - at;
            u = u < 0.0 ? 0.0 : (u >= len_ ? 0.0 : u);
            jump(u);
        } else {
            region();
            if (u_ >= len_) {
                jump(std::fmod(u_, len_));
            } else if (!pre_done_) {   // GRAIN, BEATS or the region may have moved
                seg_next_ = next_division(u_);
            }
        }
        (void)was_len;
        for (Head& h : h_) {
            if (h.kind == off || h.out) continue;
            h.rate = (h.kind == tape ? speed_ : pitch_) * double(dir_);
        }
    }

    const float fade_frames = 1.0f / fade_step_;
    int next = 0;
    for (int i = 0; i < frames; i++) {
        while (next < ndue && due[next].wait <= i) start(due[next++]);

        if (gate_ >= 0) {
            if (gate_ == 0) {
                if (gated_ && run_ && env_stage_ != env_release) env_stage_ = env_release;
                gate_ = -1;
            } else {
                gate_--;
            }
        }
        switch (env_stage_) {
            case env_attack:
                env_ += atk_step_;
                if (env_ >= 1.0f) {
                    env_ = 1.0f;
                    env_stage_ = env_hold;
                }
                break;
            case env_release:
                env_ *= rel_coef_;
                if (env_ < kEnvFloor) {
                    env_ = 0.0f;
                    env_stage_ = env_off;
                    run_ = false;
                    for (Head& h : h_) h = Head{};
                }
                break;
            case env_hold: case env_off: break;
        }
        level_ += 0.0113f * (level_to_ - level_);   // about 2 ms to a new velocity

        float sl = 0.0f, sr = 0.0f;
        for (Head& h : h_) {
            if (h.kind == off) continue;
            if (h.delay > 0) {
                if (h.out) h = Head{};
                else h.delay--;
                continue;
            }
            const SampleData& s = *h.s;
            float g = h.gain;
            if (h.win > 0) g *= hann(h.wpos, h.win);
            const double fl = std::floor(h.pos);
            const int64_t k = int64_t(fl);
            const float f = float(h.pos - fl);
            const int64_t last = int64_t(s.frames) - 1;
            const float a = hermite(s.data, k, f, last, s.channels, 0);
            const float b = s.channels == 2 ? hermite(s.data, k, f, last, s.channels, 1) : a;
            sl += g * a;
            sr += g * b;
            h.pos += h.rate;
            if (h.win > 0 && h.s == s_) {   // SMOOTH reads round the loop: past its end is its start
                if (h.pos >= rs_ + len_) h.pos -= len_;
                else if (h.pos < rs_) h.pos += len_;
            }
            if (h.out) {
                h.gain -= fade_step_;
                if (h.gain <= 0.0f) {
                    h = Head{};
                    continue;
                }
            } else if (h.in > 0.0f) {
                h.gain += h.in;
                if (h.gain >= 1.0f) {
                    h.gain = 1.0f;
                    h.in = 0.0f;
                }
            }
            if (h.win > 0 && ++h.wpos >= h.win) {
                h = Head{};
                continue;
            }
            if (h.limited && !h.out) {   // BEATS: out by the division's end
                const double left = (h.rate > 0.0 ? h.limit - h.pos : h.pos - h.limit) / std::fabs(h.rate);
                if (left <= double(fade_frames) * double(h.gain)) h.out = true;
            }
        }
        const float e = env_ * level_;
        if (stereo) {
            l[i] += e * sl;
            r[i] += e * sr;
        } else {
            l[i] += e * 0.5f * (sl + sr);
        }

        if (!run_) continue;
        if (run_sync_ != LoopSync::smooth && !pre_done_) {
            // The loop's start (REPITCH) or the next division (BEATS) 1 ms ahead: its head starts
            // now, fading in, so it is fully in when the timeline gets there.
            const double next_u = run_sync_ == LoopSync::beats ? seg_next_ : len_;
            const double frames_to = (next_u - u_) / speed_;
            if (frames_to <= double(pre_)) {
                fade_out_all();
                launch(next_u >= len_ ? 0.0 : next_u, false, frames_to < 1.0 ? 1.0 : frames_to);
                pre_done_ = true;
            }
        }
        u_ += speed_;
        if (u_ >= len_) {   // round the loop
            while (u_ >= len_) u_ -= len_;
            seg_next_ = next_division(u_);
            pre_done_ = false;
        } else if (run_sync_ == LoopSync::beats && u_ >= seg_next_) {   // into the next division
            seg_next_ = next_division(u_);
            pre_done_ = false;
        }
        if (run_sync_ == LoopSync::smooth && --launch_in_ <= 0) {
            launch(u_, false, 0.0);
            launch_in_ = grain_out_ / 2;
        }
    }
    while (next < ndue) start(due[next++]);   // never: every due trig is inside the block

    bool busy = run_ || npend_ > 0;
    for (const Head& h : h_) busy = busy || h.kind != off;
    active_ = busy;
}

void Loop::render_add(float* out, int frames) { render(out, nullptr, frames, false); }

void Loop::render_add_stereo(float* left, float* right, int frames) { render(left, right, frames, true); }

}  // namespace kern::mach
