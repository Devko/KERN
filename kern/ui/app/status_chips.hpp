// KERN UI: status chips (docs/reviews/2026-12-14-ui-coverage.md UIC2-UIC7): the states the engine keeps
// that change what is heard or what the controls do and that no page shows, as small ruled cells in
// the top right of the main area, right to left, quiet when they do not apply.
//
//   CLIP T3 +1           a track, group bus or the master went over 0 dBFS (LV42, red, flashing); held 2 s after
//                        the last one, +n: how many more are flagged on MIXER until touched. Always rightmost.
//   EXPORT 42 %          a worker renders (amber, a run along the foot); the result for a few seconds
//   LEARN                MIDI learn waits for a Q-Link, then for a controller (amber); the count of maps
//   RAMP > 128.0         a tempo ramp runs: where to, the bars left (amber)
//   VARI +1.2            VARISPEED away from zero, in semitones
//   LOCK                 scene 8 holds the stashed sound (SQ9a)
//   CUE 2                tracks are on the cue mix (LV22); XF the crossfader moves tracks (LV38)
//   RND 3                tracks play LIVE RND (SQ9)
//   MUTES 1 3 4          MIXER only: the stored mute states (SQ9)
//
// Pure: test_ui_status_chips. status_chips.cpp draws the row.
#pragma once
#include <cstdint>
#include <cstdio>
#include "ipc/views.hpp"

