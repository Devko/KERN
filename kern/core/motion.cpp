// KERN: the motion lane (core/motion.hpp).
#include "motion.hpp"

#include <cstdio>
#include <cstring>

#include "project.hpp"

namespace kern {

namespace {

MotionRef* find_ref(MotionStore& m, int pattern, int lane) {
    for (MotionRef& r : m.ref[pattern])
        if (r.lane1 == lane + 1) return &r;
    return nullptr;
}
const MotionRef* find_ref(const MotionStore& m, int pattern, int lane) {
    for (const MotionRef& r : m.ref[pattern])
        if (r.lane1 == lane + 1) return &r;
    return nullptr;
}
MotionRef* take_ref(MotionStore& m, int pattern, int lane) {
    if (MotionRef* r = find_ref(m, pattern, lane)) return r;
    for (MotionRef& r : m.ref[pattern])
        if (r.lane1 == 0) {
            std::memset(&r, 0, sizeof r);
            r.lane1 = uint8_t(lane + 1);
            return &r;
        }
    return nullptr;
}
void page_free(MotionStore& m, uint16_t& ref) {
    if (ref == 0) return;
    const int i = ref - 1;
    if ((m.map[i >> 6] >> (i & 63)) & 1u) {
        m.map[i >> 6] &= ~(1ull << (i & 63));
        m.used--;
    }
    ref = 0;
}
int page_take(MotionStore& m) {
    for (int w = 0; w < kMotionPages / 64; w++) {
        if (m.map[w] == ~0ull) continue;
        int b = 0;
        while ((m.map[w] >> b) & 1u) b++;
        const int i = w * 64 + b;
        m.map[w] |= 1ull << b;
        m.used++;
        std::memset(&m.page[i], 0, sizeof m.page[i]);
        return i;
    }
    return -1;
}
// A lane with no page left is no lane.
void ref_release_if_empty(MotionRef& r) {
    for (uint16_t pg : r.page)
        if (pg) return;
    r.lane1 = 0;
}
bool valid_args(int pattern, int lane, int slot) {
    return pattern >= 0 && pattern < kPatternSlots && lane >= 0 && lane < kMotionLanes && slot >= 0 &&
           slot < kMotionSlots;
}

}  // namespace

const char* lane_name(int lane, char* buf, int n) {
    static constexpr const char* kMaster[] = {"FILTER", "COMP", "DLY TIME", "DLY FB", "REV SIZE", "REV TONE"};
    static constexpr const char* kMaster2[] = {"WARMTH", "LOW", "MID", "HIGH"};
    if (lane_is_macro(lane)) std::snprintf(buf, size_t(n), "MACRO %d", lane - kLaneMacro0 + 1);
    else if (lane >= kLaneMaster0 && lane < kLaneMaster2) std::snprintf(buf, size_t(n), "%s", kMaster[lane - kLaneMaster0]);
    else if (lane >= kLaneMaster2 && lane < kLanePerfFx) std::snprintf(buf, size_t(n), "%s", kMaster2[lane - kLaneMaster2]);
    else if (lane == kLanePerfFx || lane == kLanePerfAmount) std::snprintf(buf, size_t(n), "PERF FX");
    else std::snprintf(buf, size_t(n), "?");
    return buf;
}

bool motion_get(const Project& p, int pattern, int lane, int slot, uint8_t* v) {
    if (!valid_args(pattern, lane, slot)) return false;
    const MotionRef* r = find_ref(p.motion, pattern, lane);
    if (r == nullptr) return false;
    const uint16_t pg = r->page[slot / kMotionPageSlots];
    if (pg == 0) return false;
    const MotionPage& page = p.motion.page[pg - 1];
    const int i = slot % kMotionPageSlots;
    if (!((page.has >> i) & 1u)) return false;
    if (v) *v = page.v[i];
    return true;
}

bool motion_value_at(const Project& p, int pattern, int lane, int slot, uint8_t* v) {
    if (!valid_args(pattern, lane, slot)) return false;
    const MotionRef* r = find_ref(p.motion, pattern, lane);
    if (r == nullptr) return false;
    for (int k = 0; k < kMotionSub && slot - k >= 0; k++) {
        const int s = slot - k;
        const uint16_t pg = r->page[s / kMotionPageSlots];
        if (pg == 0) continue;
        const MotionPage& page = p.motion.page[pg - 1];
        const int i = s % kMotionPageSlots;
        if ((page.has >> i) & 1u) {
            if (v) *v = page.v[i];
            return true;
        }
    }
    return false;
}

bool motion_set(Project& p, int pattern, int lane, int slot, uint8_t v) {
    if (!valid_args(pattern, lane, slot)) return false;
    MotionStore& m = p.motion;
    MotionRef* r = take_ref(m, pattern, lane);
    if (r == nullptr) {
        m.fails++;
        return false;
    }
    uint16_t& pg = r->page[slot / kMotionPageSlots];
    if (pg == 0) {
        const int i = page_take(m);
        if (i < 0) {
            m.fails++;
            ref_release_if_empty(*r);
            return false;
        }
        pg = uint16_t(i + 1);
    }
    MotionPage& page = m.page[pg - 1];
    const int i = slot % kMotionPageSlots;
    page.has |= 1ull << i;
    page.v[i] = v;
    return true;
}

uint32_t motion_lanes(const Project& p, int pattern) {
    if (pattern < 0 || pattern >= kPatternSlots) return 0;
    uint32_t mask = 0;
    for (const MotionRef& r : p.motion.ref[pattern]) {
        if (r.lane1 == 0 || r.lane1 > kMotionLanes) continue;
        for (uint16_t pg : r.page)
            if (pg && p.motion.page[pg - 1].has) {
                mask |= 1u << (r.lane1 - 1);
                break;
            }
    }
    return mask;
}

void motion_lane_get(const Project& p, int pattern, int lane, MotionLaneData& out) {
    std::memset(&out, 0, sizeof out);
    if (!valid_args(pattern, lane, 0)) return;
    const MotionRef* r = find_ref(p.motion, pattern, lane);
    if (r == nullptr) return;
    for (int b = 0; b < kMotionBars; b++) {
        if (r->page[b] == 0) continue;
        const MotionPage& page = p.motion.page[r->page[b] - 1];
        out.has[b] = page.has;   // kMotionPageSlots == 64: one word a bar
        std::memcpy(out.v + b * kMotionPageSlots, page.v, kMotionPageSlots);
    }
}
static_assert(kMotionPageSlots == 64, "motion_lane_get: one has-word a page");

bool motion_lane_put(Project& p, int pattern, int lane, const MotionLaneData& d) {
    if (!valid_args(pattern, lane, 0)) return false;
    MotionStore& m = p.motion;
    if (d.empty()) {
        motion_lane_clear(p, pattern, lane);
        return true;
    }
    MotionRef* r = take_ref(m, pattern, lane);
    if (r == nullptr) {
        m.fails++;
        return false;
    }
    bool ok = true;
    for (int b = 0; b < kMotionBars; b++) {
        if (d.has[b] == 0) {
            page_free(m, r->page[b]);
            continue;
        }
        if (r->page[b] == 0) {
            const int i = page_take(m);
            if (i < 0) {
                m.fails++;
                ok = false;
                continue;
            }
            r->page[b] = uint16_t(i + 1);
        }
        MotionPage& page = m.page[r->page[b] - 1];
        page.has = d.has[b];
        std::memcpy(page.v, d.v + b * kMotionPageSlots, kMotionPageSlots);
    }
    ref_release_if_empty(*r);
    return ok;
}

void motion_lane_clear(Project& p, int pattern, int lane) {
    if (!valid_args(pattern, lane, 0)) return;
    MotionRef* r = find_ref(p.motion, pattern, lane);
    if (r == nullptr) return;
    for (uint16_t& pg : r->page) page_free(p.motion, pg);
    r->lane1 = 0;
}

void motion_pattern_clear(Project& p, int pattern) {
    if (pattern < 0 || pattern >= kPatternSlots) return;
    for (MotionRef& r : p.motion.ref[pattern]) {
        for (uint16_t& pg : r.page) page_free(p.motion, pg);
        r.lane1 = 0;
    }
}

bool motion_pattern_copy(Project& p, int src, int dst) {
    if (src < 0 || src >= kPatternSlots || dst < 0 || dst >= kPatternSlots) return false;
    if (src == dst) return true;
    MotionStore& m = p.motion;
    motion_pattern_clear(p, dst);
    bool ok = true;
    for (int k = 0; k < kPatternLanes; k++) {
        const MotionRef& from = m.ref[src][k];
        if (from.lane1 == 0) continue;
        MotionRef& to = m.ref[dst][k];   // dst is clear: the same row is free
        to.lane1 = from.lane1;
        for (int b = 0; b < kMotionBars; b++) {
            if (from.page[b] == 0) continue;
            const int i = page_take(m);
            if (i < 0) {
                m.fails++;
                ok = false;
                continue;
            }
            m.page[i] = m.page[from.page[b] - 1];
            to.page[b] = uint16_t(i + 1);
        }
        ref_release_if_empty(to);
    }
    return ok;
}

int motion_free_pages(const Project& p) { return kMotionPages - int(p.motion.used); }

bool motion_valid(const Project& p) {
    static bool seen[kMotionPages];
    std::memset(seen, 0, sizeof seen);
    uint32_t refs = 0;
    for (int pat = 0; pat < kPatternSlots; pat++) {
        uint32_t lanes = 0;
        for (const MotionRef& r : p.motion.ref[pat]) {
            if (r.lane1 == 0) {
                for (uint16_t pg : r.page)
                    if (pg) return false;
                continue;
            }
            if (r.lane1 > kMotionLanes) return false;
            const uint32_t bit = 1u << (r.lane1 - 1);
            if (lanes & bit) return false;   // one ref a lane
            lanes |= bit;
            for (uint16_t pg : r.page) {
                if (pg == 0) continue;
                const int i = pg - 1;
                if (i >= kMotionPages || seen[i] || !((p.motion.map[i >> 6] >> (i & 63)) & 1u)) return false;
                seen[i] = true;
                refs++;
            }
        }
    }
    uint32_t bits = 0;
    for (uint64_t w : p.motion.map) bits += uint32_t(__builtin_popcountll(w));
    return refs == p.motion.used && bits == p.motion.used;
}

}  // namespace kern
