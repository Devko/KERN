// Shared by the touchscreen and panel. A RING release is not a launch deadline.
#pragma once
#include "views.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace kern {
inline bool launch_feedback(const EngineView& v, char* out, std::size_t n) {
    if (v.version < 85 || !v.proj_queued) return false;
    if (v.proj_queued == 1) std::snprintf(out, n, "READING");
    else if (v.launch_saving) std::snprintf(out, n, "SAVING EDITS");
    else if (v.launch_ringing) std::snprintf(out, n, "RING TAILS");
    else if (!v.playing || !(v.proj_queued_steps > 0.f)) std::snprintf(out, n, "NOW");
    else {
        const float beats = v.proj_queued_steps / float(view_beat16(v));
        const int remaining = int(std::ceil(std::min(beats, 999.f)));
        std::snprintf(out, n, "%s %d BEAT%s", v.launch_release ? "RING IN" : "IN",
                      remaining, remaining == 1 ? "" : "S");
    }
    return true;
}
} // namespace kern
