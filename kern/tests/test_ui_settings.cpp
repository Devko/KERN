// SETTINGS on the screen (docs/concept/23-settings.md, ui/app/settings.cpp): MENU's settings page
// (menu_page 2) shows the SETTINGS page; knob_page 12 makes the strip the section's rows (names and
// values from core/settings.hpp, a next-start value amber); a drag on a choice turns its Q-Link two
// detents a value; a tap on a choice's cell is the round push; readings and actions do not turn.
#include <cstring>
#include "core/settings.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/routing.hpp"
#include "ui/app/touch.hpp"

using namespace kern;
using namespace kern::ui;

namespace {

Model base() {
    Model m{};
    m.engine = true;
    m.ev.version = kViewVersion;
    m.ev.track_count = 8;
    m.ev.set_input = 1;
    m.ev.set_keep_ins = 0;   // FX7b: off by default
    m.ev.set_audition = 1;   // SN14b: the engine publishes ON by default
    m.ev.run_input = 1;
    m.ev.run_buffer = 0;
    m.ev.set_brightness = settings::kBrightnessDefault;
    m.sv.held_step = m.sv.held_track = m.sv.held_scene = 255;
    m.sv.held_steps_track = 255;
    m.sv.mode = m.sv.peek = Mode::Menu;
    m.sv.menu_page = 2;
    m.sv.knob_page = 12;
    m.sv.settings_armed = 255;
    return m;
}

}  // namespace

int main() {
    Model m = base();
    UCHECK(page_for(m.sv) == Page::Settings);
    UCHECK(std::strcmp(page_name(Page::Settings), "SETTINGS") == 0);
    UCHECK(knob_target(m.sv) == KnobTarget::Settings);
    m.sv.menu_page = 4;
    UCHECK(page_for(m.sv) == Page::SetList);
    m.sv.menu_page = 0;
    UCHECK(page_for(m.sv) == Page::Projects);
    m.sv.menu_page = 2;

    // AUDIO: Q1 INPUT, Q2 BUFFER, Q3 CLICK OUT, Q4 XF CURVE, Q5 CUE OUT, Q6 RENDER, Q7 AUDITION, Q8 KEEP INSERTS.
    KnobInfo k = knob_info(m, 0, -1);
    UCHECK(std::strcmp(k.name, "INPUT") == 0 && std::strcmp(k.text, "ON") == 0 && !k.queued);
    m.ev.set_buffer = 2;   // stored for the next start; 128 x 3 runs
    k = knob_info(m, 1, -1);
    UCHECK(std::strcmp(k.name, "BUFFER") == 0 && std::strcmp(k.text, "64 x 3") == 0 && k.queued);
    k = knob_info(m, 3, -1);
    UCHECK(std::strcmp(k.name, "XF CURVE") == 0);
    k = knob_info(m, 5, -1);
    UCHECK(std::strcmp(k.name, "RENDER") == 0 && std::strcmp(k.text, "1 CORE") == 0);   // the view's own zero
    m.ev.set_render = 1;   // the default (core/settings.hpp): AUTO
    k = knob_info(m, 5, -1);
    UCHECK(std::strcmp(k.name, "RENDER") == 0 && std::strcmp(k.text, "AUTO") == 0);
    k = knob_info(m, 6, -1);
    UCHECK(std::strcmp(k.name, "AUDITION") == 0 && std::strcmp(k.text, "ON") == 0);   // SN14b: on by default
    k = knob_info(m, 7, -1);
    UCHECK(std::strcmp(k.name, "KEEP INSERT") == 0 && std::strcmp(k.text, "OFF") == 0);

    // A drag on a choice: Turn, two detents a value; on an empty Q-Link nothing.
    DragTarget d = knob_drag(m, 0);
    UCHECK(d.kind == DragKind::Turn && d.qlink == 0 && d.detents == 2);
    UCHECK(knob_drag(m, 7).kind == DragKind::Turn);
    // A tap: the next value, round, with the row's own command.
    Command c;
    UCHECK(switch_tap(m, 1, c) && c.type == Cmd::Setting && c.a == settings::kBuffer && c.b == 0);
    UCHECK(switch_tap(m, 2, c) && c.type == Cmd::ClickOut);

    // NETWORK: readings; no drag, no tap.
    m.sv.settings_section = settings::kNetwork;
    m.ev.sys.seq = 1;
    m.ev.sys.net_state = kNetOnline;
    std::strcpy(m.ev.sys.net_addr, "10.0.0.7");
    k = knob_info(m, 0, -1);
    UCHECK(std::strcmp(k.name, "STATUS") == 0 && std::strcmp(k.text, "ONLINE") == 0);
    k = knob_info(m, 3, -1);
    UCHECK(std::strcmp(k.name, "ADDRESS") == 0 && std::strcmp(k.text, "10.0.0.7") == 0);
    UCHECK(knob_drag(m, 0).kind == DragKind::None);
    UCHECK(!switch_tap(m, 0, c));
    // SYSTEM: actions do not turn either.
    m.sv.settings_section = settings::kSystem;
    UCHECK(knob_drag(m, 1).kind == DragKind::None && !switch_tap(m, 1, c));

    // An engine from before SETTINGS: empty cells.
    m.ev.version = 35;
    m.sv.settings_section = settings::kAudio;
    UCHECK(knob_info(m, 0, -1).name[0] == 0 && knob_drag(m, 0).kind == DragKind::None);
    return uitest_result("test_ui_settings");
}
