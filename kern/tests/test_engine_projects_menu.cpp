// MENU on the panel (08 §4): the project list on the jog (push = load, a confirm press when the
// open project has unsaved edits), SAVE / SHIFT + SAVE / LOAD, the greyed pages, NEW and the
// recovery pad, and what the pads, OLEDs and SurfaceView show of it.
#include <cstdio>
#include <cstring>
#include <vector>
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
        v->track_count = 8;
        v->queued_pattern = 255;
        v->proj_count = 3;
        v->proj_total = 3;
        v->proj_gen = 7;
        v->proj_current = 0;
        const char* names[3] = {"GIG", "SKETCH", "PROJECT 01"};
        for (int i = 0; i < 3; i++) {
            std::snprintf(v->proj[i].name, kProjectNameLen, "%s", names[i]);
            v->proj[i].bpm = 120.f + float(i);
            v->proj[i].track_count = 8;
            v->proj[i].used_mask = 1;
            v->proj[i].colour[0] = uint8_t(3 + i);
        }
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
    void tap(Control c) { ev(c, EventKind::Press, 127); ev(c, EventKind::Release); }
    void jog(int d) { ev(Control::Jog, EventKind::Turn, d); }
    void render() { map.render(out, sv, t); }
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
};

Control pad(int n) { return Control(uint16_t(Control::Pad0) + n); }

void test_browse_and_load() {
    Rig r;
    r.tap(Control::Menu);
    CHECK(r.map.mode() == Mode::Menu);
    r.render();
    CHECK(r.sv.proj_cursor == 0 && r.sv.menu_page == 0);   // starts on the open project
    r.jog(1);
    r.jog(5);   // clamped to the last row
    r.render();
    CHECK(r.sv.proj_cursor == 2);
    r.jog(-1);
    r.render();
    CHECK(r.sv.proj_cursor == 1);
    // Every OLED row of the list is drawn, the cursor's inverted (mostly lit).
    CHECK(r.oled_lit(0) && r.oled_lit(1) && r.oled_lit(2) && !r.oled_lit(3));
    // The project pads carry the projects' colours; the cursor is brightest.
    const Rgb a = r.out.pads[8 + 1], b = r.out.pads[8 + 2];
    CHECK((a.r + a.g + a.b) > (b.r + b.g + b.b));
    // Saved: one push loads, quoting the list generation, and the pads go back to playing.
    r.tap(Control::JogPush);
    const Command* c = r.last(Cmd::ProjectLoad);
    CHECK(c && c->a == 1 && c->b == 7);
    CHECK(r.map.mode() == Mode::StepSeq);
}

void test_confirm_when_dirty() {
    Rig r;
    r.v->project_dirty = 1;
    r.sync();
    r.tap(Control::Load);   // LOAD opens the list
    CHECK(r.map.mode() == Mode::Menu);
    r.jog(1);
    r.tap(Control::JogPush);
    CHECK(r.last(Cmd::ProjectLoad) == nullptr);
    r.render();
    CHECK(r.sv.proj_armed == 1);
    r.tap(Control::JogPush);   // the confirm press
    CHECK(r.last(Cmd::ProjectLoad) && r.last(Cmd::ProjectLoad)->a == 1);
    // An armed load lapses after 3 s, and when the cursor moves.
    r.tap(Control::Menu);
    r.jog(1);
    r.tap(Control::JogPush);
    r.t += 3500 * kMs;
    r.cmds.clear();
    r.tap(Control::JogPush);
    CHECK(r.last(Cmd::ProjectLoad) == nullptr);   // re-armed, not loaded
    r.jog(-1);
    r.render();
    CHECK(r.sv.proj_armed == 0);
    // A pad press points at a project; the same pad again is the push.
    r.tap(pad(8 + 2));
    r.render();
    CHECK(r.sv.proj_cursor == 2);
    r.tap(pad(8 + 2));
    r.tap(pad(8 + 2));
    CHECK(r.last(Cmd::ProjectLoad) && r.last(Cmd::ProjectLoad)->a == 2);
}

