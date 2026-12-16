// KERN: SAMPLER (machines/sampler.hpp).
#include "sampler.hpp"

#include <algorithm>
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

// A shared bank of Hann-windowed sinc kernels, built once before rendering.
// At higher playback speeds the input cutoff tracks the output Nyquist limit.
// The tap count stays fixed even for extreme sample-rate or pitch ratios.
constexpr int kTaps = 16, kPhases = 64, kBanks = 24;
struct Lowpass {
    alignas(16) float taps[kPhases + 1][kTaps];
};
struct Kernels {
    Lowpass bank[kBanks];
    Kernels() {
        constexpr double pi = 3.141592653589793;
        for (int b = 0; b < kBanks; ++b) {
            const double scale = double(b + 1) / kBanks;
            const double cutoff = scale * (.94 + .06 * scale);
            for (int p = 0; p <= kPhases; ++p) {
                auto& row = bank[b].taps[p];
                double sum = 0.;
                for (int i = 0; i < kTaps; ++i) {
                    const double x = pi * (i - (kTaps/2 - 1) - double(p) / kPhases);
                    const double sinc = x == 0. ? cutoff : std::sin(x * cutoff) / x;
                    const double w = .5 + .5 * std::cos(x * (2. / kTaps));
                    row[i] = float(w * sinc);
                    sum += row[i];
                }
                for (float& tap : row) tap *= float(1. / sum); // unity DC gain
            }
        }
    }
};
const Kernels kernels;

inline const Lowpass* lowpass(double speed) {
    if (speed <= 1.) return nullptr;
    return &kernels.bank[std::max(1, int(kBanks / speed + .5)) - 1];
}

