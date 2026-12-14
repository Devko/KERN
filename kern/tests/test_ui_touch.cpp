// Touch (app/touch): finger-sized hit areas (grow, nearest centre), the drag-to-delta mapping (slop,
// up = more, speed gain, steps), double taps, and what a drag sends in each state: the commands a
// Q-Link turn sends there (NudgeParam for CUTOFF, NudgeLock on held steps, SceneEditParam, MIXER and
// MASTER nudges), Turn detents for values the control map keeps, the resets of a double tap.
#include <cmath>
#include "tests/ui_check.hpp"
#include "ui/app/touch.hpp"

using namespace kern;
using namespace kern::ui;

namespace {

Model base() {
    Model m{};
    m.ev.version = kViewVersion;
    m.ev.track_count = 16;
    m.ev.selected_track = 3;
    m.sv.held_step = m.sv.held_track = m.sv.held_scene = 255;
    m.sv.held_steps_track = 255;
    m.sv.mode = m.sv.peek = Mode::StepSeq;
    m.sv.knob_page = 0;
    m.sv.qlink_bank = 1;   // FILTER / AMP on the knobs
    return m;
}

}  // namespace

int main() {
    // ---------------------------------------------------------------- hit areas
    {
        const Rect chip{100, 100, 170, 24};   // the old machine chip: 24 px tall
        const Rect g = grow_to(chip, 0, T.touch_primary);
        UNEAR(g.h, T.touch_primary, 1e-4);
        UNEAR(g.cy(), chip.cy(), 1e-4);
        UNEAR(g.w, 170, 1e-4);   // never shrunk
        const Rect big{0, 0, 200, 200};
        UNEAR(grow_to(big, 52, 52).w, 200, 1e-4);

        // Two small badges 32 px apart (centres): each grows to 52, the overlap splits midway.
        const Rect b[2] = {{122, 18, 28, 28}, {154, 18, 28, 28}};
        UCHECK(pick(b, 2, 136, 32, 52, 64) == 0);
        UCHECK(pick(b, 2, 168, 32, 52, 64) == 1);
        UCHECK(pick(b, 2, 112, 32, 52, 64) == 0);   // outside the drawn badge, inside its grown area
        UCHECK(pick(b, 2, 151, 32, 52, 64) == 0);   // in the gap: nearer M
        UCHECK(pick(b, 2, 153, 32, 52, 64) == 1);   // inside S's drawn rect
        UCHECK(pick(b, 2, 190, 32, 52, 64) == 1);
        UCHECK(pick(b, 2, 100, 32, 52, 64) == -1);  // past both grown areas
        UCHECK(pick(b, 2, 136, 60, 52, 64) == 0);   // the height grows to 64 around the centre
        UCHECK(pick(b, 2, 136, 70, 52, 64) == -1);
        // Inside a drawn rect always wins over a grown neighbour.
        const Rect c[2] = {{0, 0, 100, 100}, {100, 40, 10, 10}};
        UCHECK(pick(c, 2, 98, 45, 52, 52) == 0);
        UCHECK(pick(c, 2, 105, 45, 52, 52) == 1);
        const Rect none{0, 0, 0, 0};
        UCHECK(pick(&none, 1, 0, 0, 52, 52) == -1);
    }

    // ---------------------------------------------------------------- drag feel
    {
        // Gain: fine when slow, 1 when fast, monotonic between.
        UNEAR(DragAcc::gain(0), T.drag_fine, 1e-5);
        UNEAR(DragAcc::gain(T.drag_slow), T.drag_fine, 1e-5);
        UNEAR(DragAcc::gain(T.drag_fast), 1, 1e-5);
        UNEAR(DragAcc::gain(5000), 1, 1e-5);
        float last = 0;
        bool mono = true;
        for (float v = 0; v < 600; v += 10) { mono &= DragAcc::gain(v) >= last; last = DragAcc::gain(v); }
        UCHECK(mono);

        // Inside the slop nothing moves (a tap stays a tap).
        DragAcc a;
        a.begin(400, 0);
        UCHECK(a.cont(400 - (T.drag_slop - 1), 0.01) == 0);
        UCHECK(!a.active());
        // Past it, a fast drag up of `range` px moves the full range, the slop not counted.
        double t = 0.01;
        float sum = 0;
        float y = 400 - (T.drag_slop - 1);
        for (int i = 0; i < 40; ++i) {
            t += 1.0 / 60;
            const float ny = 400 - T.drag_slop - T.drag_range * float(i + 1) / 40.f;
            sum += a.cont(ny, t);
            y = ny;
        }
        UCHECK(a.active());
        UCHECK(sum > 0);   // up = more
        UNEAR(a.travel(), T.drag_range, 0.01);
        UCHECK(sum > 0.9f && sum <= 1.0001f);   // the speed estimate ramps up over the first moves
        // Down = less, and a slow drag moves a quarter as far.
        DragAcc s;
        s.begin(300, 0);
        float slow = 0;
        double ts = 0;
        for (int i = 0; i < 120; ++i) { ts += 1.0 / 60; slow += s.cont(300 + 0.5f * float(i + 1), ts); }   // 30 px/s
        UCHECK(slow < 0);
        UNEAR(slow, -(60 - T.drag_slop) * T.drag_fine / T.drag_range, 0.002);
        // Steps: one value per px_per_value, the rest kept, both ways.
        DragAcc d;
        d.begin(500, 0);
        UCHECK(d.steps(500 - T.drag_slop - 27, 0.1, 28) == 0);
        UCHECK(d.steps(500 - T.drag_slop - 29, 0.2, 28) == 1);
        UCHECK(d.steps(500 - T.drag_slop - 29 - 56, 0.3, 28) == 2);
        UCHECK(d.steps(500 - T.drag_slop - 29 - 56 + 84, 0.4, 28) == -2);   // 1 px kept + 84 back: -83
        UCHECK(d.steps(500 - T.drag_slop - 29 - 56 + 85, 0.5, 28) == -1);
        (void)y;
    }

    // ---------------------------------------------------------------- double tap
    {
        DoubleTap dt;
        UCHECK(!dt.tap(7, 100, 100, 1.0));
        UCHECK(dt.tap(7, 110, 104, 1.0 + T.double_tap_s * 0.8));
        UCHECK(!dt.tap(7, 110, 104, 1.0 + T.double_tap_s * 0.9));   // a third tap starts over
        UCHECK(!dt.tap(7, 110, 104, 3.0));
        UCHECK(!dt.tap(8, 110, 104, 3.1));                            // another target
        UCHECK(!dt.tap(8, 110 + T.double_tap_px * 2, 104, 3.2));     // too far
        UCHECK(!dt.tap(8, 0, 0, 5.0));
        UCHECK(!dt.tap(8, 0, 0, 5.0 + T.double_tap_s * 1.5));        // too late
    }

    // ---------------------------------------------------------------- targets
    {
        Model m = base();
        // A strip cell on the track's bank: that parameter, on its Q-Link.
        DragTarget t = knob_drag(m, 1);
        UCHECK(t.kind == DragKind::Param && t.index == 9 && t.track == 3 && t.qlink == 1);
        // SOUND: CUTOFF of bank 2 (param 9) is on Q2 while FILTER / AMP is on the knobs; a param
        // of another bank has no Q-Link (changed by command, nothing touched).
        UCHECK(param_drag(m, 9).qlink == 1);
        UCHECK(param_drag(m, 17).qlink == -1 && param_drag(m, 17).kind == DragKind::Param);
        UCHECK(param_drag(m, 32).kind == DragKind::None);
        // MIXER: the row the knobs address.
        m.sv.knob_page = 1;
        m.sv.mixer_page = 1;
        m.sv.track_bank = 1;
        t = knob_drag(m, 2);
        UCHECK(t.kind == DragKind::Pan && t.track == 10 && t.qlink == 2);
        m.sv.mixer_page = 3;
        t = knob_drag(m, 0);
        UCHECK(t.kind == DragKind::Send && t.index == 1 && t.track == 8);
        UCHECK(mixer_drag(m, 9, 3).qlink == 1);    // that row and that track: its Q-Link
        UCHECK(mixer_drag(m, 9, 0).qlink == -1);   // another row: by command only
        UCHECK(mixer_drag(m, 3, 3).qlink == -1);   // another bank
        UCHECK(mixer_drag(m, 20, 0).kind == DragKind::None);
        m.ev.track_count = 9;
        UCHECK(knob_drag(m, 5).kind == DragKind::None);   // no track 13
        m.ev.track_count = 16;
        // WM7: MASTER (played live) VOLUME FILTER ENERGY TRANSPOSE SWING LOW MID HIGH;
        // MASTER 2 (set-up) COMP WARMTH DLY TIME DLY FDBK REV SIZE REV TONE LOOP MIX FX GLIDE.
        m.sv.knob_page = 2;
        m.sv.master_bank = 0;
        UCHECK(knob_drag(m, 1).kind == DragKind::Master && knob_drag(m, 1).index == kMFilter);
        UCHECK(knob_drag(m, 6).kind == DragKind::Master2 && knob_drag(m, 6).index == kM2Mid);
        UCHECK(knob_drag(m, 2).kind == DragKind::Energy && knob_drag(m, 3).kind == DragKind::Transpose);
        UCHECK(master_drag(m, kMFilter).qlink == 1);
        UCHECK(master_drag(m, kMDelayFb).qlink == -1);   // on the other bank
        m.sv.master_bank = 1;
        UCHECK(knob_drag(m, 1).kind == DragKind::Master2 && knob_drag(m, 1).index == kM2Warmth);
        UCHECK(knob_drag(m, 6).kind == DragKind::LoopMix && knob_drag(m, 7).kind == DragKind::Glide);
        UCHECK(master_drag(m, kMDelayFb).qlink == 3);
        UCHECK(master_drag(m, kMFilter).qlink == -1);
        // Record and click settings: the control map's own values, one per two detents.
        m.sv.knob_page = 8;
        t = knob_drag(m, 0);
        UCHECK(t.kind == DragKind::Turn && t.detents == 2 && t.qlink == 0 && t.px == T.drag_step);
        UCHECK(knob_drag(m, 4).kind == DragKind::Turn);
        // LV34 Q6 MOTION RES and SQ11 Q7 SWING GRID two detents a value; Q8 SWING 5 % a detent.
        UCHECK(knob_drag(m, 5).kind == DragKind::Turn && knob_drag(m, 5).detents == 2);
        UCHECK(knob_drag(m, 6).kind == DragKind::Turn && knob_drag(m, 6).detents == 2);
        UCHECK(knob_drag(m, 7).kind == DragKind::Turn && knob_drag(m, 7).detents == 1 && knob_drag(m, 7).qlink == 7);
        m.ev.version = 28;
        UCHECK(knob_drag(m, 5).kind == DragKind::None && knob_drag(m, 7).kind == DragKind::None);
        m.ev.version = kViewVersion;
        Command sw;
        m.ev.motion_res = 2;
        UCHECK(switch_tap(m, 5, sw) && sw.type == Cmd::SetMotionRes && sw.a == 0);
        UCHECK(switch_tap(m, 6, sw) && sw.type == Cmd::SetSwingGrid && sw.a == kSwingGrid8);
        UCHECK(!switch_tap(m, 7, sw));
        m.sv.knob_page = 5;
        UCHECK(knob_drag(m, 7).kind == DragKind::Turn && knob_drag(m, 7).detents == 2);   // LV29 TEMPO GLIDE
        m.ev.tempo_glide = 3;
        UCHECK(switch_tap(m, 7, sw) && sw.type == Cmd::TempoGlide && sw.a == 0);
        m.sv.knob_page = 3;
        UCHECK(knob_drag(m, 7).kind == DragKind::Turn && knob_drag(m, 7).detents == 2);   // LV31 LAYOUT
        m.sv.knob_page = 5;
        UCHECK(knob_drag(m, 0).kind == DragKind::ClickLevel);
        UCHECK(knob_drag(m, 2).kind == DragKind::Turn);
        UCHECK(knob_drag(m, 4).kind == DragKind::Tempo && knob_drag(m, 4).qlink == 4);
        m.sv.knob_page = 4;
        UCHECK(knob_drag(m, 0).kind == DragKind::Tempo && knob_drag(m, 4).kind == DragKind::None);
        UCHECK(knob_drag(m, 1).kind == DragKind::Turn && knob_drag(m, 2).kind == DragKind::Turn && knob_drag(m, 3).kind == DragKind::Turn);   // RAMP TO, OVER, VARISPEED
        // TRIG bank: velocity in fine detents, a condition one value per two.
        m.sv.knob_page = 6;
        m.sv.trig_page = 0;
        for (int k = 0; k < 8; ++k) {
            const StepField f = kTrigPage[0][k];
            const DragTarget tt = knob_drag(m, k);
            if (f == StepField::Velocity) UCHECK(tt.kind == DragKind::Turn && tt.px == T.drag_unit && tt.detents == 1);
            if (f == StepField::Cond) UCHECK(tt.kind == DragKind::Turn && tt.px == T.drag_step && tt.detents == 2);
            if (f == StepField::Count) UCHECK(tt.kind == DragKind::None);
        }
        // ARP held.
        m.sv.knob_page = 7;
        UCHECK(knob_drag(m, 3).kind == DragKind::Turn && knob_drag(m, 3).px == T.drag_unit);   // GATE
        UCHECK(knob_drag(m, 0).detents == 2);
        // A held step's field off the TRIG bank: by command.
        UCHECK(field_drag(StepField::Cond).kind == DragKind::Field && field_drag(StepField::Cond).qlink == -1);
        UCHECK(field_drag(StepField::Count).kind == DragKind::None);
    }

    // ---------------------------------------------------------------- what a drag sends
    {
        Model m = base();
        DragMsg out[40];
        // CUTOFF (param 9) dragged on SOUND with nothing held: NudgeParam on the selected track.
        DragTarget cut = param_drag(m, 9);
        int n = drag_msgs(m, Held{}, cut, -0.25f, 0, true, out, 40);
        UCHECK(n == 1 && !out[0].control && out[0].cmd.type == Cmd::NudgeParam && out[0].cmd.track == 3 &&
               out[0].cmd.param == 9);
        UNEAR(out[0].cmd.f, -0.25f, 1e-6);
        UCHECK(drag_msgs(m, Held{}, cut, 0, 0, false, out, 40) == 0);
        // Two steps held on the pads (the surface knows them): the first move goes through the Q-Link
        // as one detent (the control map marks the pads used), the rest as NudgeLock on both steps.
        m.sv.held_steps = (1u << 4) | (1u << 9);
        m.sv.held_steps_track = 3;
        m.sv.held_step = 4;
        Held h = held_of(m, m.sv.held_steps, 3);
        UCHECK(h.surface && h.scene < 0);
        n = drag_msgs(m, h, cut, 0.1f, 0, true, out, 40);
        UCHECK(n == 3 && out[0].control && out[0].c == qlink(1) && out[0].k == EventKind::Turn && out[0].v == 1);
        UCHECK(out[1].cmd.type == Cmd::NudgeLock && out[1].cmd.step == 4 && out[2].cmd.step == 9 && out[2].cmd.param == 9);
        UNEAR(out[1].cmd.f, 0.1f - 1.f / 128.f, 1e-6);
        n = drag_msgs(m, h, cut, 0.1f, 0, false, out, 40);
        UCHECK(n == 2 && !out[0].control && out[0].cmd.type == Cmd::NudgeLock);
        // A move smaller than the detent: the detent alone.
        UCHECK(drag_msgs(m, h, cut, 0.002f, 0, true, out, 40) == 1 && out[0].control);
        // Not on a Q-Link (another bank on SOUND): commands only.
        n = drag_msgs(m, h, param_drag(m, 17), 0.1f, 0, true, out, 40);
        UCHECK(n == 2 && out[0].cmd.type == Cmd::NudgeLock && out[0].cmd.param == 17);
        // The screen's own fallback hold (the surface does not know it): commands only.
        Model ms = base();
        n = drag_msgs(ms, held_of(ms, 1u << 6, 3), cut, 0.1f, 0, true, out, 40);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::NudgeLock && out[0].cmd.step == 6);
        // A held scene with the knobs on it: SceneEditParam.
        Model sc = base();
        sc.sv.held_scene = 1;
        const Held hs = held_of(sc, 0, -1);
        UCHECK(hs.scene == 1);
        n = drag_msgs(sc, hs, param_drag(sc, 9), 0.05f, 0, false, out, 40);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::SceneEditParam && out[0].cmd.a == 1 && out[0].cmd.param == 9);
        // MIXER, MASTER, click, tempo.
        UCHECK(drag_msgs(m, Held{}, mixer_drag(m, 5, 0), 0.1f, 0, true, out, 40) == 1 && out[0].cmd.type == Cmd::NudgeLevel);
        UCHECK(drag_msgs(m, Held{}, mixer_drag(m, 5, 2), 0.1f, 0, true, out, 40) == 1 && out[0].cmd.type == Cmd::NudgeSend &&
               out[0].cmd.a == 0);
        UCHECK(drag_msgs(m, Held{}, master_drag(m, 6), 0.1f, 0, true, out, 40) == 1 && out[0].cmd.type == Cmd::MasterNudge &&
               out[0].cmd.param == 6);
        DragTarget tempo;
        tempo.kind = DragKind::Tempo;
        UCHECK(drag_msgs(m, Held{}, tempo, 0.1f, 0, true, out, 40) == 1 && out[0].cmd.type == Cmd::NudgeTempo);
        UNEAR(out[0].cmd.f, 6.4f, 1e-4);
        // Turn: n values x detents per value through the Q-Link.
        Model rec = base();
        rec.sv.knob_page = 8;
        n = drag_msgs(rec, Held{}, knob_drag(rec, 2), 0, -1, false, out, 40);
        UCHECK(n == 1 && out[0].control && out[0].c == qlink(2) && out[0].v == -2);
        // A held step's field: NudgeStepField on every held step.
        n = drag_msgs(m, h, field_drag(StepField::Cond), 0, 2, true, out, 40);
        UCHECK(n == 2 && out[0].cmd.type == Cmd::NudgeStepField && out[0].cmd.param == int(StepField::Cond) && out[0].cmd.a == 2);
    }

    // ---------------------------------------------------------------- double tap = reset
    {
        Model m = base();
        DragMsg out[40];
        int n = reset_msgs(m, Held{}, param_drag(m, 9), out, 40);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::ResetParam && out[0].cmd.param == 9 && out[0].cmd.track == 3);
        n = reset_msgs(m, held_of(m, (1u << 2) | (1u << 3), 3), param_drag(m, 9), out, 40);
        UCHECK(n == 2 && out[0].cmd.type == Cmd::ClearLock && out[1].cmd.step == 3);
        Model sc = base();
        sc.sv.held_scene = 0;
        UCHECK(reset_msgs(sc, held_of(sc, 0, -1), param_drag(sc, 9), out, 40) == 0);   // no command for it
        UCHECK(reset_msgs(m, Held{}, mixer_drag(m, 2, 1), out, 40) == 1 && out[0].cmd.type == Cmd::SetPan && out[0].cmd.f == 0.5f);
        UCHECK(reset_msgs(m, Held{}, mixer_drag(m, 2, 3), out, 40) == 1 && out[0].cmd.type == Cmd::SetSend && out[0].cmd.a == 1);
        UCHECK(reset_msgs(m, Held{}, mixer_drag(m, 2, 0), out, 40) == 1 && out[0].cmd.type == Cmd::SetLevel);
        // MASTER and MASTER 2: RestoreMaster, the saved value (as SHIFT + touch; a = 0 / 1 the bank).
        n = reset_msgs(m, Held{}, master_drag(m, 1), out, 40);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::RestoreMaster && out[0].cmd.param == 1 && out[0].cmd.a == 0);
        Model m2 = base();
        m2.sv.knob_page = 2;
        m2.sv.master_bank = 1;
        n = reset_msgs(m2, Held{}, knob_drag(m2, 1), out, 40);   // WARMTH
        UCHECK(n == 1 && out[0].cmd.type == Cmd::RestoreMaster && out[0].cmd.param == 0 && out[0].cmd.a == 1);
        m2.sv.master_bank = 0;
        n = reset_msgs(m2, Held{}, knob_drag(m2, 6), out, 40);   // MID, a kill EQ gain (the MASTER view's cell too)
        UCHECK(n == 1 && out[0].cmd.type == Cmd::RestoreMaster && out[0].cmd.param == 2 && out[0].cmd.a == 1);
        m2.ev.version = 12;   // before D4: no command for it
        UCHECK(reset_msgs(m2, Held{}, knob_drag(m2, 6), out, 40) == 0);
        n = reset_msgs(m, held_of(m, 1u << 5, 3), field_drag(StepField::Prob), out, 40);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::SetStepField && out[0].cmd.a == 100);
        UCHECK(reset_msgs(m, held_of(m, 1u << 5, 3), field_drag(StepField::Velocity), out, 40) == 0);
    }
    return uitest_result("test_ui_touch");
}
