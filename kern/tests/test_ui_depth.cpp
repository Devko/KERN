// Performance depth on the screen: the SHIFT overlay comes from the control map's table (every SHIFT
// binding of the mode shows, nothing else), the TRIG / ARP knob pages and step fields read the v6
// detail, NAVIGATE shows the chain.
#include <cmath>
#include <cstring>
#include "personalities/step/bindings.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/shift_map.hpp"

using namespace kern;
using namespace kern::ui;

static bool has(const ShiftLine* l, int n, const char* control, const char* function_prefix) {
    for (int i = 0; i < n; ++i)
        if (!std::strcmp(l[i].control, control) && !std::strncmp(l[i].function, function_prefix, std::strlen(function_prefix)))
            return true;
    return false;
}

int main() {
    // SHIFT overlay = the table's SHIFT bindings of the mode (plus "SHIFT = " notes).
    ShiftLine l[48];
    for (Mode m : {Mode::StepSeq, Mode::Clip, Mode::Mixer, Mode::Navigate}) {
        const int n = shift_lines(m, l, 48);
        int count = 0, expect = 0;
        const step::Binding* t = step::bindings(count);
        for (int i = 0; i < count; ++i) {
            if (!(t[i].modes & step::mode_bit(m))) continue;
            if (t[i].mod == step::Mod::Shift) ++expect;
            else if (t[i].mod == step::Mod::None && std::strstr(t[i].label, "SHIFT = ")) ++expect;
        }
        UCHECK(n == expect);
        UCHECK(n > 5);
        for (int i = 0; i < n; ++i) {
            UCHECK(l[i].control[0] != 0);
            UCHECK(l[i].function[0] >= 'A' && l[i].function[0] <= 'Z');   // capitalised
            if (i) UCHECK(l[i].group >= l[i - 1].group);                  // grouped
        }
        UCHECK(has(l, n, "UNDO", "Redo"));
        UCHECK(has(l, n, "PLAY", "Play from top"));
    }
    {
        const int n = shift_lines(Mode::Clip, l, 48);
        UCHECK(has(l, n, "COLUMNS 1-2", "Switch pattern now"));
        UCHECK(l[0].group == 0);   // the mode's own line first
        const int s = shift_lines(Mode::StepSeq, l, 48);
        UCHECK(!has(l, s, "PADS", "Switch pattern now"));
    }
    char c[24];
    control_label(uint16_t(Control::Pad0), uint16_t(Control::PadLast), 0, c, sizeof c);
    UCHECK(!std::strcmp(c, "PADS"));
    control_label(uint16_t(launch(3)), uint16_t(launch(4)), 0, c, sizeof c);
    UCHECK(!std::strcmp(c, "LAUNCH 4-5"));

    // NAVIGATE (latched or peeked) shows CHAIN.
    SurfaceView sv{};
    sv.held_step = sv.held_track = sv.held_scene = 255;
    sv.mode = Mode::StepSeq;
    sv.peek = Mode::Navigate;
    UCHECK(page_for(sv) == Page::Chain);
    UCHECK(!std::strcmp(mode_name(Mode::Navigate), "NAVIGATE"));

    // TRIG page with a step held: the knobs show kTrigPage's fields of that step.
    Model m;
    m.ev.version = kViewVersion;
    m.ev.detail_flags = kDetailTrig | kDetailSteps;
    m.ev.selected_track = 2;
    // SQ3 (v23): the screen reads the 64-step fields.
    m.ev.velocity64[2][5] = 99;
    m.ev.step_cond64[5] = 7;   // 1:2
    m.ev.step_micro64[5] = -6;
    m.ev.step_retrig64[5] = 4;
    m.ev.step_retrig_rate64[5] = 2;
    m.ev.step_length64[5] = 4;
    m.ev.step_prob64[5] = 60;
    m.ev.step_note64[5] = 60;
    m.ev.step_prob64[45] = 30;   // a step on the second page
    m.ev.step_note64[45] = 62;
    m.sv.knob_page = 6;
    m.sv.held_step = 5;
    m.sv.trig_page = 0;
    UCHECK(knob_target(m.sv) == KnobTarget::Trig);
    for (int k = 0; k < 8; ++k) {
        const KnobInfo ki = knob_info(m, k, -1);
        const FieldInfo fi = step_field(m, 5, kTrigPage[0][k]);
        UCHECK(!std::strcmp(ki.name, fi.name));
        UCHECK(!std::strcmp(ki.text, fi.text));
    }
    UCHECK(!std::strcmp(step_field(m, 5, StepField::Cond).text, "1:2"));
    UCHECK(!std::strcmp(step_field(m, 5, StepField::Micro).text, "-6/24"));
    UCHECK(step_field(m, 5, StepField::Micro).bipolar);
    UCHECK(!std::strcmp(step_field(m, 5, StepField::RetrigCount).text, "4"));
    UCHECK(!std::strcmp(step_field(m, 5, StepField::RetrigRate).text, "1/32"));
    UCHECK(!std::strcmp(step_field(m, 5, StepField::Length).text, "1 ST"));
    UCHECK(!std::strcmp(step_field(m, 5, StepField::Prob).text, "60%"));
    UCHECK(!std::strcmp(step_field(m, 5, StepField::Note).text, "C4"));
    UCHECK(!std::strcmp(step_field(m, 5, StepField::Velocity).text, "99"));
    UCHECK(!std::strcmp(step_field(m, 6, StepField::Cond).text, "NONE"));
    UCHECK(!std::strcmp(step_field(m, 45, StepField::Prob).text, "30%"));
    UCHECK(!std::strcmp(step_field(m, 45, StepField::Note).text, "D4"));
    UCHECK(!std::strcmp(step_field(m, 6, StepField::RetrigCount).text, "OFF"));
    char t[16];
    step_length_text(t, sizeof t, 0);
    UCHECK(!std::strcmp(t, "1/8"));
    step_length_text(t, sizeof t, 15);
    UCHECK(!std::strcmp(t, "INF"));

    // ARP held: kArpPage.
    m.sv.knob_page = 7;
    m.ev.arp_mode = 2;
    m.ev.arp_rate = 3;
    m.ev.arp_octaves = 2;
    UCHECK(knob_target(m.sv) == KnobTarget::Arp);
    UCHECK(!std::strcmp(knob_info(m, 0, -1).text, "UPDOWN"));
    UCHECK(!std::strcmp(knob_info(m, 1, -1).text, "1/16"));
    UCHECK(!std::strcmp(knob_info(m, 2, -1).text, "2"));
    UCHECK(knob_info(m, 7, -1).name[0] == 0);   // unused knob
    m.ev.arp_mask = 1ull << 2;
    UCHECK(m.arp_on(2) && !m.arp_on(3));

    // SHIFT + REC (v10): Q4 RECORD TO (follow, or a track by number and name), Q5 LENGTH.
    m.sv.knob_page = 8;
    m.ev.version = kViewVersion;
    m.ev.track_count = 8;
    UCHECK(knob_target(m.sv) == KnobTarget::Record);
    UCHECK(!std::strcmp(knob_info(m, 3, -1).name, "RECORD TO") && !std::strcmp(knob_info(m, 3, -1).text, "FOLLOW"));
    m.ev.rec_to = 3;
    std::snprintf(m.ev.tracks[2].name, kNameLen, "BASS");
    UCHECK(!std::strcmp(knob_info(m, 3, -1).text, "3 BASS"));
    UCHECK(!std::strcmp(knob_info(m, 4, -1).name, "LENGTH") && !std::strcmp(knob_info(m, 4, -1).text, "OFF"));
    m.ev.rec_length = 4;
    UCHECK(!std::strcmp(knob_info(m, 4, -1).text, "4 BARS") && knob_info(m, 4, -1).value == 0.75f);
    // LV34 (v30) Q6 MOTION RES; SQ11 (v29) Q7 SWING GRID, Q8 the selected track's SWING share.
    UCHECK(!std::strcmp(knob_info(m, 5, -1).name, "MOTION RES") && !std::strcmp(knob_info(m, 5, -1).text, "1/16"));
    m.ev.motion_res = 2;
    UCHECK(!std::strcmp(knob_info(m, 5, -1).text, "1/64") && knob_info(m, 5, -1).value == 1.f);
    UCHECK(!std::strcmp(knob_info(m, 6, -1).name, "SWING GRID") && !std::strcmp(knob_info(m, 6, -1).text, "1/16"));
    m.ev.swing_grid = kSwingGrid8;
    UCHECK(!std::strcmp(knob_info(m, 6, -1).text, "1/8"));
    m.ev.selected_track = 2;
    m.ev.track_swing[2] = 70;
    UCHECK(!std::strcmp(knob_info(m, 7, -1).name, "SWING") && !std::strcmp(knob_info(m, 7, -1).text, "70%") &&
           knob_info(m, 7, -1).track == 2);
    m.ev.track_swing[2] = 200;   // out of range: 100 %
    UCHECK(!std::strcmp(knob_info(m, 7, -1).text, "100%"));
    m.ev.version = 29;           // before LV34: no MOTION RES
    UCHECK(knob_info(m, 5, -1).name[0] == 0 && knob_info(m, 6, -1).name[0] != 0);
    m.ev.version = 28;           // before SQ11
    UCHECK(knob_info(m, 6, -1).name[0] == 0 && knob_info(m, 7, -1).name[0] == 0);
    m.ev.version = kViewVersion;

    // SQ4 (v23): NOTE's settings page, Q6 SPEED and Q7 PLAY of the selected track; Q8 the LAYOUT ask.
    m.sv.knob_page = 3;
    m.ev.selected_track = 2;
    m.ev.track_speed[2] = kSpeedHalf;
    m.ev.track_mode[2] = kPlayPing;
    UCHECK(knob_target(m.sv) == KnobTarget::NoteSettings);
    UCHECK(!std::strcmp(knob_info(m, 5, -1).name, "SPEED") && !std::strcmp(knob_info(m, 5, -1).text, "1/2X"));
    UCHECK(std::fabs(knob_info(m, 5, -1).value - 1.f / 3.f) < 1e-6f);   // second of 1/4X 1/2X 1X 2X
    UCHECK(!std::strcmp(knob_info(m, 6, -1).name, "PLAY") && !std::strcmp(knob_info(m, 6, -1).text, "PING"));
    m.ev.track_speed[2] = 9;   // out of range reads as 1X
    UCHECK(!std::strcmp(knob_info(m, 5, -1).text, "1X"));
    m.ev.version = 22;
    UCHECK(knob_info(m, 5, -1).name[0] == 0 && knob_info(m, 6, -1).name[0] == 0);
    m.ev.version = kViewVersion;

    // LV26 (v24): the click page's Q7 CLICK OUT from EngineView; MAIN regardless on a device without 3/4.
    m.sv.knob_page = 5;
    m.ev.click_out = kClickOutBoth;
    m.ev.click_out_main = 0;
    UCHECK(!std::strcmp(knob_info(m, 6, -1).name, "CLICK OUT") && !std::strcmp(knob_info(m, 6, -1).text, "BOTH"));
    m.ev.click_out_main = 1;
    UCHECK(!std::strcmp(knob_info(m, 6, -1).text, "BOTH \xE2\x86\x92 MAIN"));
    m.ev.click_out = kClickOutMain;
    UCHECK(!std::strcmp(knob_info(m, 6, -1).text, "MAIN"));
    // LV29 (v28): Q8 TEMPO GLIDE; while a queued project's tempo glides in, GLIDING and the value
    // and Q5 TEMPO on their way (amber).
    m.ev.tempo_glide = 2;
    UCHECK(!std::strcmp(knob_info(m, 7, -1).name, "TEMPO GLIDE") && !std::strcmp(knob_info(m, 7, -1).text, "2 BARS"));
    UCHECK(!knob_info(m, 7, -1).queued && !knob_info(m, 4, -1).queued);
    m.ev.tempo_gliding = 1;
    UCHECK(!std::strcmp(knob_info(m, 7, -1).text, "GLIDING") && knob_info(m, 7, -1).queued && knob_info(m, 4, -1).queued);
    m.ev.version = 27;
    UCHECK(knob_info(m, 7, -1).name[0] == 0 && !knob_info(m, 4, -1).queued);
    m.ev.version = kViewVersion;
    m.ev.tempo_gliding = 0;
    // LV31 (v27): NOTE settings Q8 LAYOUT from SurfaceView.note_layout, the OLED's names.
    m.sv.knob_page = 3;
    UCHECK(!std::strcmp(knob_info(m, 7, -1).name, "LAYOUT") && !std::strcmp(knob_info(m, 7, -1).text, "KEYS"));
    m.sv.note_layout = 1;
    UCHECK(!std::strcmp(knob_info(m, 7, -1).text, "DRUMS") && knob_info(m, 7, -1).value == 1.f / 8.f);
    m.sv.note_layout = 2;   // WM2
    UCHECK(!std::strcmp(knob_info(m, 7, -1).text, "CHORDS") && knob_info(m, 7, -1).value == 2.f / 8.f);
    m.sv.note_layout = 8;   // LV40: TONNETZ, the last of nine layouts
    UCHECK(!std::strcmp(knob_info(m, 7, -1).text, "TONNETZ") && knob_info(m, 7, -1).value == 1.f);
    m.sv.note_layout = 3;
    UCHECK(!std::strcmp(knob_info(m, 7, -1).text, "16 VEL"));
    m.sv.note_layout = 1;
    m.ev.version = 26;
    UCHECK(knob_info(m, 7, -1).name[0] == 0);
    m.ev.version = kViewVersion;
    // LV34 (v30): MASTER knobs and PERFORM macros record into motion lanes.
    m.sv.knob_page = 2;
    m.sv.mode = m.sv.peek = Mode::Master;
    m.sv.master_bank = 0;
    UCHECK(knob_target(m.sv) == KnobTarget::Master);
    UCHECK(knob_info(m, 0, -1).lane < 0 && knob_info(m, 4, -1).lane < 0);   // VOLUME, SWING: not recorded
    UCHECK(knob_info(m, 1, -1).lane == kLaneMaster0);                       // WM7: FILTER on Q2
    UCHECK(knob_info(m, 5, -1).lane == kLaneMaster2 + 1 && knob_info(m, 7, -1).lane == kLaneMaster2 + 3);
    m.sv.master_bank = 1;
    UCHECK(knob_info(m, 0, -1).lane == kLaneMaster0 + 1 && knob_info(m, 1, -1).lane == kLaneMaster2);
    UCHECK(knob_info(m, 5, -1).lane == kLaneMaster0 + 5);
    m.sv.master_bank = 0;
    UCHECK(lane_motion(m.ev, kLaneMaster0) == KnobMotion::None);
    m.ev.motion_lanes = 1u << kLaneMaster0;
    UCHECK(lane_motion(m.ev, kLaneMaster0) == KnobMotion::Recorded);
    m.ev.lanes_heard = 1u << kLaneMaster0;
    m.ev.master[2].locked_here = 1;
    UCHECK(lane_motion(m.ev, kLaneMaster0) == KnobMotion::Heard && knob_info(m, 1, -1).locked);
    m.ev.rec_lanes = 1u << kLaneMaster0;
    UCHECK(lane_motion(m.ev, kLaneMaster0) == KnobMotion::Recording);
    UCHECK(lane_motion(m.ev, -1) == KnobMotion::None && lane_motion(m.ev, kMotionLanes) == KnobMotion::None);
    m.ev.version = 29;
    UCHECK(lane_motion(m.ev, kLaneMaster0) == KnobMotion::None);
    m.ev.version = kViewVersion;
    m.ev.rec_lanes = 1u << kLanePerfAmount;
    UCHECK(perf_fx_motion(m.ev) == KnobMotion::Recording);
    m.ev.rec_lanes = 0;
    UCHECK(perf_fx_motion(m.ev) == KnobMotion::None);
    return uitest_result("test_ui_depth");
}
