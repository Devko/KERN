// MUTATE and GEN. core/vary.hpp has the design; the numbers below are starting points, to be tuned
// by ear on the unit (BACKLOG SQ12-SQ14).
#include "vary.hpp"

#include <cstring>

namespace kern {

namespace {

inline int clamp_int(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// The "lowbias32" finalizer, as the scheduler, ENERGY and GEN use it.
inline uint32_t mix32(uint32_t h) {
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

// A fixed draw in 0 .. n-1 for (seed, step, what). Multiply-shift, no modulo.
uint32_t draw(uint32_t seed, int step, uint32_t what, uint32_t n) {
    uint32_t h = mix32(seed ^ 0x3C6EF372u);
    h = mix32(h ^ (uint32_t(step) * 0xC2B2AE3Du + 0x27D4EB2Fu));
    h = mix32(h ^ (what * 0x9E3779B1u + 0x85EBCA6Bu));
    return uint32_t((uint64_t(h) * uint64_t(n)) >> 32);
}
// True with `permille` in 1000.
bool chance(uint32_t seed, int step, uint32_t what, int permille) {
    return permille > 0 && int(draw(seed, step, what, 1000)) < permille;
}

enum : uint32_t {
    kDrawMove = 1, kDrawMoveDir, kDrawDrop, kDrawVel, kDrawVelAmt, kDrawNote, kDrawNotePick, kDrawAccent,
    kDrawRoll, kDrawRollN, kDrawAdd, kDrawAddVel, kDrawAddNote,
    kDrawStyle = 32, kDrawExtra, kDrawGhost, kDrawRot, kDrawDeg, kDrawLen, kDrawSlide, kDrawProg, kDrawRange,
    kDrawFill, kDrawSnap, kDrawKind = 48,
    kDrawBar = 64,
};

// Where a step sits in a 16-step bar, as GEN counts it (core/energy.cpp position_class): 0 the one,
// 1 another beat, 2 an off-beat 8th, 3 a 16th.
int position_class(int step) {
    const int in_bar = step & 15;
    if (in_bar == 0) return 0;
    if ((in_bar & 3) == 0) return 1;
    if ((in_bar & 1) == 0) return 2;
    return 3;
}
// A position's weight in the groove, 0..100: what a drop spares and a move keeps.
constexpr int kWeight[4] = {100, 75, 45, 20};
// Where MUTATE adds hits, in %: the off-beat 8ths most, then the 16ths; the one and the beats are
// the kick's and are kept by the anchors anyway.
constexpr int kAddWeight[4] = {10, 25, 60, 40};
// How readily a role takes new hits, in 1000ths at amount 100 and add weight 100. Chords never: a
// chord made up from nothing is not a variation.
constexpr int kAppetite[int(VaryRole::count)] = {100, 120, 450, 350, 250, 200, 0};

bool melodic(VaryRole r) { return r == VaryRole::bass || r == VaryRole::lead || r == VaryRole::chord; }
bool plain_trig(const Step& s) { return s.trig() && s.cond == 0; }

// Length indices of length_steps() (core/params.cpp kLengthSteps).
constexpr uint8_t kLen1 = 4, kLen2 = 6, kLen8 = 10, kLen16 = 12;

// The key's pitch classes from the root up, as offsets 0..11. Returns how many.
int key_offsets(const GenKey& key, int* off) {
    uint16_t m = key.mask & 0xFFF;
    if (m == 0 || !(m & (1u << key.root))) {   // natural minor on the root
        m = 0;
        static constexpr int kMinor[7] = {0, 2, 3, 5, 7, 8, 10};
        for (int o : kMinor) m |= uint16_t(1u << ((key.root + o) % 12));
    }
    int n = 0;
    for (int o = 0; o < 12; o++)
        if (m & (1u << ((key.root + o) % 12))) off[n++] = o;
    return n;
}

// A velocity in lo..hi (STRATA's GEN draws each hit's velocity from a range per role and position).
int vrange(uint32_t seed, int step, int lo, int hi) { return lo + int(draw(seed, step, kDrawRange, uint32_t(hi - lo + 1))); }

// Where `note` sits in `key`: its degree counted from the key's root at or below it (a note off the
// key counts as the degree below it).
int key_degree(const GenKey& key, int note) {
    int off[12];
    const int n = key_offsets(key, off);
    const int rel = ((note - key.root % 12) % 12 + 12) % 12;
    int idx = 0;
    for (int i = 0; i < n; i++)
        if (off[i] <= rel) idx = i;
    return idx;
}

}  // namespace

VaryRole vary_role(EnergyTier tier, int note) {
    switch (tier) {
        case EnergyTier::kick: return VaryRole::kick;
        case EnergyTier::mid: return VaryRole::snare;
        case EnergyTier::hats: return VaryRole::hats;
        case EnergyTier::perc: return VaryRole::perc;
        case EnergyTier::pad: return VaryRole::chord;
        case EnergyTier::midi: return VaryRole::lead;
        default: return note < 52 ? VaryRole::bass : VaryRole::lead;
    }
}

const char* vary_role_name(VaryRole r) {
    static constexpr const char* k[int(VaryRole::count)] = {"KICK", "SNARE", "HATS", "PERC", "BASS", "LEAD", "CHORDS"};
    return int(r) < int(VaryRole::count) ? k[int(r)] : "LEAD";
}

bool vary_anchor(VaryRole role, int step) {
    const int in_bar = step & 15;
    if (in_bar == 0) return true;
    if (role == VaryRole::kick) return (in_bar & 3) == 0;
    if (role == VaryRole::snare) return in_bar == 4 || in_bar == 12;
    return false;
}

int gen_key_note(const GenKey& key, int near, int degree) {
    int off[12];
    const int n = key_offsets(key, off);
    near = clamp_int(near, 0, 127);
    const int root_note = near - ((near - key.root % 12) % 12 + 12) % 12;   // the key's root at or below
    const int oct = degree >= 0 ? degree / n : -((-degree + n - 1) / n);
    const int idx = degree - oct * n;
    return clamp_int(root_note + 12 * oct + off[idx], 0, 127);
}

// --- MUTATE -------------------------------------------------------------------------------------

void mutate_track(const TrackPattern& in, TrackPattern& out, VaryRole role, uint32_t seed, int amount) {
    out = in;
    amount = clamp_int(amount, 0, 100);
    if (amount == 0) return;
    const int len = clamp_int(in.length, 1, kTrackSteps);

    // The track's own notes: what a melodic note change picks from, so it stays in the line's key.
    uint8_t notes[16];
    int nnotes = 0;
    for (int s = 0; s < len; s++) {
        if (!in.steps[s].trig()) continue;
        bool seen = false;
        for (int i = 0; i < nnotes; i++) seen = seen || notes[i] == in.steps[s].note;
        if (!seen && nnotes < 16) notes[nnotes++] = in.steps[s].note;
    }

    uint64_t touched = 0;   // steps a move filled or emptied: not looked at again
    for (int s = 0; s < len; s++) {
        if ((touched >> s) & 1u) continue;
        Step st = out.steps[s];
        if (!plain_trig(st)) continue;
        const int w = kWeight[position_class(s)];
        const bool anchor = vary_anchor(role, s);
        // A drop: weak positions first. Never an anchor.
        if (!anchor && chance(seed, s, kDrawDrop, amount * (100 - w) * 3 / 100)) {
            out.steps[s] = Step{};
            touched |= 1ull << s;
            continue;
        }
        // The details: velocity, note, accent, a roll on hats.
        if (chance(seed, s, kDrawVel, amount * 6)) {
            const int span = 4 + amount * 26 / 100;
            const int d = int(draw(seed, s, kDrawVelAmt, uint32_t(2 * span + 1))) - span;
            st.velocity = uint8_t(clamp_int(int(st.velocity) + d, 1, 127));
        }
        if (melodic(role) && chance(seed, s, kDrawNote, amount * (role == VaryRole::chord ? 2 : 4))) {
            const uint32_t pick = draw(seed, s, kDrawNotePick, 4);
            if (nnotes >= 2 && pick != 0) {
                int i = int(draw(seed, s, kDrawNotePick + 100, uint32_t(nnotes - 1)));
                if (notes[i] == st.note) i = nnotes - 1;   // another of the track's notes
                st.note = notes[i];
            } else {   // an octave: up on a bass, elsewhere towards the middle of the line's notes
                int lo = 127, hi = 0;
                for (int i = 0; i < nnotes; i++) {
                    lo = notes[i] < lo ? notes[i] : lo;
                    hi = notes[i] > hi ? notes[i] : hi;
                }
                const int dir = role == VaryRole::bass || 2 * int(st.note) <= lo + hi ? 12 : -12;
                const int n = int(st.note) + dir;
                st.note = uint8_t(n >= 0 && n <= 127 ? n : int(st.note) - dir);
            }
        }
        if (chance(seed, s, kDrawAccent, amount)) st.flags ^= kStepAccent;
        if (role == VaryRole::hats && st.retrig <= 1 && chance(seed, s, kDrawRoll, amount * 8 / 10)) {
            st.retrig = uint8_t(2 + draw(seed, s, kDrawRollN, 2));
            st.retrig_mode = 2;   // 1/32, flat
        }
        out.steps[s] = st;
        // A move to a free neighbour: one step on drums, up to two on lines. Never an anchor.
        if (!anchor && chance(seed, s, kDrawMove, amount * 3)) {
            const int reach = melodic(role) ? 2 : 1;
            const uint32_t r = draw(seed, s, kDrawMoveDir, uint32_t(2 * reach));
            const int d = r < uint32_t(reach) ? -int(r) - 1 : int(r) - reach + 1;
            const int to = s + d;
            if (to >= 0 && to < len && out.steps[to].empty() && !vary_anchor(role, to)) {
                out.steps[to] = st;
                out.steps[s] = Step{};
                touched |= (1ull << s) | (1ull << to);
            }
        }
    }

    // New hits on empty steps, each a copy of the plain trig before it in the input.
    for (int s = 0; s < len; s++) {
        if (!in.steps[s].empty() || !out.steps[s].empty() || ((touched >> s) & 1u)) continue;
        const int ch = amount * kAddWeight[position_class(s)] * kAppetite[int(role)] / 10000;
        if (!chance(seed, s, kDrawAdd, ch)) continue;
        int src = -1;
        for (int k = 1; k <= len && src < 0; k++) {
            const int i = (s - k + len) % len;
            if (plain_trig(in.steps[i]) && in.steps[i].prob > 0) src = i;
        }
        if (src < 0) continue;
        Step st = in.steps[src];
        st.retrig = 0;
        st.retrig_mode = 0;
        st.micro = 0;
        if (!melodic(role)) {   // a ghost: 55-80 % of its source
            const int pct = 55 + int(draw(seed, s, kDrawAddVel, 26));
            st.velocity = uint8_t(clamp_int(int(st.velocity) * pct / 100, 1, 127));
            st.flags &= uint8_t(~kStepAccent);
        } else if (nnotes > 0) {
            st.note = notes[draw(seed, s, kDrawAddNote, uint32_t(nnotes))];
        }
        out.steps[s] = st;
    }

    // A track that had trigs never comes out silent: the strongest plain trig comes back.
    bool any_in = false, any_out = false;
    for (int s = 0; s < len; s++) {
        any_in = any_in || in.steps[s].trig();
        any_out = any_out || out.steps[s].trig();
    }
    if (any_in && !any_out) {
        int best = -1;
        for (int s = 0; s < len; s++)
            if (in.steps[s].trig() && (best < 0 || kWeight[position_class(s)] > kWeight[position_class(best)])) best = s;
        out.steps[best] = in.steps[best];
    }
}

// --- MUTATE's kinds ------------------------------------------------------------------------------

void mutate_kind(const TrackPattern& in, TrackPattern& out, VaryRole role, MutateKind kind, const GenKey& key,
                 uint32_t seed, int amount) {
    if (kind == MutateKind::mix || int(kind) >= kMutateKinds) {
        mutate_track(in, out, role, seed, amount);
        return;
    }
    out = in;
    amount = clamp_int(amount, 0, 100);
    const int len = clamp_int(in.length, 1, kTrackSteps);
    const uint32_t what = kDrawKind + uint32_t(kind);
    if (kind == MutateKind::rotate_l || kind == MutateKind::rotate_r) {   // the whole part, at any amount
        const int d = kind == MutateKind::rotate_r ? 1 : len - 1;
        for (int s = 0; s < len; s++) out.steps[(s + d) % len] = in.steps[s];
        return;
    }
    if (amount == 0) return;
    const int moves = 1 + amount * ((len + 15) / 16) * 3 / 100;
    if (kind == MutateKind::denser) {
        for (int m = 0; m < moves; m++) {
            int best = -1, best_score = -1;
            for (int s = 0; s < len; s++) {
                if (!out.steps[s].empty()) continue;
                const int score = kAddWeight[position_class(s)] * 1000 + int(draw(seed, s, what, 1000));
                if (score > best_score) { best = s; best_score = score; }
            }
            if (best < 0) break;
            int src = -1;
            for (int k = 1; k <= len && src < 0; k++) {
                const int i = (best - k + len) % len;
                if (plain_trig(in.steps[i]) && in.steps[i].prob > 0) src = i;
            }
            if (src < 0) break;   // nothing to copy from
            Step st = in.steps[src];
            st.retrig = 0;
            st.retrig_mode = 0;
            st.micro = 0;
            if (!melodic(role)) {
                const int pct = 55 + int(draw(seed, best, kDrawAddVel, 26));
                st.velocity = uint8_t(clamp_int(int(st.velocity) * pct / 100, 1, 127));
                st.flags &= uint8_t(~kStepAccent);
            }
            out.steps[best] = st;
        }
        return;
    }
    if (kind == MutateKind::sparser) {
        int trigs = 0;
        for (int s = 0; s < len; s++) trigs += out.steps[s].trig() ? 1 : 0;
        for (int m = 0; m < moves && trigs > 1; m++) {
            int worst = -1, worst_score = -1;
            for (int s = 0; s < len; s++) {
                if (!plain_trig(out.steps[s]) || vary_anchor(role, s)) continue;
                const int score = (100 - kWeight[position_class(s)]) * 1000 + int(draw(seed, s, what, 1000));
                if (score > worst_score) { worst = s; worst_score = score; }
            }
            if (worst < 0) break;
            out.steps[worst] = Step{};
            trigs--;
        }
        return;
    }
    // VELOCITY, MICRO, CHANCE, NOTES: every plain trig moved by a draw in -span..+span (0: not moved).
    const int full = kind == MutateKind::velocity ? 48 : kind == MutateKind::micro ? 23 : kind == MutateKind::chance ? 40 : 3;
    int span = (amount * full + 50) / 100;
    if (span < 1) span = 1;
    for (int s = 0; s < len; s++) {
        Step& st = out.steps[s];
        if (!plain_trig(st)) continue;
        const int d = int(draw(seed, s, what, uint32_t(2 * span + 1))) - span;
        if (d == 0) continue;
        switch (kind) {
            case MutateKind::velocity: st.velocity = uint8_t(clamp_int(int(st.velocity) + d, 1, 127)); break;
            case MutateKind::micro: st.micro = int8_t(clamp_int(int(st.micro) + d, -23, 23)); break;
            case MutateKind::chance:
                if (!vary_anchor(role, s)) st.prob = uint8_t(clamp_int(int(st.prob) + d, 1, 100));
                break;
            case MutateKind::notes:
                st.note = uint8_t(gen_key_note(key, st.note, key_degree(key, st.note) + d));
                break;
            default: break;
        }
    }
}

// --- GEN ----------------------------------------------------------------------------------------

namespace {

// One bar's writer: steps past the track's length are not written.
struct Bar {
    TrackPattern& tp;
    const Step& tmpl;
    int base;    // first step of the bar
    int len;     // the track's length
    Step* put(int s, int velocity) {
        const int at = base + s;
        if (s < 0 || s > 15 || at >= len) return nullptr;
        Step& st = tp.steps[at];
        st = tmpl;
        st.flags = uint8_t((tmpl.flags & (kStepSlide | kStepAccent)) | kStepTrig);
        st.nlocks = 0;
        st.cond = 0;
        st.micro = 0;
        st.retrig = 0;
        st.retrig_mode = 0;
        st.velocity = uint8_t(clamp_int(velocity, 1, 127));
        if (st.prob == 0) st.prob = 100;
        return &st;
    }
};

// Euclid: k hits spread over 16, rotated by `rot`; bit n = step n.
uint16_t euclid16(int k, int rot) {
    k = clamp_int(k, 0, 16);
    uint16_t m = 0;
    for (int i = 0; i < 16; i++)
        if (((i * k) % 16) < k) m |= uint16_t(1u << ((i + rot) & 15));
    return m;
}

void gen_kick(Bar& b, uint32_t seed, int d) {
    if (d < 20) {
        b.put(0, vrange(seed, 0, 112, 127));
        b.put(8, vrange(seed, 8, 112, 127));
    } else {
        for (int s = 0; s < 16; s += 4) b.put(s, vrange(seed, s, 112, 127));
    }
    static constexpr int kExtra[] = {14, 10, 7, 15, 3, 11, 6};
    const int extras = d * 3 / 100;   // 0..3 pickups
    for (int i = 0, placed = 0; i < 7 && placed < extras; i++) {
        const int s = kExtra[(i + int(draw(seed, 0, kDrawExtra, 7))) % 7];
        if (b.tp.steps[b.base + s].trig()) continue;
        if (b.put(s, vrange(seed, s, 80, 100))) placed++;
    }
}

void gen_snare(Bar& b, uint32_t seed, int d) {
    if (d >= 15) b.put(4, vrange(seed, 4, 105, 125));
    b.put(12, vrange(seed, 12, 105, 125));
    static constexpr int kGhost[] = {2, 3, 6, 7, 9, 10, 11, 14, 15};
    for (int s : kGhost)
        if (chance(seed, s, kDrawGhost, d * 25 / 10)) b.put(s, vrange(seed, s, 35, 60));
    if (d > 70 && chance(seed, 15, kDrawExtra, 300))
        if (Step* st = b.put(15, 70)) { st->retrig = 2; st->retrig_mode = 2; }
}

void gen_hats(Bar& b, uint32_t seed, int d) {
    // STRATA's ranges: the off-beat 8ths 95-115, the beats 70-90, the 16ths 45-75.
    static constexpr int kLo[4] = {70, 70, 95, 45}, kHi[4] = {90, 90, 115, 75};
    for (int s = 0; s < 16; s++) {
        const int pc = position_class(s);
        const int v = vrange(seed, s, kLo[pc], kHi[pc]);
        if (d < 34) {
            if (pc == 2) b.put(s, v);
        } else if (d <= 66) {
            if (pc <= 2) b.put(s, v);
            else if (chance(seed, s, kDrawExtra, (d - 34) * 20)) b.put(s, v);
        } else {
            Step* st = b.put(s, v);
            if (st && pc == 3 && chance(seed, s, kDrawRoll, (d - 66) * 6)) {
                st->retrig = uint8_t(2 + draw(seed, s, kDrawRollN, 2));
                st->retrig_mode = 2;
            }
        }
    }
}

void gen_perc(Bar& b, uint32_t seed, int d) {
    const uint16_t m = euclid16(3 + d * 6 / 100, int(draw(seed, 0, kDrawRot, 16)));
    static constexpr int kTune[] = {0, 0, 0, 7, -5, 12};
    for (int s = 0; s < 16; s++) {
        if (!((m >> s) & 1u)) continue;
        static constexpr int kLo[4] = {90, 90, 60, 55}, kHi[4] = {115, 115, 80, 85};   // STRATA's
        const int pc = position_class(s);
        if (Step* st = b.put(s, vrange(seed, s, kLo[pc], kHi[pc])))
            st->note = uint8_t(clamp_int(int(b.tmpl.note) + kTune[draw(seed, s, kDrawNote, 6)], 0, 127));
    }
}

// A line's velocity by position, and its accents: 35 % on the off-beat 8ths, 15 % on the 16ths.
int line_velocity(uint32_t seed, int s) {
    static constexpr int kLo[4] = {95, 90, 85, 75}, kHi[4] = {118, 112, 110, 100};
    const int pc = position_class(s);
    return vrange(seed, s, kLo[pc], kHi[pc]);
}
void line_accent(Step* st, uint32_t seed, int s) {
    const int pc = position_class(s);
    if (chance(seed, s, kDrawAccent, pc == 2 ? 350 : pc == 3 ? 150 : 0)) st->flags |= kStepAccent;
}

void gen_bass(Bar& b, uint32_t seed, int d, const GenKey& key) {
    uint16_t m;
    if (draw(seed, 0, kDrawStyle, 2) == 0) {   // the rolling off-beat bass, 16ths added with density
        m = 0x4444;   // steps 3, 7, 11, 15 (1-based): the off-beat 8ths
        for (int s = 3; s < 16; s += 4)
            if (chance(seed, s, kDrawExtra, d * 7)) m |= uint16_t(1u << s);
    } else {   // a spread line that leaves the one to the kick more often than not
        static constexpr int kRot[3] = {2, 3, 1};
        m = euclid16(3 + d * 7 / 100, kRot[draw(seed, 0, kDrawRot, 3)]);
    }
    static constexpr int kDeg[] = {0, 0, 0, 0, 0, 7, 4, 2, 6};   // mostly the root, then octave, 5th, 3rd, 7th
    for (int s = 0; s < 16; s++) {
        if (!((m >> s) & 1u)) continue;
        Step* st = b.put(s, line_velocity(seed, s));
        if (!st) continue;
        // The root on the one more often than not (STRATA: 60 %).
        const int deg = s == 0 && chance(seed, s, kDrawSnap, 600) ? 0 : kDeg[draw(seed, s, kDrawDeg, 9)];
        st->note = uint8_t(gen_key_note(key, b.tmpl.note, deg));
        if (chance(seed, s, kDrawSlide, 120)) st->flags |= kStepSlide;
        line_accent(st, seed, s);
    }
}

void gen_lead(Bar& b, uint32_t seed, int d, const GenKey& key) {
    const uint16_t m = euclid16(3 + d * 6 / 100, int(draw(seed, 0, kDrawRot, 16)));
    static constexpr int kStart[3] = {0, 2, 4};          // root, 3rd, 5th
    static constexpr int kWalk[8] = {-2, -1, -1, 0, 1, 1, 2, 3};
    int deg = kStart[draw(seed, 0, kDrawDeg, 3)];
    for (int s = 0; s < 16; s++) {
        if (!((m >> s) & 1u)) continue;
        Step* st = b.put(s, line_velocity(seed, s));
        if (!st) continue;
        deg += kWalk[draw(seed, s, kDrawDeg, 8)];
        if (deg > 9) deg = 18 - deg;    // reflected at the range's edges (STRATA), not held there
        if (deg < -2) deg = -4 - deg;
        if (s == 0 && chance(seed, s, kDrawSnap, 600)) deg = 0;   // the root on the one
        line_accent(st, seed, s);
        st->note = uint8_t(gen_key_note(key, b.tmpl.note, deg));
        st->length = draw(seed, s, kDrawLen, 3) == 0 ? kLen2 : kLen1;
        if (chance(seed, s, kDrawSlide, 100)) st->flags |= kStepSlide;
    }
}

// Chords: the degree of each bar's chord, from a few short progressions (i, VI, iv, v, III in
// minor); the last two are STRATA's.
constexpr int kProgCount = 6;
constexpr int kProgressions[kProgCount][4] = {{0, 0, 0, 0}, {0, 5, 3, 4}, {0, 3, 4, 0},
                                              {0, 5, 0, 4}, {0, 5, 0, 3}, {0, 2, 5, 4}};

void gen_chord(Bar& b, uint32_t seed, int d, const GenKey& key, int bar) {
    const int* prog = kProgressions[draw(seed, 0, kDrawProg, kProgCount)];
    const int note = gen_key_note(key, b.tmpl.note, prog[bar & 3]);
    if (d < 40) {   // one long chord a bar
        if (Step* st = b.put(0, vrange(seed, b.base, 90, 118))) { st->note = uint8_t(note); st->length = kLen16; }
        return;
    }
    static constexpr int kStabs[2][4] = {{0, 3, 6, 10}, {2, 6, 10, 14}};
    const int* stabs = kStabs[draw(seed, 0, kDrawStyle, 2)];
    const int n = d < 70 ? 3 : 4;
    for (int i = 0; i < n; i++)
        if (Step* st = b.put(stabs[i], vrange(seed, b.base + stabs[i], i == 0 ? 95 : 90, i == 0 ? 118 : 108))) {
            st->note = uint8_t(note);
            st->length = kLen1;
        }
    if (d < 55 && b.base < b.len && b.tp.steps[b.base].trig()) b.tp.steps[b.base].length = kLen8;   // held under sparse stabs
}

}  // namespace

void generate_track(const TrackPattern& shape, const Step& tmpl, VaryRole role, const GenKey& key,
                    uint32_t seed, int density, TrackPattern& out) {
    const uint8_t len = uint8_t(clamp_int(shape.length, 1, kTrackSteps)), speed = shape.speed, mode = shape.mode;
    const Step t = tmpl;   // `out` may be `shape`, and tmpl one of its steps
    TrackPattern keep;     // what was programmed (merged back below)
    std::memcpy(keep.steps, shape.steps, sizeof keep.steps);
    out = TrackPattern{};
    out.length = len;
    out.speed = speed;
    out.mode = mode;
    const int d = clamp_int(density, 0, 100);
    const int bars = (len + 15) / 16;

    // Bar 1 from the recipe, into a one-bar pattern.
    TrackPattern one{};
    one.length = 16;
    Bar b{one, t, 0, 16};
    switch (role) {
        case VaryRole::kick: gen_kick(b, seed, d); break;
        case VaryRole::snare: gen_snare(b, seed, d); break;
        case VaryRole::hats: gen_hats(b, seed, d); break;
        case VaryRole::perc: gen_perc(b, seed, d); break;
        case VaryRole::bass: gen_bass(b, seed, d, key); break;
        case VaryRole::lead: gen_lead(b, seed, d, key); break;
        case VaryRole::chord: break;   // per bar, below
        default: break;
    }
    for (int bar = 0; bar < bars; bar++) {
        const int base = bar * 16;
        if (role == VaryRole::chord) {
            Bar cb{out, t, base, len};
            gen_chord(cb, seed, d, key, bar);
            continue;
        }
        if (bar == 0) {
            for (int s = 0; s < 16 && s < len; s++) out.steps[s] = one.steps[s];
            continue;
        }
        // Each further bar: the first, lightly mutated; the last of two or more a little more.
        TrackPattern scratch;
        const bool turnaround = bar == bars - 1;
        mutate_track(one, scratch, role, mix32(seed ^ (kDrawBar + uint32_t(bar)) * 0x9E3779B9u), turnaround ? 35 : 12);
        for (int s = 0; s < 16 && base + s < len; s++) out.steps[base + s] = scratch.steps[s];
    }

    // A snare's last bar of two or more may end in a fill (STRATA: its chance by LEAP; here by the
    // density): three rising hits into the next one, a roll on the last at the top.
    if (role == VaryRole::snare && bars >= 2 && d >= 40 && chance(seed, 0, kDrawFill, d * 8)) {
        Bar fb{out, t, (bars - 1) * 16, len};
        fb.put(13, vrange(seed, 13, 60, 75));
        fb.put(14, vrange(seed, 14, 75, 90));
        if (Step* st = fb.put(15, vrange(seed, 15, 95, 115)); st && d > 75) {
            st->retrig = 2;
            st->retrig_mode = 2;
        }
    }

    // What was programmed stays: a step with a condition as it was; locks on their step (on the new
    // hit, or as a lock-only step, so a programmed sweep goes on); a new hit where a plain trig was
    // keeps that trig's micro and probability.
    for (int s = 0; s < len; s++) {
        const Step& o = keep.steps[s];
        Step& n = out.steps[s];
        if (o.trig() && o.cond != 0) {
            n = o;
            continue;
        }
        if (o.trig() && n.trig()) {
            n.micro = o.micro;
            if (o.prob > 0) n.prob = o.prob;
        }
        if (o.nlocks > 0) {
            if (!n.trig()) n = Step{};
            n.nlocks = o.nlocks;
            std::memcpy(n.locks, o.locks, sizeof n.locks);
        }
    }
}

}  // namespace kern
