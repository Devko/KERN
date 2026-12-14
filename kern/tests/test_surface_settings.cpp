// MENU's SETTINGS page on the panel (docs/concept/23-settings.md §4, settings_page.cpp): MENU pad 3
// opens it; row 2 pads 1-7 are the sections; Q-Link n is row n (a choice a value per two detents,
// clamped); the jog moves the cursor (SHIFT: the section); push on a choice is the next value
// (round), on an action arm + confirm; the map asks for the readings while the page is up; the
// OLEDs show one row each.
#include <cstdio>
#include <cstring>
#include <vector>
#include "core/settings.hpp"
#include "personalities/step/step_map.hpp"

static int g_fail = 0, g_checks = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        ++g_checks;                                                                      \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using namespace kern;
using kern::step::kMs;

namespace {

struct Rig {
    step::StepMap map;
    std::vector<Command> cmds;
    EngineView* v = new EngineView{};
    SurfaceOut out{};
    SurfaceView sv{};
    uint64_t t = 1000 * kMs;

    Rig() {
        map.set_sink({this, &Rig::push});
        v->version = kViewVersion;
        v->track_count = 8;
        v->queued_pattern = 255;
        v->bpm = 120.f;
        v->set_input = 1;
        v->run_input = 1;
        v->set_buffer = 0;
        v->run_buffer = 0;
        v->set_brightness = settings::kBrightnessDefault;
        sync();
    }
    ~Rig() { delete v; }
    static bool push(void* u, const Command& c) {
        static_cast<Rig*>(u)->cmds.push_back(c);
        return true;
    }
    void sync() { map.on_view(*v, t); }
    void ev(Control c, EventKind k, int val = 0) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(val);
        map.on_event(e, t);
        t += 30 * kMs;
    }
    void press(Control c) { ev(c, EventKind::Press, 127); }
    void release(Control c) { ev(c, EventKind::Release); }
    void tap(Control c) { press(c); release(c); }
    void jog(int d) { ev(Control::Jog, EventKind::Turn, d); }
    void turn(int q, int d) { ev(qlink(q), EventKind::Turn, d); }
    void render() { map.render(out, sv, t); }
    int count(Cmd type, int a = -1) const {
        int n = 0;
        for (const auto& c : cmds) n += c.type == type && (a < 0 || c.a == a);
        return n;
    }
    const Command* last(Cmd type) const {
        for (auto it = cmds.rbegin(); it != cmds.rend(); ++it)
            if (it->type == type) return &*it;
        return nullptr;
    }
    bool oled_lit(int k) const {
        for (int y = 0; y < kOledH; y++)
            for (int x = 0; x < kOledW / 8; x++)
                if (out.oled[k][y][x]) return true;
        return false;
    }
    int sum(int pad) const { return out.pads[pad].r + out.pads[pad].g + out.pads[pad].b; }
    void open() {
        tap(Control::Menu);
        tap(pad(0, 2));   // MENU pad 3: SETTINGS
        render();
    }
};

void test_open() {
    Rig r;
    r.open();
    CHECK(r.map.mode() == Mode::Menu && r.sv.menu_page == 2);
    CHECK(r.sv.knob_page == 12 && r.sv.settings_section == settings::kAudio && r.sv.settings_cursor == 0);
    CHECK(r.sv.settings_armed == 255);
    // The map asks for the readings while the page is up, about once a second.
    r.cmds.clear();
    r.sync();
    const int asked = r.count(Cmd::Setting, settings::kWantReadings);
    r.t += 1100 * kMs;
    r.sync();
    CHECK(r.count(Cmd::Setting, settings::kWantReadings) == asked + 1);
    // The sections on row 2: the open one brighter than the others.
    for (int s = 1; s < settings::kSections; ++s) CHECK(r.sum(8) > r.sum(8 + s) && r.sum(8 + s) > 0);
    CHECK(r.sum(8 + settings::kSections) == 0);
    // AUDIO's three rows on the OLEDs, the rest dark.
    for (int k = 0; k < 8; ++k) CHECK(r.oled_lit(k) == (k < settings::rows_in(settings::kAudio)));
    // Leaving MENU: the Q-Links are the track's again.
    r.tap(Control::StepSeq);
    r.render();
    CHECK(r.sv.knob_page != 12);
}

