// KERN: a project's samples (core/project_samples.hpp).
#include "project_samples.hpp"
#include "song.hpp"

#include <cstdio>
#include <cstring>

namespace kern {

static bool current_pad(const Project& p, const XpadEdit& x, uint16_t kits) {
    if (!x.active || x.kit >= kKits || x.track >= p.track_count || !(kits & (1u << x.kit))) return false;
    const auto& m = kit_track(p, x.kit, x.track).smap;
    return m.nzones == 1 && m.zones[0].slot == x.program;
}

bool project_sample_used(const Project& p, int index) {
    const uint16_t kits = kits_used_mask(p);   // SQ10: a zone in any kit a bank plays keeps its file
    for (const auto& x : p.xpads)
        if (x.lo && x.replacement == index && current_pad(p, x, kits)) return true;
    for (int k = 0; k < kKits; k++) {
        if (!((kits >> k) & 1u)) continue;
        for (int t = 0; t < kMaxTracks; t++) {
            const SampleMap& m = kit_track(p, k, t).smap;
            for (int z = 0; z < m.nzones && z < kSampleZones; z++)
                if (m.zones[z].slot == index) return true;
        }
    }
    return false;
}

// Work out what can be dropped before changing any path. An incoming file
// already in the table must survive collection even if no live zone uses it.
static int reclaim(Project& p, const bool* keep, int minimum) {
    bool drop[kProjectSamples]{};
    int n = 0;
    for (int i = 0; i < kProjectSamples; ++i) {
        if (!p.sample_path[i][0] || (keep && keep[i]) || project_sample_used(p, i)) continue;
        drop[i] = true;
        ++n;
    }
    if (n < minimum) return -1;
    const auto kits = kits_used_mask(p);
    for (auto& x : p.xpads)
        if (x.active && !current_pad(p, x, kits)) x = {};
    for (int i = 0; i < kProjectSamples; ++i) {
        if (!drop[i]) continue;
        p.sample_path[i][0] = 0;
        p.sample_slot[i] = 0;
        p.sample_serial[i] = 0;
    }
    return n;
}

int project_samples_gc(Project& p) {
    return reclaim(p, nullptr, 0);
}

bool project_samples_add(Project& p, const char* const* paths, int count, uint8_t* indices) {
    if (!paths || !indices || count < 1 || count > kSampleZones) return false;
    bool keep[kProjectSamples]{};
    int missing = 0, available = 0;
    for (const auto& path : p.sample_path) available += !path[0];
    for (int z = 0; z < count; ++z) {
        const char* path = paths[z];
        if (!path || !path[0] || strnlen(path, kSamplePathLen) >= kSamplePathLen) return false;
        int i = 0;
        while (i < kProjectSamples && std::strcmp(p.sample_path[i], path)) ++i;
        if (i < kProjectSamples) {
            keep[i] = true;
            indices[z] = uint8_t(i);
        } else {
            indices[z] = kNoSample;
            int first = 0;
            while (first < z && std::strcmp(paths[first], path)) ++first;
            if (first == z) ++missing;
        }
    }
    if (available < missing && reclaim(p, keep, missing - available) < 0) return false;

    // All unique new paths now fit. Never collect while building a partial map.
    int next = 0;
    for (int z = 0; z < count; ++z) {
        if (indices[z] != kNoSample) continue;
        while (p.sample_path[next][0]) ++next;
        std::strcpy(p.sample_path[next], paths[z]);
        p.sample_slot[next] = 0;
        p.sample_serial[next] = 0;
        indices[z] = uint8_t(next);
        for (int j = z + 1; j < count; ++j)
            if (!std::strcmp(paths[z], paths[j])) indices[j] = indices[z];
    }
    return true;
}

int project_sample_add(Project& p, const char* path) {
    uint8_t index;
    return project_samples_add(p, &path, 1, &index) ? int(index) : -1;
}

void project_sample_map(const Project& p, int t, SampleMap& out) {
    out = p.tracks[t].smap;
    if (out.nzones > kSampleZones) out.nzones = kSampleZones;
    for (int z = 0; z < out.nzones; z++) {
        SampleZone& zone = out.zones[z];
        const int i = zone.slot;
        const bool loaded = i < kProjectSamples && p.sample_path[i][0] != 0 && p.sample_serial[i] != 0;
        zone.slot = loaded ? p.sample_slot[i] : kNoSample;
        zone.serial = loaded ? p.sample_serial[i] : 0;
    }
}

}  // namespace kern