void test_earlier_saves() {
    { Rig t; t.tap(Control::Menu);
    ControlEvent touch = history_event(1, 6);
    t.map.on_event(touch, t.t);
    CHECK(!t.last(Cmd::ProjectEarlier));
    touch.value = 7;
    t.map.on_event(touch, t.t);
    CHECK(t.last(Cmd::ProjectEarlier) && t.last(Cmd::ProjectEarlier)->a == 1);
    t.v->project_earlier.generation = 1;
    t.v->project_earlier.count = 2;
    std::strcpy(t.v->project_earlier.name, "SKETCH");
    t.v->proj_queued = 1; t.sync(); t.jog(1); t.tap(Control::JogPush); t.render();
    CHECK(t.sv.project_earlier_cursor == 1 && !t.last(Cmd::ProjectEarlierOpen));
    t.v->proj_queued = 0; t.sync(); t.tap(Control::JogPush);
    CHECK(!t.last(Cmd::ProjectLoad));
    CHECK(t.last(Cmd::ProjectEarlierOpen) && t.last(Cmd::ProjectEarlierOpen)->a == 1); }
    Rig r;
    r.v->project_dirty = 1;
    r.sync();
    r.tap(Control::Menu);
    r.ev(Control::Edit, EventKind::Press, 127);
    r.tap(pad(9));
    r.ev(Control::Edit, EventKind::Release);
    const Command* req = r.last(Cmd::ProjectEarlier);
    CHECK(req && req->a == 1 && req->b == 7);
    r.render();
    CHECK(!std::strcmp(r.sv.project_earlier_name, "SKETCH") && r.sv.project_earlier_base == 0);
    r.tap(Control::JogPush);
    CHECK(!r.last(Cmd::ProjectLoad) && !r.last(Cmd::ProjectEarlierOpen));
    r.v->project_earlier.generation = 1;
    r.v->project_earlier.count = 2;
    std::strcpy(r.v->project_earlier.name, "SKETCH");
    r.sync();
    r.jog(1);
    r.tap(Control::JogPush);
    r.render();
    CHECK(r.oled_lit(2) && r.sv.project_earlier_cursor == 1 && r.sv.project_earlier_confirm);
    CHECK(!r.last(Cmd::ProjectEarlierOpen));
    ++r.v->project_earlier.generation;
    r.sync();
    r.tap(Control::JogPush);    // a refresh invalidates the first push's confirmation
    CHECK(!r.last(Cmd::ProjectEarlierOpen));
    r.tap(Control::JogPush);
    const Command* load = r.last(Cmd::ProjectEarlierOpen);
    CHECK(load && load->a == 1 && load->b == 2);
    CHECK(r.map.mode() == Mode::StepSeq);
}

void test_save_buttons_and_pages() {
    Rig r;
    r.tap(Control::Save);
    CHECK(r.last(Cmd::ProjectSave) != nullptr);
    r.ev(Control::Shift, EventKind::Press, 127);
    r.tap(Control::Save);
    r.ev(Control::Shift, EventKind::Release);
    CHECK(r.last(Cmd::ProjectSaveAs) && r.last(Cmd::ProjectSaveAs)->a == 1);   // the next PROJECT nn
    CHECK(r.map.mode() == Mode::StepSeq);   // saving never changes the mode
    // SAVE is lit while there are unsaved edits.
    r.render();
    const Led before = r.out.leds[uint16_t(Control::Save)];
    r.v->project_dirty = 1;
    r.sync();
    r.render();
    CHECK(before == Led::Dim && r.out.leds[uint16_t(Control::Save)] == Led::On);

    // The greyed pages: settings, Akai MPC. The jog does nothing there.
    r.tap(Control::Menu);
    r.tap(pad(3));
    r.render();
    CHECK(r.sv.menu_page == 3);
    r.jog(1);
    r.tap(Control::JogPush);
    CHECK(r.last(Cmd::ProjectLoad) == nullptr);
    CHECK(r.oled_lit(0) && r.oled_lit(1));   // the note: needs the starter (ADR-0007)
    r.tap(pad(0));
    r.render();
    CHECK(r.sv.menu_page == 0);
    // NEW with unsaved edits asks first.
    r.tap(pad(7));
    CHECK(r.last(Cmd::ProjectNew) == nullptr);
    r.tap(pad(7));
    CHECK(r.last(Cmd::ProjectNew) != nullptr && r.last(Cmd::ProjectNew)->a == 0);   // empty
    // DEMO (pad 6) asks first too, then opens the demo as a new project.
    r.tap(pad(5));
    r.tap(pad(5));
    CHECK(r.last(Cmd::ProjectNew) != nullptr && r.last(Cmd::ProjectNew)->a == 1);
}

