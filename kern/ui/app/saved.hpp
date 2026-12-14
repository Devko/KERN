// KERN UI: D4, the saved value (docs/concept/11-live-set-flow.md §5). SHIFT + touch on a Q-Link returns
// its parameter to the project as last saved or loaded (EngineView v13 saved_value / saved_master /
// saved_master2 / saved_bpm). The instrument panel prints that value as a small hollow box on the
// parameter's scale wherever the value heard differs from it, and answers a restore (restore_seq
// changes) with a brief SAVED receipt at the parameter that went back.
//
// Used by the Q-Link strip, SOUND and MIXER (the panel look only: Graphite & Light draws none of it).
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cmath>
#include "core/params.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/routing.hpp"
#include "ui/data/model.hpp"
#include "ui/kit/anim.hpp"
#include "ui/kit/gfx.hpp"

namespace kern::ui {

// The view carries saved values: v13 and a tempo (a real project's tempo is never 0; a zeroed view
// from an older engine or a test has none).
inline bool saved_valid(const Model& m) { return m.ev.version >= 13 && m.ev.saved_bpm > 0.f; }

// The tempo knob's 0..1 (knobs.hpp: 30 .. 300 BPM).
inline float tempo01(float bpm) { return std::fmin(1.f, std::fmax(0.f, (bpm - 30.f) / 270.f)); }

// Track parameter p of the selected track as saved, 0..1; < 0 none (STEPS keeps its value).
inline float saved_param(const Model& m, int p) {
    if (!saved_valid(m) || p < 0 || p >= kTrackParams || p == kPSteps) return -1.f;
    return m.ev.saved_value[p];
}
// MIXER: what row `what` (0 level, 1 pan, 2 send A, 3 send B) of track t was saved at. The view
// saves the selected track only (saved_value), so other strips have none.
inline int mixer_param(int what) {
    switch (what & 3) {
    case 1: return kPPan;
    case 2: return kPDelay;
    case 3: return kPReverb;
    default: return kPVolume;
    }
}
inline float saved_mixer(const Model& m, int t, int what) {
    if (t != m.ev.selected_track) return -1.f;
    return saved_param(m, mixer_param(what));
}
// Master knob k of bank 0 (the eight master knobs) or 1 (MASTER 2), as saved; < 0 none.
inline float saved_master(const Model& m, int bank, int k) {
    if (!saved_valid(m) || k < 0 || k > 7) return -1.f;
    const float v = bank ? m.ev.saved_master2[k] : m.ev.saved_master[k];
    return v < 0.f ? -1.f : v;
}

// Q-Link `knob` as the knobs address it now: the value SHIFT + touch returns it to; < 0 when it
// has none or SHIFT + touch does something else there (held steps clear their locks, a held scene,
// the TRIG fields go back to a plain trig's).
inline float knob_saved(const Model& m, int knob, int screen_held_step) {
    if (!saved_valid(m) || knob < 0 || knob > 7) return -1.f;
    switch (knob_target(m.sv)) {
    case KnobTarget::TrackParams:
        if (screen_held_step >= 0 || m.sv.held_track != 255) return -1.f;
        if (knob == 0 && held_pattern_kit(m)) return -1.f;  // Q1 is the held pattern's kit
        return saved_param(m, (m.sv.qlink_bank & 3) * 8 + knob);
    case KnobTarget::Mixer: {
        const int t = m.bank_first_track() + knob;
        return t < m.ev.track_count ? saved_mixer(m, t, m.sv.mixer_page) : -1.f;
    }
    case KnobTarget::Master: {   // WM7: the knob's parameter
        const MasterSlot ms = master_knob(m.sv.master_bank ? 1 : 0, knob);
        if (ms.kind == MasterKnob::Master) return saved_master(m, 0, ms.id);
        if (ms.kind == MasterKnob::Master2) return saved_master(m, 1, ms.id);
        return -1.f;
    }
    case KnobTarget::Tempo: return knob == 0 ? tempo01(m.ev.saved_bpm) : -1.f;
    default: return -1.f;
    }
}

// The mark is drawn where the value heard is this far or more from the saved one.
inline bool saved_differs(float saved, float value) { return saved >= 0.f && std::fabs(saved - value) > 0.005f; }

// The mark: a hollow box of layout.scale.saved px centred on the baseline at x (a horizontal scale)
// or on the slot at y (a vertical one), `ground` inside so it reads over the run.
inline void draw_saved_mark(Gfx& g, float cx, float cy, NVGcolor ink, NVGcolor ground) {
    const float s = T.scale_saved, x = Gfx::snap(cx - s * .5f), y = Gfx::snap(cy - s * .5f);
    g.rect(x, y, s, s, ground);
    g.frame(x, y, s, s, T.rule_w, ink);
}
// On a horizontal Gfx::scale at x, baseline y, width w.
inline void draw_saved_on_scale(Gfx& g, float x, float y, float w, float saved, NVGcolor ink, NVGcolor ground) {
    if (saved < 0.f) return;
    draw_saved_mark(g, x + w * std::fmin(1.f, std::fmax(0.f, saved)), y + T.rule_w * .5f, ink, ground);
}

// A restore seen in the view: restore_seq moved. k() is the receipt's strength: 1 for
// motion.saved.hold s, then it decays with motion.saved.tau.
struct RestoreRx {
    uint32_t seq = 0;
    double t = -100;
    bool seen = false;
    uint8_t kind = 0, track = 0, param = 0;
    // True when a new restore arrived this frame.
    bool update(const Model& m, double now) {
        if (m.ev.version < 13) return false;
        const bool fresh = seen && m.ev.restore_seq != seq;
        if (fresh) {
            t = now;
            kind = m.ev.restore_kind;
            track = m.ev.restore_track;
            param = m.ev.restore_param;
        }
        seq = m.ev.restore_seq;
        seen = true;
        return fresh;
    }
    float k(double now) const {
        const float age = float(now - t);
        if (age < 0) return 0.f;
        return age < T.saved_hold ? 1.f : decay(age - T.saved_hold, T.saved_tau);
    }
    bool live(double now) const { return k(now) > 0.01f; }
    // The restore was track parameter p of track tr / master knob k of bank b / the tempo.
    bool is_param(int tr, int p) const { return kind == 1 && track == tr && param == p; }
    bool is_master(int bank, int k) const { return kind == (bank ? 3 : 2) && param == k; }
    bool is_tempo() const { return kind == 4; }
};

// The Q-Link the last restore is on, as the knobs address them now; -1 none.
inline int restored_knob(const Model& m, const RestoreRx& rx) {
    const int sel = m.ev.selected_track;
    switch (knob_target(m.sv)) {
    case KnobTarget::TrackParams: {
        const int p = int(rx.param) - (m.sv.qlink_bank & 3) * 8;
        return rx.kind == 1 && rx.track == sel && p >= 0 && p < 8 ? p : -1;
    }
    case KnobTarget::Mixer: {
        const int k = int(rx.track) - m.bank_first_track();
        return rx.kind == 1 && k >= 0 && k < 8 && rx.param == mixer_param(m.sv.mixer_page) ? k : -1;
    }
    case KnobTarget::Master: {   // WM7: the knob that turns the restored parameter on this bank
        if (rx.kind != 2 && rx.kind != 3) return -1;
        return master_knob_of(m.sv.master_bank ? 1 : 0, rx.kind == 3 ? MasterKnob::Master2 : MasterKnob::Master, rx.param);
    }
    case KnobTarget::Tempo: return rx.kind == 4 ? 0 : -1;
    default: return -1;
    }
}

// A tag in legend caps on an ink block, its cap top at y, its left edge at x (right edge with
// `right`), at strength k; `rev`: on a reversed cell (a ground block, ink type). Returns its width.
inline float draw_ink_tag(Gfx& g, float x, float y, float k, const char* text, bool right = false, float rev = 0.f) {
    if (k <= 0.01f) return 0.f;
    const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
    const float w = g.measure(kLegend, T.fs_legend, text) + T.fs_legend * T.track_label * float(std::strlen(text)) + U * 1.5f;
    const float x0 = right ? x - w : x;
    g.rect(Gfx::snap(x0), Gfx::snap(y - U * .5f), Gfx::snap(w), Gfx::snap(cap + U), scale_alpha(mix(hex(T.invert), hex(T.bg), rev), k));
    g.legend(x0 + w * .5f, y, text, scale_alpha(mix(hex(T.ink), hex(T.text), rev), k), NVG_ALIGN_CENTER);
    return w;
}
// The receipt's tag: SAVED.
inline float draw_saved_tag(Gfx& g, float x, float y, float k, bool right = false, float rev = 0.f) {
    return draw_ink_tag(g, x, y, k, "SAVED", right, rev);
}

// While a macro learns (v21): the parameter Q-Link `knob` addresses has been caught ("M4", the
// learning macro, tagged where SAVED goes: the hand's doing, not a wait). 0 when not, else its
// place among the catches. What the strip, SOUND and the master cells mark.
inline int knob_caught(const Model& m, int knob) {
    if (m.ev.macro_learn < 0 || knob < 0 || knob > 7) return 0;
    const int sel = m.ev.selected_track < kMaxTracks ? m.ev.selected_track : 0;
    switch (knob_target(m.sv)) {
    case KnobTarget::TrackParams: return learn_caught(m.ev, sel, (m.sv.qlink_bank & 3) * 8 + knob);
    case KnobTarget::Mixer: return learn_caught(m.ev, m.bank_first_track() + knob, mixer_param(m.sv.mixer_page));
    case KnobTarget::Master: {   // WM7
        const MasterSlot ms = master_knob(m.sv.master_bank ? 1 : 0, knob);
        if (ms.kind == MasterKnob::Master) return learn_caught(m.ev, kMacroTrackMaster, ms.id);
        if (ms.kind == MasterKnob::Master2) return learn_caught(m.ev, kMacroTrackMaster2, ms.id);
        return 0;
    }
    default: return 0;
    }
}
inline void caught_tag_text(const EngineView& ev, char* out, std::size_t n) {
    std::snprintf(out, n, "M%d", std::clamp<int>(ev.macro_learn, 0, kMacros - 1) + 1);
}

}  // namespace kern::ui
