#include "ui/app/touch.hpp"
#include <algorithm>
#include <cmath>
#include "core/perffx.hpp"
#include "ui/app/app.hpp"
#include "ui/app/knobs.hpp"
#include "ui/theme/theme.hpp"

namespace kern::ui {

// ------------------------------------------------------------------------------------ hit areas

Rect grow_to(const Rect& r, float min_w, float min_h) {
    const float w = std::max(r.w, min_w), h = std::max(r.h, min_h);
    return {r.cx() - w * .5f, r.cy() - h * .5f, w, h};
}

int pick(const Rect* r, int n, float x, float y, float min_w, float min_h) {
    int best = -1;
    float bd = 0;
    for (int i = 0; i < n; ++i) {
        if (r[i].w <= 0 || r[i].h <= 0) continue;
        const Rect g = grow_to(r[i], min_w, min_h);
        if (!g.contains(x, y)) continue;
        // Inside the drawn rect wins outright; else the nearest centre (in units of the grown size,
        // so a wide and a tall neighbour split the overlap fairly).
        const float d = r[i].contains(x, y) ? -1.f : std::hypot((x - g.cx()) / g.w, (y - g.cy()) / g.h);
        if (best < 0 || d < bd) { best = i; bd = d; }
    }
    return best;
}

// ------------------------------------------------------------------------------------ drag feel

void DragAcc::begin(float y, double t) {
    y_ = start_ = y;
    t_ = t;
    travel_ = acc_ = speed_ = 0;
    active_ = false;
}

float DragAcc::advance(float y, double t) {
    const float dy = y_ - y;   // + = up
    const float dt = float(std::max(t - t_, 1.0 / 120.0));
    y_ = y;
    t_ = t;
    // Speed, smoothed over a few events (touch reports and frames do not line up).
    speed_ = 0.6f * speed_ + 0.4f * std::fabs(dy) / dt;
    if (!active_) {
        const float from = start_ - y;
        if (std::fabs(from) <= T.drag_slop) return 0;
        active_ = true;
        const float past = from > 0 ? from - T.drag_slop : from + T.drag_slop;
        travel_ = past;
        return past;
    }
    travel_ += dy;
    return dy;
}

float DragAcc::gain(float px_per_s) {
    const float lo = T.drag_slow, hi = std::max(T.drag_fast, lo + 1.f);
    const float k = std::clamp((px_per_s - lo) / (hi - lo), 0.f, 1.f);
    const float s = k * k * (3.f - 2.f * k);
    return T.drag_fine + (1.f - T.drag_fine) * s;
}

float DragAcc::cont(float y, double t) {
    const float px = advance(y, t);
    if (px == 0) return 0;
    return px * gain(speed_) / std::max(T.drag_range, 1.f);
}

int DragAcc::steps(float y, double t, float px_per_value) {
    acc_ += advance(y, t);
    const float step = std::max(px_per_value, 1.f);
    const int n = int(acc_ / step);   // toward zero
    acc_ -= float(n) * step;
    return n;
}

bool DoubleTap::tap(int key, float x, float y, double t) {
    if (key == key_ && t - t_ <= double(T.double_tap_s) && std::hypot(x - x_, y - y_) <= T.double_tap_px) {
        key_ = -1;
        return true;
    }
    key_ = key;
    x_ = x;
    y_ = y;
    t_ = t;
    return false;
}

// ------------------------------------------------------------------------------------ targets

namespace {

DragTarget turn(int knob, float px, int detents) {
    DragTarget t;
    t.kind = DragKind::Turn;
    t.index = knob;
    t.qlink = knob;
    t.px = px;
    t.detents = detents;
    return t;
}

// A TRIG field turned through its Q-Link (step_map.cpp step_field_turn): velocity and probability
// take the accelerated delta (fine detents), note, micro and retrig count one value per detent, the
// choices one value per two detents.
DragTarget trig_turn(int knob, StepField f) {
    switch (f) {
    case StepField::Velocity:
    case StepField::Prob: return turn(knob, T.drag_unit, 1);
    case StepField::Note: return turn(knob, T.drag_step * 0.4f, 1);
    case StepField::Micro: return turn(knob, T.drag_step * 0.3f, 1);
    case StepField::RetrigCount: return turn(knob, T.drag_step * 0.6f, 1);
    case StepField::Count: return {};
    default: return turn(knob, T.drag_step, 2);
    }
}

}  // namespace

DragTarget knob_drag(const Model& m, int knob) {
    DragTarget t;
    if (knob < 0 || knob > 7) return t;
    const int sel = m.ev.selected_track < kMaxTracks ? m.ev.selected_track : 0;
    switch (knob_target(m.sv)) {
    case KnobTarget::TrackParams:
    case KnobTarget::StepLocks:
    case KnobTarget::SceneEdit:
        if (knob == 0 && held_pattern_kit(m)) return turn(0, T.drag_step, 2);   // KS3: the held pattern's kit
        t.kind = DragKind::Param;
        t.track = sel;
        t.index = (m.sv.qlink_bank & 3) * 8 + knob;
        t.qlink = knob;
        return t;
    case KnobTarget::Mixer: {
        const int tr = m.bank_first_track() + knob;
        if (tr >= m.ev.track_count) return t;
        const int page = m.sv.mixer_page < 6 ? m.sv.mixer_page : 0;
        if (page >= 4) return turn(knob, T.drag_unit, 1);   // SEND C, D (FX4): as the Q-Link turns them
        t.kind = page == 0 ? DragKind::Level : page == 1 ? DragKind::Pan : DragKind::Send;
        t.track = tr;
        t.index = page >= 2 ? page - 2 : 0;
        t.qlink = knob;
        return t;
    }
    case KnobTarget::Master: {   // WM7: core/params.hpp kMasterKnobs
        const MasterSlot ms = master_knob(m.sv.master_bank ? 1 : 0, knob);
        switch (ms.kind) {
        case MasterKnob::LoopMix: return m.ev.version >= 14 ? perf_drag(m, DragKind::LoopMix) : t;
        case MasterKnob::Glide: return m.ev.version >= 14 ? perf_drag(m, DragKind::Glide) : t;
        case MasterKnob::Energy: return m.ev.version >= 14 ? perf_drag(m, DragKind::Energy) : t;
        case MasterKnob::Transpose: return m.ev.version >= 14 ? perf_drag(m, DragKind::Transpose) : t;
        case MasterKnob::Master: t.kind = DragKind::Master; break;
        case MasterKnob::Master2: t.kind = DragKind::Master2; break;
        case MasterKnob::None: return t;
        }
        t.index = ms.id;
        t.qlink = knob;
        return t;
    }
    case KnobTarget::FxSlot:   // FX4: as the Q-Link turns it; TYPE two detents a type
        return knob == 0 ? turn(knob, T.drag_step, 2) : turn(knob, T.drag_unit, 1);
    case KnobTarget::NoteSettings:
        // NOTE held: Q1 scale, Q2 root, Q3 octave, Q4 fixed velocity (two detents per value), Q5
        // the pressure amount (accelerated); Q6 SPEED and Q7 PLAY of the selected track (SQ4, two
        // detents a value, step_map.cpp NoteSetTurn); Q8 LAYOUT, KEYS / DRUMS (LV31, two detents).
        if (knob < 4) return turn(knob, T.drag_step, 2);
        if (knob == 4) return turn(knob, T.drag_unit, 1);
        if ((knob == 5 || knob == 6) && m.ev.version >= 23) return turn(knob, T.drag_step, 2);
        if (knob == 7 && m.ev.version >= 27) return turn(knob, T.drag_step, 2);   // LV31: LAYOUT (a surface state)
        return t;
    case KnobTarget::Tempo:
        // Q2 RAMP TO, Q3 OVER (v60), Q4 VARISPEED (v57): a value a detent through the Q-Link; Q1 is the tempo itself
        if (knob == 1 || knob == 2) return m.ev.version >= 61 ? turn(knob, T.drag_unit, 1) : t;
        if (knob == 3) return m.ev.version >= 57 ? turn(knob, T.drag_unit, 1) : t;
        if (knob != 0) return t;
        t.kind = DragKind::Tempo;
        t.qlink = 0;
        return t;
    case KnobTarget::Click:
        // Q1 level, Q2 sound, Q3 count-in, Q4 click on / off, Q5 tempo, Q6 MIDI CLOCK (v20), Q7
        // CLICK OUT (v24, LV26), Q8 TEMPO GLIDE (v28, LV29): the switches two detents a value
        // (step_map.cpp KnobPage::Click).
        if (knob == 0) { t.kind = DragKind::ClickLevel; t.qlink = 0; return t; }
        if (knob == 4) { t.kind = DragKind::Tempo; t.qlink = 4; return t; }
        if (knob < 4 || (knob == 5 && m.ev.version >= 20) || (knob == 6 && m.ev.version >= 24) || (knob == 7 && m.ev.version >= 28))
            return turn(knob, T.drag_step, 2);
        return t;
    case KnobTarget::Record:
        // Q1 quantize, Q2 count-in, Q3 REC MODE, Q4 RECORD TO, Q5 LENGTH (v10), Q6 MOTION RES (v30,
        // LV34), Q7 SWING GRID (v29, SQ11): two detents a value; Q8 the track's SWING (v29): 5 % a
        // detent (step_map.cpp KnobPage::Record, swing_turn).
        if (knob < 3 || (knob < 5 && m.ev.version >= 10) || (knob == 5 && m.ev.version >= 30) || (knob == 6 && m.ev.version >= 29))
            return turn(knob, T.drag_step, 2);
        if (knob == 7 && m.ev.version >= 29) return turn(knob, T.drag_step * .5f, 1);
        return t;
    case KnobTarget::Settings: {
        // MENU's SETTINGS page: a choice a value per two detents (settings_page.cpp settings_turn).
        const settings::Row* r = m.ev.version >= 36 ? settings::row_at(m.sv.settings_section, knob) : nullptr;
        if (r && r->kind == settings::Kind::Choice) return turn(knob, T.drag_step, 2);
        return t;
    }
    case KnobTarget::Trig:
        return trig_turn(knob, kTrigPage[m.sv.trig_page & 1][knob]);
    case KnobTarget::Arp: {
        const ArpField f = kArpPage[knob];
        if (f == ArpField::Count) return t;
        return f == ArpField::Gate ? turn(knob, T.drag_unit, 1) : turn(knob, T.drag_step, 2);
    }
    case KnobTarget::Section:
        // KS3 (SQ7): the held chain slot's field, turned through its Q-Link (step_map.cpp
        // SectionTurn: MORPH and TEMPO one value a detent, the rest one per two).
        if (knob == int(SectionField::Morph) || knob == int(SectionField::Tempo)) return turn(knob, T.drag_unit, 1);
        return turn(knob, T.drag_step, 2);
    case KnobTarget::Perform:   // the PERFORM bank: macro n's knob
        t.kind = DragKind::Macro;
        t.index = knob;
        t.qlink = knob;
        return t;
    case KnobTarget::PerfFx:   // an effect pad held (v37): Q1 DEPTH a point a detent, Q2 TIME two detents a value
        return knob == 0 ? turn(knob, T.drag_unit, 1) : knob == 1 ? turn(knob, T.drag_step, 2) : t;
    case KnobTarget::Resample:   // SHIFT + MASTER: the choices two detents a value, LOOP LVL (Q7) a point a detent
        if (knob == 3 || knob == 7) return t;   // the input's peak and the take: readings
        return knob == 6 ? turn(knob, T.drag_unit, 1) : turn(knob, T.drag_step, 2);
    case KnobTarget::SampleEdit:   // SHIFT + EDIT: EDIT, AMOUNT, CHOP BY a value per two detents
        return knob < 3 ? turn(knob, T.drag_step, 2) : t;
    case KnobTarget::Mod: {   // SHIFT + MIXER: shape, free, retrig, dest two detents a value; rate and depth finer
        const bool fine = knob == 3 || knob == 5 || knob == 6;
        return fine ? turn(knob, T.drag_unit, 1) : turn(knob, T.drag_step, 2);
    }
    case KnobTarget::Seq:   // EUCLID / LIVE RND held, COPY RANGE made (41 §9): a value a detent
        return knob < 3 && m.ev.version >= 61 && (m.sv.seq_held == 1 || knob < 2) ? turn(knob, T.drag_unit, 1) : t;
    case KnobTarget::Gen:
        // The GEN SONG panel (step_map.cpp KnobPage::Gen; gen_panel.cpp gen_turn): the SHAPE dials a point a detent,
        // on HARMONY KEY a detent a value, the choices two detents a value, TARGET one.
        if (m.sv.gen_bank == 0) return turn(knob, T.drag_unit, 1);
        return (knob == 0 || knob == 6) ? turn(knob, T.drag_unit, 1) : turn(knob, T.drag_step, 2);
    case KnobTarget::Vary:
        // A MUTATE / GEN pad held (v32, 20; step_map.cpp KnobPage::Vary): Q1 AMOUNT / DENSITY a point
        // a detent (fine detents, accelerated by the map), Q2 EVOLVE and Q3 KIND two detents a value (MUTATE).
        if (knob == 0) return turn(knob, T.drag_unit, 1);
        if ((knob == 1 || knob == 2) && m.sv.vary_held == 1) return turn(knob, T.drag_step, 2);   // EVOLVE, KIND
        return t;
    }
    return t;
}

int next_speed(int cur) {
    int i = 0;
    while (i < kSpeeds - 1 && kSpeedOrder[i] != cur) ++i;
    return kSpeedOrder[(i + 1) % kSpeeds];
}

bool switch_tap(const Model& m, int knob, Command& out) {
    out = Command{};
    const KnobTarget kt = knob_target(m.sv);
    const int sel = m.ev.selected_track < kMaxTracks ? m.ev.selected_track : 0;
    if (kt == KnobTarget::Click && knob == 6 && m.ev.version >= 24) {
        out.type = Cmd::ClickOut;
        out.a = int16_t((int(m.ev.click_out) + 1) % kClickOuts);
        return true;
    }
    if (kt == KnobTarget::Click && knob == 7 && m.ev.version >= 28) {   // TEMPO GLIDE (LV29)
        out.type = Cmd::TempoGlide;
        out.a = int16_t((std::min<int>(m.ev.tempo_glide, kTempoGlides - 1) + 1) % kTempoGlides);
        return true;
    }
    if (kt == KnobTarget::Record && knob == 5 && m.ev.version >= 30) {   // MOTION RES (LV34)
        out.type = Cmd::SetMotionRes;
        out.a = int16_t((std::min<int>(m.ev.motion_res, kMotionRes - 1) + 1) % kMotionRes);
        return true;
    }
    if (kt == KnobTarget::Record && knob == 6 && m.ev.version >= 29) {   // SWING GRID (SQ11)
        out.type = Cmd::SetSwingGrid;
        out.a = int16_t(m.ev.swing_grid == kSwingGrid8 ? kSwingGrid16 : kSwingGrid8);
        return true;
    }
    if (kt == KnobTarget::Settings && m.ev.version >= 36) {   // a choice: the next value, round
        const settings::Row* r = settings::row_at(m.sv.settings_section, knob);
        if (!r || r->kind != settings::Kind::Choice) return false;
        out = settings::command(r->id, settings::step(r->id, settings::value(m.ev, r->id), 1, true));
        return true;
    }
    if (kt == KnobTarget::NoteSettings && knob == 4 && m.ev.version >= 40 && m.sv.note_page_bars) {
        out.type = Cmd::SetTrackBars;   // WM14: a tap walks 1 2 4 8 16 bars and round
        out.track = uint8_t(sel);
        TrackSlot ts{};
        ts.length = m.ev.tracks[sel].length;
        ts.speed = m.speed(sel);
        out.a = int16_t(kBarsList[(bars_choice(ts, m.bar16()) + 1) % kBarsChoices]);
        return true;
    }
    if (kt == KnobTarget::NoteSettings && (knob == 5 || knob == 6) && m.ev.version >= 23) {
        out.type = knob == 5 ? Cmd::SetTrackSpeed : Cmd::SetPlayMode;
        out.track = uint8_t(sel);
        out.a = int16_t(knob == 5 ? next_speed(m.speed(sel)) : (m.play_mode(sel) + 1) % kPlayModes);
        return true;
    }
    return false;
}

DragTarget perf_drag(const Model& m, DragKind kind) {
    DragTarget t;
    MasterKnob mk = MasterKnob::None;
    switch (kind) {
    case DragKind::LoopMix: mk = MasterKnob::LoopMix; break;
    case DragKind::Glide: mk = MasterKnob::Glide; t.px = T.drag_step * 2.f; break;
    case DragKind::Energy: mk = MasterKnob::Energy; t.px = T.drag_range / 64.f; break;   // 64 clicks over the range
    case DragKind::Transpose: mk = MasterKnob::Transpose; t.px = T.drag_step; break;
    default: return t;
    }
    t.kind = kind;
    if (knob_target(m.sv) == KnobTarget::Master) t.qlink = int8_t(master_knob_of(m.sv.master_bank ? 1 : 0, mk, 0));   // WM7
    return t;
}

DragTarget param_drag(const Model& m, int param) {
    DragTarget t;
    if (param < 0 || param >= kTrackParams) return t;
    t.kind = DragKind::Param;
    t.track = m.ev.selected_track < kMaxTracks ? m.ev.selected_track : 0;
    t.index = param;
    if (on_sound_bank(knob_target(m.sv)) && param / 8 == (m.sv.qlink_bank & 3)) t.qlink = param % 8;
    return t;
}

DragTarget mixer_drag(const Model& m, int track, int what) {
    DragTarget t;
    if (track < 0 || track >= m.ev.track_count) return t;
    what &= 3;
    t.kind = what == 0 ? DragKind::Level : what == 1 ? DragKind::Pan : DragKind::Send;
    t.track = track;
    t.index = what >= 2 ? what - 2 : 0;
    const int knob = track - m.bank_first_track();
    if (knob_target(m.sv) == KnobTarget::Mixer && (m.sv.mixer_page & 3) == what && knob >= 0 && knob < 8) t.qlink = knob;
    return t;
}

DragTarget master_drag(const Model& m, int k) {
    DragTarget t;
    if (k < 0 || k > 7) return t;
    t.kind = DragKind::Master;
    t.index = k;
    if (knob_target(m.sv) == KnobTarget::Master)   // WM7: the knob that turns it on this bank, if any
        t.qlink = int8_t(master_knob_of(m.sv.master_bank ? 1 : 0, MasterKnob::Master, k));
    return t;
}

DragTarget field_drag(StepField f) {
    DragTarget t;
    if (f >= StepField::Count) return t;
    t.kind = DragKind::Field;
    t.index = int(f);
    switch (f) {
    case StepField::Velocity:
    case StepField::Prob: t.px = T.drag_range / 100.f; break;   // the full range over a normal drag
    case StepField::Note: t.px = T.drag_step * 0.4f; break;
    case StepField::Micro: t.px = T.drag_step * 0.3f; break;
    default: t.px = T.drag_step; break;
    }
    return t;
}

Held held_of(const Model& m, uint64_t mask, int track) {
    Held h;
    h.steps = mask;
    h.track = track;
    h.surface = m.sv.held_steps64 != 0 || m.sv.held_step != 255;
    if (knob_target(m.sv) == KnobTarget::SceneEdit && m.sv.held_scene != 255) h.scene = m.sv.held_scene;
    return h;
}

namespace {

struct Out {
    DragMsg* p;
    int max, n = 0;
    void cmd(Cmd type, int track = 0, int step = 0, int param = 0, int a = 0, int b = 0, float f = 0) {
        if (n >= max) return;
        DragMsg& o = p[n++];
        o = DragMsg{};
        o.cmd.type = type;
        o.cmd.track = uint8_t(track);
        o.cmd.step = uint8_t(step);
        o.cmd.param = int16_t(param);
        o.cmd.a = int16_t(a);
        o.cmd.b = b;
        o.cmd.f = f;
    }
    void control(Control c, EventKind k, int v) {
        if (n >= max) return;
        DragMsg& o = p[n++];
        o = DragMsg{};
        o.control = true;
        o.c = c;
        o.k = k;
        o.v = int16_t(v);
    }
};

}  // namespace

int drag_msgs(const Model& m, const Held& h, const DragTarget& t, float d, int n, bool first, DragMsg* out, int max) {
    Out o{out, max};
    switch (t.kind) {
    case DragKind::Param: {
        if (d == 0) break;
        const int sel = t.track;
        // A held scene or held steps on the surface: the first move goes through the Q-Link (one
        // detent: the control map marks the held button used, so its release is a hold, not a tap
        // that recalls the scene or toggles the step), the rest as the commands it sends.
        if (first && t.qlink >= 0 && (h.scene >= 0 || (h.steps && h.surface))) {
            o.control(qlink(t.qlink), EventKind::Turn, d > 0 ? 1 : -1);
            d -= d > 0 ? 1.f / 128.f : -1.f / 128.f;
            if (d == 0 || (d > 0) != (o.p[0].v > 0)) break;
        }
        if (h.scene >= 0) o.cmd(Cmd::SceneEditParam, sel, 0, t.index, h.scene, 0, d);
        else if (h.steps && h.track >= 0) {
            for (int s = 0; s < kTrackSteps; ++s)
                if (h.steps >> s & 1ull) o.cmd(Cmd::NudgeLock, h.track, s, t.index, 0, 0, d);
        } else {
            o.cmd(Cmd::NudgeParam, sel, 0, t.index, 0, 0, d);
        }
        break;
    }
    case DragKind::Level: if (d != 0) o.cmd(Cmd::NudgeLevel, t.track, 0, 0, 0, 0, d); break;
    case DragKind::Pan: if (d != 0) o.cmd(Cmd::NudgePan, t.track, 0, 0, 0, 0, d); break;
    case DragKind::Send: if (d != 0) o.cmd(Cmd::NudgeSend, t.track, 0, 0, t.index, 0, d); break;
    case DragKind::Master: if (d != 0) o.cmd(Cmd::MasterNudge, 0, 0, t.index, 0, 0, d); break;
    case DragKind::Master2: if (d != 0) o.cmd(Cmd::Master2Nudge, 0, 0, t.index, 0, 0, d); break;
    case DragKind::ClickLevel: if (d != 0) o.cmd(Cmd::NudgeClickLevel, 0, 0, 0, 0, 0, d); break;
    // NudgeTempo takes BPM: 64 BPM over the full drag (a normal drag of a cell's height moves
    // about 25, a slow one a few tenths at a time).
    case DragKind::Tempo: if (d != 0) o.cmd(Cmd::NudgeTempo, 0, 0, 0, 0, 0, d * 64.f); break;
    case DragKind::Turn:
        if (n != 0 && t.qlink >= 0) o.control(qlink(t.qlink), EventKind::Turn, n * std::max(1, t.detents));
        break;
    case DragKind::Field:
        if (n == 0 || h.track < 0) break;
        for (int s = 0; s < kTrackSteps; ++s)
            if (h.steps >> s & 1ull) o.cmd(Cmd::NudgeStepField, h.track, s, t.index, n);
        break;
    case DragKind::Macro: if (d != 0) o.cmd(Cmd::MacroSet, 0, 0, 0, t.index, 1, d); break;
    case DragKind::LoopMix: if (d != 0) o.cmd(Cmd::PerfLooper, 0, 0, 0, 3, 0, d); break;
    case DragKind::Glide:
        if (n != 0) o.cmd(Cmd::PerfGlide, 0, 0, 0, std::clamp(int(m.ev.perf_glide) + n, 0, 3));
        break;
    case DragKind::Energy: if (n != 0) o.cmd(Cmd::Energy, 0, 0, 0, 1, n); break;
    case DragKind::Transpose: if (n != 0) o.cmd(Cmd::Transpose, 0, 0, 0, 1, n); break;
    case DragKind::None: break;
    }
    (void)m;
    return o.n;
}

namespace {

// A plain trig's value of a field (the control map's SHIFT + touch on the TRIG bank); -1: none.
int field_default(StepField f) {
    switch (f) {
    case StepField::Micro: case StepField::Cond: case StepField::RetrigRate: case StepField::RetrigCount:
    case StepField::RetrigRamp: case StepField::Slide: case StepField::Accent:
    case StepField::LockRnd: case StepField::LockGlide: return 0;
    case StepField::Prob: return 100;
    default: return -1;
    }
}

}  // namespace

int reset_msgs(const Model& m, const Held& h, const DragTarget& t, DragMsg* out, int max) {
    Out o{out, max};
    // The same resets as SHIFT + touch on the Q-Link (step_map.cpp QlinkReset).
    switch (t.kind) {
    case DragKind::Param:
        if (h.scene >= 0) break;   // no command takes one parameter out of a scene
        if (h.steps && h.track >= 0) {
            for (int s = 0; s < kTrackSteps; ++s)
                if (h.steps >> s & 1ull) o.cmd(Cmd::ClearLock, h.track, s, t.index);
        } else {
            o.cmd(Cmd::ResetParam, t.track, 0, t.index);
        }
        break;
    case DragKind::Level: o.cmd(Cmd::SetLevel, t.track, 0, 0, 0, 0, 0.7071f); break;   // unity
    case DragKind::Pan: o.cmd(Cmd::SetPan, t.track, 0, 0, 0, 0, 0.5f); break;
    case DragKind::Send:   // SEND D (index 3, v45) is the track's FX slot send
        if (t.index == 3) o.cmd(Cmd::FxSet, t.track, 0, kFxTgtSendD, 0, 0);
        else o.cmd(Cmd::SetSend, t.track, 0, 0, t.index, 0, 0.f);
        break;
    case DragKind::ClickLevel: o.cmd(Cmd::SetClickLevel, 0, 0, 0, 0, 0, 0.7071f); break;   // the click's own level
    case DragKind::Field:
    case DragKind::Turn: {
        StepField f = StepField::Count;
        if (t.kind == DragKind::Field) f = StepField(t.index);
        else if (knob_target(m.sv) == KnobTarget::Trig && t.qlink >= 0) f = kTrigPage[m.sv.trig_page & 1][t.qlink & 7];
        const int def = f < StepField::Count ? field_default(f) : -1;
        if (def < 0 || h.track < 0) break;
        for (int s = 0; s < kTrackSteps; ++s)
            if (h.steps >> s & 1ull) o.cmd(Cmd::SetStepField, h.track, s, int(f), def);
        break;
    }
    // The control map's SHIFT + touch on the PERFORM bank and MASTER 2 (step_map.cpp QlinkReset).
    case DragKind::Macro: o.cmd(Cmd::MacroSet, 0, 0, 0, t.index, 0, 0.f); break;            // back to rest
    case DragKind::LoopMix: o.cmd(Cmd::PerfLooper, 0, 0, 0, 0, 127); break;                  // the loop alone
    case DragKind::Glide: o.cmd(Cmd::PerfGlide, 0, 0, 0, int(PerfGlide::beat)); break;      // the default
    case DragKind::Energy: o.cmd(Cmd::Energy, 0, 0, 0, 2); break;                            // rest
    case DragKind::Transpose: o.cmd(Cmd::Transpose, 0, 0, 0, 2); break;                      // 0
    // MASTER and MASTER 2 (the kill EQ gains, WARMTH): back to the saved value, as SHIFT + touch
    // (step_map.cpp: RestoreMaster, D4).
    case DragKind::Master: if (m.ev.version >= 13) o.cmd(Cmd::RestoreMaster, 0, 0, t.index, 0); break;
    case DragKind::Master2: if (m.ev.version >= 13) o.cmd(Cmd::RestoreMaster, 0, 0, t.index, 1); break;
    default: break;   // tempo, the control map's own values
    }
    return o.n;
}

}  // namespace kern::ui

