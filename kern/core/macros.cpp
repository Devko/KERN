// core/macros.hpp has the design.
#include "macros.hpp"

namespace kern {

bool macro_target_usable(const MacroTarget& m, int track_count) {
    if (!m.on) return false;
    if (m.track == kMacroMaster) return m.param < kMasterParams;
    if (m.track == kMacroMaster2) return m.param < kMaster2Params;
    return m.track < track_count && m.param < kAddrs && param_sceneable(m.param);
}

int macro_count(const Macro& m, int track_count) {
    int n = 0;
    for (const MacroTarget& x : m.targets) n += macro_target_usable(x, track_count) ? 1 : 0;
    return n;
}

bool macros_active(const Project& p) {
    for (int i = 0; i < kMacros; i++)
        if (p.macro_pos[i] > 0.0f)
            for (const MacroTarget& x : p.macros[i].targets)
                if (x.on) return true;
    return false;
}

namespace {
float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN comes out 0 (as core/params)
}  // namespace

void macro_apply_track(const Project& p, int t, float v[kAddrs], uint64_t locked, int skip, const float* heard) {
    for (int i = 0; i < kMacros; i++) {
        const float pos = heard ? heard[i] : p.macro_pos[i];
        if (!(pos > 0.0f) || i == skip) continue;
        for (const MacroTarget& x : p.macros[i].targets) {
            if (!x.on || x.track != t || !macro_target_usable(x, p.track_count)) continue;
            if ((locked >> x.param) & 1u) continue;
            v[x.param] = clamp01(macro_sweep(v[x.param], x.high, pos));
        }
    }
}

void macro_apply_master(const Project& p, float master[kMasterParams], float master2[kMaster2Params], int skip,
                        const float* heard) {
    for (int i = 0; i < kMacros; i++) {
        const float pos = heard ? heard[i] : p.macro_pos[i];
        if (!(pos > 0.0f) || i == skip) continue;
        for (const MacroTarget& x : p.macros[i].targets) {
            if (!macro_target_usable(x, p.track_count)) continue;
            if (x.track == kMacroMaster) master[x.param] = clamp01(macro_sweep(master[x.param], x.high, pos));
            else if (x.track == kMacroMaster2) master2[x.param] = clamp01(macro_sweep(master2[x.param], x.high, pos));
        }
    }
}

}  // namespace kern
