// The PERFORM bank's macros and the 8 stored scenes (the STRATA port, 2026-12-12; Roland's layout
// decision of the same day: docs/concept/10-force-workflow-study.md §2.6, SHIFT + KNOBS fills a
// macro). core/macros.hpp has the sweep; this is the engine's side: the commands, the scene picks
// at the launch line, and learning by turning.
//
// Learning: Cmd::MacroLearn a = 1 starts it for one macro. The next parameters turned -- a track's
// Q-Links on any page, the MASTER page's two banks -- are heard as they move but not undone, and
// become the macro's targets (four at most; a fifth turn is refused with a toast). When it ends
// (a = 0) each one goes back to where it was and its new value is the macro's end, so the macro
// knob at the top plays the sound that was dialled in. a = 2 puts them back and keeps the macro.
#include <cstdio>
#include <cstring>

#include "../core/macros.hpp"
#include "engine.hpp"
#include "track_rt.hpp"

namespace kern {

namespace {
float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN comes out 0 (as core/params)
}  // namespace

// AUTO MACROS (workflow review WM13, COPY + KNOBS): the empty PERFORM macros, in order, get the
// moves a set is played with, from each track's role (the role GEN reads, engine/vary.cpp, with a
// melodic track's own notes deciding bass or lead):
//   OPEN   the leads' and chords' CUTOFF towards open
//   SPACE  the leads' and chords' reverb and delay sends up
//   DRIVE  the bass's DRIVE up and its CUTOFF a little open
//   DARK   the master filter down (low-pass)
//   BUILD  the hats' DECAY long, the snare's and perc's delay send up
// A macro with targets is left as it is; a move with no track to act on is left out. Four targets
// a macro at most (kMacroTargets), the first tracks first. Not undoable, as learning is not; DELETE +
// touch Q-Link n clears one again.
void Engine::macro_auto() {
    Project& p = *live_;
    if (learn_macro_ >= 0) learn_end(true);
    static constexpr const char* kNames[5] = {"OPEN", "SPACE", "DRIVE", "DARK", "BUILD"};
    auto find = [&](int t, const char* name) -> int {   // a parameter of track t by its name, -1 none
        const MachineId m = track_machine(p, t);
        for (int i = 0; i < kTrackParams; i++)
            if (param_def(m, i).name && std::strcmp(param_def(m, i).name, name) == 0) return i;
        return -1;
    };
    // The role GEN reads goes by the track's new-step NOTE; a track that plays a line already is a
    // bass when its trigs in this pattern sit low (under E3 on average), as a hand would hear it.
    auto role = [&](int t) {
        const VaryRole r = track_role(t);
        if (r != VaryRole::lead && r != VaryRole::bass) return r;
        int sum = 0, count = 0;
        for (int s = 0; s < kTrackSteps; s++) {
            const Step& st = step_get(p, edit_pat(t), t, s);
            if (st.trig()) { sum += st.note; count++; }
        }
        if (count == 0) return r;
        return sum < 52 * count ? VaryRole::bass : VaryRole::lead;
    };
    int filled = 0, used[5] = {-1, -1, -1, -1, -1};
    int next = 0;   // the next macro slot to look at
    for (int k = 0; k < 5; k++) {
        Macro mac{};
        int n = 0;
        auto add = [&](int track, int param, float high) {
            if (param < 0 || n >= kMacroTargets) return;
            mac.targets[n++] = MacroTarget{1, uint8_t(track), uint8_t(param), 0, high};
        };
        for (int t = 0; t < p.track_count && n < kMacroTargets; t++) {
            const VaryRole r = role(t);
            const bool melodic = r == VaryRole::lead || r == VaryRole::chord;
            switch (k) {
            case 0: if (melodic) add(t, find(t, "CUTOFF"), 0.95f); break;
            case 1:
                if (melodic) {
                    add(t, kPReverb, 0.85f);
                    add(t, kPDelay, 0.70f);
                }
                break;
            case 2:
                if (r == VaryRole::bass) {
                    add(t, find(t, "DRIVE"), 0.75f);
                    add(t, find(t, "CUTOFF"), 0.80f);
                }
                break;
            case 4:
                if (r == VaryRole::hats) add(t, find(t, "DECAY"), 0.90f);
                if (r == VaryRole::snare || r == VaryRole::perc) add(t, kPDelay, 0.60f);
                break;
            default: break;
            }
        }
        if (k == 3) add(kMacroMaster, kMFilter, 0.15f);
        if (n == 0) continue;
        while (next < kMacros && macro_count(p.macros[next], p.track_count) > 0) next++;
        if (next >= kMacros) break;
        p.macros[next] = mac;
        p.macro_pos[next] = 0.0f;
        used[k] = next++;
        filled++;
    }
    if (filled == 0) {
        toast(next >= kMacros ? "AUTO MACROS: no empty macro" : "AUTO MACROS: nothing to fill");
        return;
    }
    char msg[80];
    int len = std::snprintf(msg, sizeof msg, "AUTO:");   // the toast holds 47 characters
    for (int k = 0; k < 5 && len < int(sizeof msg); k++)
        if (used[k] >= 0) len += std::snprintf(msg + len, sizeof msg - size_t(len), " %d %s", used[k] + 1, kNames[k]);
    toast("%s", msg);
}

void Engine::scene_pick_now(int side, int slot) {
    resolve_dirty();   // scene_ab: every track's morph (also at the launch line, off the command path)
    Project& p = *live_;
    side &= 1;
    if (pick_side_ == side) pick_side_ = pick_slot_ = -1;   // this side's waiting pick is done
    if (slot < 0 || slot >= kSceneSlots) return;
    const int other = scene_slot(p, 1 - side);
    if (slot == other) {   // already at the other end: the two swap
        p.scene_ab[1 - side] = uint8_t(scene_slot(p, side));
        p.scene_ab[side] = uint8_t(slot);
        toast("Scenes swapped: A %d, B %d", p.scene_ab[0] + 1, p.scene_ab[1] + 1);
        return;
    }
    p.scene_ab[side] = uint8_t(slot);
    toast("Scene %c: %d%s", 'A' + side, slot + 1, scene_used(p, slot) ? "" : " (empty)");
}

float* Engine::learn_value(uint8_t track, uint8_t param) {
    Project& p = *live_;
    if (track == kMacroMaster) return param < kMasterParams ? &p.master[param] : nullptr;
    if (track == kMacroMaster2) return param < kMaster2Params ? &p.master2[param] : nullptr;
    if (track >= p.track_count || param >= kTrackParams) return nullptr;
    return edit_slot(track, param);
}

bool Engine::learn_touch(uint8_t track, uint8_t param, float cur) {
    for (int i = 0; i < nlearn_; i++)
        if (learn_[i].track == track && learn_[i].param == param) return true;
    if (nlearn_ >= kMacroTargets) {
        toast("Macro %d has %d targets: KNOBS ends", learn_macro_ + 1, kMacroTargets);
        return false;
    }
    learn_[nlearn_++] = LearnHit{track, param, cur};
    const Project& p = *live_;
    char fxname[12];
    if (track < p.track_count && addr_is_fx(param)) {   // FX4b: "FX1 TIME", "FX2 MIX"
        const mach::FxDesc& d = mach::fx_desc(p.tracks[track].fx[fx_addr_slot(param)].type);
        const int f = fx_addr_field(param);
        std::snprintf(fxname, sizeof fxname, "FX%d %s", fx_addr_slot(param) + 1, f == kFxMixField ? "MIX" : d.param[f]);
    }
    const char* name = track == kMacroMaster    ? master_def(param).name
                       : track == kMacroMaster2 ? master2_def(param).name
                       : addr_is_fx(param)      ? fxname
                                                : param_def(track_machine(p, track), param).name;
    if (track >= kMacroMaster2) toast("Macro %d + MASTER %s (%d/%d)", learn_macro_ + 1, name, nlearn_, kMacroTargets);
    else toast("Macro %d + T%d %s (%d/%d)", learn_macro_ + 1, track + 1, name, nlearn_, kMacroTargets);
    return true;
}

void Engine::learn_end(bool keep) {
    if (learn_macro_ < 0) return;
    Project& p = *live_;
    Macro m{};
    int n = 0;
    for (int i = 0; i < nlearn_; i++) {
        float high;
        if (addr_is_fx(learn_[i].param)) {   // FX4b: an insert's byte, no float to point at
            if (learn_[i].track >= p.track_count) continue;
            mach::FxSlot& s = p.tracks[learn_[i].track].fx[fx_addr_slot(learn_[i].param)];
            uint8_t& b = fx_field_byte(s, fx_addr_field(learn_[i].param));
            high = fx_byte_value(b);
            b = fx_value_byte(learn_[i].orig);
        } else {
            float* v = learn_value(learn_[i].track, learn_[i].param);
            if (!v) continue;
            high = *v;
            *v = learn_[i].orig;   // the sound goes back; the macro keeps where it was turned to
        }
        if (high == learn_[i].orig) continue;   // touched, not moved: no target
        MacroTarget& x = m.targets[n++];
        x.on = 1;
        x.track = learn_[i].track;
        x.param = learn_[i].param;
        x.high = high;
    }
    const int mi = learn_macro_;
    if (!keep) toast("Macro %d learn cancelled", mi + 1);
    else if (n == 0) toast("Macro %d unchanged", mi + 1);
    else {
        p.macros[mi] = m;
        toast("Macro %d: %d target%s", mi + 1, n, n == 1 ? "" : "s");
    }
    learn_reset();
}

void Engine::bank_command(const Command& c) {
    Project& p = *live_;
    switch (c.type) {
        case Cmd::ScenePick: {
            if (c.a < 0 || c.a >= kScenes || c.b < 0 || c.b >= kSceneSlots) break;
            const int side = c.a;
            // WM3: the hand's side (and the other one, when the pick swaps them)
            hand_take(uint8_t((side == 0 ? kSecSceneA : kSecSceneB) |
                              (c.b == scene_slot(p, 1 - side) ? (side == 0 ? kSecSceneB : kSecSceneA) : 0)));
            if (c.b == scene_slot(p, side)) {   // already there: a waiting pick for this side goes
                if (pick_side_ == side) pick_side_ = pick_slot_ = -1;
                break;
            }
            // Only a side being heard waits for the line: picking the far end changes nothing yet.
            const bool heard = side == 0 ? xfade_ < 1.0f : xfade_ > 0.0f;
            if (c.param == 1 || !playing_ || launch_quantize_steps() == 0 || !heard) {
                scene_pick_now(side, c.b);
            } else {
                pick_side_ = int8_t(side);
                pick_slot_ = int8_t(c.b);
            }
            break;
        }
        case Cmd::MacroSet:
            if (c.a < 0 || c.a >= kMacros) break;
            if (auto_turn(kLaneMacro0 + c.a, c.f, c.b != 1)) break;   // AUTO REC (SQ14)
            if (lane_turn(kLaneMacro0 + c.a, c.f, c.b != 1)) break;   // a recording pass: the lane's (LV34)
            hand_lane(kLaneMacro0 + c.a);   // SQ14: the hand takes it from the song
            p.macro_pos[c.a] = clamp01(c.b == 1 ? p.macro_pos[c.a] + c.f : c.f);
            break;
        case Cmd::MacroLearn:
            if (c.a == 1) {
                if (c.b < 0 || c.b >= kMacros) break;
                learn_end(true);   // another macro learning: it keeps what it has
                learn_macro_ = int8_t(c.b);
                nlearn_ = 0;
                toast("Macro %d: turn up to %d knobs, then SHIFT + KNOBS", c.b + 1, kMacroTargets);
            } else {
                learn_end(c.a == 0);
            }
            break;
        case Cmd::MacroAuto: macro_auto(); break;   // WM13
        case Cmd::MacroClear:
            if (c.a < 0 || c.a >= kMacros) break;
            if (learn_macro_ == c.a) learn_end(false);
            p.macros[c.a] = Macro{};
            toast("Macro %d cleared", c.a + 1);
            break;
        default: break;
    }
}

}  // namespace kern
