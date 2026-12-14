// KERN UI: what Q-Link n shows right now, for the strip and the callout. Derived from the surface
// state the same way the control map assigns the knobs (routing.hpp knob_target).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "core/bars.hpp"
#include "core/mod.hpp"
#include "core/motion.hpp"
#include "core/scales.hpp"
#include "core/sample_edit.hpp"
#include "core/settings.hpp"
#include "core/spine.hpp"
#include "personalities/step/layouts.hpp"
#include "personalities/step/scales.hpp"
#include "personalities/step/song_view.hpp"
#include "ui/app/perform_bank.hpp"
#include "ui/app/routing.hpp"
#include "ui/app/vary_logic.hpp"
#include "ui/data/model.hpp"
#include "ui/kit/gfx.hpp"

namespace kern::ui {

struct KnobInfo {
    const char* name = "";
    char text[16] = {};
    float value = 0, base = 0;
    bool bipolar = false, locked = false;
    float scene[2] = {-1, -1};   // A / B marks, < 0 when not set or unknown
    NVGcolor colour{};
    int param = -1;              // track param id, -1 for mixer/master
    int track = -1;
    const char* what = nullptr;  // what of that track, when the name is the track's (MIXER: "PAN")
    int lane = -1;               // LV34: the motion lane this knob records into (MASTER, PERFORM), -1 none
    bool queued = false;         // the value is on its way, not the hand's (LV29: a tempo glide): amber
    bool keep = false;           // KS3: a section field that keeps (sets nothing): KEEP in ink3, no scale
    bool plain = false;          // a fact or a key, not a value on a range: no scale (20: the role, PUSH: KEEP)
};

// LV34 (EngineView v30): what a knob's motion lane is doing. Recorded: the pattern has moves for it;
// Heard: a recorded move plays over it now (the knob's own value stays, the heard one shows);
// Recording: a recording pass writes it now (vermilion, as a track parameter's REC).
enum class KnobMotion : uint8_t { None, Recorded, Heard, Recording };
inline KnobMotion lane_motion(const EngineView& ev, int lane) {
    if (ev.version < 30 || lane < 0 || lane >= kMotionLanes) return KnobMotion::None;
    const uint32_t b = 1u << lane;
    if (ev.rec_lanes & b) return KnobMotion::Recording;
    if (ev.lanes_heard & b) return KnobMotion::Heard;
    if (ev.motion_lanes & b) return KnobMotion::Recorded;
    return KnobMotion::None;
}
// The lane of MASTER knob `knob` on bank `bank` (0: VOLUME .. REV TONE, 1: WARMTH LOW MID HIGH);
// VOLUME and SWING are not recorded.
inline int master_lane(int bank, int knob) {   // WM7: the knob's parameter (core/params.hpp kMasterKnobs)
    const MasterSlot ms = master_knob(bank, knob);
    return ms.kind == MasterKnob::Master ? lane_of_master(ms.id) : ms.kind == MasterKnob::Master2 ? lane_of_master2(ms.id) : -1;
}
// The perf FX lanes (slot, amount) count as one.
inline KnobMotion perf_fx_motion(const EngineView& ev) {
    const KnobMotion a = lane_motion(ev, kLanePerfFx), b = lane_motion(ev, kLanePerfAmount);
    return a > b ? a : b;
}

inline void level_text(char* out, std::size_t n, float v) {
    if (v < 0.001f) std::snprintf(out, n, "-inf");
    else std::snprintf(out, n, "%.1fdB", double(40.f * std::log10(v / 0.8f)));
}

inline void pan_text(char* out, std::size_t n, float v) {
    const int p = int(std::lround((v - .5f) * 200.f));
    if (p == 0) std::snprintf(out, n, "C");
    else std::snprintf(out, n, "%c%d", p < 0 ? 'L' : 'R', p < 0 ? -p : p);
}

// The value MIXER page `page` (0 level, 1 pan, 2 send A, 3 send B) shows for track t.
inline float mixer_value(const Model& m, int t, int page) {
    switch (page) {
    case 1: return m.ev.pan[t];
    case 2: return m.ev.send[0][t];
    case 3: return m.ev.send[1][t];
    case 4: case 5: return m.ev.version >= 45 ? float(m.ev.send_cd[page - 4][t]) / 127.f : 0.f;   // SEND C, D (FX4)
    default: return m.ev.tracks[t].level;
    }
}
inline void mixer_text(char* out, std::size_t n, int page, float v) {
    switch (page) {
    case 0: level_text(out, n, v); break;
    case 1: pan_text(out, n, v); break;
    default: std::snprintf(out, n, "%d%%", int(std::lround(v * 100.f))); break;
    }
}

// Step length index -> steps (core/params.cpp kLengthSteps; < 0 = no gate, the machine decides).
inline float step_length_steps(int i) {
    static constexpr float k[16] = {0.125f, 0.25f, 0.5f, 0.75f, 1, 1.5f, 2, 3, 4, 6, 8, 12, 16, 24, 32, -1};
    return k[std::clamp(i, 0, 15)];
}
inline void step_length_text(char* out, std::size_t n, int i) {
    const float s = step_length_steps(i);
    if (s < 0) std::snprintf(out, n, "INF");
    else if (s == 0.75f) std::snprintf(out, n, "3/4");
    else if (s < 1) std::snprintf(out, n, "1/%d", int(1.f / s + .5f));
    else std::snprintf(out, n, "%g ST", double(s));
}

// Record quantize (EngineView v8 rec_quantize): 0 off (micro-timing kept), 1 1/16, 2 1/32.
inline const char* rec_quantize_name(int q) {
    static const char* n[3] = {"OFF", "1/16", "1/32"};
    return n[q < 0 ? 0 : q > 2 ? 2 : q];
}

// A trig field of step `s` of the selected track (EngineView v6 detail): its name, text and 0..1.
struct FieldInfo {
    const char* name = "";
    char text[16] = {};
    float value = 0;
    bool bipolar = false, set = false;   // set: differs from the plain trig (draws emphasised)
};
inline FieldInfo step_field(const Model& m, int s, StepField fld) {
    FieldInfo fi;
    if (s < 0 || s >= kTrackSteps) return fi;
    const EngineView& ev = m.ev;
    const int t = ev.selected_track < kMaxTracks ? ev.selected_track : 0;
    switch (fld) {
    case StepField::Note: {
        static const char* nn[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        const int n = ev.step_note64[s];
        fi.name = "NOTE"; std::snprintf(fi.text, sizeof fi.text, "%s%d", nn[n % 12], n / 12 - 1);
        fi.value = float(n) / 127.f; break;
    }
    case StepField::Velocity:
        fi.name = "VELOCITY"; std::snprintf(fi.text, sizeof fi.text, "%d", m.velocity(t, s));
        fi.value = float(m.velocity(t, s)) / 127.f; break;
    case StepField::Length:
        fi.name = "LENGTH"; step_length_text(fi.text, sizeof fi.text, ev.step_length64[s]);
        fi.value = float(ev.step_length64[s]) / 15.f; break;
    case StepField::Prob:
        fi.name = "PROB"; std::snprintf(fi.text, sizeof fi.text, "%d%%", ev.step_prob64[s]);
        fi.value = float(ev.step_prob64[s]) / 100.f; fi.set = ev.step_prob64[s] < 100; break;
    case StepField::Micro:
        fi.name = "MICRO";
        if (ev.step_micro64[s]) std::snprintf(fi.text, sizeof fi.text, "%+d/24", ev.step_micro64[s]);
        else std::snprintf(fi.text, sizeof fi.text, "0");
        fi.value = (float(ev.step_micro64[s]) + 23.f) / 46.f; fi.bipolar = true; fi.set = ev.step_micro64[s] != 0; break;
    case StepField::Cond:
        fi.name = "COND"; std::snprintf(fi.text, sizeof fi.text, "%s", ev.step_cond64[s] ? trig_cond_name(ev.step_cond64[s]) : "NONE");
        fi.value = float(ev.step_cond64[s]) / float(kTrigConds - 1); fi.set = ev.step_cond64[s] != 0; break;
    case StepField::RetrigRate:
        fi.name = "RTRG RATE"; std::snprintf(fi.text, sizeof fi.text, "%s", retrig_rate_name(ev.step_retrig_rate64[s]));
        fi.value = float(ev.step_retrig_rate64[s]) / float(kRetrigRates - 1); fi.set = ev.step_retrig64[s] > 1; break;
    case StepField::RetrigCount:
        fi.name = "RTRG HITS";
        if (ev.step_retrig64[s] > 1) std::snprintf(fi.text, sizeof fi.text, "%d", ev.step_retrig64[s]);
        else std::snprintf(fi.text, sizeof fi.text, "OFF");
        fi.value = float(ev.step_retrig64[s]) / 16.f; fi.set = ev.step_retrig64[s] > 1; break;
    case StepField::RetrigRamp:
        fi.name = "RTRG RAMP"; std::snprintf(fi.text, sizeof fi.text, "%s", retrig_ramp_name(ev.step_retrig_ramp64[s]));
        fi.value = float(ev.step_retrig_ramp64[s]) / 2.f; fi.set = ev.step_retrig_ramp64[s] != 0; break;
    case StepField::Slide:
        fi.name = "SLIDE"; std::snprintf(fi.text, sizeof fi.text, "%s", ev.step_flags64[s] & 2 ? "ON" : "OFF");
        fi.value = ev.step_flags64[s] & 2 ? 1.f : 0.f; fi.set = ev.step_flags64[s] & 2; break;
    case StepField::Accent:
        fi.name = "ACCENT"; std::snprintf(fi.text, sizeof fi.text, "%s", ev.step_flags64[s] & 4 ? "ON" : "OFF");
        fi.value = ev.step_flags64[s] & 4 ? 1.f : 0.f; fi.set = ev.step_flags64[s] & 4; break;
    case StepField::LockRnd: {
        const int n = ev.step_flags64[s] >> kStepRndShift;
        fi.name = "LOCK RND";
        if (n) std::snprintf(fi.text, sizeof fi.text, "%d%%", n * 100 / kStepRndMax);
        else std::snprintf(fi.text, sizeof fi.text, "OFF");
        fi.value = float(n) / float(kStepRndMax); fi.set = n != 0; break;
    }
    case StepField::LockGlide:
        fi.name = "LOCK GLIDE"; std::snprintf(fi.text, sizeof fi.text, "%s", ev.step_flags64[s] & kStepGlideBit ? "ON" : "OFF");
        fi.value = ev.step_flags64[s] & kStepGlideBit ? 1.f : 0.f; fi.set = (ev.step_flags64[s] & kStepGlideBit) != 0; break;
    default: break;
    }
    return fi;
}

// The ARP field of the selected track.
inline FieldInfo arp_field(const Model& m, ArpField fld) {
    FieldInfo fi;
    const EngineView& ev = m.ev;
    switch (fld) {
    case ArpField::Mode: fi.name = "MODE"; std::snprintf(fi.text, sizeof fi.text, "%s", arp_mode_name(ev.arp_mode));
        fi.value = float(ev.arp_mode) / float(kArpModes - 1); break;
    case ArpField::Rate: fi.name = "RATE"; std::snprintf(fi.text, sizeof fi.text, "%s", arp_rate_name(ev.arp_rate));
        fi.value = float(ev.arp_rate) / float(kArpRates - 1); break;
    case ArpField::Octaves: fi.name = "OCTAVES"; std::snprintf(fi.text, sizeof fi.text, "%d", int(ev.arp_octaves));
        fi.value = float(std::max(1, int(ev.arp_octaves)) - 1) / 3.f; break;
    case ArpField::Gate: fi.name = "GATE"; std::snprintf(fi.text, sizeof fi.text, "%d%%", int(ev.arp_gate));
        fi.value = float(ev.arp_gate) / 100.f; break;
    case ArpField::Latch: fi.name = "LATCH"; std::snprintf(fi.text, sizeof fi.text, "%s", ev.arp_latch ? "ON" : "OFF");
        fi.value = ev.arp_latch ? 1.f : 0.f; break;
    default: break;
    }
    return fi;
}

// KS3: a pattern pad held where Q1 turns its bank's kit (step_map.cpp KitTurn: CLIP, NAVIGATE).
inline bool held_pattern_kit(const Model& m) {
    return song_view::has_kits(m.ev) && m.sv.held_pattern != 255 && (m.sv.peek == Mode::Clip || m.sv.peek == Mode::Navigate) &&
           knob_target(m.sv) == KnobTarget::TrackParams;
}
inline KnobInfo knob_info(const Model& m, int knob, int screen_held_step) {
    KnobInfo k;
    const KnobTarget t = knob_target(m.sv);
    const int sel = m.ev.selected_track < kMaxTracks ? m.ev.selected_track : 0;
    if (t == KnobTarget::Section) {
        // KS3 (SQ7): the held chain slot's section, Q1 REPEAT .. Q8 MUTES (song_view.hpp, the
        // engine's words; the OLEDs show the same).
        const int slot = song_view::held_slot(m.ev, m.sv);
        if (slot < 0 || knob < 0 || knob >= kSectionFields) return k;
        const Section& s = m.ev.section[slot];
        const SectionField fld = SectionField(knob);
        k.name = song_view::field_name(fld);
        song_view::field_text(s, fld, k.text, sizeof k.text);
        if (fld == SectionField::Tempo && song_view::field_set(s, fld)) std::snprintf(k.text, sizeof k.text, "%.1fBPM", double(s.bpm));
        const float pos = song_view::field_pos(s, fld);
        k.keep = !song_view::field_set(s, fld);
        k.value = k.base = pos < 0.f ? 0.f : pos;
        k.bipolar = song_view::field_def(fld).bipolar;
        return k;
    }
    if (t == KnobTarget::Mixer && m.sv.mixer_page == 6) {   // FX11: GROUP, the track's bus
        const int tr = m.bank_first_track() + knob;
        const TrackView& tv = m.ev.tracks[tr];
        const int g = tr < m.ev.track_count ? m.ev.group_of[tr] : 0;
        k.track = tr;
        k.name = tr < m.ev.track_count ? tv.name : "";
        k.value = k.base = float(g) / float(kGroupBuses);
        k.what = "GROUP";
        if (g) std::snprintf(k.text, sizeof k.text, "G%d", g);
        else std::snprintf(k.text, sizeof k.text, "NONE");
        k.colour = track_col(tv.colour);
        return k;
    }
    if (t == KnobTarget::Mixer && m.sv.mixer_page == 7) {   // SN11: CHOKE, the track's choke group
        const int tr = m.bank_first_track() + knob;
        const TrackView& tv = m.ev.tracks[tr];
        const int g = tr < m.ev.track_count && m.ev.version >= 60 ? m.ev.choke_of[tr] : 0;
        k.track = tr;
        k.name = tr < m.ev.track_count ? tv.name : "";
        k.value = k.base = float(g) / float(kChokeGroups);
        k.what = "CHOKE";
        if (g) std::snprintf(k.text, sizeof k.text, "%d", g);
        else std::snprintf(k.text, sizeof k.text, "NONE");
        k.colour = track_col(tv.colour);
        return k;
    }
    if (t == KnobTarget::Mixer) {
        const int tr = m.bank_first_track() + knob;
        const TrackView& tv = m.ev.tracks[tr];
        const int page = m.sv.mixer_page < 6 ? m.sv.mixer_page : 0;
        k.track = tr;
        k.name = tr < m.ev.track_count ? tv.name : "";
        k.value = k.base = mixer_value(m, tr, page);
        k.bipolar = page == 1;
        k.what = mixer_page_name(page);
        mixer_text(k.text, sizeof k.text, page, k.value);
        k.colour = track_col(tv.colour);
        return k;
    }
    if (t == KnobTarget::FxSlot) {
        // FX4 (v45): a slot bank, as the engine lays it out (ipc/fx_panel.hpp): Q1 TYPE, the effect,
        // MIX or LEVEL. The screen's slot pictures and picker sheet are FX5.
        if (m.sv.fx_bank == kFxPanelGroupsBank) {   // FX11: GROUPS: Q1-Q4 the faders, Q5-Q8 the mutes
            const int g = (knob & 3);
            static char names[8][16];   // k.name points at it
            char* const nm = names[knob & 7];
            const bool mute_knob = (knob & 7) >= kGroupBuses;
            const bool muted = (m.ev.group_muted >> g) & 1u;
            std::snprintf(nm, 16, mute_knob ? "MUTE G%c" : "G%c", char('1' + g));
            k.name = nm;
            std::snprintf(k.text, sizeof k.text, "%s", mute_knob ? (muted ? "MUTED" : "ON") : m.ev.group_level_text[g]);
            k.value = k.base = mute_knob ? (muted ? 1.f : 0.f) : float(m.ev.group_level[g]) / 127.f;
            return k;
        }
        if (m.sv.fx_bank == kFxPanelMasteringBank || m.sv.fx_bank == kFxPanelSidechainBank) {   // SN10 / SN11
            const ParamView& mp = m.ev.mg_knob[m.sv.fx_bank == kFxPanelSidechainBank ? 1 : 0][knob & 7];
            k.name = mp.name;
            std::snprintf(k.text, sizeof k.text, "%s", mp.text);
            k.value = k.base = mp.value;
            k.what = m.sv.fx_bank == kFxPanelSidechainBank ? "SIDECHAIN" : "MASTERING";
            return k;
        }
        const ParamView& p = fx_knob_at(m.ev, m.sv.fx_bank, knob);
        k.name = p.name;
        std::snprintf(k.text, sizeof k.text, "%s", p.text);
        k.value = k.base = p.value;
        k.bipolar = p.bipolar != 0;
        k.plain = (knob & 7) == 0;
        k.what = fx_panel_name(m.sv.fx_bank);
        return k;
    }
    if (t == KnobTarget::Perform) {
        // The PERFORM bank (v16): macro n, its knob; EMPTY with no targets, LEARN n/4 while it learns.
        static const char* const names[8] = {"MACRO 1", "MACRO 2", "MACRO 3", "MACRO 4", "MACRO 5", "MACRO 6", "MACRO 7", "MACRO 8"};
        k.name = names[knob & 7];
        macro_value_text(m.ev, knob & 7, k.text, sizeof k.text);
        k.value = k.base = macro_pos01(m.ev, knob & 7);
        k.colour = hex(T.knob_perform);
        // LV34: a recorded move of this macro plays (lane = macro): the heard position over the knob's.
        k.lane = kLaneMacro0 + (knob & 7);
        if (lane_motion(m.ev, k.lane) == KnobMotion::Heard) {
            k.value = std::clamp(m.ev.lane_value[k.lane], 0.f, 1.f);
            k.locked = true;
            if (macro_state(m.ev, knob & 7) == MacroState::Set) std::snprintf(k.text, sizeof k.text, "%d%%", int(k.value * 100.f + .5f));
        }
        return k;
    }
    if (t == KnobTarget::Gen) {
        // The GEN SONG panel (v65, 50; the OLEDs' oled_pages.cpp KnobPage::Gen, the same names).
        static constexpr const char* kShape[8] = {"DENSITY", "VARIATION", "BRIGHTNESS", "TENSION", "MUTATION", "SWING", "HUMANIZE", "SPACE"};
        k.colour = hex(T.knob_master);
        if (m.sv.gen_bank == 0) {
            const int pct = std::min<int>(m.ev.gen_dial[knob & 7], 100);
            k.name = kShape[knob & 7];
            std::snprintf(k.text, sizeof k.text, "%d%%", pct);
            k.value = k.base = float(pct) / 100.f;
            return k;
        }
        k.plain = true;
        switch (knob) {
        case 0:
            k.name = "KEY";
            std::snprintf(k.text, sizeof k.text, "%s", kNoteNames[m.ev.key_root % 12]);
            break;
        case 1:
            k.name = "SCALE";
            std::snprintf(k.text, sizeof k.text, "%.15s", kScales[std::min<int>(m.ev.key_scale, kScaleCount - 2)].name);
            break;
        case 2:
            k.name = "VIBE";
            std::snprintf(k.text, sizeof k.text, "%s", spine_vibe_name(m.ev.gen_dial[kSpineDialVibe] % kSpineVibes));
            break;
        case 3:
            k.name = "PROG";
            std::snprintf(k.text, sizeof k.text, "%s", spine_prog_name(m.ev.gen_dial[kSpineDialProg] % kSpineProgs));
            break;
        case 4: {
            static constexpr const char* kBars[3] = {"1 BAR", "2 BARS", "4 BARS"};
            k.name = "BARS";
            std::snprintf(k.text, sizeof k.text, "%s", kBars[std::min<int>(m.ev.gen_dial[kSpineDialBars], 2)]);
            break;
        }
        case 5:
            k.name = "SECTIONS";
            std::snprintf(k.text, sizeof k.text, "%d", int(m.ev.gen_dial[kSpineDialSections]));
            break;
        case 6: {
            const int tg = m.ev.gen_dial[kSpineDialTarget];
            k.name = "TARGET";
            if (tg >= kSpineTargetAuto) std::snprintf(k.text, sizeof k.text, "AUTO");
            else std::snprintf(k.text, sizeof k.text, "%c%d", 'A' + (tg / 8) % 16, tg % 8 + 1);
            break;
        }
        default:
            k.name = "TO";
            std::snprintf(k.text, sizeof k.text, "%s", m.ev.gen_dial[kSpineDialTo] ? "CLIP" : "STEP");
            if (m.ev.gen_cand) k.queued = true;
            break;
        }
        return k;
    }
    if (t == KnobTarget::Vary) {
        // A MUTATE / GEN pad held (v32, 20; the OLEDs' oled_pages.cpp KnobPage::Vary, the same names):
        // Q1 AMOUNT (MUTATE) or DENSITY (GEN), Q2 EVOLVE (MUTATE), Q3 KIND (MUTATE), Q4 the role GEN writes on the
        // selected track, Q8 what ends a candidate while one plays (amber: it waits for a decision).
        const bool gen = m.sv.vary_held == 2;
        k.colour = track_col(m.ev.tracks[sel].colour);
        k.track = sel;
        switch (knob) {
        case 0: {
            const int pct = vary_amount(m.ev, gen ? 2 : 1);
            k.name = gen ? "DENSITY" : "AMOUNT";
            std::snprintf(k.text, sizeof k.text, "%d%%", pct);
            k.value = k.base = float(pct) / 100.f;
            break;
        }
        case 1:
            if (gen) break;
            k.name = "EVOLVE";
            std::snprintf(k.text, sizeof k.text, "%s", vary_evolve_word(m.ev.evolve));
            k.value = k.base = float(std::min<int>(m.ev.evolve, kVaryEvolves - 1)) / float(kVaryEvolves - 1);
            break;
        case 2:
            // Q3 KIND (MUTATE, PR 13): the kind of the next press lives in the control map and is
            // not in the views; its OLED names it.
            if (gen) break;
            k.name = "KIND";
            std::snprintf(k.text, sizeof k.text, "%s", "ON THE OLED");
            k.plain = true;
            break;
        case 3:
            k.name = "TRACK";
            std::snprintf(k.text, sizeof k.text, "T%d %s", sel + 1, vary_role_word(m.ev.vary_role));
            k.plain = true;
            break;
        case 7:
            if (!vary_plays(m.ev)) break;
            k.name = vary_kind_word(m.ev.vary_kind);
            std::snprintf(k.text, sizeof k.text, "PUSH: KEEP");
            k.queued = k.plain = true;
            break;
        default: break;
        }
        return k;
    }
    // The pages the UI coverage audit found without a strip (docs/reviews/2026-12-14-ui-coverage.md): the
    // same names and values as the OLEDs' pages (personalities/step/oled_pages.cpp), so the strip and
    // the eight displays agree.
    if (t == KnobTarget::PerfFx) {
        // An effect pad held (v37): Q1 its DEPTH, Q2 its TIME (core/perffx.hpp PerfTime, mirrored);
        // the tape stop's TIME is how long it takes to stop.
        static constexpr int kTimes = 9;
        static constexpr const char* kTime[kTimes] = {"AUTO", "OFF", "1/16", "1/8", "1 BEAT", "2 BEATS", "1 BAR", "2 BARS", "4 BARS"};
        k.colour = hex(T.knob_perform);
        if (m.ev.version < 37) return k;
        const int slot = m.sv.perf_held >= 1 && m.sv.perf_held <= 16 ? m.sv.perf_held : 1;
        if (knob == 0) {
            const int d = m.ev.perf_depth[slot - 1];
            k.name = "DEPTH";
            std::snprintf(k.text, sizeof k.text, "%d%%", int(float(d) * 100.f / 127.f + .5f));
            k.value = k.base = float(d) / 127.f;
        } else if (knob == 1) {
            const int tm = m.ev.perf_time[slot - 1] < kTimes ? m.ev.perf_time[slot - 1] : 0;
            k.name = slot == 8 ? "STOP TIME" : "RIDE IN";
            std::snprintf(k.text, sizeof k.text, "%s", kTime[tm]);
            k.value = k.base = float(tm) / float(kTimes - 1);
        }
        return k;
    }
    if (t == KnobTarget::Resample) {
        // SHIFT + MASTER (v22, v47): Q1 SOURCE, Q2 LENGTH, Q3 START, Q4 the input's peak, Q5-Q7 the input
        // looper's LENGTH, MONITOR and LEVEL, Q8 the take or the looper.
        const EngineView& v = m.ev;
        k.colour = hex(T.knob_master);
        switch (knob) {
        case 0: {
            const int n = kResampleTrack0 + (v.track_count ? v.track_count : 8);
            k.name = "SOURCE";
            if (v.rs_source == kResampleMaster) std::snprintf(k.text, sizeof k.text, "MASTER");
            else if (v.rs_source == kResampleInput) std::snprintf(k.text, sizeof k.text, "INPUT");
            else std::snprintf(k.text, sizeof k.text, "T%d", int(v.rs_source) - kResampleTrack0 + 1);
            k.value = k.base = n > 1 ? float(v.rs_source) / float(n - 1) : 0.f;
            break;
        }
        case 1: k.name = "LENGTH"; std::snprintf(k.text, sizeof k.text, "%s", resample_length_name(v.rs_length));
            k.value = k.base = float(v.rs_length) / float(kResampleLengths - 1); break;
        case 2: k.name = "START"; std::snprintf(k.text, sizeof k.text, "%s", resample_start_name(v.rs_start));
            k.value = k.base = float(v.rs_start) / float(kResampleStarts - 1); break;
        case 3: {
            k.name = "INPUT";
            if (!v.rs_input) { std::snprintf(k.text, sizeof k.text, "NONE"); k.plain = true; break; }
            const float pk = v.rs_in_peak, db = pk > 0.001f ? 20.f * std::log10(pk) : -60.f;
            std::snprintf(k.text, sizeof k.text, "%.0fdB", double(db));
            k.value = k.base = db <= -60.f ? 0.f : db >= 0.f ? 1.f : 1.f + db / 60.f;
            break;
        }
        case 4: k.name = "LOOP LEN"; std::snprintf(k.text, sizeof k.text, "%s", resample_length_name(v.il_length));
            k.value = k.base = float(v.il_length) / float(kResampleLengths - 1); break;
        case 5: k.name = "MONITOR"; std::snprintf(k.text, sizeof k.text, "%s", inloop_monitor_name(v.il_monitor));
            k.value = k.base = float(v.il_monitor) / float(kInLoopMonitors - 1); break;
        case 6: k.name = "LOOP LVL"; std::snprintf(k.text, sizeof k.text, "%d", int(v.il_level));
            k.value = k.base = float(v.il_level) / 127.f; break;
        case 7:
            if (v.version >= 47 && v.il_state != 0 && v.rs_state == 0) {
                k.name = "LOOPER";
                if (v.il_state == 1) std::snprintf(k.text, sizeof k.text, "ARMED");
                else if (v.il_state == 2) std::snprintf(k.text, sizeof k.text, "REC %.1fs", double(v.il_seconds));
                else std::snprintf(k.text, sizeof k.text, "L%d/%d%s", int(v.il_layers), int(v.il_max_layers), (v.il_flags & kInLoopFlagMuted) ? " M" : "");
                k.queued = v.il_state == 1;
            } else {
                k.name = "TAKE";
                if (v.rs_state == 1) { std::snprintf(k.text, sizeof k.text, "ARMED"); k.queued = true; }
                else if (v.rs_state == 3) std::snprintf(k.text, sizeof k.text, "SAVING");
                else if (v.rs_state == 2) std::snprintf(k.text, sizeof k.text, "REC %u:%02u", unsigned(v.rs_frames / 44100 / 60), unsigned(v.rs_frames / 44100 % 60));
                else if (v.rs_number) std::snprintf(k.text, sizeof k.text, "RS-%03u", unsigned(v.rs_number % 1000));
                else std::snprintf(k.text, sizeof k.text, "-");
            }
            k.plain = true;
            break;
        default: break;
        }
        return k;
    }
    if (t == KnobTarget::SampleEdit) {
        // SHIFT + EDIT (v50; 32 §4): Q1 EDIT, Q2 AMOUNT (named for what it sets), Q3 CHOP BY (CHOP only), Q4 the
        // last answer, Q8 how it runs. The jog push applies.
        const EngineView& v = m.ev;
        const SampleEditOp op = SampleEditOp(v.ed_op < kSampleEditOps ? v.ed_op : 0);
        const ChopMode chop = ChopMode(v.ed_chop < kChopModes ? v.ed_chop : 0);
        k.colour = hex(T.knob_master);
        switch (knob) {
        case 0: k.name = "EDIT"; std::snprintf(k.text, sizeof k.text, "%s", sample_edit_op_name(op));
            k.value = k.base = float(v.ed_op) / float(kSampleEditOps - 1); break;
        case 1: {
            const int steps = sample_edit_amount_steps(op, chop);
            k.name = op == SampleEditOp::Normalise ? "LEVEL"
                   : (op == SampleEditOp::FadeIn || op == SampleEditOp::FadeOut) ? "FADE"
                   : op != SampleEditOp::Chop ? "AMOUNT"
                   : chop == ChopMode::Transient ? "SENSE" : chop == ChopMode::Threshold ? "BELOW PEAK"
                   : chop == ChopMode::Beats ? "NOTE" : "SLICES";
            sample_edit_amount_text(op, chop, v.ed_amount, k.text, sizeof k.text);
            if (steps > 1) k.value = k.base = float(v.ed_amount) / float(steps - 1);
            else k.plain = true;
            break;
        }
        case 2:
            k.name = "CHOP BY";
            std::snprintf(k.text, sizeof k.text, "%s", op == SampleEditOp::Chop ? sample_chop_mode_name(chop) : "-");
            if (op == SampleEditOp::Chop) k.value = k.base = float(v.ed_chop) / float(kChopModes - 1);
            else k.plain = true;
            break;
        case 3: k.name = "RESULT"; std::snprintf(k.text, sizeof k.text, "%s", v.sample_busy ? "WORKING" : v.ed_text[0] ? v.ed_text : "-");
            k.plain = true; break;
        case 7: k.name = "APPLY"; std::snprintf(k.text, sizeof k.text, "PUSH JOG"); k.plain = true; break;
        default: break;
        }
        return k;
    }
    if (t == KnobTarget::Mod) {
        // SHIFT + MIXER (v57; 41 §5, latched): MOD 1 (the FX bank's LFO) Q1 SHAPE, Q2 FREE, Q3 RETRIG, Q4 RATE (FREE
        // Hz); MOD 2 Q5 SHAPE, Q6 RATE, Q7 DEPTH, Q8 DEST. SHIFT + Q5 is RETRIG, SHIFT + Q6 FREE of MOD 2.
        k.colour = track_col(m.ev.tracks[sel].colour);
        k.track = sel;
        if (m.ev.version < 57) return k;
        const int slot = knob < 4 ? 0 : 1;
        const uint8_t* md = m.ev.sel_mod[slot];   // shape, mode, rate, depth (int8), dest
        const bool free_r = (md[1] & kModFree) != 0;
        const ModField f = knob == 0 || knob == 4 ? ModField::Shape : knob == 1 ? ModField::Free : knob == 2 ? ModField::Retrig
                         : knob == 3 || knob == 5 ? ModField::Rate : knob == 6 ? ModField::Depth : ModField::Dest;
        switch (f) {
        case ModField::Shape:
            k.name = slot ? "2 SHAPE" : "1 SHAPE";
            std::snprintf(k.text, sizeof k.text, "%s", mod_shape_name(md[0]));
            k.value = k.base = float(md[0] < kModShapes ? md[0] : 0) / float(kModShapes - 1);
            break;
        case ModField::Free: k.name = "FREE"; std::snprintf(k.text, sizeof k.text, "%s", free_r ? "ON" : "OFF"); k.value = k.base = free_r ? 1.f : 0.f; break;
        case ModField::Retrig: k.name = "RETRIG"; std::snprintf(k.text, sizeof k.text, "%s", (md[1] & kModRetrig) ? "ON" : "OFF");
            k.value = k.base = (md[1] & kModRetrig) ? 1.f : 0.f; break;
        case ModField::Rate:
            k.name = slot ? "2 RATE" : "1 RATE";
            if (free_r) {
                std::snprintf(k.text, sizeof k.text, "%.2fHZ", double(mod_free_hz(md[2])));
                k.value = k.base = float(md[2]) / 127.f;
            } else if (slot == 0) {
                std::snprintf(k.text, sizeof k.text, "FX BANK");
                k.plain = true;
            } else {
                const float bars = lfo_rate_bars(int(md[2]) * kLfoRates / 128);
                if (bars < 1.f) std::snprintf(k.text, sizeof k.text, "1/%d", int(1.f / bars + .5f));
                else std::snprintf(k.text, sizeof k.text, "%d BAR%s", int(bars + .5f), bars > 1.f ? "S" : "");
                k.value = k.base = float(md[2]) / 127.f;
            }
            break;
        case ModField::Depth: {
            const int d = int(int8_t(md[3]));
            k.name = "DEPTH";
            std::snprintf(k.text, sizeof k.text, "%+d%%", d * 100 / 64);
            k.value = k.base = .5f + float(d) / 127.f;
            k.bipolar = true;
            break;
        }
        case ModField::Dest: {
            const int dest = md[4];
            const MachineId mid = MachineId(m.ev.tracks[sel].machine);
            k.name = "DEST";
            std::snprintf(k.text, sizeof k.text, "%s", dest > 0 && dest <= kLfoDests - 1 ? param_def(mid, dest - 1).name : "OFF");
            k.value = k.base = float(dest) / 16.f;
            break;
        }
        default: break;
        }
        return k;
    }
    if (t == KnobTarget::Seq) {
        // The sequencer extras (41 §9, v60): EUCLID held (Q1 HITS, Q2 ROTATE, Q3 STEPS, the release writes), LIVE RND
        // held (Q1 N), a COPY RANGE made (Q1 TRANSPOSE, Q2 NUDGE).
        k.colour = track_col(m.ev.tracks[sel].colour);
        k.track = sel;
        if (m.ev.version < 61) return k;
        const SurfaceView& sv = m.sv;
        if (sv.seq_held == 1) {
            if (knob == 0) { k.name = "HITS"; std::snprintf(k.text, sizeof k.text, "%d", int(sv.eu_hits)); k.value = k.base = float(sv.eu_hits) / 64.f; }
            else if (knob == 1) { k.name = "ROTATE"; std::snprintf(k.text, sizeof k.text, "%d", int(sv.eu_rot)); k.value = k.base = float(sv.eu_rot) / 63.f; }
            else if (knob == 2) {
                k.name = "STEPS";
                if (sv.eu_steps) std::snprintf(k.text, sizeof k.text, "%d", int(sv.eu_steps));
                else std::snprintf(k.text, sizeof k.text, "LENGTH");
                k.value = k.base = float(sv.eu_steps) / 63.f;
            } else if (knob == 7) { k.name = "LET GO"; std::snprintf(k.text, sizeof k.text, "WRITES"); k.plain = true; }
        } else if (sv.seq_held == 2) {
            if (knob == 0) {
                const int n = m.ev.live_rnd[sel];
                k.name = "N";
                if (n) std::snprintf(k.text, sizeof k.text, "%d STEPS", n);
                else std::snprintf(k.text, sizeof k.text, "OFF");
                k.value = k.base = float(n) / float(kLiveRndMax);
            }
        } else {
            if (knob == 0) {
                k.name = "TRANSPOSE";
                std::snprintf(k.text, sizeof k.text, "%+d", int(sv.copy_tr));
                k.value = k.base = .5f + float(sv.copy_tr) / 48.f;
                k.bipolar = true;
            } else if (knob == 1) {
                k.name = "NUDGE";
                std::snprintf(k.text, sizeof k.text, "%+d", int(sv.copy_nudge));
                k.value = k.base = .5f + float(sv.copy_nudge) / 46.f;
                k.bipolar = true;
            }
        }
        return k;
    }
    if (t == KnobTarget::Master) {
        // WM7 (core/params.hpp kMasterKnobs): bank 1 VOLUME, FILTER, ENERGY, TRANSPOSE, SWING, LOW, MID,
        // HIGH; bank 2 COMP, WARMTH, the delay and reverb, LOOP MIX, FX GLIDE. The looper's mix, FX
        // GLIDE, ENERGY and TRANSPOSE are the engine's own fields, not ParamViews.
        const MasterSlot ms = master_knob(m.sv.master_bank ? 1 : 0, knob & 7);
        k.colour = hex(T.knob_master);
        switch (ms.kind) {
        case MasterKnob::LoopMix:
            k.name = "LOOP MIX";
            std::snprintf(k.text, sizeof k.text, "%d%%", int(std::lround(float(std::min<int>(m.ev.looper_mix, 127)) * 100.f / 127.f)));
            k.value = k.base = float(std::min<int>(m.ev.looper_mix, 127)) / 127.f;
            return k;
        case MasterKnob::Glide:
            k.name = "FX GLIDE";
            std::snprintf(k.text, sizeof k.text, "%s", perf_glide_text(m.ev.perf_glide));
            k.value = k.base = float(std::min<int>(m.ev.perf_glide, 3)) / 3.f;
            return k;
        case MasterKnob::Energy:
            k.name = "ENERGY";
            signed_text(k.text, sizeof k.text, energy_of(m.ev));
            k.value = k.base = energy01(energy_of(m.ev));
            k.bipolar = true;
            return k;
        case MasterKnob::Transpose:
            k.name = "TRANSPOSE";
            signed_text(k.text, sizeof k.text, transpose_of(m.ev));
            if (transpose_of(m.ev)) {   // WM1: IN KEY counts the key's degrees, SEMI semitones
                const bool deg = m.ev.version >= 44 && key_in(m.ev.key_follow);
                std::snprintf(k.text + std::strlen(k.text), sizeof k.text - std::strlen(k.text), deg ? " deg" : " st");
            }
            k.value = k.base = transpose01(transpose_of(m.ev));
            k.bipolar = true;
            return k;
        case MasterKnob::Master: case MasterKnob::Master2: {
            const ParamView& pv = ms.kind == MasterKnob::Master2 ? m.ev.master2[ms.id & 7] : m.ev.master[ms.id & 7];
            k.name = pv.name;
            std::snprintf(k.text, sizeof k.text, "%s", pv.text);
            k.value = pv.value;
            k.base = pv.base;
            k.bipolar = pv.bipolar;
            k.lane = master_lane(m.sv.master_bank ? 1 : 0, knob & 7);   // LV34: its moves, if recorded
            k.locked = pv.locked_here;                                    // a recorded move plays over it
            return k;
        }
        case MasterKnob::None: return k;
        }
        return k;
    }
    if (t == KnobTarget::NoteSettings) {
        // NOTE held: Q1 scale, Q2 root, Q3 octave, Q6 SPEED, Q7 PLAY, Q8 LAYOUT (the control map's NoteSetTurn).
        using namespace kern::step;
        k.colour = hex(T.knob_note);
        const int sc = m.sv.scale < kScaleCount ? m.sv.scale : 0;
        switch (knob) {
        case 0: k.name = "SCALE"; std::snprintf(k.text, sizeof k.text, "%s", kScales[sc].name);
                k.value = k.base = float(sc) / float(kScaleCount - 1); break;
        case 1: k.name = "ROOT"; std::snprintf(k.text, sizeof k.text, "%s", kNoteNames[m.sv.root % 12]);
                k.value = k.base = float(m.sv.root % 12) / 11.f; break;
        case 2: k.name = "OCTAVE"; std::snprintf(k.text, sizeof k.text, "%d", int(m.sv.note_octave));
                k.value = k.base = float(m.sv.note_octave) / 8.f; break;
        case 4: {  // WM14 (v40): SHIFT + STEP SEQ opened the page: the selected track's BARS
            if (m.ev.version < 40 || !m.sv.note_page_bars) break;
            const int sel = m.ev.selected_track < kMaxTracks ? m.ev.selected_track : 0;
            TrackSlot ts{};
            ts.length = m.ev.tracks[sel].length;
            ts.speed = m.speed(sel);
            const int t16 = track_time16(ts);
            k.name = "BARS";
            const int b16 = m.bar16();   // SQ13
            if (t16 % b16 == 0) std::snprintf(k.text, sizeof k.text, "%d", t16 / b16);
            else std::snprintf(k.text, sizeof k.text, "%d/16", t16);
            k.value = k.base = float(bars_choice(ts, b16)) / float(kBarsChoices - 1);
            k.colour = track_col(m.ev.tracks[sel].colour);
            break;
        }
        case 5:   // SQ4 (v23): the selected track's speed in this pattern, slow to fast
        case 6: {  // and its play mode
            if (m.ev.version < 23) break;
            const int sel = m.ev.selected_track;
            if (knob == 5) {
                int i = 0;
                while (i < kSpeeds - 1 && kSpeedOrder[i] != m.speed(sel)) ++i;
                k.name = "SPEED";
                std::snprintf(k.text, sizeof k.text, "%s", speed_name(m.speed(sel)));
                k.value = k.base = float(i) / float(kSpeeds - 1);
            } else {
                k.name = "PLAY";
                std::snprintf(k.text, sizeof k.text, "%s", play_mode_name(m.play_mode(sel)));
                k.value = k.base = float(m.play_mode(sel)) / float(kPlayModes - 1);
            }
            k.colour = track_col(m.ev.tracks[sel].colour);
            break;
        }
        case 7:   // LV31 (SurfaceView v27 note_layout): what the pads play, KEYS or DRUMS (a column a
                  // track, rows = velocity); the OLED's names (oled_pages.cpp layout_name)
            if (m.ev.version < 27) break;
            k.name = "LAYOUT";
            std::snprintf(k.text, sizeof k.text, "%s", step::layout_name(m.sv.note_layout));   // LV39, LV40: nine layouts
            k.value = k.base = float(m.sv.note_layout >= step::kLayoutCount ? step::kLayoutCount - 1 : m.sv.note_layout) /
                               float(step::kLayoutCount - 1);
            break;
        default: break;
        }
        return k;
    }
    if (t == KnobTarget::Tempo) {
        k.colour = hex(T.knob_tempo);
        if (knob == 0) {
            k.name = "TEMPO";
            std::snprintf(k.text, sizeof k.text, "%.1f", double(m.ev.bpm));
            k.value = k.base = std::clamp((m.ev.bpm - 30.f) / 270.f, 0.f, 1.f);
        } else if (m.ev.version >= 61 && knob == 1) {   // TEMPO RAMP (LV24, 41 §7): the target and the bars; the jog push runs it
            const float to = float(m.sv.ramp_to_lo | m.sv.ramp_to_hi << 8) / 10.f;
            const float tgt = to >= 30.f ? to : m.ev.bpm;
            k.name = "RAMP TO";
            std::snprintf(k.text, sizeof k.text, "%.1f", double(tgt));
            k.value = k.base = std::clamp((tgt - 30.f) / 270.f, 0.f, 1.f);
            k.queued = m.ev.tramp_bars_left_x10 > 0;   // running: amber
        } else if (m.ev.version >= 61 && knob == 2) {
            const int bars = m.sv.ramp_bars;
            k.name = "OVER";
            std::snprintf(k.text, sizeof k.text, "%d BAR%s", bars, bars == 1 ? "" : "S");
            k.value = k.base = float(bars) / 64.f;
        } else if (m.ev.version >= 57 && knob == 3) {   // VARISPEED (SQ9): tempo and pitch together
            k.name = "VARISPEED";
            std::snprintf(k.text, sizeof k.text, "%+.1fST", double(m.ev.vari_tenths) / 10.0);
            k.value = k.base = .5f + float(m.ev.vari_tenths) / 240.f;
            k.bipolar = true;
        }
        return k;
    }
    if (t == KnobTarget::Settings) {
        // MENU's SETTINGS page (23 §4): Q-Link n = row n of the panel's section (core/settings.hpp,
        // the OLEDs' settings_page.cpp). Choices a value per two detents; readings and actions show
        // their text and do nothing when turned.
        k.colour = hex(T.knob_click);
        if (m.ev.version < 36) return k;
        const settings::Row* r = settings::row_at(m.sv.settings_section, knob);
        if (!r) return k;
        k.name = r->name;
        if (r->section == settings::kPads && r->kind != settings::Kind::Choice)   // PAD TEST (WM9)
            settings::pad_text(m.sv.pad_hits, m.sv.pad_hit_seq, r->id, k.text, sizeof k.text);
        else settings::text(m.ev, r->id, k.text, sizeof k.text);
        if (r->kind == settings::Kind::Choice && r->count > 1) {
            k.value = k.base = float(settings::value(m.ev, r->id)) / float(r->count - 1);
            k.queued = settings::pending(m.ev, r->id);   // stored for the next start: amber
        }
        return k;
    }
    if (t == KnobTarget::Click) {
        // SHIFT + TAP TEMPO: Q1 level, Q2 sound, Q3 count-in, Q4 click on / off, Q5 tempo, Q6 MIDI
        // clock (step_map.cpp, the OLEDs' oled_pages.cpp), Q7 CLICK OUT (LV26: where the click and
        // the count-in go; EngineView click_out since v24), Q8 TEMPO GLIDE (LV29, v28: a queued
        // project's tempo glides in over its bars; the value says GLIDING while one runs).
        k.colour = hex(T.knob_click);
        switch (knob) {
        case 0: {
            k.name = "CLICK LEVEL";
            const float g = 2.f * m.ev.click_level * m.ev.click_level;
            if (g < 0.0001f) std::snprintf(k.text, sizeof k.text, "-inf");
            else std::snprintf(k.text, sizeof k.text, "%+.1fdB", double(20.f * std::log10(g)));
            k.value = k.base = m.ev.click_level;
            break;
        }
        case 1: k.name = "SOUND"; std::snprintf(k.text, sizeof k.text, "%s", m.ev.click_sound ? "LOW" : "HIGH");
                k.value = k.base = m.ev.click_sound ? 0.f : 1.f; break;
        case 2: k.name = "COUNT-IN";
                if (m.ev.count_in) std::snprintf(k.text, sizeof k.text, "%d BAR%s", int(m.ev.count_in), m.ev.count_in > 1 ? "S" : "");
                else std::snprintf(k.text, sizeof k.text, "OFF");
                k.value = k.base = float(m.ev.count_in) / 2.f; break;
        case 3: k.name = "CLICK"; std::snprintf(k.text, sizeof k.text, "%s", m.ev.metronome ? "ON" : "OFF");
                k.value = k.base = m.ev.metronome ? 1.f : 0.f; break;
        case 4:
            k.name = "TEMPO";
            std::snprintf(k.text, sizeof k.text, "%.1f", double(m.ev.bpm));
            k.value = k.base = std::clamp((m.ev.bpm - 30.f) / 270.f, 0.f, 1.f);
            k.colour = hex(T.knob_tempo);
            k.queued = m.ev.version >= 28 && m.ev.tempo_gliding;   // LV29: gliding to a queued project's
            break;
        case 5:
            if (m.ev.version < 20) break;
            k.name = "MIDI CLOCK";
            std::snprintf(k.text, sizeof k.text, "%s", clock_mode_name(m.ev.clock_mode));
            k.value = k.base = float(std::min<int>(m.ev.clock_mode, kClockModes - 1)) / float(kClockModes - 1);
            break;
        case 6: {
            // LV26 (EngineView v24): MAIN, 3/4, BOTH. A device without outputs 3/4 (the desktop)
            // plays it on MAIN whatever is set (click_out_main): the cell says so, as the OLED's chip.
            if (m.ev.version < 24) break;
            const int co = std::min<int>(m.ev.click_out, kClickOuts - 1);
            k.name = "CLICK OUT";
            if (m.ev.click_out_main && co != kClickOutMain) std::snprintf(k.text, sizeof k.text, "%s \xE2\x86\x92 MAIN", click_out_name(co));
            else std::snprintf(k.text, sizeof k.text, "%s", click_out_name(co));
            k.value = k.base = float(co) / float(kClickOuts - 1);
            break;
        }
        case 7: {
            if (m.ev.version < 28) break;
            const int g = m.ev.tempo_glide < kTempoGlides ? m.ev.tempo_glide : 0;
            k.name = "TEMPO GLIDE";
            std::snprintf(k.text, sizeof k.text, "%s", m.ev.tempo_gliding ? "GLIDING" : tempo_glide_name(g));
            k.value = k.base = float(g) / float(kTempoGlides - 1);
            k.queued = m.ev.tempo_gliding != 0;
            break;
        }
        default: break;
        }
        return k;
    }
    if (t == KnobTarget::Record) {
        // SHIFT + REC: Q1 quantize, Q2 count-in, Q3 REC replaces or adds, Q4 RECORD TO, Q5 LENGTH
        // (v10), Q6 MOTION RES (LV34, v30), Q7 SWING GRID and Q8 the track's SWING (SQ11, v29)
        // (step_map.cpp; the same names and values as the OLEDs, oled_pages.cpp).
        k.colour = hex(T.knob_rec);
        switch (knob) {
        case 0: {
            const int q = std::min<int>(m.ev.rec_quantize, 2);
            k.name = "QUANTIZE"; std::snprintf(k.text, sizeof k.text, "%s", rec_quantize_name(q));
            k.value = k.base = float(q) / 2.f; break;
        }
        case 1: k.name = "COUNT-IN";
                if (m.ev.count_in) std::snprintf(k.text, sizeof k.text, "%d BAR%s", int(m.ev.count_in), m.ev.count_in > 1 ? "S" : "");
                else std::snprintf(k.text, sizeof k.text, "OFF");
                k.value = k.base = float(m.ev.count_in) / 2.f; break;
        case 2: k.name = "REC MODE"; std::snprintf(k.text, sizeof k.text, "%s", m.sv.rec_overdub ? "OVERDUB" : "REPLACE");
                k.value = k.base = m.sv.rec_overdub ? 1.f : 0.f; break;
        case 3: {   // rec_to: 0 follow the selected track, else track + 1 (named, in its colour)
            if (m.ev.version < 10) break;
            const int n = std::max<int>(1, m.ev.track_count), to = std::min<int>(m.ev.rec_to, n);
            k.name = "RECORD TO";
            if (to) {
                std::snprintf(k.text, sizeof k.text, "%d %s", to, m.ev.tracks[to - 1].name);
                k.colour = track_col(m.ev.tracks[to - 1].colour);
            } else {
                std::snprintf(k.text, sizeof k.text, "FOLLOW");
            }
            k.value = k.base = float(to) / float(n);
            break;
        }
        case 4:
            if (m.ev.version < 10) break;
            k.name = "LENGTH"; std::snprintf(k.text, sizeof k.text, "%s", rec_length_name(m.ev.rec_length));
            k.value = k.base = float(rec_length_index(m.ev.rec_length)) / float(kRecLengths - 1);
            break;
        case 5: {   // LV34 (v30): how finely MASTER, macro and perf FX moves are recorded
            if (m.ev.version < 30) break;
            const int r = m.ev.motion_res < kMotionRes ? m.ev.motion_res : 0;
            k.name = "MOTION RES"; std::snprintf(k.text, sizeof k.text, "%s", motion_res_name(r));
            k.value = k.base = float(r) / float(kMotionRes - 1);
            break;
        }
        case 6: {   // SQ11 (v29): the playing pattern's swing grid
            if (m.ev.version < 29) break;
            const int g = m.ev.swing_grid == kSwingGrid8 ? 1 : 0;
            k.name = "SWING GRID"; std::snprintf(k.text, sizeof k.text, "%s", swing_grid_name(g));
            k.value = k.base = float(g);
            break;
        }
        case 7: {   // SQ11 (v29): the selected track's share of the pattern's swing, in its colour
            if (m.ev.version < 29) break;
            const int a = std::min<int>(m.ev.track_swing[sel], 100);
            k.name = "SWING"; std::snprintf(k.text, sizeof k.text, "%d%%", a);
            k.value = k.base = float(a) / 100.f;
            k.track = sel;
            k.colour = track_col(m.ev.tracks[sel].colour);
            break;
        }
        default: break;
        }
        return k;
    }
    if (t == KnobTarget::Trig || t == KnobTarget::Arp) {
        // A step held on the TRIG bank (kTrigPage), or ARP held (kArpPage): the selected track.
        const FieldInfo fi = t == KnobTarget::Arp ? arp_field(m, kArpPage[knob & 7])
                                                 : step_field(m, m.sv.held_step != 255 ? m.sv.held_step : screen_held_step,
                                                              kTrigPage[m.sv.trig_page & 1][knob & 7]);
        k.name = fi.name;
        std::snprintf(k.text, sizeof k.text, "%s", fi.text);
        k.value = k.base = fi.value;
        k.bipolar = fi.bipolar;
        k.track = sel;
        k.colour = track_col(m.ev.tracks[sel].colour);
        return k;
    }
    if (held_pattern_kit(m) && knob == 0) {
        // KS3 (SQ10): a pattern pad held in CLIP or NAVIGATE: Q1 turns its bank's kit (the OLED's KIT).
        const int kit = song_view::pattern_kit(m.ev, m.sv.held_pattern);
        k.name = "KIT";
        std::snprintf(k.text, sizeof k.text, "%d", kit + 1);
        k.value = k.base = float(kit) / float(kKits - 1);
        return k;
    }
    const int p = (m.sv.qlink_bank & 3) * 8 + (knob & 7);
    const ParamView& pv = m.ev.params[p];
    k.param = p;
    k.track = sel;
    k.name = pv.name;
    std::snprintf(k.text, sizeof k.text, "%s", pv.text);
    k.value = pv.value;
    k.base = pv.base;
    k.bipolar = pv.bipolar;
    k.locked = pv.locked_here;
    k.colour = track_col(m.ev.tracks[sel].colour);
    if (m.ev.detail_flags & kDetailScenes) {
        k.scene[0] = m.ev.scene_value[0][p];
        k.scene[1] = m.ev.scene_value[1][p];
    }
    // A step held on the screen (not known to the surface thread): show its lock if it has one.
    if (screen_held_step >= 0 && screen_held_step < kTrackSteps && (m.ev.detail_flags & kDetailSteps)) {
        for (int l = 0; l < kMaxLocks; ++l)
            if (m.ev.lock_param64[screen_held_step][l] == p) { k.locked = true; k.value = m.ev.lock_value64[screen_held_step][l]; }
    }
    return k;
}

}  // namespace kern::ui