void test_qlinks() {
    Rig r;
    r.open();
    r.cmds.clear();
    // Q1 INPUT: a value per two detents, clamped at the ends.
    r.turn(0, -1);
    CHECK(r.count(Cmd::Setting) == 0);
    r.turn(0, -1);
    const Command* c = r.last(Cmd::Setting);
    CHECK(c && c->a == settings::kInput && c->b == 0);
    r.cmds.clear();
    r.turn(0, -4);   // already OFF (held until the view catches up): nothing more
    CHECK(r.count(Cmd::Setting) == 0);
    // Q3 CLICK OUT keeps its own command.
    r.turn(2, 2);
    c = r.last(Cmd::ClickOut);
    CHECK(c && c->a == 1);
    r.render();
    CHECK(r.sv.settings_cursor == 2);   // the turned row is the cursor
    // Q4 XF CURVE and Q5 CUE OUT (LV38, AU9) go through Cmd::Setting; Q6 is RENDER (AU6), Q7 AUDITION (SN14b), Q8 KEEP INSERTS (FX7b).
    r.cmds.clear();
    r.turn(3, 2);
    c = r.last(Cmd::Setting);
    CHECK(c && c->a == settings::kXfCurve && c->b == 1);
    r.cmds.clear();
    r.turn(5, 4);   // Q6 RENDER (AU6): two detents a value
    c = r.last(Cmd::Setting);
    CHECK(c && c->a == settings::kRender);
    r.cmds.clear();
    r.turn(6, 4);   // Q7 AUDITION (SN14b)
    c = r.last(Cmd::Setting);
    CHECK(c && c->a == settings::kAudition);
    r.cmds.clear();
    r.turn(7, 4);   // Q8 KEEP INSERTS (FX7b)
    c = r.last(Cmd::Setting);
    CHECK(c && c->a == settings::kKeepIns);
    // DELETE or COPY held: the page's controls do nothing (R3), a section pad neither.
    for (Control m : {Control::Delete, Control::Copy}) {
        r.press(m);
        r.cmds.clear();
        r.turn(0, 4);
        r.tap(Control::JogPush);
        r.tap(pad(1, settings::kSystem));
        r.release(m);
        CHECK(r.count(Cmd::Setting) == 0 && r.count(Cmd::SetListRemove) == 0 && r.count(Cmd::SetListAppend) == 0);
    }
}

void test_sections_and_push() {
    Rig r;
    r.open();
    // SCREEN by its pad; BRIGHTNESS by the push goes round.
    r.tap(pad(1, settings::kScreen));
    r.render();
    CHECK(r.sv.settings_section == settings::kScreen && r.sv.settings_cursor == 0);
    r.v->set_brightness = 9;
    r.sync();
    r.cmds.clear();
    r.tap(Control::JogPush);
    const Command* c = r.last(Cmd::Setting);
    CHECK(c && c->a == settings::kBrightness && c->b == 0);
    // The jog moves the cursor within the section; SHIFT + jog the section.
    r.jog(1);
    r.jog(5);
    r.jog(5);
    r.jog(5);
    r.render();
    CHECK(r.sv.settings_cursor == settings::rows_in(settings::kScreen) - 1);   // clamped at the last row (SCREEN has four: UI35)
    r.press(Control::Shift);
    r.jog(1);
    r.release(Control::Shift);
    r.render();
    CHECK(r.sv.settings_section == settings::kNetwork && r.sv.settings_cursor == 0);
    // A reading: push and turn do nothing.
    r.cmds.clear();
    r.tap(Control::JogPush);
    r.turn(0, 4);
    for (const Command& k : r.cmds) CHECK(k.type == Cmd::Setting && k.a == settings::kWantReadings);
    // NETWORK pad amber while not online, the hue otherwise.
    r.v->sys.seq = 1;
    r.v->sys.net_state = kNetNone;
    r.sync();
    r.render();
    const Rgb off = r.out.pads[8 + settings::kNetwork];
    r.v->sys.net_state = kNetOnline;
    r.sync();
    r.render();
    const Rgb on = r.out.pads[8 + settings::kNetwork];
    CHECK(off.r != on.r || off.g != on.g || off.b != on.b);
}

