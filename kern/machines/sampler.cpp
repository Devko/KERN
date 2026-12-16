// KERN: SAMPLER (machines/sampler.hpp).
#include "sampler.hpp"

#include <cmath>

namespace kern::mach {

namespace {

constexpr float kEnvFloor = 1e-4f;            // -80 dB: an envelope this low has ended
constexpr float kLn1000 = 6.907755f;          // a decay or release reaches -60 dB in its time
constexpr int kWaitMax = 65535;
constexpr int kGateMax = 14400000;

const char* const kNames[12] = {"TUNE", "FINE", "MODE", "SLICES", "", "", "", "",
                                "START", "LENGTH", "PLAY", "VEL>LEVEL"};

float unit(uint8_t b) { return float(b) * (1.0f / 127.0f); }

float coef_for_ms(float ms, float rate) {
    const float n = ms * 0.001f * rate;
    return n < 1.0f ? 0.0f : std::exp(-kLn1000 / n);
}

inline float at(const float* d, int64_t k, int64_t last, int ch, int c) {
    k = k < 0 ? 0 : (k > last ? last : k);
    return d[k * ch + c];
}

// 4-point, 3rd-order Hermite at frame i + f.
inline float hermite(const float* d, int64_t i, float f, int64_t last, int ch, int c) {
    const float xm = at(d, i - 1, last, ch, c), x0 = at(d, i, last, ch, c);
    const float x1 = at(d, i + 1, last, ch, c), x2 = at(d, i + 2, last, ch, c);
    const float c1 = 0.5f * (x1 - xm);
    const float c2 = xm - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}

}  // namespace

void Sampler::init(float sample_rate) {
    rate_ = sample_rate > 1000.0f ? sample_rate : 44100.0f;
    fade_step_ = 1.0f / (0.002f * rate_);
    declick_ = std::exp(-1.0f / (kDeclickMs * 0.001f * rate_));
    kill_all();
    TrackParams p{};
    p.v[0] = 64; p.v[1] = 64; p.v[9] = 127; p.v[11] = 64;
    p.v[26] = 127; p.v[27] = 40;
    prepare(p);
}

void Sampler::prepare(const TrackParams& p) {
    tune_ = float(int(p.v[0]) * 49 / 128 - 24) + (float(p.v[1]) - 64.0f) * (0.5f / 64.0f);
    mode_ = SamplerMode(int(p.v[2]) * kSamplerModes / 128);
    grid_ = kSamplerGrid[int(p.v[3]) * kSamplerGrids / 128];
    start_ = unit(p.v[8]);
    length_ = p.v[9] == 0 ? 1.0f / 127.0f : unit(p.v[9]);
    play_ = SamplerPlay(int(p.v[10]) * kSamplerPlays / 128);
    if (rack_) {   // the pads say how they play; the knobs' bytes for MODE .. PLAY are not mapped
        mode_ = SamplerMode::multi;
        grid_ = 0;
        start_ = 0.0f;
        length_ = 1.0f;
        play_ = SamplerPlay::one_shot;
    }
    vel_amt_ = unit(p.v[11]);
    if (p.v[24] == 0) {
        atk_step_ = 1.0f;   // no attack: a drum's first sample as it is
    } else {
        const float n = 0.5f * std::exp2(12.0f * unit(p.v[24])) * 0.001f * rate_;
        atk_step_ = n < 1.0f ? 1.0f : 1.0f / n;
    }
    dec_coef_ = coef_for_ms(5.0f * std::exp2(10.0f * unit(p.v[25])), rate_);
    sus_ = unit(p.v[26]);
    rel_coef_ = coef_for_ms(5.0f * std::exp2(10.0f * unit(p.v[27])), rate_);
}

const char* Sampler::param_name(int index) const {
    return index >= 0 && index < 12 ? kNames[index] : "";
}

bool Sampler::setup(Voice& v, const Trig& t, int z, float zone_gain) {
    if (table_ == nullptr || map_.nzones == 0 || z < 0 || z >= map_.nzones) return false;
    const SampleZone& zone = map_.zones[z];
    const SampleData* s = table_->get(zone.slot);
    if (s == nullptr || s->data == nullptr || s->frames < 2) return false;
    if (zone.serial != 0 && s->serial != zone.serial) return false;   // the slot was reloaded since
    uint32_t rs = 0, re = s->frames;
    float semis = 0.0f;
    float start = start_;
    SamplerPlay play = play_;
    if (rack_) {   // a pad plays its own sample at its own pitch
        semis = float(zone.pad.tune) + float(zone.pad.fine) * 0.01f;
        start = float(zone.pad.start) * (1.0f / 127.0f);
        play = (zone.pad.flags & kPadReverse) ? SamplerPlay::reverse : (zone.pad.flags & kPadGate) ? SamplerPlay::gate : SamplerPlay::one_shot;
    } else if (mode_ == SamplerMode::slice) {
        if (!sample_slice(*s, grid_, int(t.note) - 60, rs, re)) return false;
    } else {
        const int root = zone.root == kZoneFileRoot ? (s->root >= 0 ? s->root : 60) : int(zone.root);
        semis = float(int(t.note) - root);
    }
    uint32_t st = rs + uint32_t(start * float(re - rs));
    if (preview_end_ && preview_end_ <= re && preview_first_ < preview_end_) {
        st = preview_first_;
        re = preview_end_;
    }
    if (st >= re) st = re - 1;
    uint32_t en = st + uint32_t(length_ * float(re - st) + 0.5f);
    if (en <= st) en = st + 1;
    if (en > re) en = re;

    v = Voice{};
    v.s = s;
    v.slot = zone.slot;
    v.note = int(t.note);
    v.ratio = double(s->rate) / double(rate_) * double(std::exp2(semis / 12.0f));
    v.dir = play == SamplerPlay::reverse ? -1 : 1;
    v.start = st;
    v.end = en;
    v.loop = play == SamplerPlay::loop;
    if (v.loop) {
        const bool file_loop = mode_ != SamplerMode::slice && s->has_loop && s->loop_start >= st && s->loop_end < en;
        v.lstart = file_loop ? s->loop_start : st;
        v.lend = file_loop ? s->loop_end + 1 : en;
        // The seam (review AU-10): kSeamMs of crossfade, at most half the loop; audio past the
        // loop end first, else audio before the loop start, else a decaying step.
        const double len = double(v.lend) - double(v.lstart);
        double xf = double(kSeamMs) * 0.001 * double(s->rate);
        if (xf > 0.5 * len) xf = 0.5 * len;
        if (xf >= 2.0) {
            v.xf = xf;
            if (double(v.lend) + xf + 2.0 <= double(s->frames)) v.seam = 1;
            else if (double(v.lstart) >= xf + 1.0) v.seam = 2;
            else v.seam = 3;
        }
    }
    v.gated = play == SamplerPlay::gate || play == SamplerPlay::loop;
    v.loop_once = v.loop && t.gate_frames == 0 && !t.held;
    v.gate = t.gate_frames == 0 ? -1 : int(t.gate_frames > uint32_t(kGateMax) ? kGateMax : t.gate_frames);
    v.edge_in = v.dir > 0 ? st > 0 : en < s->frames;
    v.edge_out = !v.loop && (v.dir > 0 ? en < s->frames : st > 0);
    v.pos = v.dir > 0 ? double(st) : double(en - 1);
    const float vel = float(t.velocity) * (1.0f / 127.0f);
    v.gain = (1.0f - vel_amt_ + vel_amt_ * vel * vel) * (t.accent ? 1.25f : 1.0f) * zone_gain;
    v.in = v.edge_in ? 0.0f : 1.0f;
    if (rack_) {
        v.gain *= std::exp2(float(zone.pad.level) * (1.0f / 6.0206f));   // dB
        if (zone.pad.pan != 0) {   // constant power, 1 and 1 in the middle
            const float a = (float(zone.pad.pan) + 63.0f) * (1.5707963f / 126.0f);
            v.pgl = 1.4142135f * std::cos(a);
            v.pgr = 1.4142135f * std::sin(a);
        }
        if (zone.pad.decay != 0) {   // 10 ms .. 2.6 s to -60 dB
            v.pdec = true;
            v.pad_coef = coef_for_ms(10.0f * std::exp2(8.0f * unit(zone.pad.decay)), rate_);
        }
        v.choke_group = uint8_t(zone.pad.flags & kPadChokeMask);
    }
    return true;
}

int Sampler::pick_slot(int avoid) {
    for (int i = 0; i < kSlots; i++)
        if (i != avoid && !v_[i].busy()) return i;
    // Every slot busy: the fading voice that is quietest now (its level, not how far its fade
    // got) is cut short (review AU-11; kSlots makes this rare).
    int pick = avoid == 0 ? 1 : 0;
    float lowest = 1e9f;
    for (int i = 0; i < kSlots; i++) {
        const Voice& v = v_[i];
        if (i == avoid || !v.choking) continue;
        const float level = v.env * v.gain * v.in * v.cut;
        if (level < lowest) {
            pick = i;
            lowest = level;
        }
    }
    return pick;
}

void Sampler::audition_region(const Trig& t, uint32_t first, uint32_t end) {
    preview_first_ = first;
    preview_end_ = end;
    trigger(t);
    preview_first_ = preview_end_ = 0;
}

void Sampler::trigger(const Trig& t) {
    Voice nv, nv2;
    bool second = false;
    if (rack_) {   // the pad whose note it is
        const int z = sample_zone_pad(map_, int(t.note));
        if (z < 0 || !setup(nv, t, z, 1.0f)) return;
        if (nv.choke_group != 0)   // the pads of its group stop (a closed hat cuts the open one)
            for (Voice& v : v_) {
                if (!v.busy() || v.choking || v.choke_group != nv.choke_group || v.note == int(t.note)) continue;
                if (v.pending) v = Voice{};
                else v.choking = true;
            }
    } else if (mode_ == SamplerMode::multi) {   // round robin and the layers' crossfade (sample_zone_pick)
        if (table_ == nullptr || map_.nzones == 0) return;
        const ZonePick pk = sample_zone_pick(map_, int(t.note), int(t.velocity), rr_);
        if (pk.n == 0) return;
        if (!setup(nv, t, pk.zone[0], pk.gain[0])) return;
        if (pk.n == 2) second = setup(nv2, t, pk.zone[1], pk.gain[1]);
    } else if (!setup(nv, t, 0, 1.0f)) {
        return;
    }
    // The same note again: the old one is cut (2 ms), as a drum machine retriggers.
    for (Voice& v : v_) {
        if (v.note != int(t.note) || v.choking || !v.busy()) continue;
        if (v.pending) v = Voice{};   // never started
        else v.choking = true;
    }
    if (budget_voices() >= kVoices) {
        float level = 0.0f;
        const int q = quietest_voice(level);
        if (q >= 0) v_[q].choking = true;
        else for (Voice& v : v_) if (v.pending) { v = Voice{}; break; }
    }
    const int i = pick_slot();
    v_[i] = nv;
    v_[i].pending = true;
    v_[i].wait = int(t.frame > uint32_t(kWaitMax) ? uint32_t(kWaitMax) : t.frame);
    if (second) {   // the other layer of a crossfade: a voice of its own, released with the note
        const int j = pick_slot(i);   // never the first layer's slot, also at full polyphony
        v_[j] = nv2;
        v_[j].pending = true;
        v_[j].wait = v_[i].wait;
    }
    active_ = true;
}

void Sampler::note_off(Voice& v) {
    if (v.stage != idle && v.stage != release_) v.stage = release_;
}

void Sampler::release(uint8_t note) {
    for (Voice& v : v_) {
        if (v.note != int(note) || !v.busy() || v.choking) continue;
        v.loop_once = false;
        if (!v.gated) continue;
        if (v.pending) v.gate = 1;   // let go one frame after it starts
        else note_off(v);
    }
}

void Sampler::release_all() {
    for (Voice& v : v_) {
        if (v.pending) v = Voice{};
        else note_off(v);
    }
}

void Sampler::kill_all() {
    for (Voice& v : v_) v = Voice{};
    active_ = false;
}

void Sampler::render_voice(Voice& v, float* l, float* r, int frames, bool stereo) {
    const SampleData& s = *v.s;
    const float* d = s.data;
    const int ch = s.channels;
    const int64_t last = int64_t(s.frames) - 1;
    const double step = v.ratio * double(std::exp2(tune_ * (1.0f / 12.0f)) * pitch_mod_ratio());
    const float fade_frames = 1.0f / fade_step_;
    const double loop_len = double(v.lend) - double(v.lstart);
    for (int i = 0; i < frames; i++) {
        if (v.gate >= 0) {
            if (v.gate == 0) {
                if (v.gated) note_off(v);
                v.gate = -1;
            } else {
                v.gate--;
            }
        }
        switch (v.stage) {
            case attack:
                v.env += atk_step_;
                if (v.env >= 1.0f) {
                    v.env = 1.0f;
                    v.stage = decay;
                }
                break;
            case decay:
                v.env = sus_ + (v.env - sus_) * dec_coef_;
                if (v.env - sus_ < kEnvFloor) {
                    v.env = sus_;
                    v.stage = sustain;
                }
                break;
            case sustain: v.env = sus_; break;
            case release_: v.env *= rel_coef_; break;
            case idle: break;
        }
        if (v.env < kEnvFloor && v.stage != attack) {
            v = Voice{};
            return;
        }
        float e = v.env * v.gain * v.in * v.cut;
        if (v.pdec) {
            v.pad_env *= v.pad_coef;
            if (v.pad_env < kEnvFloor) {
                v = Voice{};
                return;
            }
            e *= v.pad_env;
        }
        if (v.in < 1.0f) v.in = v.in + fade_step_ < 1.0f ? v.in + fade_step_ : 1.0f;
        if (v.choking) {
            v.cut -= fade_step_;
            if (v.cut <= 0.0f) {
                v = Voice{};
                return;
            }
        }
        if (v.edge_out) {
            const double left = v.dir > 0 ? (double(v.end) - v.pos) / step : (v.pos - double(v.start) + 1.0) / step;
            if (left < double(fade_frames)) e *= float(left) / fade_frames;
        }
        const double fl = std::floor(v.pos);
        const int64_t k = int64_t(fl);
        const float f = float(v.pos - fl);
        float a = hermite(d, k, f, last, ch, 0);
        float b = ch == 2 ? hermite(d, k, f, last, ch, 1) : a;
        if (v.seam != 0) {
            const int64_t n = int64_t(loop_len);
            if (v.seam == 1 && v.wrapped && v.pos - double(v.lstart) < v.xf) {
                // After the wrap: the audio past the loop end goes on under the loop start, out.
                const float t = float((v.pos - double(v.lstart)) / v.xf);
                a = a * t + hermite(d, k + n, f, last, ch, 0) * (1.0f - t);
                if (ch == 2) b = b * t + hermite(d, k + n, f, last, ch, 1) * (1.0f - t);
            } else if (v.seam == 2 && double(v.lend) - v.pos <= v.xf) {
                // Before the wrap: the audio before the loop start comes in, and goes on into it.
                const float t = 1.0f - float((double(v.lend) - v.pos) / v.xf);
                a = a * (1.0f - t) + hermite(d, k - n, f, last, ch, 0) * t;
                if (ch == 2) b = b * (1.0f - t) + hermite(d, k - n, f, last, ch, 1) * t;
            } else if (v.seam == 3) {
                if (v.stepped) {   // the first frame after a wrap: start from where it was
                    v.jump[0] = v.prev[0] - a;
                    v.jump[1] = v.prev[1] - b;
                    v.stepped = false;
                }
                a += v.jump[0];
                b += v.jump[1];
                v.jump[0] *= declick_;
                v.jump[1] *= declick_;
                v.prev[0] = a;
                v.prev[1] = b;
            }
        }
        if (ch == 2) {
            if (stereo) {
                l[i] += e * a * v.pgl;
                r[i] += e * b * v.pgr;
            } else {
                l[i] += e * 0.5f * (a + b);
            }
        } else {
            l[i] += e * a * v.pgl;
            if (stereo) r[i] += e * a * v.pgr;
        }
        v.pos += double(v.dir) * step;
        if (v.dir > 0) {
            if (v.loop) {
                if (v.pos >= double(v.lend) && loop_len >= 1.0) {
                    // One turn of the loop, then a modulo for a step longer than the loop (a
                    // 1-frame loop at a high note): the cost never grows with pitch (review AU-9).
                    v.pos -= loop_len;
                    if (v.pos >= double(v.lend))
                        v.pos = double(v.lstart) + std::fmod(v.pos - double(v.lstart), loop_len);
                    v.wrapped = true;
                    v.stepped = true;
                    if (v.loop_once) {
                        v.loop_once = false;
                        note_off(v);
                    }
                }
            } else if (v.pos >= double(v.end)) {
                v = Voice{};
                return;
            }
        } else if (v.pos < double(v.start)) {
            v = Voice{};
            return;
        }
    }
}

void Sampler::render_add(float* out, int frames) {
    if (!active_) return;
    bool busy = false;
    for (Voice& v : v_) {
        if (!v.busy()) continue;
        int off = 0;
        if (v.pending) {
            if (v.wait >= frames) {
                v.wait -= frames;
                busy = true;
                continue;
            }
            off = v.wait;
            v.pending = false;
            v.wait = 0;
            v.stage = attack;
        }
        render_voice(v, out + off, nullptr, frames - off, false);
        busy = busy || v.busy();
    }
    active_ = busy;
}

void Sampler::render_add_stereo(float* left, float* right, int frames) {
    if (!active_) return;
    bool busy = false;
    for (Voice& v : v_) {
        if (!v.busy()) continue;
        int off = 0;
        if (v.pending) {
            if (v.wait >= frames) {
                v.wait -= frames;
                busy = true;
                continue;
            }
            off = v.wait;
            v.pending = false;
            v.wait = 0;
            v.stage = attack;
        }
        render_voice(v, left + off, right + off, frames - off, true);
        busy = busy || v.busy();
    }
    active_ = busy;
}

int Sampler::budget_voices() const {
    int n = 0;
    for (const Voice& v : v_) n += v.busy() && !v.choking ? 1 : 0;
    return n;
}

bool Sampler::would_add_voice(uint8_t note) const {
    for (const Voice& v : v_)
        if (!v.pending && v.note == int(note) && v.busy() && !v.choking) return false;   // replaces itself
    return budget_voices() < kVoices;
}

int Sampler::quietest_voice(float& level) const {
    int pick = -1;
    for (int i = 0; i < kSlots; i++) {
        const Voice& v = v_[i];
        if (v.pending || v.stage == idle || v.choking) continue;
        const float l = v.env * v.gain;
        if (pick < 0 || l < level) {
            pick = i;
            level = l;
        }
    }
    return pick;
}

void Sampler::choke(int slot) {
    if (slot >= 0 && slot < kSlots && v_[slot].busy()) {
        if (v_[slot].pending) v_[slot] = Voice{};
        else v_[slot].choking = true;
    }
}

void Sampler::add_use(SampleUse& use) const {
    for (const Voice& v : v_)
        if (v.busy() && v.s != nullptr) use.set(v.slot);
}

int Sampler::sounding_voices() const {
    int n = 0;
    for (const Voice& v : v_) n += v.stage != idle ? 1 : 0;
    return n;
}

}  // namespace kern::mach