namespace kern::ui {

class Widget;
Widget* make_status_chips(Widget& parent);

enum class ChipTone : uint8_t { Info, On, Pending, Alert, Clip };

struct Chip {
    char text[40] = {};
    ChipTone tone = ChipTone::Info;
    float run = -1.f;   // 0..1 a run along the foot; < 0 none
};

// What the widget remembers of the export worker: how long ago it finished (s, < 0 never) and how.
struct ExportMemo {
    float since = -1.f;
    uint8_t state = 0;   // engine/export.hpp kExDone / kExFailed / kExCancelled
};
inline constexpr float kExportShowDone = 6.f, kExportShowFailed = 10.f;

inline constexpr int kMaxChips = 10;

inline int bit_count(uint64_t x) {
    int n = 0;
    for (; x; x &= x - 1) ++n;
    return n;
}

// The CLIP chip's text (LV42), or false when nothing went over in the last OverFlags::kHoldMs: the newest
// source by name, and how many others are still flagged.
inline constexpr int kClipHoldMs = 2000;   // engine/over_flags.hpp kHoldMs
inline bool clip_chip_text(const EngineView& ev, char* out, int n) {
    if (ev.version < 67 || ev.over_kind == 0 || ev.over_age_ms >= kClipHoldMs) return false;
    const int more = bit_count(ev.over_tracks) + bit_count(ev.over_groups & 0xFu) + (ev.over_master ? 1 : 0) - 1;
    char src[16];
    switch (ev.over_kind) {
    case 1: std::snprintf(src, sizeof src, "T%d", int(ev.over_idx) + 1); break;
    case 2: std::snprintf(src, sizeof src, "GRP %d", int(ev.over_idx) + 1); break;
    default: std::snprintf(src, sizeof src, "MASTER"); break;
    }
    if (more > 0) std::snprintf(out, size_t(n), "CLIP %s +%d", src, more);
    else std::snprintf(out, size_t(n), "CLIP %s", src);
    return true;
}

inline int status_chips(const EngineView& ev, bool mixer_page, const ExportMemo& ex, Chip* out, bool sustained = true, bool menu = false) {
    int n = 0;
    auto add = [&](ChipTone tone, float run, const char* fmt, auto... a) {
        if (n >= kMaxChips) return;
        Chip& c = out[n++];
        if constexpr (sizeof...(a) == 0) std::snprintf(c.text, sizeof c.text, "%s", fmt);
        else std::snprintf(c.text, sizeof c.text, fmt, a...);
        c.tone = tone;
        c.run = run;
    };
    const int v = int(ev.version);
    {   // LV42: first, so it is the one in the corner
        char t[40];
        if (clip_chip_text(ev, t, sizeof t)) add(ChipTone::Clip, -1.f, "%s", t);
    }
    if (v >= 85) {
        if (ev.checkpoint_failed)
            add(ChipTone::Alert, -1.f, "SAVE FAILED / %.23s", ev.checkpoint_name[0] ? ev.checkpoint_name : "UNTITLED");
        else if (ev.checkpoint_pending && !ev.launch_saving) add(ChipTone::Pending, -1.f, "SAVING STAGE EDITS");
        if (!menu && ev.chain_on && ev.playing && !ev.proj_queued) {
            if (ev.song_flags & kSongFlagBack) add(ChipTone::Pending, -1.f, "BACK TO SONG PENDING");
            else if (ev.song_flags & kSongFlagHold) add(ChipTone::On, -1.f, "SONG HOLD");
            else if (ev.hand_set || ev.hand_mutes || ev.auto_held) add(ChipTone::On, -1.f, "MANUAL OVERRIDE");
        }
        if (!menu && ev.cpu_hot && sustained) add(ChipTone::Alert, -1.f, "CPU HIGH / FREEZE A TRACK");
        else if (!menu && ev.poly_limited) add(ChipTone::Alert, -1.f, "VOICE LIMIT / SHORTEN RELEASE");
        else if (!menu && ev.poly_load >= 90) add(ChipTone::Pending, ev.poly_load * .01f, "VOICES %d / %d%% USED", int(ev.poly_voices), int(ev.poly_load));
    }
    if (v >= 51) {
        if (ev.ex_state == 1) add(ChipTone::Pending, float(ev.ex_percent) / 100.f, "EXPORT %d %%", int(ev.ex_percent));
        else if (ex.since >= 0.f && ex.state == 2 && ex.since < kExportShowDone) add(ChipTone::On, -1.f, "EXPORT DONE %d FILES", int(ev.ex_files));
        else if (ex.since >= 0.f && ex.state == 3 && ex.since < kExportShowFailed) add(ChipTone::Alert, -1.f, "EXPORT FAILED");
    }
    if (v >= 52 && ev.learn_state) {
        if (ev.learn_state == 1) add(ChipTone::Pending, -1.f, "LEARN: TOUCH A Q-LINK \xC2\xB7 %d MAPPED", int(ev.learn_maps));
        else add(ChipTone::Pending, -1.f, "LEARN: MOVE A CONTROLLER \xC2\xB7 %d MAPPED", int(ev.learn_maps));
    }
    if (v >= 57) {
        if (ev.tramp_bars_left_x10 > 0 && ev.tramp_target > 0.f)
            add(ChipTone::Pending, -1.f, "RAMP > %.1f \xC2\xB7 %.1f BARS", double(ev.tramp_target), double(ev.tramp_bars_left_x10) / 10.0);
        if (ev.vari_tenths != 0) {
            const int t = ev.vari_tenths < 0 ? -ev.vari_tenths : ev.vari_tenths;
            add(ChipTone::On, -1.f, "VARI %s%d.%d", ev.vari_tenths < 0 ? "-" : "+", t / 10, t % 10);
        }
    }
    if (v >= 58 && ev.lock_on) add(ChipTone::On, -1.f, "LOCK");
    if (v >= 53) {
        int cue = 0;
        for (int t = 0; t < kMaxTracks && t < 64; ++t) cue += int(ev.cue_mask >> t & 1u);
        if (cue) add(ChipTone::On, -1.f, "CUE %d", cue);
        if (ev.xf_any) {
            int a = 0, b = 0;
            for (int t = 0; t < kMaxTracks; ++t) { a += ev.xf_side[t] == 1; b += ev.xf_side[t] == 2; }
            add(ChipTone::On, -1.f, "XF A %d B %d", a, b);
        }
    }
    if (v >= 57) {
        int rnd = 0;
        for (int t = 0; t < kMaxTracks; ++t) rnd += ev.live_rnd[t] != 0;
        if (rnd) add(ChipTone::On, -1.f, "RND %d", rnd);
        if (mixer_page && ev.mute_state_set) {
            char s[24] = {};
            int k = 0;
            for (int i = 0; i < 8 && k < 20; ++i)
                if (ev.mute_state_set >> i & 1u) k += std::snprintf(s + k, sizeof s - size_t(k), "%s%d", k ? " " : "", i + 1);
            add(ChipTone::Info, -1.f, "MUTES %s", s);
        }
    }
    return n;
}

}  // namespace kern::ui