void test_actions() {
    Rig r;
    r.open();
    r.tap(pad(1, settings::kSystem));
    r.jog(1);   // RESET
    r.render();
    CHECK(r.sv.settings_cursor == 1);
    r.cmds.clear();
    r.tap(Control::JogPush);   // arm
    r.render();
    CHECK(r.sv.settings_armed == 1 && r.count(Cmd::Setting, settings::kReset) == 0);
    CHECK(r.oled_lit(1));
    r.tap(Control::JogPush);   // confirm
    r.render();
    CHECK(r.count(Cmd::Setting, settings::kReset) == 1 && r.sv.settings_armed == 255);
    // Too late: the arm lapses, the next push arms again.
    r.tap(Control::JogPush);
    r.t += 4000 * kMs;
    r.tap(Control::JogPush);
    CHECK(r.count(Cmd::Setting, settings::kReset) == 1);
    // AKAI MPC without the starter (the host): nothing happens, the OLED says why.
    r.jog(-1);
    r.cmds.clear();
    r.tap(Control::JogPush);
    r.tap(Control::JogPush);
    for (const Command& k : r.cmds) CHECK(k.type == Cmd::Setting && k.a == settings::kWantReadings);
    r.render();
    CHECK(r.oled_lit(0));
}

// PADS (WM9): CURVE and MIN VEL are rig settings; rows 3-8 are PAD TEST's pads: a hit is logged
// (strike, what it plays at, first and highest pressure) and plays the selected track's note at
// the curved velocity; CLEAR is one push. Every played pad goes through the curve.
void test_pad_test() {
    Rig r;
    r.open();
    r.tap(pad(1, settings::kPads));
    r.render();
    CHECK(r.sv.settings_section == settings::kPads && r.sv.pad_hit_seq == 0);
    CHECK(r.sum(16) > 0);   // the test pads (row 3 on) are visible, dim
    r.v->set_pad_curve = 2;   // HARD+ (the view: index - LINEAR's)
    r.v->set_pad_floor = 0;
    r.sync();
    // Q1 CURVE by its Q-Link.
    r.cmds.clear();
    r.turn(0, -2);
    const Command* c = r.last(Cmd::Setting);
    CHECK(c && c->a == settings::kPadCurve && c->b == 3);
    // A hit on row 3: logged, heard at the curved velocity.
    const int want = settings::pad_curve(64, 4, 0);
    CHECK(want < 64);
    r.cmds.clear();
    r.ev(pad(2, 3), EventKind::Press, 64);
    c = r.last(Cmd::NoteOn);
    CHECK(c && c->track == 0 && c->b == want);
    r.ev(pad(2, 3), EventKind::Pressure, 50);
    r.ev(pad(2, 3), EventKind::Pressure, 90);
    r.ev(pad(2, 3), EventKind::Pressure, 70);
    r.ev(pad(2, 3), EventKind::Release);
    CHECK(r.count(Cmd::NoteOff) == 1);
    r.render();
    CHECK(r.sv.pad_hit_seq == 1);
    const PadHit& h = r.sv.pad_hits[0];
    CHECK(h.pad == 19 && h.vel == 64 && h.out == want && h.press_first == 50 && h.press_max == 90 && h.first_ms == 30);
    CHECK(r.oled_lit(2) && r.oled_lit(3) && r.oled_lit(6));   // LAST HIT, RANGE, CLEAR
    // A firm hit lights its pad amber; the row 2 section pads are untouched by the test.
    r.ev(pad(5, 7), EventKind::Press, 127);
    r.ev(pad(5, 7), EventKind::Release);
    r.render();
    CHECK(r.sv.pad_hit_seq == 2 && r.sv.pad_hits[1].vel == 127 && r.sv.pad_hits[1].press_first == 0);
    const Rgb amber = r.out.pads[47];
    CHECK(amber.r > amber.b);
    // Recording: logged, not played.
    r.v->recording = 1;
    r.sync();
    r.cmds.clear();
    r.ev(pad(3, 0), EventKind::Press, 30);
    r.ev(pad(3, 0), EventKind::Release);
    CHECK(r.count(Cmd::NoteOn) == 0 && r.count(Cmd::NoteOff) == 0);
    r.render();
    CHECK(r.sv.pad_hit_seq == 3);
    r.v->recording = 0;
    r.sync();
    // CLEAR (Q7): one push.
    for (int k = 0; k < 6; ++k) r.jog(1);   // the jog moves a row a detent
    r.tap(Control::JogPush);
    r.render();
    CHECK(r.sv.pad_hit_seq == 0 && r.sv.settings_armed == 255);
    // In another section the same pads do nothing.
    r.tap(pad(1, settings::kAudio));
    r.cmds.clear();
    r.ev(pad(3, 0), EventKind::Press, 30);
    r.ev(pad(3, 0), EventKind::Release);
    r.render();
    CHECK(r.sv.pad_hit_seq == 0 && r.count(Cmd::NoteOn) == 0);
    // Played pads go through the curve: NOTE's keys.
    r.tap(Control::Note);
    r.cmds.clear();
    r.ev(pad(7, 0), EventKind::Press, 64);
    c = r.last(Cmd::NoteOn);
    CHECK(c && c->b == want);
    r.ev(pad(7, 0), EventKind::Release);
    r.v->set_pad_curve = 0;   // LINEAR
    r.v->set_pad_floor = 3;   // MIN VEL 48
    r.sync();
    r.ev(pad(7, 0), EventKind::Press, 1);
    c = r.last(Cmd::NoteOn);
    CHECK(c && c->b == 48);
    r.ev(pad(7, 0), EventKind::Release);
}

