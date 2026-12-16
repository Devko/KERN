// KERN UI: the PERFORM bank, the 8 stored scenes and the performance mixer (the STRATA port,
// EngineView v14 / v16) in the screen's words. Pure: host-tested in test_ui_perform_bank; the strip
// (macros), PERFORM's SCENES block (slots) and MIXER's MASTER view (perf FX, kill EQ, looper,
// ENERGY, TRANSPOSE) draw from it.
//
//  - Macros (core/macros.hpp, engine/perform_bank.cpp): eight knobs on the PERFORM bank
//    (SurfaceView.knob_page 9), each driving up to four parameters (a track's, or the MASTER
//    page's two banks). SHIFT + KNOBS makes the macro last touched learn: the next parameters
//    turned become its targets; SHIFT + KNOBS again ends it. The view carries each target's track
//    and parameter id, not its name: a name is the track's (its machine's when it has none) and
//    the parameter's: KERN's own (ids 15-31, the same on every machine), the selected track's
//    ParamViews where the track plays the same machine (what the engine published), else the
//    machine's table (core/params.cpp param_def, linked into kern-ui). While a macro learns (v21)
//    the view also carries what it has caught so far (learn_track / learn_param).
//  - Scenes: eight stored scenes; scene_ab says which sit at A and B; a ScenePick for the side
//    being heard waits for the launch line (scene_pick_side / slot).
//  - The performance mixer (engine/perfmix.hpp): one effect at a time (slots 1-15, 13 MORPH is the
//    crossfader's), the glide's target, the kill EQ's switches, the master looper.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "core/perffx.hpp"
#include "ipc/views.hpp"
#include "ui/app/machines.hpp"

