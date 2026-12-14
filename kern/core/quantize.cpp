// KERN: quantize and humanize (SQ17, core/quantize.hpp).
#include "quantize.hpp"
#include <cmath>
#include <cstring>

namespace kern {

namespace {

int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
int round_div(int a, int b) { return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b); }   // nearest, halves away from 0
int micro_limit(int speed) { return speed == kSpeedX2 ? 11 : 23; }

uint32_t mix(uint32_t x) {
    x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16;
    return x;
}

}  // namespace

int quantize_pattern(TrackPattern& tp, int grid, int strength, int from, int to) {
    const int len = tp.length < 1 ? 1 : tp.length;
    const int T = speed_ticks(tp.speed < kSpeeds ? tp.speed : kSpeedX1);   // ticks a step lasts
    const int G = kQuantGridSteps[clampi(grid, 0, kQuantGrids - 1)] * T;     // ticks between grid lines
    const int pct = clampi(strength, 0, 100);
    const int lim = micro_limit(tp.speed);
    if (from < 0) from = 0;
    if (to <= 0 || to > len) to = len;
    TrackPattern out = tp;
    int dst[kTrackSteps], micro[kTrackSteps], npos[kTrackSteps];
    bool moves[kTrackSteps] = {};
    for (int s = from; s < to; ++s) {
        const Step& st = tp.steps[s];
        if (!st.trig()) continue;
        const int pos = s * T + st.micro;
        const int line = round_div(pos, G) * G;
        const int np = pos + round_div((line - pos) * pct, 100);
        int s2 = round_div(np, T);
        int m2 = np - s2 * T;
        if (m2 < -lim || m2 > lim) m2 = clampi(m2, -lim, lim);
        if (s2 >= len) s2 -= len;
        if (s2 < 0) s2 += len;
        if (s2 < from || s2 >= to) { s2 = s; m2 = clampi(np - s * T, -lim, lim); }   // outside the range: stay
        dst[s] = s2;
        micro[s] = m2;
        npos[s] = np;
        moves[s] = s2 != s;
    }
    for (int s = from; s < to; ++s)
        if (moves[s]) out.steps[s] = Step{};   // a moving trig takes its locks with it
    int changed = 0;
    for (int s = from; s < to; ++s) {
        const Step& st = tp.steps[s];
        if (!st.trig()) continue;
        if (!moves[s]) {
            if (out.steps[s].micro != int8_t(micro[s])) { out.steps[s].micro = int8_t(micro[s]); ++changed; }
            continue;
        }
        if (!out.steps[dst[s]].empty()) {   // the place is taken: stay, as near as the micro-timing reaches
            out.steps[s] = st;
            const int m = clampi(npos[s] - s * T, -lim, lim);   // where it wanted to go, from its own line (no wrap)
            if (out.steps[s].micro != int8_t(m)) { out.steps[s].micro = int8_t(m); ++changed; }
            continue;
        }
        out.steps[dst[s]] = st;
        out.steps[dst[s]].micro = int8_t(micro[s]);
        ++changed;
    }
    std::memcpy(&tp, &out, sizeof tp);
    return changed;
}

int humanize_pattern(TrackPattern& tp, int ticks, int spread, uint32_t seed, int from, int to) {
    const int len = tp.length < 1 ? 1 : tp.length;
    const int lim = micro_limit(tp.speed);
    ticks = clampi(ticks, 0, 23);
    spread = clampi(spread, 0, 63);
    if (from < 0) from = 0;
    if (to <= 0 || to > len) to = len;
    int changed = 0;
    for (int s = from; s < to; ++s) {
        Step& st = tp.steps[s];
        if (!st.trig()) continue;
        const uint32_t h = mix(seed ^ (uint32_t(s) * 0x9E3779B9u));
        const int dm = ticks ? int(h % uint32_t(2 * ticks + 1)) - ticks : 0;
        const int dv = spread ? int(mix(h) % uint32_t(2 * spread + 1)) - spread : 0;
        const int m = clampi(int(st.micro) + dm, -lim, lim);
        const int v = clampi(int(st.velocity) + dv, 1, 127);
        if (m != st.micro || v != st.velocity) ++changed;
        st.micro = int8_t(m);
        st.velocity = uint8_t(v);
    }
    return changed;
}

}  // namespace kern