inline void filtered(const float* d, int64_t k, int64_t start, int64_t end, int ch,
                     const float* taps, float& a, float& b) {
    const int64_t first = k - (kTaps/2 - 1);
    a = b = 0.f;
    if (first < start || first + kTaps > end) {
        for (int j = 0; j < kTaps; ++j) {
            const auto idx = std::clamp(first + j, start, end - 1) * ch;
            a += taps[j] * d[idx];
            if (ch == 2) b += taps[j] * d[idx + 1];
        }
    } else {
        const float* x = d + first * ch;
        // Four independent accumulators keep the dot products vectorizable without fast-math.
        float left[4]{}, right[4]{};
        if (ch == 2) {
            for (int j = 0; j < kTaps; ++j) {
                left[j & 3] += taps[j] * x[2*j];
                right[j & 3] += taps[j] * x[2*j + 1];
            }
            b = (right[0] + right[1]) + (right[2] + right[3]);
        } else {
            for (int j = 0; j < kTaps; ++j) left[j & 3] += taps[j] * x[j];
        }
        a = (left[0] + left[1]) + (left[2] + left[3]);
    }
    if (ch != 2) b = a;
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

bool Sampler::setup(Voice& v, const Trig& t, int z, float zone_gain, const SampleKitLayer* layer, bool keys) {
    if (table_ == nullptr || map_.nzones == 0 || z < 0 || z >= map_.nzones) return false;
    const SampleZone& zone = map_.zones[z];
    // A kit's serial belongs to the parent slot, checked once at trigger time.
    const SampleData* s = layer ? layer->sample : table_->get(zone.slot);
    if (!s || s->kit || !s->data || s->frames < 2) return false;
    if (!layer && zone.serial != 0 && s->serial != zone.serial) return false;
    uint32_t rs = 0, re = s->frames;
    float semis = 0.0f;
    float start = start_;
    SamplerPlay play = play_;
    const PadVoice* edit = layer && !keys && kit_pads_ && t.note < 128 ? &kit_pads_[t.note] : nullptr;
    if (layer) {
        semis = layer->semis;
        if (edit) semis += float(edit->tune) + .01f * float(edit->fine);
        play = keys ? (s->has_loop ? SamplerPlay::loop : SamplerPlay::gate) : SamplerPlay::one_shot;
    } else if (rack_) {   // a pad plays its own sample at its own pitch
        semis = float(zone.pad.tune) + float(zone.pad.fine) * 0.01f;
        start = float(zone.pad.start) * (1.0f / 127.0f);
        play = (zone.pad.flags & kPadReverse) ? SamplerPlay::reverse : (zone.pad.flags & kPadGate) ? SamplerPlay::gate : SamplerPlay::one_shot;
    } else if (mode_ == SamplerMode::slice) {
        if (!sample_slice(*s, grid_, int(t.note) - 60, rs, re)) return false;
    } else {
        const int root = zone.root == kZoneFileRoot ? (s->root >= 0 ? s->root : 60) : int(zone.root);
        semis = float(int(t.note) - root);
    }
    const auto* shape = layer && shapes_ && t.note < 128 ? &shapes_[keys ? 128 : t.note] : nullptr;
    if (shape && shape->start) start = unit(shape->start);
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
    uint32_t loop_a = 0, loop_b = 0;
    if (shape && shape->loop_end > shape->loop_start) {
        loop_a = std::max(st, uint32_t(uint64_t(s->frames) * shape->loop_start / 127));
        loop_b = std::min(en, uint32_t(uint64_t(s->frames) * shape->loop_end / 127));
    }
    const bool custom_loop = loop_b > loop_a + 1;
    v.loop = custom_loop || play == SamplerPlay::loop;
    if (v.loop) {
        const bool file_loop = (keys || mode_ != SamplerMode::slice) && s->has_loop && s->loop_start >= st && s->loop_end < en;
        v.lstart = file_loop ? s->loop_start : st;
        v.lend = file_loop ? s->loop_end + 1 : en;
        if (custom_loop) {
            v.lstart = loop_a;
            v.lend = loop_b;
        }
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
    v.gated = play == SamplerPlay::gate || v.loop || (shape && shape->release);
    v.loop_once = v.loop && t.gate_frames == 0 && !t.held;
    v.gate = t.gate_frames == 0 ? -1 : int(t.gate_frames > uint32_t(kGateMax) ? kGateMax : t.gate_frames);
    v.edge_in = v.dir > 0 ? st > 0 : en < s->frames;
    v.edge_out = !v.loop && (v.dir > 0 ? en < s->frames : st > 0);
    v.pos = v.dir > 0 ? double(st) : double(en - 1);
    const float vel = float(t.velocity) * (1.0f / 127.0f);
    v.pitched = keys;
    v.velocity = vel;
    v.gain = (1.0f - vel_amt_ + vel_amt_ * vel * vel) * (t.accent ? 1.25f : 1.0f) * zone_gain;
    v.in = v.edge_in ? 0.0f : 1.0f;
    v.gain *= kit_trim_;
    if (layer) {
        float pan = layer->pan;
        v.choke_group = layer->choke;
        if (edit) {
            v.gain *= std::exp2(float(edit->level) / 6.0206f);
            pan = std::clamp(pan + float(edit->pan) / 63.f, -1.f, 1.f);
            if (edit->flags & kPadChokeMask) v.choke_group = edit->flags & kPadChokeMask;
            if (edit->decay) {
                v.pdec = true;
                v.pad_coef = coef_for_ms(10.f * std::exp2(8.f * unit(edit->decay)), rate_);
            }
        }
        if (pan != 0.f) width_gains(pan, v.pgl, v.pgr);
        if (keys) {
            // Imported normalized ADSR positions use the existing SAMPLER time curves.
            v.keygroup = true;
            const auto& env = layer->env;
            const float frames = .0005f * rate_ * std::exp2(12.f * env.attack);
            v.attack_step = env.attack <= 0.f || frames < 1.f ? 1.f : 1.f / frames;
            v.decay_coef = coef_for_ms(5.f * std::exp2(10.f * env.decay), rate_);
            v.sustain_level = env.sustain;
            v.release_coef = coef_for_ms(5.f * std::exp2(10.f * env.release), rate_);
        }
        if (shape) {
            v.send = unit(shape->send);
            if (shape->filter) {
                const float cutoff = 18000.f * std::exp2(-7.f * unit(shape->filter));
                v.filter = 1.f - std::exp(-6.2831853f * cutoff / rate_);
            }
            if (!keys && (shape->attack || shape->release)) {
                v.keygroup = true; // use voice-local ADSR
                v.attack_step = atk_step_;
                v.decay_coef = dec_coef_;
                v.sustain_level = sus_;
                v.release_coef = rel_coef_;
            }
            if (shape->attack)
                v.attack_step = std::min(1.f, 1.f / (.0005f * rate_ * std::exp2(12.f * unit(shape->attack))));
            if (shape->release)
                v.release_coef = coef_for_ms(5.f * std::exp2(10.f * unit(shape->release)), rate_);
            if (keys) {
                v.gain *= 1.f - unit(shape->expression) * (1.f - vel);
                if (shape->articulation == 1) { // short
                    const int cap = int(.09f * rate_);
                    if (v.gate < 0 || v.gate > cap) v.gate = cap;
                    v.release_coef = coef_for_ms(30.f, rate_);
                } else if (shape->articulation == 2) { // sustain
                    v.sustain_level = 1.f;
                    v.release_coef = std::max(v.release_coef, coef_for_ms(420.f, rate_));
                } else if (shape->articulation == 3) { // soft
                    v.attack_step = std::min(v.attack_step, 1.f / (.025f * rate_));
                    v.gain *= .7f;
                }
            }
        }
    }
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

void Sampler::schedule(const Trig& t, const SampleData& parent, const KeyPerformance& kp) {
    if (t.note >= 128) return;
    const auto& pad = parent.kit->notes[t.note];
    // An unmapped note must not displace a playable note of the same chord.
    bool playable = false;
    for (int i = 0; i < pad.count && i < 4; ++i) {
        const auto& layer = pad.layers[i];
        if (layer.lo <= t.velocity && t.velocity <= layer.hi && layer.gain > 0.f &&
            layer.sample && layer.sample->data && layer.sample->frames >= 2) playable = true;
    }
    if (!playable) return;
    const uint16_t frame = uint16_t(std::min(t.frame, uint32_t(kWaitMax)));
    int i = scheduled_;
    while (i && strikes_[i - 1].frame >= frame) --i;
    if (i == scheduled_ || strikes_[i].frame != frame) {
        if (scheduled_ == KERN_BLOCK_FRAMES) return; // more distinct offsets than a block
        for (int j = scheduled_; j > i; --j) strikes_[j] = strikes_[j - 1];
        ++scheduled_;
    }
    strikes_[i] = {parent.serial, t.gate_frames, frame, map_.zones[0].slot, t.note, t.velocity,
                   kp.mode, kp.glide, t.accent, t.held};
    active_ = true;
}

void Sampler::activate(const Strike& s) {
    if (!table_ || rack_ || map_.nzones != 1 || map_.zones[0].slot != s.slot) return;
    const auto* parent = table_->get(s.slot);
    const auto serial = map_.zones[0].serial;
    if (!parent || !parent->kit || parent->serial != s.serial || (serial && serial != s.serial)) return;
    KeyPerformance kp{};
    kp.mode = s.mode;
    kp.glide = s.glide;
    Trig t{};
    t.note = s.note;
    t.velocity = s.velocity;
    t.gate_frames = s.gate;
    t.accent = s.accent;
    t.held = s.held;
    trigger_kit(t, *parent->kit, &kp);
}

// The bank owns all children of a kit until the last voice releases the
// parent slot. The audio thread only visits this note's four possible layers.
void Sampler::trigger_kit(const Trig& t, const SampleKit& kit, const KeyPerformance* kp) {
    if (t.note >= 128) return;
    const auto& pad = kit.notes[t.note];
    Voice hits[4];
    int n = 0;
    const KitSwap* swap = kit_swaps_ && !kit.keygroup ? &kit_swaps_[t.note] : nullptr;
    if (swap && swap->serial && t.velocity >= swap->lo && t.velocity <= swap->hi) {
        const auto* replacement = table_->get(swap->slot);
        if (replacement && replacement->serial == swap->serial && !replacement->kit) {
            SampleKitLayer layer{replacement, 1, 127, 0.f, 1.f, 0.f};
            if (pad.count) layer.choke = pad.layers[0].choke;
            if (setup(hits[0], t, 0, 1.f, &layer)) hits[n++].slot = swap->slot;
        }
    }
    const bool replaced = n != 0;
    for (int i = 0; !replaced && i < pad.count && i < 4; ++i) {
        const auto& layer = pad.layers[i];
        if (t.velocity < layer.lo || t.velocity > layer.hi || layer.gain <= 0.f) continue;
        if (setup(hits[n], t, 0, layer.gain, &layer, kit.keygroup)) ++n;
    }
    if (!n) return;
    const int mode = shapes_ ? shapes_[kit.keygroup ? 128 : t.note].mode : 0;
    if (n > 1 && (mode == 1 || mode == 2)) {
        uint32_t pick = 0;
        if (mode == 1) pick = turns_[t.note]++;
        else {
            random_ ^= random_ << 13;
            random_ ^= random_ >> 17;
            random_ ^= random_ << 5;
            pick = random_;
        }
        hits[0] = hits[pick % unsigned(n)];
        n = 1;
    }
    if (kit.keygroup) {
        ++note_age_;
        for (int i = 0; i < n; ++i) hits[i].age = note_age_;
    }
    if (hits[0].choke_group) {
        for (auto& v : v_) {
            if (!v.busy() || v.note == int(t.note) || v.choke_group != hits[0].choke_group) continue;
            if (v.pending) v = Voice{};
            else v.choking = true;
        }
    }
    if (kp && (kp->mode || kp->glide)) {
        Voice* last = nullptr;
        for (auto& v : v_) {
            if (!v.pitched || !v.busy() || v.choking || v.stage == release_) continue;
            if (!last || note_age_ - v.age < note_age_ - last->age) last = &v;
        }
        if (last && kp->glide) {
            const int frames = std::max(1, int(.005f * rate_ * std::exp2(8.f * unit(kp->glide))));
            const double start = std::clamp(last->glide_ratio * std::exp2((last->note - int(t.note)) / 12.), 1./256., 256.);
            const double mul = std::exp(-std::log(start) / frames);
            for (int i = 0; i < n; ++i) {
                hits[i].glide_left = frames;
                hits[i].glide_ratio = start;
                hits[i].glide_mul = mul;
            }
        }
        if (kp->mode) {
            // A linked strike keeps the sounding envelope. Continue the playhead
            // only in the same region, otherwise crossfade into the new sample.
            const bool link = kp->mode == 2 && last && !last->pending;
            const bool resume = link && n == 1 && last->s == hits[0].s &&
                last->start == hits[0].start && last->end == hits[0].end;
            if (link) {
                for (int i = 0; i < n; ++i) {
                    hits[i].env = last->env;
                    hits[i].stage = last->stage;
                }
            }
            for (auto& v : v_) {
                if (!v.pitched || !v.busy() || (&v == last && resume)) continue;
                if (v.pending) v = Voice{};
                else v.choking = true;
            }
            if (resume) {
                auto& hit = hits[0];
                hit.pos = last->pos;
                hit.in = last->in;
                hit.lp_l = last->lp_l;
                hit.lp_r = last->lp_r;
                hit.wrapped = last->wrapped;
                *last = hit;
                return;
            }
        }
    }
    make_room(t, n, kp ? kp->steal : 0);
    for (int i = 0; i < n; ++i) {
        Voice& v = v_[pick_slot()];
        v = hits[i];
        v.pending = true;
        v.wait = int(t.frame > uint32_t(kWaitMax) ? uint32_t(kWaitMax) : t.frame);
    }
    active_ = true;
}

void Sampler::trigger(const Trig& t) {
    if (!rack_ && map_.nzones == 1 && table_) {
        const SampleZone& zone = map_.zones[0];
        const SampleData* parent = table_->get(zone.slot);
        if (parent && parent->kit) {
            if (zone.serial && zone.serial != parent->serial) return;
            const auto* kp = parent->kit->keygroup ? performance_ : nullptr;
            if (kp && kp->mode && t.frame) schedule(t, *parent, *kp);
            else trigger_kit(t, *parent->kit, kp);
            return;
        }
    }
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
    make_room(t, 1);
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

void Sampler::make_room(const Trig& t, int voices, int steal) {
    // Retrigger the whole pad once, so simultaneous layers do not choke one another.
    for (Voice& v : v_) {
        if (v.note != int(t.note) || v.choking || !v.busy()) continue;
        if (v.pending) v = Voice{};
        else v.choking = true;
    }
    const int excess = budget_voices() + voices - kVoices;
    for (int i = 0; i < excess; ++i) {
        float level = 0.0f;
        int q = -1;
        if (steal) {
            for (int j = 0; j < kSlots; ++j) {
                const auto& candidate = v_[j];
                if (!candidate.busy() || candidate.choking || !candidate.pitched) continue;
                const auto age = note_age_ - candidate.age;
                if (q < 0 || (steal == 1 ? age > note_age_ - v_[q].age : age < note_age_ - v_[q].age)) q = j;
            }
            if (q >= 0 && v_[q].pending) {
                v_[q] = Voice{};
                continue;
            }
        }
        if (q < 0) q = quietest_voice(level);
        if (q >= 0) v_[q].choking = true;
        else for (Voice& v : v_) if (v.pending) { v = Voice{}; break; }
    }
}

void Sampler::note_off(Voice& v) {
    if (v.stage != idle && v.stage != release_) v.stage = release_;
}

void Sampler::release(uint8_t note) {
    for (int i = 0; i < scheduled_; ++i) if (strikes_[i].note == note) strikes_[i].gate = 1;
    for (Voice& v : v_) {
        if (v.note != int(note) || !v.busy() || v.choking) continue;
        v.loop_once = false;
        if (!v.gated) continue;
        if (v.pending) v.gate = 1;   // let go one frame after it starts
        else note_off(v);
    }
}

void Sampler::release_all() {
    scheduled_ = 0;
    for (Voice& v : v_) {
        if (v.pending) v = Voice{};
        else note_off(v);
    }
}

void Sampler::kill_all() {
    for (Voice& v : v_) v = Voice{};
    active_ = false;
    scheduled_ = 0;
}

void Sampler::render_voice(Voice& v, float* l, float* r, int frames, bool stereo, int offset) {
    const SampleData& s = *v.s;
    const float* d = s.data;
    const int ch = s.channels;
    const int64_t last = int64_t(s.frames) - 1;
    double step = v.ratio * double(std::exp2(tune_ * (1.0f / 12.0f)) * pitch_mod_ratio());
    float gain = v.gain, send = v.send, filter = v.filter;
    float bright = 0.f;
    if (v.pitched && performance_) {
        const auto& kp = *performance_;
        auto route = [&](int dst) {
            return std::max(kp.pressure == dst ? pressure_ : 0.f, kp.wheel == dst ? wheel_ : 0.f);
        };
        gain *= 1.f - unit(kp.velocity_amp) * (1.f - v.velocity);
        gain *= 1.f + .6f * std::max(unit(kp.swell), route(2));
        if (kp.velocity_filter && v.velocity < 1.f) {
            const float cutoff = 18000.f * std::exp2(-8.f * unit(kp.velocity_filter) * (1.f - v.velocity));
            filter = std::min(filter > 0.f ? filter : 1.f, 1.f - std::exp(-6.2831853f * cutoff / rate_));
        }
        bright = std::max(unit(kp.bright), route(1));
        if (filter > 0.f) filter += bright * (1.f - filter);
        send = std::max(send, std::max(unit(kp.space), route(4)));
        const float vibrato = route(3);
        if (vibrato) step *= 1. + .015 * vibrato * std::sin(vibrato_phase_);
    }
    const float fade_frames = 1.0f / fade_step_;
    const float atk = v.keygroup ? v.attack_step : atk_step_;
    const float dec = v.keygroup ? v.decay_coef : dec_coef_;
    const float sus = v.keygroup ? v.sustain_level : sus_;
    const float rel = v.keygroup ? v.release_coef : rel_coef_;
    const double loop_len = double(v.lend) - double(v.lstart);
    const Lowpass* fixed = lowpass(step);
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
                v.env += atk;
                if (v.env >= 1.0f) {
                    v.env = 1.0f;
                    v.stage = decay;
                }
                break;
            case decay:
                v.env = sus + (v.env - sus) * dec;
                if (v.env - sus < kEnvFloor) {
                    v.env = sus;
                    v.stage = sustain;
                }
                break;
            case sustain: v.env = sus; break;
            case release_: v.env *= rel; break;
            case idle: break;
        }
        if (v.env < kEnvFloor && v.stage != attack) {
            v = Voice{};
            return;
        }
        float e = v.env * gain * v.in * v.cut;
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
        const Lowpass* kernel = v.glide_left ? lowpass(step * v.glide_ratio) : fixed;
        auto read = [&](int64_t pos, float& a, float& b) {
            if (kernel) {
                const auto* taps = kernel->taps[int(f * kPhases + .5f)];
                filtered(d, pos, v.start, v.end, ch, taps, a, b);
            } else {
                a = hermite(d, pos, f, last, ch, 0);
                b = ch == 2 ? hermite(d, pos, f, last, ch, 1) : a;
            }
        };
        float a, b;
        read(k, a, b);
        if (v.seam != 0) {
            const int64_t n = int64_t(loop_len);
            if (v.seam == 1 && v.wrapped && v.pos - double(v.lstart) < v.xf) {
                // After the wrap: the audio past the loop end goes on under the loop start, out.
                const float t = float((v.pos - double(v.lstart)) / v.xf);
                float l2, r2;
                read(k + n, l2, r2);
                a = a * t + l2 * (1.f - t);
                b = b * t + r2 * (1.f - t);
            } else if (v.seam == 2 && double(v.lend) - v.pos <= v.xf) {
                // Before the wrap: the audio before the loop start comes in, and goes on into it.
                const float t = 1.0f - float((double(v.lend) - v.pos) / v.xf);
                float l2, r2;
                read(k - n, l2, r2);
                a = a * (1.f - t) + l2 * t;
                b = b * (1.f - t) + r2 * t;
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
        if (bright > 0.f) {
            // A gentle high shelf works even when the imported keygroup has no filter.
            v.dark_l += .22f * (a - v.dark_l);
            a += .6f * bright * (a - v.dark_l);
            if (ch == 2) {
                v.dark_r += .22f * (b - v.dark_r);
                b += .6f * bright * (b - v.dark_r);
            }
        }
        if (filter > 0.f) {
            v.lp_l += filter * (a - v.lp_l);
            a = v.lp_l;
            if (ch == 2) {
                v.lp_r += filter * (b - v.lp_r);
                b = v.lp_r;
            }
        }
        if (send > 0.f && send_frames_) {
            if (!send_live_) {
                std::fill_n(send_, send_frames_, 0.f);
                send_live_ = true;
            }
            send_[i + offset] += .5f * e * send * (a * v.pgl + (ch == 2 ? b : a) * v.pgr);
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
        v.pos += double(v.dir) * step * v.glide_ratio;
        if (v.glide_left) v.glide_ratio = --v.glide_left ? v.glide_ratio * v.glide_mul : 1.;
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
    render(out, nullptr, frames);
}

void Sampler::render_add_stereo(float* left, float* right, int frames) {
    render(left, right, frames);
}

void Sampler::render(float* left, float* right, int frames) {
    send_live_ = false;
    send_frames_ = frames <= int(KERN_BLOCK_FRAMES) ? frames : 0;
    if (!active_ || frames <= 0) return;
    if (performance_ && (performance_->pressure == 3 || performance_->wheel == 3)) {
        vibrato_phase_ += 6.2831853f * 5.2f * float(frames) / rate_;
        if (vibrato_phase_ >= 6.2831853f) vibrato_phase_ -= 6.2831853f;
    }
    int pos = 0, taken = 0;
    while (pos < frames) {
        if (taken < scheduled_ && strikes_[taken].frame == pos) activate(strikes_[taken++]);
        const int stop = taken < scheduled_ ? std::min(frames, int(strikes_[taken].frame)) : frames;
        const int span = stop - pos;
        bool busy = false;
        for (auto& v : v_) {
            if (!v.busy()) continue;
            int off = pos;
            if (v.pending) {
                if (v.wait >= span) {
                    v.wait -= span;
                    busy = true;
                    continue;
                }
                off += v.wait;
                v.pending = false;
                v.wait = 0;
                if (v.stage == idle) v.stage = attack;
            }
            render_voice(v, left + off, right ? right + off : nullptr, pos + span - off, right != nullptr, off);
            busy = busy || v.busy();
        }
        active_ = busy;
        pos = stop;
    }
    // A caller may render the block in smaller pieces.
    scheduled_ -= taken;
    for (int i = 0; i < scheduled_; ++i) {
        strikes_[i] = strikes_[i + taken];
        strikes_[i].frame -= frames;
    }
    if (scheduled_) active_ = true;
}

int Sampler::budget_voices() const {
    int n = 0;
    for (const Voice& v : v_) n += v.busy() && !v.choking ? 1 : 0;
    return n;
}

bool Sampler::would_add_voice(uint8_t note) const {
    if (performance_ && performance_->mode && budget_voices()) return false;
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
    for (int i = 0; i < scheduled_; ++i) use.set(strikes_[i].slot);
    for (const Voice& v : v_)
        if (v.busy() && v.s != nullptr) use.set(v.slot);
}

int Sampler::sounding_voices() const {
    int n = 0;
    for (const Voice& v : v_) n += v.stage != idle ? 1 : 0;
    return n;
}

}  // namespace kern::mach