namespace kern::ui {

// ---------------------------------------------------------------- macros

// EngineView.macro_track: a track, or the MASTER page's banks (core/project.hpp kMacroMaster*).
inline constexpr uint8_t kMacroTrackMaster = 0xFE, kMacroTrackMaster2 = 0xFD, kMacroTrackNone = 0xFF;

inline bool perform_bank_view(const EngineView& ev) { return ev.version >= 16; }
inline bool perf_mixer_view(const EngineView& ev) { return ev.version >= 14; }

// KERN's own track parameters (core/params.hpp kPVolume .. kPTranspose): the same name on every
// machine (core/params.cpp kFxBank / kTrigBank and the VOLUME on bank 1 knob 8).
inline const char* kern_param_name(int id) {
    static const char* const n[17] = {"VOLUME", "DELAY", "REVERB", "CHORUS", "PAN", "DUCK", "LFO RATE", "LFO DEPTH",
                                      "LFO DEST", "NOTE", "VELOCITY", "LENGTH", "PROB", "SLIDE", "ACCENT", "STEPS",
                                      "TRANSPOSE"};
    return id >= 15 && id < 32 ? n[id - 15] : nullptr;
}

// The name of track `t`'s parameter `p`: KERN's own parameters always; the selected track's
// ParamViews when `t` plays the same machine (the names the engine published); else the machine's
// table (core/params.cpp); "" when neither knows it (a machine this build has no table for: the
// caller prints the bank and knob).
inline const char* track_param_name(const EngineView& ev, int t, int p) {
    if (p < 0 || p >= kTrackParams) return "";
    if (const char* k = kern_param_name(p)) return k;
    if (t < 0 || t >= kMaxTracks) return "";
    const int sel = ev.selected_track;
    if (sel < kMaxTracks && ev.tracks[t].machine == ev.tracks[sel].machine && ev.params[p].name[0]) return ev.params[p].name;
    const int mach = ev.tracks[t].machine;
    if (mach >= kMachineCount) return "";
    const char* n = param_def(MachineId(mach), p).name;
    return n ? n : "";
}

// A track as a target names it: its name in caps; its machine's name when it has none; else its
// number ("07").
inline void target_track_text(const EngineView& ev, int tr, char* out, std::size_t n) {
    if (!n) return;
    out[0] = 0;
    if (tr < 0 || tr >= kMaxTracks) return;
    std::snprintf(out, n, "%.*s", int(kNameLen), ev.tracks[tr].name);
    for (char* c = out; *c; ++c)
        if (*c >= 'a' && *c <= 'z') *c = char(*c - 'a' + 'A');
    if (out[0]) return;
    const int mach = ev.tracks[tr].machine;
    if (mach < machines_known() && std::strcmp(machine_label(mach), "?") != 0) std::snprintf(out, n, "%.16s", machine_label(mach));
    else std::snprintf(out, n, "%02d", tr + 1);
}

// One (track, parameter) as the screen prints it: "BASS CUTOFF", "KICK DECAY", "MASTER REVERB",
// "MASTER 2 LOW"; "07 SOUND Q3" for a parameter no table names. `tr` is coded as macro_track
// (0xFE MASTER bank 1, 0xFD bank 2). False when there is no such target.
inline bool param_target_text(const EngineView& ev, int tr, int p, char* out, std::size_t n) {
    if (!n) return false;
    out[0] = 0;
    if (tr == kMacroTrackNone || p < 0) return false;
    if (tr == kMacroTrackMaster || tr == kMacroTrackMaster2) {
        const ParamView* bank = tr == kMacroTrackMaster ? ev.master : ev.master2;
        const char* name = p < 8 ? bank[p].name : "";
        if (name[0]) std::snprintf(out, n, "%s %.10s", tr == kMacroTrackMaster ? "MASTER" : "MASTER 2", name);
        else std::snprintf(out, n, "%s Q%d", tr == kMacroTrackMaster ? "MASTER" : "MASTER 2", (p & 7) + 1);
        return true;
    }
    if (tr < 0 || tr >= kMaxTracks || p >= kTrackParams) return false;
    char who[kNameLen + 20];
    target_track_text(ev, tr, who, sizeof who);
    const char* name = track_param_name(ev, tr, p);
    if (name[0]) std::snprintf(out, n, "%s %.10s", who, name);
    else {
        static const char* const bank[4] = {"SOUND", "FILTER", "FX", "TRIG"};
        std::snprintf(out, n, "%s %s Q%d", who, bank[(p / 8) & 3], p % 8 + 1);
    }
    return true;
}

// A macro's target i (param_target_text). False when the target is unused.
inline bool macro_target_text(const EngineView& ev, int macro, int i, char* out, std::size_t n) {
    if (!n) return false;
    out[0] = 0;
    if (macro < 0 || macro >= kMacros || i < 0 || i >= kMacroTargets) return false;
    return param_target_text(ev, ev.macro_track[macro][i], ev.macro_param[macro][i], out, n);
}

// A macro's state on the strip.
enum class MacroState : uint8_t { Empty, Set, Learning };
inline MacroState macro_state(const EngineView& ev, int k) {
    if (k < 0 || k >= kMacros) return MacroState::Empty;
    if (ev.macro_learn == k) return MacroState::Learning;
    return ev.macro_count[k] ? MacroState::Set : MacroState::Empty;
}
inline int macro_targets(const EngineView& ev, int k) {
    return k >= 0 && k < kMacros ? std::min<int>(ev.macro_count[k], kMacroTargets) : 0;
}
inline float macro_pos01(const EngineView& ev, int k) {
    return k >= 0 && k < kMacros ? std::clamp(ev.macro_pos[k], 0.f, 1.f) : 0.f;
}

// Every target of macro k, joined: "BASS CUTOFF · BASS RESO · MASTER REVERB". The number written.
inline int macro_target_list(const EngineView& ev, int k, char* out, std::size_t n) {
    if (!n) return 0;
    out[0] = 0;
    int w = 0;
    for (int i = 0; i < kMacroTargets; ++i) {
        char one[40];
        if (!macro_target_text(ev, k, i, one, sizeof one)) continue;
        const std::size_t len = std::strlen(out);
        std::snprintf(out + len, n - len, "%s%s", w ? "  \xC2\xB7  " : "", one);
        ++w;
    }
    return w;
}

// The strip cell's value line: "45%", "EMPTY", "LEARN 2/4".
inline void macro_value_text(const EngineView& ev, int k, char* out, std::size_t n) {
    switch (macro_state(ev, k)) {
    case MacroState::Learning: std::snprintf(out, n, "LEARN %d/%d", std::min<int>(ev.macro_learn_count, kMacroTargets), kMacroTargets); break;
    case MacroState::Empty: std::snprintf(out, n, "EMPTY"); break;
    case MacroState::Set: std::snprintf(out, n, "%d%%", int(macro_pos01(ev, k) * 100.f + 0.5f)); break;
    }
}

// While a macro learns: how many of its catches the view names (EngineView v21 learn_track /
// learn_param, the first macro_learn_count entries); 0 before v21 (the count alone).
inline int learn_known(const EngineView& ev) {
    if (!perform_bank_view(ev) || ev.version < 21 || ev.macro_learn < 0 || ev.macro_learn >= kMacros) return 0;
    return std::min<int>(ev.macro_learn_count, kMacroTargets);
}
inline bool learn_target_text(const EngineView& ev, int i, char* out, std::size_t n) {
    if (n) out[0] = 0;
    if (i < 0 || i >= learn_known(ev)) return false;
    return param_target_text(ev, ev.learn_track[i], ev.learn_param[i], out, n);
}
// The catches joined ("BASS CUTOFF  ·  KICK DECAY"). The number written.
inline int learn_target_list(const EngineView& ev, char* out, std::size_t n) {
    if (!n) return 0;
    out[0] = 0;
    int w = 0;
    for (int i = 0; i < learn_known(ev); ++i) {
        char one[40];
        if (!learn_target_text(ev, i, one, sizeof one)) continue;
        const std::size_t len = std::strlen(out);
        std::snprintf(out + len, n - len, "%s%s", w ? "  \xC2\xB7  " : "", one);
        ++w;
    }
    return w;
}
// Whether the learning macro has caught (track, param) (track coded as macro_track): its place
// among the catches, 1-based; 0 when not caught or nothing learns.
inline int learn_caught(const EngineView& ev, int track, int param) {
    for (int i = 0; i < learn_known(ev); ++i)
        if (ev.learn_track[i] == track && ev.learn_param[i] == param) return i + 1;
    return 0;
}

// While a macro learns (on any knob page): the band's block and words, as the engine's toast puts
// it ("Macro 4: turn up to 4 knobs, then SHIFT + KNOBS"). The binding (SHIFT + KNOBS,
// Act::MacroLearn; test_ui_perform_bank checks it) both starts and ends it. From v21 the words
// name the catches: "BASS CUTOFF  ·  KICK DECAY  ·  2/4  ·  THEN SHIFT + KNOBS".
struct LearnPrompt {
    char control[24] = {};   // "MACRO 3 LEARNS"
    char text[232] = {};
};
inline bool xy_learning(const EngineView& ev) {
    return ev.version >= 74 && ev.xy_slot >= 1 && ev.xy_slot <= 3 && (ev.xy_learning == 1 || ev.xy_learning == 2);
}

inline int xy_caught(const EngineView& ev) {
    if (!xy_learning(ev)) return 0;
    int count = 0;
    for (const auto& t : ev.xy_target[ev.xy_learning - 1]) count += t.on != 0;
    return count;
}

// Occupies the wordmark even when a held control has taken over the hint strip.
inline bool learn_badge(const EngineView& ev, char* out, std::size_t n) {
    if (xy_learning(ev))
        std::snprintf(out, n, "LEARN %c %d/8", 'X' + ev.xy_learning - 1, xy_caught(ev));
    else if (perform_bank_view(ev) && ev.macro_learn >= 0 && ev.macro_learn < kMacros)
        std::snprintf(out, n, "LEARN M%d %d/%d", ev.macro_learn + 1,
                      std::min<int>(ev.macro_learn_count, kMacroTargets), kMacroTargets);
    else return false;
    return true;
}

inline bool xy_learn_prompt(const EngineView& ev, LearnPrompt& out) {
    if (!xy_learning(ev)) return false;
    const int count = xy_caught(ev);
    std::snprintf(out.control, sizeof out.control, "XY %d  %c  %d/8%s", ev.xy_slot, 'X' + ev.xy_learning - 1,
                  count, count == 8 ? " FULL" : "");
    std::size_t used = 0;
    if (ev.version >= 77) for (const auto& prior : ev.xy_replaced) {
        if (!prior[0]) continue;
        std::snprintf(out.text + used, sizeof out.text - used, "%s%.23s", used ? ", " : "NEW PASS REPLACES  ", prior);
        used = std::strlen(out.text);
    }
    if (!used) std::snprintf(out.text, sizeof out.text, "%s", count == 8 ? "AXIS FULL  /  DONE OR CANCEL IN LAYOUT" :
                             "TURN KNOBS  /  DONE OR CANCEL IN LAYOUT");
    return true;
}

inline bool macro_learn_prompt(const EngineView& ev, LearnPrompt& out) {
    if (!perform_bank_view(ev) || ev.macro_learn < 0 || ev.macro_learn >= kMacros) return false;
    const int got = std::min<int>(ev.macro_learn_count, kMacroTargets);
    std::snprintf(out.control, sizeof out.control, "MACRO %d LEARNS", ev.macro_learn + 1);
    char list[160];
    const bool named = learn_target_list(ev, list, sizeof list) > 0;
    if (!got && macro_targets(ev, ev.macro_learn) && macro_target_list(ev, ev.macro_learn, list, sizeof list))
        std::snprintf(out.text, sizeof out.text, "NEW PASS REPLACES  %s  /  SHIFT + KNOBS TO END", list);
    else if (got == 0)
        std::snprintf(out.text, sizeof out.text, "TURN UP TO %d KNOBS, THEN SHIFT + KNOBS", kMacroTargets);
    else if (got >= kMacroTargets)
        std::snprintf(out.text, sizeof out.text, "%s  \xC2\xB7  %d/%d FULL  \xC2\xB7  SHIFT + KNOBS", named ? list : "KNOBS", got,
                      kMacroTargets);
    else
        std::snprintf(out.text, sizeof out.text, "%s  \xC2\xB7  %d/%d  \xC2\xB7  THEN SHIFT + KNOBS",
                      named ? list : "TURN UP TO 4 KNOBS", got, kMacroTargets);
    return true;
}

// ---------------------------------------------------------------- the 8 stored scenes

struct SceneSlot {
    bool used = false;       // stores anything
    bool at[2] = {};         // sits at A / at B
    int pick = -1;           // a pick waiting for the line brings it to this side (0 A, 1 B), -1 none
    bool leaving = false;    // sits at the side a waiting pick replaces
};
inline int scene_at(const EngineView& ev, int side) {
    const int s = ev.scene_ab[side & 1];
    return s >= 0 && s < kSceneSlots ? s : (side & 1);
}
inline bool scene_pick_waiting(const EngineView& ev) {
    return perform_bank_view(ev) && ev.scene_pick_side >= 0 && ev.scene_pick_side < kScenes && ev.scene_pick_slot >= 0 &&
           ev.scene_pick_slot < kSceneSlots;
}
inline SceneSlot scene_slot_info(const EngineView& ev, int slot) {
    SceneSlot s;
    if (slot < 0 || slot >= kSceneSlots) return s;
    s.used = ev.scene_slots_used >> slot & 1u;
    for (int side = 0; side < kScenes; ++side) s.at[side] = scene_at(ev, side) == slot;
    if (scene_pick_waiting(ev)) {
        if (ev.scene_pick_slot == slot) s.pick = ev.scene_pick_side;
        if (scene_at(ev, ev.scene_pick_side) == slot) s.leaving = true;
    }
    return s;
}
// The side a tap on a slot picks for: the one the morph is farther from, so the change is not heard
// and needs no line (B at exactly 50 %). The panel's way is to hold that scene and press the pad.
inline int scene_tap_side(float morph) { return morph > 0.5f ? 0 : 1; }

// ---------------------------------------------------------------- the performance mixer

// The slots' names (core/perffx.cpp perf_fx_name / perf_fx_short, mirrored: kern-ui does not link
// core/; test_ui_perform_bank compares them).
inline const char* perf_name(int fx) {
    static const char* const n[] = {"OFF", "LP SWEEP", "HP SWEEP", "HP RISER", "ECHO RISER", "ECHO FREEZE", "REVERB WASH",
                                    "MUTE BUS", "TAPE STOP", "BASS KILL", "PUMP", "CRUSH", "NOISE RISER", "MORPH", "GATE",
                                    "BUILD", "LOOPER"};
    static_assert(sizeof n / sizeof n[0] == size_t(PerfFx::count), "one name per PerfFx");
    return fx >= 0 && fx < int(PerfFx::count) ? n[fx] : "OFF";
}
inline const char* perf_short(int fx) {
    static const char* const n[] = {"OFF", "LP", "HP", "HPRIS", "ECHO", "FREEZ", "WASH", "MUTE", "TAPE",
                                    "BASS", "PUMP", "CRUSH", "NOISE", "MORPH", "GATE", "BUILD", "LOOP"};
    static_assert(sizeof n / sizeof n[0] == size_t(PerfFx::count), "one short name per PerfFx");
    return fx >= 0 && fx < int(PerfFx::count) ? n[fx] : "OFF";
}
inline const char* perf_glide_text(int g) {
    static const char* const n[4] = {"OFF", "1/16", "1 BEAT", "1 BAR"};
    return n[std::clamp(g, 0, 3)];
}

// The effects on the MASTER pads (rows 2-3, pads 9-22: personalities/step/step_map.cpp
// perf_slot_of_pad), in pad order: slots 1-12, then 14 and 15 (13 MORPH is the crossfader).
inline constexpr int kPerfPadSlots = 14;
inline int perf_slot_of_cell(int i) { return i < 0 || i >= kPerfPadSlots ? 0 : (i < 12 ? i + 1 : i + 2); }

// What the mixer does now and where a glide goes.
struct PerfNow {
    int fx = 0, amount = 0;            // heard now (0: dry)
    int target_fx = 0, target_amount = 0;
    bool gliding = false;              // a ride is under way (target differs)
    bool on = false;                   // an effect is up (amount > 0)
};
inline PerfNow perf_now(const EngineView& ev) {
    PerfNow p;
    if (!perf_mixer_view(ev)) return p;
    p.fx = ev.perf_fx < uint8_t(PerfFx::count) ? ev.perf_fx : 0;
    p.amount = std::min<int>(ev.perf_amount, kPerfAmountMax);
    p.target_fx = ev.perf_target_fx < uint8_t(PerfFx::count) ? ev.perf_target_fx : p.fx;
    p.target_amount = std::min<int>(ev.perf_target_amount, kPerfAmountMax);
    p.on = p.fx != 0 && p.amount > 0;
    p.gliding = p.target_fx != p.fx || p.target_amount != p.amount;
    return p;
}
// A slot's cell: heard (reversed), the glide's target (amber: it is on its way there), or neither.
enum class PerfCell : uint8_t { Off, Heard, Target, HeardAndTarget };
inline PerfCell perf_cell(const PerfNow& p, int slot) {
    const bool heard = p.on && p.fx == slot;
    const bool target = p.gliding && p.target_fx == slot && p.target_amount > 0;
    if (heard && target) return PerfCell::HeardAndTarget;
    if (heard) return PerfCell::Heard;
    return target ? PerfCell::Target : PerfCell::Off;
}

// Kill EQ (bit 0 LOW, 1 MID, 2 HIGH).
inline bool killed(const EngineView& ev, int band) { return perf_mixer_view(ev) && (ev.kills >> (band & 3) & 1u) && band < 3; }
inline const char* kill_band_name(int band) {
    static const char* const n[3] = {"LOW", "MID", "HIGH"};
    return n[std::clamp(band, 0, 2)];
}

// The master looper (EngineView.looper_state): how the screen shows it.
enum class LoopLamp : uint8_t { Idle, Armed, Recording, Playing };
inline LoopLamp loop_lamp(const EngineView& ev) {
    if (!perf_mixer_view(ev)) return LoopLamp::Idle;
    switch (ev.looper_state) {
    case 1: return LoopLamp::Armed;
    case 2: return LoopLamp::Recording;
    case 3: return LoopLamp::Playing;
    default: return LoopLamp::Idle;
    }
}
struct LoopText {
    char state[24] = {};     // "PLAYING", "ARMED", "RECORDING", "NO LOOP"
    char detail[64] = {};    // "2 BARS · BAR 2 OF 2", "RECORDS FROM THE BAR LINE", "1 · 2 · 4 · 8 BARS: PADS 5-8"
};
inline LoopText loop_text(const EngineView& ev) {
    LoopText t;
    const int bars = ev.looper_bars;
    switch (loop_lamp(ev)) {
    case LoopLamp::Armed:
        std::snprintf(t.state, sizeof t.state, "ARMED");
        std::snprintf(t.detail, sizeof t.detail, "RECORDS FROM THE BAR LINE");
        break;
    case LoopLamp::Recording:
        std::snprintf(t.state, sizeof t.state, "RECORDING");
        if (bars && ev.version >= 21) {   // looper_pos runs through the take (v21)
            const int b = std::min(bars, int(std::clamp(ev.looper_pos, 0.f, 0.9999f) * float(bars)) + 1);
            std::snprintf(t.detail, sizeof t.detail, "%d BAR%s OF THE MIX \xC2\xB7 BAR %d OF %d", bars, bars == 1 ? "" : "S", b, bars);
        } else if (bars) {
            std::snprintf(t.detail, sizeof t.detail, "%d BAR%s OF THE MIX", bars, bars == 1 ? "" : "S");
        } else {
            std::snprintf(t.detail, sizeof t.detail, "THE MIX");
        }
        break;
    case LoopLamp::Playing: {
        std::snprintf(t.state, sizeof t.state, "PLAYING");
        const int b = bars ? std::min(bars, int(std::clamp(ev.looper_pos, 0.f, 0.9999f) * float(bars)) + 1) : 0;
        if (bars) std::snprintf(t.detail, sizeof t.detail, "%d BAR%s \xC2\xB7 BAR %d OF %d", bars, bars == 1 ? "" : "S", b, bars);
        break;
    }
    case LoopLamp::Idle:
        std::snprintf(t.state, sizeof t.state, "NO LOOP");
        std::snprintf(t.detail, sizeof t.detail, "1 \xC2\xB7 2 \xC2\xB7 4 \xC2\xB7 8 BARS FROM THE BAR LINE");
        break;
    }
    return t;
}
// A length key (1, 2, 4, 8 bars): the command a press sends, as the MASTER pads 5-8 do
// (step_map.cpp LoopPad): the length playing or waiting again leaves (a = 2), else records (a = 1).
inline bool loop_key_is_current(const EngineView& ev, int bars) {
    return loop_lamp(ev) != LoopLamp::Idle && ev.looper_bars == bars;
}
inline int loop_key_action(const EngineView& ev, int bars) { return loop_key_is_current(ev, bars) ? 2 : 1; }

// ENERGY (-64 .. +64) and TRANSPOSE (-12 .. +12) as text and as a centred 0..1.
inline int energy_of(const EngineView& ev) { return perf_mixer_view(ev) ? std::clamp<int>(ev.energy, -64, 64) : 0; }
inline int transpose_of(const EngineView& ev) { return perf_mixer_view(ev) ? std::clamp<int>(ev.transpose, -12, 12) : 0; }
inline float energy01(int e) { return (float(std::clamp(e, -64, 64)) + 64.f) / 128.f; }
inline float transpose01(int s) { return (float(std::clamp(s, -12, 12)) + 12.f) / 24.f; }
inline void signed_text(char* out, std::size_t n, int v) {
    if (v == 0) std::snprintf(out, n, "0");
    else std::snprintf(out, n, "%+d", v);
}

}  // namespace kern::ui
