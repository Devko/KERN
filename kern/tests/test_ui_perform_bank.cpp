// The PERFORM bank, the 8 stored scenes and the performance mixer in the screen's words
// (ui/app/perform_bank.hpp): macro targets and learn, scene slot states, the perf FX cells, the
// looper's lamp and keys, ENERGY / TRANSPOSE; the drags and resets the screen sends for them
// (touch.cpp); the panel bindings the words name (personalities/step/bindings.cpp, compiled into
// kern-ui); the mirrored effect names against core/perffx.cpp.
#include <cstring>
#include "core/perffx.cpp"   // perf_fx_name / perf_fx_short: kern-ui mirrors them (no core/ in the UI)
#include "personalities/step/bindings.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/perform_bank.hpp"
#include "ui/app/touch.hpp"
#include "ui/data/model.hpp"

using namespace kern;
using namespace kern::ui;

static EngineView& view() {
    static EngineView ev;
    std::memset(&ev, 0, sizeof ev);
    ev.version = kViewVersion;
    ev.queued_pattern = 255;
    ev.track_count = 8;
    ev.selected_track = 6;
    std::strcpy(ev.tracks[0].name, "KICK");
    ev.tracks[0].machine = uint8_t(MachineId::Kick);
    std::strcpy(ev.tracks[6].name, "Bass");
    ev.tracks[6].machine = uint8_t(MachineId::Va);
    std::strcpy(ev.tracks[4].name, "LEAD");
    ev.tracks[4].machine = uint8_t(MachineId::Va);
    std::strcpy(ev.params[8].name, "CUTOFF");
    std::strcpy(ev.params[9].name, "RESO");
    std::strcpy(ev.master[6].name, "REVERB");
    std::strcpy(ev.master2[1].name, "LOW");
    ev.scene_ab[0] = 0;
    ev.scene_ab[1] = 1;
    ev.scene_pick_side = ev.scene_pick_slot = -1;
    ev.macro_learn = -1;
    for (auto& t : ev.macro_track)
        for (auto& x : t) x = kMacroTrackNone;
    return ev;
}

static bool has(Control first, step::Trig trig, step::Mod mod, step::Act act, Mode m) {
    const step::Mod mods[2] = {mod, step::Mod::None};
    const step::Binding* b = step::lookup(first, trig, m, mods, mod == step::Mod::None ? 1 : 2);
    return b && b->act == act;
}

