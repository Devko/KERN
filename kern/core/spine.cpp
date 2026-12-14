// SPINE (core/spine.hpp, docs/concept/50-gen-song.md): the composer. Integer only; every decision
// is a hash of (the part's seed, the step, the bar's or the section's draw, what is being decided),
// so a bar repeats its first bar's draws except where VARIATION makes it draw again, a section
// repeats the section before except where MUTATION does, and the same parameters give the same song.
#include "spine.hpp"

#include <cstring>

#include "params.hpp"    // length_steps, kLengths
#include "scales.hpp"

namespace kern {

namespace {

// ---- hash and draws ------------------------------------------------------------------------------

inline uint32_t mix32(uint32_t h) {
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}
inline uint32_t H(uint32_t a, uint32_t b = 0, uint32_t c = 0, uint32_t d = 0) {
    uint32_t h = mix32(a * 0x9E3779B1u + 0x7F4A7C15u);
    h = mix32(h ^ (b * 0x85EBCA6Bu + 0x165667B1u));
    h = mix32(h ^ (c * 0xC2B2AE35u + 0x27D4EB2Fu));
    return mix32(h ^ (d * 0x9E3779B9u + 0x2545F491u));
}
inline int pct(uint32_t h) { return int(h % 100u); }
inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
inline int floordiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

uint32_t part_seed(const SpineParams& p, int part) {
    return mix32(p.seed * 0x9E3779B1u ^ (uint32_t(part) + 1u) * 0x85EBCA77u ^ uint32_t(p.reroll[part]) * 0xC2B2AE3Du);
}

// ---- the key and the harmony ---------------------------------------------------------------------

struct Key {
    int root;
    int n;
    const uint8_t* steps;
    bool major;   // the scale's third is major: the bright progressions
};

Key key_of(const SpineParams& p) {
    int sc = p.scale;
    if (scale_of(sc).n > 7) sc = kScaleMinor;   // the chromatic scale has no chords to stack
    const Scale& s = scale_of(sc);
    return {p.root % 12, s.n, s.steps, s.n > 2 && s.steps[2] == 4};
}

// The note of scale degree `deg` (any integer, 0 the root) with the root's octave at `oct_c`.
int deg_note(const Key& k, int deg, int oct_c) {
    const int oct = floordiv(deg, k.n);
    const int idx = deg - oct * k.n;
    return clampi(oct_c + k.root + 12 * oct + k.steps[idx], 0, 127);
}

// Four chords, one a bar, as scale degrees of the root. AUTO takes one of the six from the seed.
constexpr uint8_t kProgMinor[6][4] = {{0, 5, 2, 6}, {0, 3, 5, 4}, {0, 6, 5, 6}, {0, 0, 3, 4}, {0, 2, 3, 6}, {0, 4, 5, 3}};
constexpr uint8_t kProgMajor[6][4] = {{0, 4, 5, 3}, {0, 5, 3, 4}, {0, 3, 4, 3}, {0, 2, 5, 4}, {0, 3, 0, 4}, {0, 5, 1, 4}};

int prog_index(const SpineParams& p) {
    return p.progression >= 1 && p.progression <= 6 ? p.progression - 1 : int(H(p.seed, 0xC0DEu) % 6u);
}

int chord_degree(const SpineParams& p, const Key& k, int sec, int bar) {
    const int bars = spine_bars_of(p.section_bars);
    const int i = (sec * bars + bar) & 3;
    return (k.major ? kProgMajor : kProgMinor)[prog_index(p)][i];
}

// A chord's notes ascending, voiced around a centre that rises with BRIGHTNESS. Returns the count.
int chord_voicing(const SpineParams& p, const Key& k, int degree, int* out) {
    int n = 0;
    int stack[5];
    stack[n++] = deg_note(k, degree, 48);
    stack[n++] = deg_note(k, degree + 2, 48);
    stack[n++] = deg_note(k, degree + 4, 48);
    const bool seventh = p.brightness >= 60 || (p.tension >= 75 && p.brightness >= 35);
    if (seventh) stack[n++] = deg_note(k, degree + 6, 48);
    if (p.brightness >= 85) stack[n++] = deg_note(k, degree + 8, 48);
    const int centre = 60 + (int(p.brightness) - 50) / 6;
    int best_r = 0, best_d = 1 << 20;
    for (int r = 0; r < n; r++) {   // raise the r lowest notes an octave: an inversion
        int sum = 0;
        for (int i = 0; i < n; i++) sum += stack[i] + (i < r ? 12 : 0);
        const int d = (sum * 2 - centre * 2 * n) < 0 ? (centre * 2 * n - sum * 2) : (sum * 2 - centre * 2 * n);
        if (d < best_d) { best_d = d; best_r = r; }
    }
    for (int i = 0; i < n; i++) out[i] = stack[i] + (i < best_r ? 12 : 0);
    for (int i = 1; i < n; i++) {   // ascending
        const int v = out[i];
        int j = i;
        while (j > 0 && out[j - 1] > v) { out[j] = out[j - 1]; j--; }
        out[j] = v;
    }
    int sum = 0;
    for (int i = 0; i < n; i++) sum += out[i];
    const int shift = floordiv(centre * n - sum + 6 * n, 12 * n) * 12;   // the octave nearest the centre
    for (int i = 0; i < n; i++) out[i] = clampi(out[i] + shift, 0, 127);
    return n;
}

// ---- the rhythms: a priority per sixteenth, 100 = an anchor (always plays) -----------------------

constexpr uint8_t kKickTab[kSpineVibes][16] = {
    {100, 0, 0, 0, 100, 0, 0, 0, 100, 0, 0, 0, 100, 0, 8, 0},
    {100, 0, 0, 0, 100, 0, 0, 0, 100, 0, 0, 18, 100, 0, 0, 0},
    {100, 0, 0, 35, 0, 0, 55, 0, 0, 0, 100, 0, 0, 0, 40, 0},
    {100, 0, 0, 0, 0, 0, 0, 0, 0, 0, 60, 0, 0, 0, 0, 0}};
constexpr uint8_t kHatTab[kSpineVibes][16] = {
    {40, 50, 100, 50, 40, 50, 100, 50, 40, 50, 100, 50, 40, 50, 100, 60},
    {0, 35, 100, 40, 0, 35, 100, 40, 0, 35, 100, 40, 0, 35, 100, 45},
    {90, 30, 70, 40, 90, 30, 70, 45, 90, 30, 70, 40, 90, 30, 70, 60},
    {70, 0, 60, 0, 70, 0, 60, 0, 70, 0, 60, 0, 70, 0, 60, 0}};
constexpr uint8_t kBassTab[kSpineVibes][16] = {
    {0, 70, 100, 60, 0, 70, 100, 60, 0, 70, 100, 60, 0, 70, 100, 70},
    {100, 0, 0, 45, 0, 0, 80, 0, 0, 45, 0, 0, 100, 0, 45, 0},
    {100, 0, 0, 55, 0, 0, 70, 0, 0, 0, 100, 0, 0, 60, 0, 40},
    {100, 0, 0, 0, 0, 0, 0, 0, 0, 0, 60, 0, 0, 0, 0, 0}};
constexpr uint8_t kChordTab[kSpineVibes][16] = {
    {60, 0, 0, 100, 0, 0, 80, 0, 0, 0, 100, 0, 0, 0, 50, 0},
    {100, 0, 0, 0, 0, 0, 80, 0, 0, 0, 100, 0, 0, 0, 0, 50},
    {100, 0, 0, 60, 0, 0, 0, 0, 0, 0, 80, 0, 0, 50, 0, 0},
    {100, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}};
constexpr uint8_t kArpTab[kSpineVibes][16] = {
    {70, 70, 70, 70, 70, 70, 70, 70, 70, 70, 70, 70, 70, 70, 70, 70},
    {80, 0, 70, 0, 80, 0, 70, 0, 80, 0, 70, 0, 80, 0, 70, 0},
    {80, 0, 60, 60, 0, 70, 0, 60, 80, 0, 60, 60, 0, 70, 0, 60},
    {80, 0, 0, 0, 60, 0, 0, 0, 80, 0, 0, 0, 60, 0, 0, 0}};
constexpr uint8_t kLeadTab[kSpineVibes][16] = {
    {100, 0, 0, 0, 60, 0, 50, 0, 100, 0, 0, 0, 50, 0, 60, 0},
    {100, 0, 0, 50, 0, 0, 70, 0, 0, 0, 100, 0, 0, 50, 0, 0},
    {100, 0, 50, 0, 0, 60, 0, 0, 0, 50, 0, 70, 0, 0, 50, 0},
    {100, 0, 0, 0, 0, 0, 0, 0, 60, 0, 0, 0, 0, 0, 0, 0}};

// The gate of a hit in steps by vibe: a stab or a long note.
constexpr uint8_t kBassLen[kSpineVibes] = {1, 2, 2, 8};
constexpr uint8_t kChordLen[kSpineVibes] = {2, 3, 2, 16};
constexpr uint8_t kArpLen[kSpineVibes] = {1, 2, 1, 3};
constexpr uint8_t kLeadLen[kSpineVibes] = {2, 3, 2, 6};

// ---- the draws of one part -----------------------------------------------------------------------

struct Ctx {
    const SpineParams& p;
    Key k;
    int part;
    uint32_t ps;
    int sec, bars, vibe;
    SpineSection kind;
};

// The draw's salt for step s of bar b of the section: 0 where the bar repeats the first bar and the
// section repeats the one before, else the bar and section numbers.
uint32_t salt(const Ctx& c, int s, int bar) {
    const uint32_t bs = bar > 0 && pct(H(c.ps, uint32_t(s), uint32_t(bar), 0xB1u)) < c.p.variation ? uint32_t(bar) : 0u;
    const uint32_t ms = c.sec > 0 && pct(H(c.ps, uint32_t(s), uint32_t(c.sec), 0xB2u)) < c.p.mutation ? uint32_t(c.sec) : 0u;
    return bs * 16u + ms;
}

// Does a hit with priority `pr` play? Anchors always; the rest by DENSITY (50 plays them at their
// priority, 100 at twice it) and, in the last bar of a section, TENSION's fill on the last beat.
bool hits_at(const Ctx& c, int s, int bar, int pr, int dens, bool fill_part, uint32_t sl) {
    if (pr >= 100) return true;
    int eff = pr * dens / 50;
    if (fill_part && bar == c.bars - 1 && s >= 12) {
        const int w = c.kind == SpineSection::build || c.kind == SpineSection::intro ? 100 : 40;
        eff += int(c.p.tension) * w / 100;
    }
    if (pr == 0 && !(fill_part && bar == c.bars - 1 && s >= 12)) return false;
    return pct(H(c.ps, uint32_t(s), sl, 0xA1u)) < eff;
}

void put(SpineLane& ln, int idx, int note, int vel, int len, bool accent) {
    SpineStep& st = ln.step[idx];
    st.flags = uint8_t(kSpineHit | (accent ? kSpineAccent : 0));
    st.note = uint8_t(clampi(note, 0, 127));
    st.vel = uint8_t(clampi(vel, 1, 127));
    st.len = uint8_t(clampi(len, 1, kSpineLaneSteps));
    st.micro = 0;
    std::memset(st.chord, 0, sizeof st.chord);
}

// The gap from step `idx` to the next hit of the lane (within the bar), capped.
int gap_to_next(const SpineLane& ln, int idx, int bar, int cap) {
    const int end = (bar + 1) * 16;
    int g = 1;
    while (idx + g < end && !ln.step[idx + g].hit() && g < cap) g++;
    return g;
}

void gen_kick(const Ctx& c, SpineLane& ln) {
    for (int b = 0; b < c.bars; b++)
        for (int s = 0; s < 16; s++) {
            const uint32_t sl = salt(c, s, b);
            const int pr = kKickTab[c.vibe][s];
            if (!hits_at(c, s, b, pr, c.p.density, false, sl)) continue;
            put(ln, b * 16 + s, 0, s == 0 ? 120 : 112, 1, s == 0);
        }
    if (c.kind == SpineSection::build || c.kind == SpineSection::intro) {   // a roll into the drop
        const int b = c.bars - 1;
        for (int s = 13; s < 16; s++)
            if (!ln.step[b * 16 + s].hit() && pct(H(c.ps, uint32_t(s), 0xF1u)) < int(c.p.tension) / 2 + 10)
                put(ln, b * 16 + s, 0, 96 + s, 1, false);
    }
}

void gen_hat(const Ctx& c, SpineLane& ln) {
    for (int b = 0; b < c.bars; b++)
        for (int s = 0; s < 16; s++) {
            const uint32_t sl = salt(c, s, b);
            const int pr = kHatTab[c.vibe][s];
            if (!hits_at(c, s, b, pr, c.p.density, true, sl)) continue;
            const bool off = (s & 3) == 2;
            const int v = off ? 100 : (s & 1) == 0 ? 82 : 60 + pct(H(c.ps, uint32_t(s), sl, 0xA2u)) / 5;
            put(ln, b * 16 + s, 0, v, 1, off);
        }
}

// BASS: the chord's root, mostly; an octave, the fifth or a passing note by VARIATION, TENSION.
void gen_bass(const Ctx& c, SpineLane& ln) {
    for (int b = 0; b < c.bars; b++) {
        const int d = chord_degree(c.p, c.k, c.sec, b);
        int root = deg_note(c.k, d, 36);
        while (root > 47) root -= 12;
        while (root < 33) root += 12;
        for (int s = 0; s < 16; s++) {
            const uint32_t sl = salt(c, s, b);
            const int pr = kBassTab[c.vibe][s];
            if (!hits_at(c, s, b, pr, c.p.density, false, sl)) continue;
            int note = root;
            const int r = pct(H(c.ps, uint32_t(s), sl, 0xA3u));
            const int oct = c.p.brightness >= 40 ? int(c.p.variation) / 3 : 0;
            const int fifth = 8 + int(c.p.tension) / 4;
            const int pass = int(c.p.tension) / 5;
            if (s != 0 || b != 0) {
                if (r < oct) note = root + 12;
                else if (r < oct + fifth) note = deg_note(c.k, d + 4, 36) + (deg_note(c.k, d + 4, 36) < root ? 12 : 0);
                else if (r < oct + fifth + pass) note = deg_note(c.k, d + 6, 36) + (deg_note(c.k, d + 6, 36) < root ? 12 : 0);
            }
            put(ln, b * 16 + s, note, 96 + pct(H(c.ps, uint32_t(s), sl, 0xA4u)) / 5, 1, (s & 3) == 0);
        }
        for (int s = 0; s < 16; s++) {   // the gate: to the next hit, at most the vibe's
            const int i = b * 16 + s;
            if (!ln.step[i].hit()) continue;
            const int g = gap_to_next(ln, i, b, 16);
            const int cap = int(kBassLen[c.vibe]);
            ln.step[i].len = uint8_t(g < cap ? g : cap);
        }
    }
}

void gen_chord(const Ctx& c, SpineLane& ln) {
    for (int b = 0; b < c.bars; b++) {
        const int d = chord_degree(c.p, c.k, c.sec, b);
        int notes[5];
        const int n = chord_voicing(c.p, c.k, d, notes);
        for (int s = 0; s < 16; s++) {
            const uint32_t sl = salt(c, s, b);
            const int pr = kChordTab[c.vibe][s];
            if (!hits_at(c, s, b, pr, c.p.density, false, sl)) continue;
            const int len = clampi((int(kChordLen[c.vibe]) * (100 + int(c.p.space))) / 100, 1, 16 - s);
            put(ln, b * 16 + s, notes[0], 80 + pct(H(c.ps, uint32_t(s), sl, 0xA5u)) / 5, len, s == 0);
            SpineStep& st = ln.step[b * 16 + s];
            for (int i = 1; i < n && i <= kStepChordMax; i++) st.chord[i - 1] = int8_t(notes[i] - notes[0]);
        }
    }
}

// Where an arp bar starts in its tones: the first bar's start (0), or, where VARIATION draws the bar again, its own.
int bar_variant_offset(const Ctx& c, int bar, int m) {
    if (bar == 0 || m < 2 || pct(H(c.ps, uint32_t(bar), 0xACu)) >= c.p.variation) return 0;
    return int(H(c.ps, uint32_t(bar), 0xADu) % uint32_t(m));
}

// ARP: the chord's tones up (or up and down), over one octave or two, three on a bright setting.
void gen_arp(const Ctx& c, SpineLane& ln) {
    for (int b = 0; b < c.bars; b++) {
        const int d = chord_degree(c.p, c.k, c.sec, b);
        int notes[5];
        const int n = chord_voicing(c.p, c.k, d, notes);
        int tones[15];
        int m = 0;
        const int range = c.p.brightness >= 85 ? 3 : c.p.brightness >= 50 ? 2 : 1;
        for (int o = 0; o < range; o++)
            for (int i = 0; i < n; i++) tones[m++] = notes[i] + 12 * (o + 1);
        const bool pingpong = c.vibe == 3 || (c.vibe == 2 && (H(c.ps, 0xA6u) & 1u));
        const int period = pingpong && m > 1 ? 2 * m - 2 : m;
        const int off = bar_variant_offset(c, b, m);
        for (int s = 0; s < 16; s++) {
            const uint32_t sl = salt(c, s, b);
            const int pr = kArpTab[c.vibe][s];
            if (!hits_at(c, s, b, pr, c.p.density, false, sl)) continue;
            int i = (s / (c.vibe == 1 || c.vibe == 3 ? 2 : 1) + off) % period;
            if (i >= m) i = period - i;
            const int len = clampi((int(kArpLen[c.vibe]) * (100 + int(c.p.space))) / 100, 1, 8);
            put(ln, b * 16 + s, tones[i], 70 + pct(H(c.ps, uint32_t(s), sl, 0xA7u)) / 4, len, (s & 3) == 0);
        }
    }
}

// LEAD: a line that walks the scale, on a chord tone on the beats; SPACE thins it and lengthens it.
void gen_lead(const Ctx& c, SpineLane& ln) {
    const int oct_c = c.p.brightness >= 70 ? 72 : 60;
    const int scale_n = c.k.n;
    for (int b = 0; b < c.bars; b++) {
        // the chord's root folded below the tonic's octave when it is a fifth up or more, so the line stays in one register
        const int d0 = chord_degree(c.p, c.k, c.sec, b);
        const int d = d0 >= (scale_n + 1) / 2 ? d0 - scale_n : d0;
        int cur = d + 4;
        for (int s = 0; s < 16; s++) {
            const uint32_t sl = salt(c, s, b);
            const int pr = kLeadTab[c.vibe][s];
            const int dens = int(c.p.density) * (200 - int(c.p.space)) / 200;
            if (pr == 0) continue;
            // the lead rests where SPACE says, anchors too
            if (pct(H(c.ps, uint32_t(s), sl, 0xA8u)) >= pr * dens / 50) continue;
            const int r = pct(H(c.ps, uint32_t(s), sl, 0xA9u));
            if ((s & 3) == 0) {   // a beat: a chord tone near where the line is, or a colour note
                int best = d, bd = 1 << 20;
                for (int t = 0; t < 3; t++) {
                    const int cand = d + 2 * t + scale_n * floordiv(cur - d + scale_n / 2, scale_n);
                    const int dist = cand > cur ? cand - cur : cur - cand;
                    if (dist < bd || (dist == bd && r < 50)) { bd = dist; best = cand; }
                }
                cur = r < int(c.p.tension) / 2 ? d + 1 + 2 * (r & 1) + scale_n * floordiv(cur - d + scale_n / 2, scale_n) : best;
            } else {   // between: a step, a leap on TENSION
                const int leap = r < int(c.p.tension) / 3 ? 3 : r < 50 ? 1 : 2;
                cur += (H(c.ps, uint32_t(s), sl, 0xAAu) & 1u) ? leap : -leap;
            }
            cur = clampi(cur, d - 1, d + scale_n + 1);
            const int base = 1 + int(c.p.space) / 25;
            const int cap = int(kLeadLen[c.vibe]) * (100 + int(c.p.space)) / 100;
            put(ln, b * 16 + s, deg_note(c.k, cur, oct_c), 84 + pct(H(c.ps, uint32_t(s), sl, 0xABu)) / 5, base < cap ? cap : base, (s & 3) == 0);
        }
        for (int s = 0; s < 16; s++) {
            const int i = b * 16 + s;
            if (!ln.step[i].hit()) continue;
            const int g = gap_to_next(ln, i, b, 16);
            if (ln.step[i].len > g) ln.step[i].len = uint8_t(g);
        }
    }
}

// SWING (the off-beat sixteenths late, in ticks: 12 = the 75 % of the MPC's scale) and HUMANIZE
// (timing and velocity noise), after the notes are drawn.
void finish_lane(const Ctx& c, SpineLane& ln) {
    const int sw = int(c.p.swing) * 12 / 100;
    const int hu = int(c.p.humanize);
    for (int i = 0; i < ln.length; i++) {
        SpineStep& st = ln.step[i];
        if (!st.hit()) continue;
        int micro = (i & 1) ? sw : 0;
        int vel = st.vel;
        if (hu > 0) {
            const bool anchor = (st.flags & kSpineAccent) != 0 && (c.part == int(SpinePart::kick));
            const int tj = anchor ? hu * 2 / 100 : hu * 6 / 100;
            const uint32_t r = H(c.ps, uint32_t(i), 0xE1u);
            micro += tj > 0 ? int(r % uint32_t(2 * tj + 1)) - tj : 0;
            vel += int(H(c.ps, uint32_t(i), 0xE2u) % uint32_t(hu / 5 * 2 + 1)) - hu / 5;
        }
        st.micro = int8_t(clampi(micro, -22, 22));
        st.vel = uint8_t(clampi(vel, 1, 127));
    }
}

void gen_lane(const SpineParams& p, int part, int sec, SpineSection kind, SpineLane& ln) {
    ln = SpineLane{};
    const int bars = spine_bars_of(p.section_bars);
    ln.length = uint8_t(bars * 16);
    const Ctx c{p, key_of(p), part, part_seed(p, part), sec, bars, int(p.vibe) % kSpineVibes, kind};
    switch (SpinePart(part)) {
        case SpinePart::kick: gen_kick(c, ln); break;
        case SpinePart::bass: gen_bass(c, ln); break;
        case SpinePart::hat: gen_hat(c, ln); break;
        case SpinePart::chord: gen_chord(c, ln); break;
        case SpinePart::arp: gen_arp(c, ln); break;
        case SpinePart::lead: gen_lead(c, ln); break;
        default: break;
    }
    finish_lane(c, ln);
}

}  // namespace

// ---- public ---------------------------------------------------------------------------------------

SpineSection spine_arc_kind(int n, int i) {
    using S = SpineSection;
    static constexpr S arcs[kSpineSections + 1][kSpineSections] = {
        {},
        {S::drop},
        {S::build, S::drop},
        {S::intro, S::groove, S::drop},
        {S::intro, S::build, S::drop, S::outro},
        {S::intro, S::build, S::drop, S::brk, S::drop},
        {S::intro, S::build, S::drop, S::brk, S::drop, S::outro},
        {S::intro, S::build, S::groove, S::drop, S::brk, S::drop, S::outro}};
    n = clampi(n, 1, kSpineSections);
    return arcs[n][clampi(i, 0, n - 1)];
}

uint8_t spine_arc_parts(SpineSection k) {
    constexpr uint8_t kK = 1u << int(SpinePart::kick), kB = 1u << int(SpinePart::bass), kH = 1u << int(SpinePart::hat),
                      kC = 1u << int(SpinePart::chord), kA = 1u << int(SpinePart::arp), kL = 1u << int(SpinePart::lead);
    switch (k) {
        case SpineSection::intro: return kK | kH;
        case SpineSection::build: return kK | kB | kH;
        case SpineSection::groove: return kK | kB | kH | kC;
        case SpineSection::drop: return kK | kB | kH | kC | kA | kL;
        case SpineSection::brk: return kC | kA | kL;
        case SpineSection::outro: return kK | kH | kC;
        default: return 0;
    }
}

void spine_generate(const SpineParams& in, const SpineScore* keep, uint8_t locked, SpineScore& out) {
    SpineParams p = in;
    p.sections = uint8_t(clampi(p.sections, 1, kSpineSections));
    p.section_bars = uint8_t(spine_bars_of(p.section_bars));
    p.vibe = uint8_t(p.vibe % kSpineVibes);
    p.root = uint8_t(p.root % 12);
    const bool can_keep = keep && keep->sections == p.sections && keep->bars == spine_bars_of(p.section_bars);
    // `out` may be `keep`: locked lanes stay where they are, every other lane is drawn.
    uint8_t old_present[kSpineSections] = {};
    if (keep) std::memcpy(old_present, keep->present, sizeof old_present);
    out.params = p;
    out.sections = p.sections;
    out.bars = uint8_t(spine_bars_of(p.section_bars));
    const Key k = key_of(p);
    for (int s = 0; s < kSpineSections; s++) {
        if (s >= p.sections) {
            out.kind[s] = 0;
            out.present[s] = 0;
            for (int i = 0; i < kSpineParts; i++) out.lane[s][i] = SpineLane{};
            continue;
        }
        const SpineSection kind = spine_arc_kind(p.sections, s);
        out.kind[s] = uint8_t(kind);
        uint8_t present = spine_arc_parts(kind);
        for (int b = 0; b < kSpineMaxBars; b++) out.chord_degree[s][b] = uint8_t(b < out.bars ? chord_degree(p, k, s, b) : 0);
        for (int i = 0; i < kSpineParts; i++) {
            if (can_keep && ((locked >> i) & 1u)) {   // a locked part stays, its presence too
                if (keep != &out) out.lane[s][i] = keep->lane[s][i];
                present = uint8_t((present & ~(1u << i)) | (old_present[s] & (1u << i)));
            } else {
                gen_lane(p, i, s, kind, out.lane[s][i]);
            }
        }
        out.present[s] = present;
    }
}

void spine_reroll_part(SpineScore& s, int part) {
    if (part < 0 || part >= kSpineParts) return;
    s.params.reroll[part] = uint16_t(s.params.reroll[part] + 1);
    for (int sec = 0; sec < s.sections; sec++) gen_lane(s.params, part, sec, SpineSection(s.kind[sec]), s.lane[sec][part]);
}

int spine_chord_notes(const SpineParams& p, int sec, int bar, int* out) {
    SpineParams q = p;
    q.section_bars = uint8_t(spine_bars_of(q.section_bars));
    const Key k = key_of(q);
    return chord_voicing(q, k, chord_degree(q, k, sec, bar), out);
}

void spine_lane_to_track(const SpineLane& lane, const Step& tmpl, bool drum, TrackPattern& out) {
    out = TrackPattern{};
    out.length = lane.length;
    out.speed = kSpeedX1;
    out.mode = kPlayFwd;
    for (int i = 0; i < lane.length && i < kTrackSteps; i++) {
        const SpineStep& a = lane.step[i];
        if (!a.hit()) continue;
        Step s{};
        s.flags = uint8_t(kStepTrig | ((a.flags & kSpineAccent) ? kStepAccent : 0));
        s.velocity = a.vel;
        s.prob = 100;
        s.micro = a.micro;
        if (drum) {
            s.note = tmpl.note;
            s.length = tmpl.length;
        } else {
            s.note = a.note;
            int best = kDefaultLengthIndex;
            float bd = 1e9f;
            for (int l = 0; l < kLengths; l++) {
                const float ls = length_steps(l);
                if (ls <= 0.0f) continue;
                const float d = ls > float(a.len) ? ls - float(a.len) : float(a.len) - ls;
                if (d < bd) { bd = d; best = l; }
            }
            s.length = uint8_t(best);
            for (int j = 0; j < kStepChordMax; j++) s.chord[j] = a.chord[j];
        }
        out.steps[i] = s;
    }
}

}  // namespace kern