// ------------------------------------------------------------------------------------ in a widget

namespace kern::ui {

namespace {

void send_all(Frame& f, const DragMsg* m, int n) {
    for (int i = 0; i < n; ++i) {
        if (m[i].control) f.act.control(m[i].c, m[i].k, m[i].v);
        else f.act.send(m[i].cmd);
    }
}

Held held_now(Frame& f) {
    App& app = f.act.app();
    const int ht = app.held_track();
    return held_of(f.m, ht >= 0 ? app.held_mask(ht) : 0ull, ht);
}

}  // namespace

void ValueDrags::press(Frame& f, const Pointer& p, const DragTarget& t) {
    Slot& s = s_[p.id];
    if (s.on && s.t.qlink >= 0) f.act.control(qlink(s.t.qlink), EventKind::Untouch);
    s = Slot{};
    if (t.kind == DragKind::None && t.qlink < 0) return;   // nothing to change; a bare Q-Link is still touched
    s.t = t;
    s.on = true;
    s.acc.begin(p.y, f.now);
    if (t.qlink >= 0) f.act.control(qlink(t.qlink), EventKind::Touch);
}

bool ValueDrags::drag(Frame& f, const Pointer& p) {
    Slot& s = s_[p.id];
    if (!s.on) return false;
    float d = 0;
    int n = 0;
    if (s.t.kind == DragKind::Turn || s.t.kind == DragKind::Field || s.t.kind == DragKind::Glide || s.t.kind == DragKind::Energy ||
        s.t.kind == DragKind::Transpose)
        n = s.acc.steps(p.y, f.now, s.t.px);
    else d = s.acc.cont(p.y, f.now);
    if (d != 0 || n != 0) {
        DragMsg m[kTrackSteps + 1];
        send_all(f, m, drag_msgs(f.m, held_now(f), s.t, d, n, s.first, m, kTrackSteps + 1));
        s.first = false;
        f.keep_alive();
    }
    return s.acc.active();
}

ValueDrags::End ValueDrags::release(Frame& f, const Pointer& p) {
    Slot& s = s_[p.id];
    if (!s.on) return End::None;
    if (s.t.qlink >= 0) f.act.control(qlink(s.t.qlink), EventKind::Untouch);
    const bool dragged = s.acc.active() || p.moved;
    const DragTarget t = s.t;
    s = Slot{};
    if (dragged) { taps_.clear(); return End::Drag; }
    if (taps_.tap(t.key(), p.x, p.y, f.now)) {
        DragMsg m[kTrackSteps + 1];
        const int n = reset_msgs(f.m, held_now(f), t, m, kTrackSteps + 1);
        send_all(f, m, n);
        if (n) return End::Reset;
    }
    return End::Tap;
}

const DragTarget* ValueDrags::target(int id) const {
    const Slot& s = s_[id];
    return s.on ? &s.t : nullptr;
}
bool ValueDrags::dragging(int id) const { return s_[id].on && s_[id].acc.active(); }
bool ValueDrags::holds(const DragTarget& t) const {
    for (const Slot& s : s_)
        if (s.on && s.t == t) return true;
    return false;
}
bool ValueDrags::any() const {
    for (const Slot& s : s_)
        if (s.on) return true;
    return false;
}

}  // namespace kern::ui
