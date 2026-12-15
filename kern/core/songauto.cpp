// KERN: song automation, the data side (core/songauto.hpp).
#include "songauto.hpp"

#include <cmath>
#include <cstring>

namespace kern {

const AutoLane* auto_find(const SongAuto& a, int target) {
    for (const AutoLane& l : a.lane)
        if (l.target1 == target + 1) return &l;
    return nullptr;
}

AutoLane* auto_find(SongAuto& a, int target) {
    return const_cast<AutoLane*>(auto_find(static_cast<const SongAuto&>(a), target));
}

AutoLane* auto_take(SongAuto& a, int target) {
    if (target < 0 || target >= kAutoTargets) return nullptr;
    if (AutoLane* l = auto_find(a, target)) return l;
    for (AutoLane& l : a.lane)
        if (!l.used()) {
            l = AutoLane{};
            l.target1 = uint8_t(target + 1);
            return &l;
        }
    return nullptr;
}

uint32_t auto_targets(const SongAuto& a) {
    uint32_t m = 0;
    for (const AutoLane& l : a.lane)
        if (l.used() && l.n > 0) m |= 1u << (l.target1 - 1);
    return m;
}

namespace {
int lower(const AutoLane& l, uint32_t key) {   // first point with a key >= `key`
    int lo = 0, hi = l.n;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (auto_key(l.pt[mid]) < key) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}
AutoPoint make(uint32_t key, uint8_t v) {
    return AutoPoint{uint8_t(key / kAutoPos), v, uint16_t(key % kAutoPos)};
}
}  // namespace

bool auto_put(AutoLane& l, uint32_t key, uint8_t v) {
    const int i = lower(l, key);
    if (i < l.n && auto_key(l.pt[i]) == key) {
        l.pt[i].v = v;
        return true;
    }
    if (l.n >= kAutoPoints) return false;
    std::memmove(&l.pt[i + 1], &l.pt[i], size_t(l.n - i) * sizeof(AutoPoint));
    l.pt[i] = make(key, v);
    l.n++;
    return true;
}

bool auto_remove(AutoLane& l, uint32_t key) {
    const int i = lower(l, key);
    if (i >= l.n || auto_key(l.pt[i]) != key) return false;
    std::memmove(&l.pt[i], &l.pt[i + 1], size_t(l.n - i - 1) * sizeof(AutoPoint));
    l.n--;
    return true;
}

int auto_erase(AutoLane& l, uint32_t k0, uint32_t k1) {
    const int a = lower(l, k0);
    int b = a;
    while (b < l.n && auto_key(l.pt[b]) <= k1) b++;
    if (b == a) return 0;
    std::memmove(&l.pt[a], &l.pt[b], size_t(l.n - b) * sizeof(AutoPoint));
    l.n = uint8_t(l.n - (b - a));
    return b - a;
}

bool auto_value(const AutoLane& l, uint32_t key, float* v) {
    if (l.n == 0) return false;
    const int i = lower(l, key);   // l.pt[i] is at or after key
    if (i < l.n && auto_key(l.pt[i]) == key) {
        *v = float(l.pt[i].v) * (1.0f / 255.0f);
        return true;
    }
    if (i == 0) return false;
    const AutoPoint& a = l.pt[i - 1];
    if (i >= l.n) {
        *v = float(a.v) * (1.0f / 255.0f);
        return true;
    }
    const AutoPoint& b = l.pt[i];
    const float x = float(key - auto_key(a)) / float(auto_key(b) - auto_key(a));
    *v = (float(a.v) + (float(b.v) - float(a.v)) * x) * (1.0f / 255.0f);
    return true;
}

namespace {
// Distance of sample i from the line through samples a and b, in value units.
float off_line(const AutoPoint* s, int a, int b, int i) {
    const float ka = float(auto_key(s[a])), kb = float(auto_key(s[b])), ki = float(auto_key(s[i]));
    const float va = float(s[a].v), vb = float(s[b].v);
    const float line = kb > ka ? va + (vb - va) * (ki - ka) / (kb - ka) : va;
    return std::fabs(float(s[i].v) - line);
}

// Ramer-Douglas-Peucker without recursion: marks in keep[] the samples that hold the line within tol.
int reduce(const AutoPoint* s, int n, float tol, bool* keep) {
    for (int i = 0; i < n; i++) keep[i] = false;
    keep[0] = keep[n - 1] = true;
    int kept = n > 1 ? 2 : 1;
    int stack[2 * 64];
    int top = 0;
    if (n > 2) {
        stack[top++] = 0;
        stack[top++] = n - 1;
    }
    while (top >= 2) {
        const int b = stack[--top], a = stack[--top];
        float worst = -1.0f;
        int at = -1;
        for (int i = a + 1; i < b; i++) {
            const float d = off_line(s, a, b, i);
            if (d > worst) {
                worst = d;
                at = i;
            }
        }
        if (at < 0 || worst <= tol) continue;
        keep[at] = true;
        kept++;
        if (top + 4 <= int(sizeof stack / sizeof stack[0])) {
            stack[top++] = a;
            stack[top++] = at;
            stack[top++] = at;
            stack[top++] = b;
        }
    }
    return kept;
}
}  // namespace

bool auto_record(AutoLane& l, const AutoPoint* s, int n, int tol) {
    constexpr int kMaxSamples = 512;
    if (n <= 0) return true;
    if (n > kMaxSamples) n = kMaxSamples;
    const uint32_t k0 = auto_key(s[0]), k1 = auto_key(s[n - 1]);
    // Points outside the range stay: the room left for the move.
    AutoLane rest = l;
    auto_erase(rest, k0, k1);
    const int room = kAutoPoints - rest.n;
    const int need = n > 1 && k1 > k0 ? 2 : 1;
    if (room < need) return false;
    bool keep[kMaxSamples];
    float t = float(tol < 0 ? 0 : tol);
    int kept = reduce(s, n, t, keep);
    while (kept > room && t < 512.0f) {
        t = t < 1.0f ? 1.0f : t * 2.0f;
        kept = reduce(s, n, t, keep);
    }
    if (kept > room) {   // the ends only: a flat reading of the move (cannot happen with room >= 2)
        for (int i = 0; i < n; i++) keep[i] = i == 0 || i == n - 1;
    }
    l = rest;
    uint32_t last_key = ~0u;
    for (int i = 0; i < n; i++) {
        if (!keep[i]) continue;
        const uint32_t k = auto_key(s[i]);
        if (k == last_key) continue;   // a repeated key: the first sample keeps it
        last_key = k;
        auto_put(l, k, s[i].v);
    }
    return true;
}

bool auto_lane_put(SongAuto& a, int target, const AutoLane& d) {
    if (d.n == 0) {
        if (AutoLane* l = auto_find(a, target)) *l = AutoLane{};
        return true;
    }
    AutoLane* l = auto_take(a, target);
    if (l == nullptr) return false;
    *l = d;
    l->target1 = uint8_t(target + 1);
    return true;
}

void auto_trim(SongAuto& a) {
    for (AutoLane& l : a.lane)
        if (l.used() && l.n == 0) l = AutoLane{};
}

void auto_slot_removed(SongAuto& a, int slot) {
    for (AutoLane& l : a.lane) {
        int j = 0;
        for (int i = 0; i < l.n; i++) {
            AutoPoint p = l.pt[i];
            if (p.slot == slot) continue;
            if (p.slot > slot) p.slot--;
            l.pt[j++] = p;
        }
        for (int i = j; i < l.n; i++) l.pt[i] = AutoPoint{};
        l.n = uint8_t(j);
    }
    auto_trim(a);
}

void auto_slot_inserted(SongAuto& a, int slot) {
    for (AutoLane& l : a.lane)
        for (int i = 0; i < l.n; i++)
            if (l.pt[i].slot >= slot) l.pt[i].slot++;
}

void auto_drop_from(SongAuto& a, int first) {
    for (AutoLane& l : a.lane) {
        int j = 0;
        while (j < l.n && l.pt[j].slot < first) j++;
        for (int i = j; i < l.n; i++) l.pt[i] = AutoPoint{};
        l.n = uint8_t(j);
    }
    auto_trim(a);
}

bool auto_valid(const SongAuto& a) {
    uint32_t seen = 0;
    for (const AutoLane& l : a.lane) {
        if (!l.used()) {
            if (l.n != 0) return false;
            continue;
        }
        const int t = l.target1 - 1;
        if (t >= kAutoTargets || ((seen >> t) & 1u) || l.n > kAutoPoints) return false;
        seen |= 1u << t;
        for (int i = 0; i < l.n; i++) {
            if (l.pt[i].pos >= kAutoPos) return false;
            if (i > 0 && auto_key(l.pt[i]) <= auto_key(l.pt[i - 1])) return false;
        }
    }
    return true;
}

}  // namespace kern