int main() {
    // Macro targets: the selected track's ParamViews name its machine's parameters, KERN's own
    // parameters always, the master banks by their ParamViews; any other track by its machine's
    // table (core/params.cpp); a track with no name by its machine; a machine no table knows by bank
    // and knob.
    {
        EngineView& ev = view();
        ev.macro_count[2] = 4;
        ev.macro_track[2][0] = 6; ev.macro_param[2][0] = 8;                    // Bass CUTOFF (selected)
        ev.macro_track[2][1] = 4; ev.macro_param[2][1] = 9;                    // LEAD RESO (same machine)
        ev.macro_track[2][2] = kMacroTrackMaster; ev.macro_param[2][2] = 6;    // MASTER REVERB
        ev.macro_track[2][3] = 0; ev.macro_param[2][3] = 4;                    // KICK: another machine
        char s[48];
        UCHECK(macro_target_text(ev, 2, 0, s, sizeof s) && !std::strcmp(s, "BASS CUTOFF"));
        UCHECK(macro_target_text(ev, 2, 1, s, sizeof s) && !std::strcmp(s, "LEAD RESO"));
        UCHECK(macro_target_text(ev, 2, 2, s, sizeof s) && !std::strcmp(s, "MASTER REVERB"));
        UCHECK(macro_target_text(ev, 2, 3, s, sizeof s) && !std::strcmp(s, "KICK DECAY"));   // param_def(Kick, 4)
        ev.macro_param[2][3] = 9;    // the drum insert's CUTOFF (the selected VA's ParamView 9 is RESO)
        UCHECK(macro_target_text(ev, 2, 3, s, sizeof s) && !std::strcmp(s, "KICK CUTOFF"));
        // Every track resolves: each machine's parameters by its own table, on any track.
        for (int mach = 0; mach < kMachineCount; ++mach) {
            ev.tracks[3].machine = uint8_t(mach);
            std::strcpy(ev.tracks[3].name, "T4");
            ev.macro_track[2][3] = 3;
            for (int p = 0; p < kTrackParams; ++p) {
                ev.macro_param[2][3] = uint8_t(p);
                const char* n = param_def(MachineId(mach), p).name;
                char want[48];
                if (p >= 15) std::snprintf(want, sizeof want, "T4 %s", kern_param_name(p));
                else if (mach == int(MachineId::Va)) std::snprintf(want, sizeof want, "T4 %s", ev.params[p].name);   // the selected's machine
                else if (n[0]) std::snprintf(want, sizeof want, "T4 %s", n);
                else std::snprintf(want, sizeof want, "T4 %s Q%d", p < 8 ? "SOUND" : "FILTER", p % 8 + 1);
                if (mach == int(MachineId::Va) && !ev.params[p].name[0]) std::snprintf(want, sizeof want, "T4 %s", n);
                UCHECK(macro_target_text(ev, 2, 3, s, sizeof s) && !std::strcmp(s, want));
            }
        }
        // No name: the machine's (the catalogue's when one is published, else the table); a machine
        // this build does not know: the number and the bank / knob.
        ev.tracks[3].name[0] = 0;
        ev.tracks[3].machine = uint8_t(MachineId::Snare);
        ev.macro_param[2][3] = 4;
        UCHECK(macro_target_text(ev, 2, 3, s, sizeof s) && !std::strcmp(s, "SNARE DECAY"));
        ev.tracks[3].machine = 200;
        ev.macro_param[2][3] = 2;
        UCHECK(macro_target_text(ev, 2, 3, s, sizeof s) && !std::strcmp(s, "04 SOUND Q3"));
        ev.macro_param[2][3] = 17;
        UCHECK(macro_target_text(ev, 2, 3, s, sizeof s) && !std::strcmp(s, "04 REVERB"));
        ev.macro_track[2][3] = 0;
        ev.macro_param[2][3] = 16;   // DELAY: KERN's own, named on any machine
        UCHECK(macro_target_text(ev, 2, 3, s, sizeof s) && !std::strcmp(s, "KICK DELAY"));
        ev.macro_track[2][3] = kMacroTrackMaster2; ev.macro_param[2][3] = 1;
        UCHECK(macro_target_text(ev, 2, 3, s, sizeof s) && !std::strcmp(s, "MASTER 2 LOW"));
        ev.macro_param[2][3] = 5;    // an unused MASTER 2 knob: by its Q-number
        UCHECK(macro_target_text(ev, 2, 3, s, sizeof s) && !std::strcmp(s, "MASTER 2 Q6"));
        UCHECK(!macro_target_text(ev, 1, 0, s, sizeof s) && s[0] == 0);   // unused
        UCHECK(!macro_target_text(ev, 9, 0, s, sizeof s));                // out of range
        char list[200];
        ev.macro_track[2][3] = kMacroTrackNone;
        UCHECK(macro_target_list(ev, 2, list, sizeof list) == 3);
        UCHECK(!std::strcmp(list, "BASS CUTOFF  \xC2\xB7  LEAD RESO  \xC2\xB7  MASTER REVERB"));
        char tiny[8];
        macro_target_list(ev, 2, tiny, sizeof tiny);   // truncates, terminated
        UCHECK(std::strlen(tiny) == 7);
        UCHECK(macro_targets(ev, 2) == 4 && macro_targets(ev, 0) == 0);
    }
    {
        EngineView& ev = view();
        char badge[24];
        LearnPrompt lp;
        UCHECK(!learn_badge(ev, badge, sizeof badge));
        ev.xy_learning = 2;
        ev.xy_slot = 3;
        // Leave the exit instruction visible beside MIXER's bank tabs.
        UCHECK(xy_learn_prompt(ev, lp) && std::strlen(lp.text) <= 42 && std::strstr(lp.text, "CANCEL"));
        std::strcpy(ev.xy_replaced[6], "T2 PAN");
        UCHECK(learn_badge(ev, badge, sizeof badge) && !std::strcmp(badge, "LEARN Y 0/8"));
        UCHECK(xy_learn_prompt(ev, lp) && std::strstr(lp.text, "T2 PAN"));
        for (auto& t : ev.xy_target[1]) t.on = 1;
        UCHECK(learn_badge(ev, badge, sizeof badge) && !std::strcmp(badge, "LEARN Y 8/8"));
        UCHECK(xy_learn_prompt(ev, lp) && std::strstr(lp.control, "FULL"));
        ev.xy_learning = 3;
        UCHECK(!xy_learn_prompt(ev, lp));
        ev.xy_learning = 0;
        ev.macro_learn = 2;
        ev.macro_count[2] = 1;
        ev.macro_track[2][0] = 6;
        ev.macro_param[2][0] = 8;
        UCHECK(learn_badge(ev, badge, sizeof badge) && !std::strcmp(badge, "LEARN M3 0/4"));
        UCHECK(macro_learn_prompt(ev, lp) && std::strstr(lp.text, "BASS CUTOFF"));
    }
    // States and the value line; learning on any page, with its prompt.
    {
        EngineView& ev = view();
        ev.macro_count[0] = 2;
        ev.macro_pos[0] = 0.454f;
        ev.macro_pos[1] = 1.7f;   // clamped
        char v[24];
        UCHECK(macro_state(ev, 0) == MacroState::Set);
        macro_value_text(ev, 0, v, sizeof v);
        UCHECK(!std::strcmp(v, "45%"));
        UCHECK(macro_state(ev, 1) == MacroState::Empty);
        macro_value_text(ev, 1, v, sizeof v);
        UCHECK(!std::strcmp(v, "EMPTY"));
        UNEAR(macro_pos01(ev, 1), 1.0, 1e-6);
        LearnPrompt lp;
        UCHECK(!macro_learn_prompt(ev, lp));
        ev.macro_learn = 3;
        ev.macro_learn_count = 2;
        UCHECK(macro_state(ev, 3) == MacroState::Learning);
        macro_value_text(ev, 3, v, sizeof v);
        UCHECK(!std::strcmp(v, "LEARN 2/4"));
        // v21: what it has caught, named as targets are; the words as the engine's toast's.
        ev.learn_track[0] = 6; ev.learn_param[0] = 8;     // Bass CUTOFF
        ev.learn_track[1] = 0; ev.learn_param[1] = 4;     // KICK DECAY (not selected, another machine)
        ev.learn_track[2] = kMacroTrackMaster; ev.learn_param[2] = 6;   // published past the count: not caught
        UCHECK(learn_known(ev) == 2);
        UCHECK(macro_learn_prompt(ev, lp));
        UCHECK(!std::strcmp(lp.control, "MACRO 4 LEARNS"));
        UCHECK(!std::strcmp(lp.text, "BASS CUTOFF  \xC2\xB7  KICK DECAY  \xC2\xB7  2/4  \xC2\xB7  THEN SHIFT + KNOBS"));
        char list[200];
        UCHECK(learn_target_list(ev, list, sizeof list) == 2 && !std::strcmp(list, "BASS CUTOFF  \xC2\xB7  KICK DECAY"));
        UCHECK(learn_target_text(ev, 1, list, sizeof list) && !std::strcmp(list, "KICK DECAY"));
        UCHECK(!learn_target_text(ev, 2, list, sizeof list) && list[0] == 0);
        UCHECK(learn_caught(ev, 6, 8) == 1 && learn_caught(ev, 0, 4) == 2 && learn_caught(ev, 6, 9) == 0);
        UCHECK(learn_caught(ev, kMacroTrackMaster, 6) == 0);
        ev.macro_learn_count = 0;
        UCHECK(macro_learn_prompt(ev, lp) && !std::strcmp(lp.text, "TURN UP TO 4 KNOBS, THEN SHIFT + KNOBS"));
        ev.macro_learn_count = 4;
        ev.learn_track[3] = kMacroTrackMaster2; ev.learn_param[3] = 1;
        UCHECK(learn_caught(ev, kMacroTrackMaster, 6) == 3 && learn_caught(ev, kMacroTrackMaster2, 1) == 4);
        UCHECK(macro_learn_prompt(ev, lp));
        UCHECK(!std::strcmp(lp.text, "BASS CUTOFF  \xC2\xB7  KICK DECAY  \xC2\xB7  MASTER REVERB  \xC2\xB7  MASTER 2 LOW  \xC2\xB7  4/4 FULL  "
                                     "\xC2\xB7  SHIFT + KNOBS"));
        ev.macro_learn_count = 2;
        ev.version = 20;   // before v21: the count alone
        UCHECK(learn_known(ev) == 0 && learn_caught(ev, 6, 8) == 0);
        UCHECK(macro_learn_prompt(ev, lp));
        UCHECK(!std::strcmp(lp.text, "TURN UP TO 4 KNOBS  \xC2\xB7  2/4  \xC2\xB7  THEN SHIFT + KNOBS"));
        ev.version = 15;   // an engine before the PERFORM bank: no prompt
        UCHECK(!macro_learn_prompt(ev, lp));
        ev.version = kViewVersion;
        ev.macro_learn = -1;   // nothing learns: nothing caught
        UCHECK(learn_known(ev) == 0 && learn_caught(ev, 6, 8) == 0);
    }
    // The words name what the panel does (the STEP control map's table).
    {
        using step::Act;
        using step::Mod;
        using step::Trig;
        for (Mode m : {Mode::StepSeq, Mode::Clip, Mode::Master, Mode::Mixer})
            UCHECK(has(Control::Knobs, Trig::Press, Mod::Shift, Act::MacroLearn, m));   // SHIFT + KNOBS learns, ends
        UCHECK(has(qlink(2), Trig::Touch, Mod::Delete, Act::MacroClear, Mode::StepSeq));
        for (int i = 0; i < 8; ++i) UCHECK(has(pad(0, i), Trig::Press, Mod::HoldScene, Act::ScenePick, Mode::StepSeq));
        // WM10: MASTER in CLIP's live shape (kills row 1 columns 3-5, loops row 2 columns 3-6, effects
        // columns 7-8 rows 1-7).
        for (int b = 0; b < 3; ++b) UCHECK(has(pad(0, 2 + b), Trig::Press, Mod::None, Act::KillPad, Mode::Master));
        for (int b = 0; b < 4; ++b) UCHECK(has(pad(1, 2 + b), Trig::Press, Mod::None, Act::LoopPad, Mode::Master));
        for (int i = 0; i < kPerfPadSlots; ++i) UCHECK(has(pad(i % 7, 6 + i / 7), Trig::Press, Mod::None, Act::PerfPad, Mode::Master));
    }
    // Scene slots: A and B, used, a pick waiting for the line (amber until it lands).
    {
        EngineView& ev = view();
        ev.scene_ab[0] = 2;
        ev.scene_ab[1] = 5;
        ev.scene_slots_used = 0x25;   // 1, 3, 6
        SceneSlot s = scene_slot_info(ev, 2);
        UCHECK(s.used && s.at[0] && !s.at[1] && s.pick < 0 && !s.leaving);
        s = scene_slot_info(ev, 5);
        UCHECK(s.used && s.at[1]);
        s = scene_slot_info(ev, 1);
        UCHECK(!s.used && !s.at[0] && !s.at[1]);
        ev.scene_pick_side = 1;
        ev.scene_pick_slot = 3;
        UCHECK(scene_pick_waiting(ev));
        s = scene_slot_info(ev, 3);
        UCHECK(s.pick == 1 && !s.at[1]);
        s = scene_slot_info(ev, 5);
        UCHECK(s.leaving && s.at[1]);
        ev.scene_pick_slot = 9;   // out of range: nothing waits
        UCHECK(!scene_pick_waiting(ev));
        ev.scene_ab[0] = 200;     // a bad slot: the side's own default
        UCHECK(scene_at(ev, 0) == 0);
        UCHECK(scene_tap_side(0.f) == 1 && scene_tap_side(0.5f) == 1 && scene_tap_side(0.8f) == 0);
        UCHECK(scene_slot_info(ev, -1).used == false);
    }
    // The performance mixer: names mirror core/perffx.cpp; the pad order skips MORPH.
    {
        for (int f = 0; f < int(PerfFx::count); ++f) {
            UCHECK(!std::strcmp(perf_name(f), perf_fx_name(PerfFx(f))));
            UCHECK(!std::strcmp(perf_short(f), perf_fx_short(PerfFx(f))));
        }
        for (int g = 0; g < 4; ++g) UCHECK(!std::strcmp(perf_glide_text(g), perf_glide_name(PerfGlide(g))));
        UCHECK(perf_slot_of_cell(0) == 1 && perf_slot_of_cell(11) == 12 && perf_slot_of_cell(12) == 14 &&
               perf_slot_of_cell(13) == 15 && perf_slot_of_cell(14) == 0);
        EngineView& ev = view();
        PerfNow p = perf_now(ev);
        UCHECK(!p.on && !p.gliding && perf_cell(p, 4) == PerfCell::Off);
        ev.perf_fx = ev.perf_target_fx = 4;   // ECHO RISER riding up to 127
        ev.perf_amount = 60;
        ev.perf_target_amount = 127;
        p = perf_now(ev);
        UCHECK(p.on && p.gliding && perf_cell(p, 4) == PerfCell::HeardAndTarget);
        ev.perf_target_fx = 14;               // a slot change: ECHO rides out, GATE comes
        p = perf_now(ev);
        UCHECK(perf_cell(p, 4) == PerfCell::Heard && perf_cell(p, 14) == PerfCell::Target);
        ev.perf_target_fx = 4;
        ev.perf_target_amount = 60;           // steady
        p = perf_now(ev);
        UCHECK(!p.gliding && perf_cell(p, 4) == PerfCell::Heard);
        ev.perf_target_amount = 0;            // a let-go riding down: the target is no cell
        p = perf_now(ev);
        UCHECK(p.gliding && perf_cell(p, 4) == PerfCell::Heard);
        ev.perf_fx = 40;                      // bad: off
        UCHECK(perf_now(ev).fx == 0);
    }
    // Kill EQ, the looper, ENERGY and TRANSPOSE.
    {
        EngineView& ev = view();
        ev.kills = 5;
        UCHECK(killed(ev, 0) && !killed(ev, 1) && killed(ev, 2) && !killed(ev, 3));
        UCHECK(!std::strcmp(kill_band_name(2), "HIGH"));
        UCHECK(loop_lamp(ev) == LoopLamp::Idle);
        LoopText t = loop_text(ev);
        UCHECK(!std::strcmp(t.state, "NO LOOP"));
        UCHECK(loop_key_action(ev, 2) == 1);
        ev.looper_state = 1;
        ev.looper_bars = 2;
        UCHECK(loop_lamp(ev) == LoopLamp::Armed && !std::strcmp(loop_text(ev).state, "ARMED"));
        UCHECK(loop_key_action(ev, 2) == 2 && loop_key_action(ev, 4) == 1);
        ev.looper_state = 2;
        UCHECK(loop_lamp(ev) == LoopLamp::Recording);
        UCHECK(!std::strcmp(loop_text(ev).detail, "2 BARS OF THE MIX \xC2\xB7 BAR 1 OF 2"));   // v21: through the take
        ev.looper_pos = 0.7f;
        UCHECK(!std::strcmp(loop_text(ev).detail, "2 BARS OF THE MIX \xC2\xB7 BAR 2 OF 2"));
        ev.version = 20;
        UCHECK(!std::strcmp(loop_text(ev).detail, "2 BARS OF THE MIX"));
        ev.version = kViewVersion;
        ev.looper_state = 3;
        ev.looper_pos = 0.6f;
        t = loop_text(ev);
        UCHECK(!std::strcmp(t.state, "PLAYING") && !std::strcmp(t.detail, "2 BARS \xC2\xB7 BAR 2 OF 2"));
        ev.looper_pos = 1.0f;   // never "BAR 3 OF 2"
        UCHECK(!std::strcmp(loop_text(ev).detail, "2 BARS \xC2\xB7 BAR 2 OF 2"));
        ev.looper_state = 9;
        UCHECK(loop_lamp(ev) == LoopLamp::Idle);
        ev.energy = -64;
        ev.transpose = 30;   // clamped
        UCHECK(energy_of(ev) == -64 && transpose_of(ev) == 12);
        UNEAR(energy01(0), 0.5, 1e-6);
        UNEAR(energy01(64), 1.0, 1e-6);
        UNEAR(transpose01(-12), 0.0, 1e-6);
        char s[16];
        signed_text(s, sizeof s, -3);
        UCHECK(!std::strcmp(s, "-3"));
        signed_text(s, sizeof s, 24);
        UCHECK(!std::strcmp(s, "+24"));
        signed_text(s, sizeof s, 0);
        UCHECK(!std::strcmp(s, "0"));
        ev.version = 13;   // before the port: nothing
        UCHECK(!killed(ev, 0) && energy_of(ev) == 0 && loop_lamp(ev) == LoopLamp::Idle);
    }
    // Touch: the PERFORM bank's cells drag their macro (MacroSet, a delta) and reset to rest; the
    // MASTER 2 knobs past the kill EQ, and the MASTER view's cells, send what the control map sends.
    {
        static Model m;
        std::memset(&m.ev, 0, sizeof m.ev);
        std::memset(&m.sv, 0, sizeof m.sv);
        m.ev.version = kViewVersion;
        m.sv.knob_page = 9;
        DragTarget t = knob_drag(m, 2);
        UCHECK(t.kind == DragKind::Macro && t.index == 2 && t.qlink == 2);
        DragMsg out[4];
        const Held h{};
        int n = drag_msgs(m, h, t, 0.1f, 0, false, out, 4);
        UCHECK(n == 1 && !out[0].control && out[0].cmd.type == Cmd::MacroSet && out[0].cmd.a == 2 && out[0].cmd.b == 1);
        UNEAR(out[0].cmd.f, 0.1, 1e-6);
        n = reset_msgs(m, h, t, out, 4);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::MacroSet && out[0].cmd.a == 2 && out[0].cmd.b == 0 && out[0].cmd.f == 0.f);
        // WM7, MASTER 2 (set-up): Q7 LOOP MIX (a command), Q8 FX GLIDE.
        m.sv.knob_page = 2;
        m.sv.master_bank = 1;
        t = knob_drag(m, 6);
        UCHECK(t.kind == DragKind::LoopMix && t.qlink == 6);
        n = drag_msgs(m, h, t, -0.2f, 0, false, out, 4);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::PerfLooper && out[0].cmd.a == 3);
        UNEAR(out[0].cmd.f, -0.2, 1e-6);
        n = reset_msgs(m, h, t, out, 4);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::PerfLooper && out[0].cmd.a == 0 && out[0].cmd.b == 127);
        m.ev.perf_glide = 2;
        t = knob_drag(m, 7);
        UCHECK(t.kind == DragKind::Glide && t.px > 0);
        n = drag_msgs(m, h, t, 0, 1, false, out, 4);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::PerfGlide && out[0].cmd.a == 3);
        n = drag_msgs(m, h, t, 0, 5, false, out, 4);   // clamped to 1 BAR
        UCHECK(n == 1 && out[0].cmd.a == 3);
        n = reset_msgs(m, h, t, out, 4);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::PerfGlide && out[0].cmd.a == 2);
        // MASTER (played live): Q3 ENERGY, Q4 TRANSPOSE.
        m.sv.master_bank = 0;
        t = knob_drag(m, 2);
        UCHECK(t.kind == DragKind::Energy);
        n = drag_msgs(m, h, t, 0, -3, false, out, 4);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::Energy && out[0].cmd.a == 1 && out[0].cmd.b == -3);   // clicks (the engine counts 2 a click)
        n = reset_msgs(m, h, t, out, 4);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::Energy && out[0].cmd.a == 2);
        t = knob_drag(m, 3);
        UCHECK(t.kind == DragKind::Transpose);
        n = drag_msgs(m, h, t, 0, 2, false, out, 4);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::Transpose && out[0].cmd.a == 1 && out[0].cmd.b == 2);
        n = reset_msgs(m, h, t, out, 4);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::Transpose && out[0].cmd.a == 2);
        n = drag_msgs(m, h, t, 0, 0, false, out, 4);   // nothing moved: nothing sent
        UCHECK(n == 0);
        // The same targets off the knobs (the MASTER view): no Q-Link to touch on the other bank.
        m.sv.master_bank = 1;
        UCHECK(perf_drag(m, DragKind::Energy).qlink < 0 && perf_drag(m, DragKind::Energy).kind == DragKind::Energy);
        m.sv.master_bank = 0;
        UCHECK(perf_drag(m, DragKind::Transpose).qlink == 3 && perf_drag(m, DragKind::Energy).qlink == 2);
        // Kill EQ gains (Q6-Q8) are MASTER 2 parameters on the played bank.
        UCHECK(knob_drag(m, 5).kind == DragKind::Master2 && knob_drag(m, 5).index == 1);
        // ... and a double tap puts one back to its saved value (RestoreMaster a = 1), as SHIFT + touch.
        n = reset_msgs(m, h, knob_drag(m, 7), out, 4);
        UCHECK(n == 1 && out[0].cmd.type == Cmd::RestoreMaster && out[0].cmd.param == 3 && out[0].cmd.a == 1);
    }
    return uitest_result("test_ui_perform_bank");
}
