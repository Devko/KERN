// Live arrangement ownership and the existing BACK TO SONG launch policy, from one EngineView.
#pragma once
#include <cstdio>
#include "personalities/step/song_view.hpp"
#include "ui/data/model.hpp"
#include "ui/app/perform_logic.hpp"

namespace kern::ui::song_return {

inline bool waiting(const EngineView& v) { return (v.song_flags & kSongFlagBack) != 0; }
inline bool available(const EngineView& v) {
    return v.version >= 39 && (v.hand_set || v.hand_mutes || v.auto_held || waiting(v) || (v.song_flags & kSongFlagHold));
}
inline bool mute_held(const EngineView& v, int track) { return (v.hand_mutes >> track & 1u) != 0; }
inline int grid(const EngineView& v) { return launch_quantize_grid(v.launch_quantize, view_bar16(v)); }
inline bool quantized(const EngineView& v) { return v.playing && (waiting(v) || grid(v) > 1); }

// During read-ahead the exact line is unknown. A ready project only supersedes
// a quantized return when it lands on that line or earlier.
inline bool project_first(const EngineView& v) {
    return proj_waiting(v) && (v.proj_queued == 3 ||
        (quantized(v) && (v.proj_queued == 1 || v.proj_queued_steps <= v.launch_steps + .001f)));
}

inline const Section* target(const EngineView& v) {
    if (!v.chain_on || project_first(v)) return nullptr;
    if (quantized(v)) {
        // A project or explicit launch can change the song before BACK lands. A natural cycle
        // boundary can do so too, except while HOLD keeps the slot repeating.
        const bool at_boundary = v.switch_steps <= v.launch_steps + 0.001f;
        const bool held = (v.song_flags & kSongFlagHold) != 0;
        if (v.queued_pattern != 255 || (!held && at_boundary && v.chain_next != v.chain_pos))
            return nullptr;
    }
    return song_view::slot_section(v, v.chain_pos);
}

inline void timing_text(const EngineView& v, char* out, int size) {
    if (project_first(v)) {
        std::snprintf(out, size, "%s", v.proj_queued == 1 ? "READING" : "LOAD FIRST");
        return;
    }
    if (!quantized(v)) {
        std::snprintf(out, size, "NOW");
        return;
    }
    if (v.count_in_left) {
        std::snprintf(out, size, "AFTER COUNT-IN");
        return;
    }
    const uint64_t q = std::max(1, grid(v));  // a waiting return survives a change to NONE.
    const uint64_t pos = position16(v);
    const uint64_t line = pos + q - pos % q;
    const auto bp = meter_pos(line, view_meter_num(v), view_meter_den(v));
    if (bp.sixteenth)
        std::snprintf(out, size, "AT %u.%u.%u", bp.bar + 1, bp.beat + 1, bp.sixteenth + 1);
    else if (bp.beat)
        std::snprintf(out, size, "AT %u.%u", bp.bar + 1, bp.beat + 1);
    else
        std::snprintf(out, size, "AT BAR %u", bp.bar + 1);
}

inline void append(char* out, int size, const char* token) {
    const int used = int(std::strlen(out));
    if (used < size) std::snprintf(out + used, size - used, "%s%s", used ? " \xC2\xB7 " : "", token);
}

inline void held_text(const EngineView& v, char* out, int size) {
    out[0] = 0;
    if (v.hand_set & kSecSceneA) append(out, size, "A");
    if (v.hand_set & kSecSceneB) append(out, size, "B");
    if (v.hand_set & kSecMorph) append(out, size, "MORPH");
    if (v.hand_set & kSecEnergy) append(out, size, "ENERGY");
    if (v.hand_set & kSecTempo) append(out, size, "BPM");
    if (v.hand_set & kSecTranspose) append(out, size, "TRANS");
    char n[16];
    if (v.hand_mutes) {
        const int count = __builtin_popcountll(v.hand_mutes);
        std::snprintf(n, sizeof n, "%d MUTE%s", count, count == 1 ? "" : "S");
        append(out, size, n);
    }
    if (v.auto_held) {
        std::snprintf(n, sizeof n, "%d AUTO", __builtin_popcount(v.auto_held));
        append(out, size, n);
    }
    if (v.song_flags & kSongFlagHold) append(out, size, "HOLD");
}

inline void target_text(const EngineView& v, char* out, int size) {
    out[0] = 0;
    if (project_first(v)) {
        ProjNext project;
        proj_next_text(v, project);
        std::snprintf(out, size, "%s  %s", v.proj_queued == 1 ? "READING" : "NEXT PROJECT", project.name);
        return;
    }
    if (const Section* s = target(v)) {
        char values[112];
        const char* tokens[7];
        const int n = song_view::field_tokens(*s, values, sizeof values, tokens, 7);
        for (int i = 0; i < n; ++i) append(out, size, tokens[i]);
        if (v.auto_held) append(out, size, "AUTO");
        if (v.song_flags & kSongFlagHold) append(out, size, "RESUME");
    } else if (v.chain_on) {
        append(out, size, "ACTIVE SECTION AT RETURN");
    }
    if (out[0] == 0) append(out, size, "RELEASE OVERRIDES");
}

}  // namespace kern::ui::song_return
