// Preflight copies before touching a destination, its follow action or the undo ring.
#pragma once
#include "project.hpp"

namespace kern {

struct CopyCapacity {
    // All shrinking tracks first. Undo applies the same records in reverse,
    // so it also frees pages before growing another track.
    uint8_t order[kMaxTracks]{};

    bool fits(const Project& p, int src, int st, int dst, int dt, int count = 1) {
        int need = 0, first = 0, last = count;
        for (int i = 0; i < count; ++i) {
            const int delta = pages(p, src, st + i) - pages(p, dst, dt + i);
            need += delta;
            order[delta < 0 ? first++ : --last] = uint8_t(i);
        }
        // A cleared step may still own a page. Count reclaimable pages only
        // if needed. Leave collection to track_put, so a failed preflight
        // cannot change the page map during an in-flight save.
        int shortfall = need - pool_free_pages(p);
        if (shortfall <= 0) return true;
        for (int i = 0; i < kStepPages; ++i) {
            if (!((p.pool.map[i >> 6] >> (i & 63)) & 1u)) continue;
            if (empty(p.pool.page[i]) && --shortfall == 0) return true;
        }
        return false;
    }

    static int motion_pages(const Project& p, int pattern) {
        int count = 0;
        for (const auto& lane : p.motion.ref[pattern])
            for (auto page : lane.page) count += page != 0;
        return count;
    }

private:
    static bool empty(const StepPage& page) {
        for (const auto& step : page.steps)
            if (!step.empty()) return false;
        return true;
    }

    static int pages(const Project& p, int pattern, int track) {
        int count = 0;
        for (auto page : p.patterns[pattern].tracks[track].page)
            if (page && !empty(p.pool.page[page - 1])) ++count;
        return count;
    }
};

} // namespace kern