// A finished update step moves the cursor on: CHECK -> DOWNLOAD -> INSTALL, only from the row that ran.
void test_update_cursor() {
    Rig r;
    r.open();
    r.tap(pad(1, settings::kCard));
    r.sync();
    r.render();
    for (int k = 0; k < 3; ++k) r.jog(1);   // BUILD, FREE, UPDATE, then CHECK
    r.render();
    const int check_q = settings::row(settings::kUpdCheck).q;
    CHECK(r.sv.settings_cursor == check_q);
    r.v->sys.upd_state = kUpdChecking;
    r.sync();
    r.render();
    CHECK(r.sv.settings_cursor == check_q);   // still asking
    r.v->sys.upd_state = kUpdAvailable;
    r.sync();
    r.render();
    CHECK(r.sv.settings_cursor == settings::row(settings::kUpdGet).q);   // DOWNLOAD
    r.v->sys.upd_state = kUpdStaged;
    r.sync();
    r.render();
    CHECK(r.sv.settings_cursor == settings::row(settings::kUpdInstall).q);   // INSTALL
    // A player who moved away is left where they are.
    Rig q;
    q.open();
    q.tap(pad(1, settings::kCard));
    q.sync();
    q.v->sys.upd_state = kUpdChecking;
    q.sync();
    q.jog(1);
    q.v->sys.upd_state = kUpdAvailable;
    q.sync();
    q.render();
    CHECK(q.sv.settings_cursor == 1);
}

}  // namespace

int main() {
    test_open();
    test_qlinks();
    test_sections_and_push();
    test_actions();
    test_pad_test();
    test_update_cursor();
    std::printf("test_surface_settings: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
