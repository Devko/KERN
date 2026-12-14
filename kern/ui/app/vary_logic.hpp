// KERN UI: MUTATE and GEN on the screen (docs/concept/20-mutate-gen.md, EngineView / SurfaceView v32).
// A press of the MUTATE or GEN pad (MASTER row 3 pads 7 / 8, CLIP row 3 columns 3 / 4) writes a
// CANDIDATE into the playing pattern: heard at once, kept by the jog push (one undo step) or thrown
// away by UNDO or DELETE + the pad (REVERT). Until then it is undecided: the screen marks it as
// pending (amber), never as the hand or as a record / delete.
//
// Pure words and numbers for the pages (the strip's Q-Link cells, the band's prompt, STEP's plate,
// PERFORM's lanes, MASTER's cells); host-tested in test_ui_vary. The role and EVOLVE names mirror
// core/vary.hpp (the UI does not link core/vary.cpp; the OLED page mirrors them the same way).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include "ipc/views.hpp"
#include "personalities/step/scales.hpp"

namespace kern::ui {

constexpr int kVaryRoles = 7;      // core/vary.hpp VaryRole: KICK .. CHORDS
constexpr int kVaryEvolves = 9;    // core/vary.hpp kEvolveChoices: OFF, ORBIT 1-8 bars, DRIFT 1-8 bars
inline const char* vary_role_word(int r) {
    static constexpr const char* k[kVaryRoles] = {"KICK", "SNARE", "HATS", "PERC", "BASS", "LEAD", "CHORDS"};
    return r >= 0 && r < kVaryRoles ? k[r] : "LEAD";
}
inline const char* vary_evolve_word(int e) {
    static constexpr const char* k[kVaryEvolves] = {"OFF",          "ORBIT 1 BAR",  "ORBIT 2 BARS",
                                                    "ORBIT 4 BARS", "ORBIT 8 BARS", "DRIFT 1 BAR",
                                                    "DRIFT 2 BARS", "DRIFT 4 BARS", "DRIFT 8 BARS"};
    return e >= 0 && e < kVaryEvolves ? k[e] : "OFF";
}
inline int vary_evolve_bars(int e) {
    static constexpr int k[kVaryEvolves] = {0, 1, 2, 4, 8, 1, 2, 4, 8};
    return e >= 0 && e < kVaryEvolves ? k[e] : 0;
}
// 1 MUTATE, 2 GEN (EngineView.vary_kind, SurfaceView.vary_held).
inline const char* vary_kind_word(int kind) { return kind == 2 ? "GEN" : "MUTATE"; }

// The engine publishes v32.
inline bool vary_known(const EngineView& ev) { return ev.version >= 32; }
// A candidate plays (until KEEP or REVERT).
inline bool vary_plays(const EngineView& ev) { return vary_known(ev) && ev.vary_kind != 0 && ev.vary_tracks != 0; }
// Track t holds the candidate in the pattern the screen shows (the playing one).
inline bool vary_on_track(const EngineView& ev, int t) {
    return vary_plays(ev) && t >= 0 && t < kMaxTracks && (ev.vary_tracks >> t & 1u) && ev.vary_pattern == ev.pattern;
}
inline int vary_track_count(const EngineView& ev) { return vary_plays(ev) ? __builtin_popcountll(ev.vary_tracks) : 0; }
// The amount the held pad (or the candidate's kind) works at: MUTATE AMOUNT, GEN DENSITY (0..100).
inline int vary_amount(const EngineView& ev, int kind) { return std::min<int>(kind == 2 ? ev.gen_density : ev.mutate_amount, 100); }

// The candidate in words: "MUTATE BASS" (one track: its name), "GEN ALL · 5" (ALL, the tracks).
inline void vary_title(const EngineView& ev, char* out, std::size_t n) {
    if (!vary_plays(ev)) { if (n) out[0] = 0; return; }
    const int c = vary_track_count(ev);
    if (c == 1) {
        const int t = __builtin_ctzll(ev.vary_tracks);
        std::snprintf(out, n, "%s %.*s", vary_kind_word(ev.vary_kind), kNameLen, ev.tracks[t].name);
    } else {
        std::snprintf(out, n, "%s ALL \xC2\xB7 %d", vary_kind_word(ev.vary_kind), c);
    }
}

// EVOLVE's next draw: the bar (1-based) of the next bar line that counts (every n bars from the
// start of play, as engine/vary.cpp vary_evolve counts them), 0 when EVOLVE is off, no candidate
// plays, or the transport is stopped. A MUTATE candidate and a GEN one both evolve (by MUTATE).
inline int vary_evolve_bar(const EngineView& ev) {
    if (!vary_plays(ev) || !ev.playing) return 0;
    const int n = vary_evolve_bars(ev.evolve);
    if (n <= 0) return 0;
    return int((ev.bar / uint32_t(n) + 1) * uint32_t(n)) + 1;
}

// The key GEN writes melodic parts in: the NOTE pads' scale on their root, packed as Cmd::Generate's
// b (core/vary.hpp gen_key_pack; step_map.cpp gen_key does the same for the pad).
inline int32_t vary_gen_key(const SurfaceView& sv) {
    using namespace kern::step;
    const Scale& sc = kScales[sv.scale < kScaleCount ? sv.scale : 0];
    const int root = sv.root % 12;
    int32_t mask = 0;
    for (int i = 0; i < sc.n; ++i) mask |= int32_t(1) << ((root + sc.steps[i]) % 12);
    return mask | (int32_t(root) << 12);
}

}  // namespace kern::ui