void test_stage_history_without_named_projects() {
    Rig r;
    r.v->version = kViewVersion;
    r.v->proj_count = r.v->proj_total = 0;
    r.v->proj_current = 255;
    r.v->project_stage.generation = 12;
    r.v->project_stage.count = 2;
    std::strcpy(r.v->project_stage.entry[0].name, "FIRST");
    std::strcpy(r.v->project_stage.entry[1].name, "SECOND");
    r.sync();
    r.tap(Control::Menu);
    r.ev(Control::Shift, EventKind::Press, 127);
    r.tap(Control::JogPush);
    r.ev(Control::Shift, EventKind::Release);
    CHECK(r.last(Cmd::ProjectStageList) && !r.last(Cmd::ProjectLoad));
    r.jog(1);
    r.render();
    CHECK(r.sv.project_stage_active && r.sv.project_earlier_cursor == 1 && r.oled_lit(2));
    r.ev(Control::Delete, EventKind::Press, 127);
    r.tap(Control::JogPush);
    CHECK(!r.last(Cmd::ProjectStageDiscard));
    r.render();
    CHECK(r.sv.project_stage_discard_armed);
    r.tap(Control::JogPush);
    r.ev(Control::Delete, EventKind::Release);
    CHECK(r.last(Cmd::ProjectStageDiscard) && r.last(Cmd::ProjectStageDiscard)->a == 1 &&
          r.last(Cmd::ProjectStageDiscard)->b == 12);

    r.v->project_stage.generation = 13;
    r.v->project_stage.count = 1;
    r.v->project_dirty = 1;
    r.sync();
    r.map.on_event(history_event(kHistoryStageOpen, 12), r.t);
    CHECK(!r.last(Cmd::ProjectStageOpen));
    r.map.on_event(history_event(kHistoryStageOpen, 13), r.t);
    CHECK(!r.last(Cmd::ProjectStageOpen));
    r.map.on_event(history_event(kHistoryStageOpen, 13), r.t);
    CHECK(r.last(Cmd::ProjectStageOpen) && r.last(Cmd::ProjectStageOpen)->a == 0 &&
          r.last(Cmd::ProjectStageOpen)->b == 13);
}

// WM12: with templates on the card NEW acts on release. A tap is NEW (empty) as before; held, row 2
// lights the templates and a press makes a new project from one; let go after a hold without one:
// nothing.
void test_templates() {
    Rig r;
    std::snprintf(r.v->tmpl_name[0], kProjectNameLen, "MELODIC");
    std::snprintf(r.v->tmpl_name[1], kProjectNameLen, "DUB");
    r.v->tmpl_count = 2;
    r.sync();
    r.tap(Control::Menu);
    r.tap(pad(7));                                   // a tap: an empty project, at once (saved)
    CHECK(r.last(Cmd::ProjectNew) && r.last(Cmd::ProjectNew)->a == 0);
    r.cmds.clear();
    r.ev(pad(7), EventKind::Press, 127);             // held
    r.render();
    const Rgb t0 = r.out.pads[8], t2 = r.out.pads[10], p1 = r.out.pads[9];
    CHECK((t0.r + t0.g + t0.b) > 0 && (p1.r + p1.g + p1.b) > 0 && (t2.r + t2.g + t2.b) == 0);
    CHECK(r.oled_lit(0) && r.oled_lit(1) && !r.oled_lit(2) && r.oled_lit(7));
    r.tap(pad(9));                                   // template 2
    const Command* c = r.last(Cmd::ProjectNew);
    CHECK(c && c->a == 2 && c->b == 1 && c->step == (r.v->proj_gen & 0xFF));
    r.tap(pad(10));                                  // no third template: nothing
    r.ev(pad(7), EventKind::Release);
    int n = 0;
    for (const Command& k : r.cmds) n += k.type == Cmd::ProjectNew;
    CHECK(n == 1);                                   // the release makes no empty project
    r.cmds.clear();
    r.ev(pad(7), EventKind::Press, 127);             // held a while, nothing chosen
    r.t += 600 * kMs;
    r.ev(pad(7), EventKind::Release);
    CHECK(r.last(Cmd::ProjectNew) == nullptr);
    r.render();
    CHECK((r.out.pads[8].r + r.out.pads[8].g + r.out.pads[8].b) > 0);   // the project list again
}

