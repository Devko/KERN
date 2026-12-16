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

int project_samples_gc(Project& p) {
    // Drop detached overrides before reusing either of their file indices.
    const auto kits = kits_used_mask(p);
    for (auto& x : p.xpads)
        if (x.active && !current_pad(p, x, kits)) x = {};
    int n = 0;
    for (int i = 0; i < kProjectSamples; i++) {
        if (p.sample_path[i][0] == 0 || project_sample_used(p, i)) continue;
        p.sample_path[i][0] = 0;
        p.sample_slot[i] = 0;
        p.sample_serial[i] = 0;
        n++;
    }
    return n;
}

int project_sample_add(Project& p, const char* path) {
    if (path == nullptr || path[0] == 0) return -1;
    for (int pass = 0; pass < 2; pass++) {
        int free_at = -1;
        for (int i = 0; i < kProjectSamples; i++) {
            if (p.sample_path[i][0] == 0) {
                if (free_at < 0) free_at = i;
            } else if (std::strncmp(p.sample_path[i], path, kSamplePathLen - 1) == 0) {
                return i;
            }
        }
        if (free_at >= 0) {
            std::snprintf(p.sample_path[free_at], kSamplePathLen, "%s", path);
            p.sample_slot[free_at] = 0;
            p.sample_serial[free_at] = 0;
            return free_at;
        }
        if (pass == 0 && project_samples_gc(p) == 0) break;
    }
    return -1;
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