void test_recovery_pad() {
    Rig r;
    r.v->recovery = 1;
    r.sync();
    r.tap(Control::Menu);
    r.render();
    const Rgb p = r.out.pads[6];
    CHECK(p.r > p.b);   // amber
    r.tap(pad(6));
    CHECK(r.last(Cmd::ProjectRecover) == nullptr);   // recovery always asks
    r.tap(pad(6));
    CHECK(r.last(Cmd::ProjectRecover) && r.last(Cmd::ProjectRecover)->a == 1);
    // Outside MENU the MENU button blinks while an autosave is on offer.
    r.tap(Control::Menu);
    bool on = false, dim = false;
    for (int i = 0; i < 20; i++) {
        r.t += 100 * kMs;
        r.render();
        on = on || r.out.leds[uint16_t(Control::Menu)] == Led::On;
        dim = dim || r.out.leds[uint16_t(Control::Menu)] == Led::Dim;
    }
    CHECK(on && dim);
}

// D1: a push loads at the launch line (step 0), SHIFT + push now (step 1); while a project waits,
// pushing it again or the open one cancels without a confirm; its pad and MENU pulse.
void test_queued_load() {
    Rig r;
    r.tap(Control::Menu);
    r.jog(1);
    r.tap(Control::JogPush);
    CHECK(r.last(Cmd::ProjectLoad) && r.last(Cmd::ProjectLoad)->step == 0);
    r.tap(Control::Menu);
    r.jog(1);
    r.ev(Control::Shift, EventKind::Press, 127);
    r.tap(Control::JogPush);
    r.ev(Control::Shift, EventKind::Release);
    CHECK(r.last(Cmd::ProjectLoad) && r.last(Cmd::ProjectLoad)->step == 1);
    // SKETCH waits for its line.
    r.v->proj_queued = 2;
    std::snprintf(r.v->proj_queued_name, kProjectNameLen, "SKETCH");
    r.v->project_dirty = 1;   // no confirm for a cancel, even with unsaved edits
    r.sync();
    r.tap(Control::Menu);
    CHECK(r.map.mode() == Mode::Menu);
    int lo = 1000, hi = 0;
    bool menu_on = false, menu_dim = false;
    for (int k = 0; k < 40; k++) {   // over a beat: SKETCH's pad and MENU pulse
        r.render();
        const Rgb p = r.out.pads[8 + 1];
        const int sum = p.r + p.g + p.b;
        lo = sum < lo ? sum : lo;
        hi = sum > hi ? sum : hi;
        (r.out.leds[uint16_t(Control::Menu)] == Led::On ? menu_on : menu_dim) = true;
        r.t += 25 * kMs;
    }
    std::printf("queued pad %d..%d, MENU on %d dim %d\n", lo, hi, int(menu_on), int(menu_dim));
    CHECK(hi > 2 * lo && menu_on && menu_dim);
    r.cmds.clear();
    r.jog(1);
    r.tap(Control::JogPush);   // SKETCH again: cancel
    CHECK(r.last(Cmd::ProjectCancel) != nullptr && r.last(Cmd::ProjectLoad) == nullptr);
    CHECK(r.map.mode() == Mode::StepSeq);
    r.v->proj_queued = 2;
    r.sync();
    r.cmds.clear();
    r.tap(Control::Menu);
    r.tap(Control::JogPush);   // the open project (the cursor starts there): cancel too
    CHECK(r.last(Cmd::ProjectCancel) != nullptr);
    // UNDO's LED is lit while UNDO would bring a project back.
    r.v->proj_queued = 0;
    r.v->undo_depth = 0;
    r.v->proj_undo_back = 1;
    r.sync();
    r.render();
    CHECK(r.out.leds[uint16_t(Control::Undo)] != Led::Off);
    // D7: after an engine restart PLAY blinks until it is pressed.
    r.v->engine_restarted = 1;
    r.sync();
    bool on = false, off = false;
    for (int k = 0; k < 40; k++) {
        r.render();
        (r.out.leds[uint16_t(Control::Play)] == Led::On ? on : off) = true;
        r.t += 25 * kMs;
    }
    CHECK(on && off);
}

}  // namespace

int main() {
    test_queued_load();
    test_browse_and_load();
    test_confirm_when_dirty();
    test_earlier_saves();
    test_stage_history_without_named_projects();
    test_save_buttons_and_pages();
    test_recovery_pad();
    test_templates();
    std::printf("test_engine_projects_menu: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
