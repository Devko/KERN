// The set list on the panel (LV23, menu.cpp): SHIFT + MENU is NEXT in every mode; MENU's pad 5 opens
// the SET LIST page, whose pads are the entries (the open one, the next one read ahead, the waiting
// one on the beat, missing ones dim red); press = point, again = go at the line (SHIFT: now); the
// jog points, SHIFT + jog moves the entry, push goes; DELETE + an entry removes it; on the PROJECT
// page COPY + a project appends it. The OLEDs list the entries around the cursor.
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <vector>
#include "personalities/step/step_map.hpp"
#include "core/setlist.hpp"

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
        std::snprintf(v->project_name, kProjectNameLen, "GIG");
        // The set: GIG (open), SKETCH (next, read ahead), GONE (missing), PROJECT 01.
        const char* set[4] = {"GIG", "SKETCH", "GONE", "PROJECT 01"};
        v->setlist_count = 4;
        for (int i = 0; i < 4; i++) std::snprintf(v->setlist_name[i], kProjectNameLen, "%s", set[i]);
        v->setlist_missing = 1u << 2;
        v->setlist_pos = v->setlist_at = 0;
        v->setlist_next = 1;
        v->setlist_preload = 2;
        v->setlist_preload_entry = 1;
        v->setlist_gen = 3;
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
    void render() { map.render(out, sv, t); }
    int count(Cmd type) const {
        int n = 0;
        for (const auto& c : cmds) n += c.type == type;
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
};

Control pad(int n) { return Control(uint16_t(Control::Pad0) + n); }
constexpr int kRow2 = 8;   // the first list pad (menu.cpp kProjPad0)

void test_shift_menu_is_next() {
    for (Control mode : {Control::StepSeq, Control::Clip, Control::Mixer, Control::Menu}) {
        Rig r;
        r.tap(mode);
        const Mode before = r.map.mode();
        r.cmds.clear();
        r.press(Control::Shift);
        r.tap(Control::Menu);
        r.release(Control::Shift);
        CHECK(r.count(Cmd::SetListNext) == 1 && r.cmds.size() == 1);
        const Command* c = r.last(Cmd::SetListNext);
        CHECK(c != nullptr && c->step == 0);   // at the line; again cancels (the engine decides)
        CHECK(r.map.mode() == before);         // the pads stay where they are
    }
    Rig r;   // MENU alone still opens the menu
    r.tap(Control::Menu);
    CHECK(r.map.mode() == Mode::Menu && r.count(Cmd::SetListNext) == 0);
}

void test_page() {
    Rig r;
    r.tap(Control::Menu);
    r.tap(pad(4));   // pad 5: SET LIST
    r.render();
    CHECK(r.sv.menu_page == 4 && r.sv.setlist_cursor == 0);   // on the open project's entry
    CHECK(r.count(Cmd::ProjectRescan) == 2 && r.cmds.size() == 2);   // MENU opening and SET LIST read the card again, nothing else
    // Pads: the open entry white-blended and bright, the missing one dim red, empty rows faint.
    const Rgb open = r.out.pads[kRow2 + 0], gone = r.out.pads[kRow2 + 2];
    CHECK(gone.r > 2 * gone.g && gone.r > 2 * gone.b && r.sum(kRow2 + 2) < r.sum(kRow2 + 3));
    CHECK(open.r > 0 && open.g > 0 && open.b > 0);
    CHECK(r.sum(kRow2 + 5) < r.sum(kRow2 + 3));
    // The next entry, read ahead: steady over time, brighter than an ordinary entry.
    r.jog(1);   // the cursor away from the first rows (one entry a detent event)
    r.jog(1);
    r.jog(1);
    r.render();
    const int next0 = r.sum(kRow2 + 1);
    r.t += 450 * kMs;
    r.render();
    CHECK(r.sum(kRow2 + 1) == next0);
    // Being read: it blinks slowly.
    r.v->setlist_preload = 1;
    r.sync();
    int lo = 100000, hi = 0;
    for (int k = 0; k < 8; k++) {
        r.render();
        lo = std::min(lo, r.sum(kRow2 + 1));
        hi = std::max(hi, r.sum(kRow2 + 1));
        r.t += 200 * kMs;
    }
    CHECK(hi > lo);
    // OLEDs: one entry a display, the rest dark.
    for (int k = 0; k < 8; k++) CHECK(r.oled_lit(k) == (k < 4));

    // Press = point, again = go at the line; the pads go back to playing.
    r.cmds.clear();
    r.tap(pad(kRow2 + 1));
    r.render();
    CHECK(r.cmds.empty() && r.sv.setlist_cursor == 1 && r.map.mode() == Mode::Menu);
    r.tap(pad(kRow2 + 1));
    const Command* go = r.last(Cmd::SetListGo);
    CHECK(go != nullptr && go->a == 1 && go->step == 0);
    CHECK(r.map.mode() == Mode::StepSeq);
    // SHIFT + the pad again: now.
    r.tap(Control::Menu);
    r.tap(pad(4));
    r.tap(pad(kRow2 + 3));
    r.cmds.clear();
    r.press(Control::Shift);
    r.tap(pad(kRow2 + 3));
    r.release(Control::Shift);
    go = r.last(Cmd::SetListGo);
    CHECK(go != nullptr && go->a == 3 && go->step == 1);
    // The open entry again: back to playing, nothing sent.
    r.tap(Control::Menu);
    r.tap(pad(4));
    r.cmds.clear();
    r.tap(pad(kRow2 + 0));
    CHECK(r.cmds.empty() && r.map.mode() == Mode::StepSeq);
}

void test_waiting_pulses() {
    Rig r;
    r.v->proj_queued = 2;
    r.v->proj_queued_setlist = 1;
    r.v->proj_queued_bar = 8;
    std::snprintf(r.v->proj_queued_name, kProjectNameLen, "SKETCH");
    r.sync();   // (stopped, the pulse runs on the clock; playing, on the view's sixteenths)
    r.tap(Control::Menu);
    r.tap(pad(4));
    int lo = 100000, hi = 0;
    for (int k = 0; k < 40; k++) {   // over a beat
        r.render();
        lo = std::min(lo, r.sum(kRow2 + 1));
        hi = std::max(hi, r.sum(kRow2 + 1));
        r.t += 25 * kMs;
    }
    CHECK(hi > 2 * lo);
    // The waiting entry again: SetListGo of it (the engine cancels).
    r.cmds.clear();
    r.tap(pad(kRow2 + 1));
    r.tap(pad(kRow2 + 1));
    const Command* go = r.last(Cmd::SetListGo);
    CHECK(go != nullptr && go->a == 1);
}

void test_jog() {
    Rig r;
    r.tap(Control::Menu);
    r.tap(pad(4));
    r.jog(1);
    r.jog(1);
    r.render();
    CHECK(r.sv.setlist_cursor == 2 && r.cmds.size() == size_t(r.count(Cmd::ProjectRescan)));
    r.jog(5);   // clamped
    r.render();
    CHECK(r.sv.setlist_cursor == 3);
    // SHIFT + jog: the pointed entry moves, the cursor with it.
    r.press(Control::Shift);
    r.jog(-1);
    r.release(Control::Shift);
    r.render();
    const Command* mv = r.last(Cmd::SetListMove);
    CHECK(mv != nullptr && mv->a == 3 && mv->b == 2 && r.sv.setlist_cursor == 2);
    // Push: go to the cursor's entry.
    r.cmds.clear();
    r.tap(Control::JogPush);
    const Command* go = r.last(Cmd::SetListGo);
    CHECK(go != nullptr && go->a == 2 && go->step == 0);
}

void test_edit() {
    Rig r;
    // PROJECT page: COPY + a project pad appends it; nothing loads, the cursor stays.
    r.tap(Control::Menu);
    r.press(Control::Copy);
    r.tap(pad(kRow2 + 1));
    r.release(Control::Copy);
    r.render();
    const Command* add = r.last(Cmd::SetListAppend);
    CHECK(add != nullptr && add->a == 1 && add->b == 7);
    CHECK(r.count(Cmd::ProjectLoad) == 0 && r.sv.proj_cursor == 0 && r.map.mode() == Mode::Menu);
    // DELETE + a project pad on the PROJECT page does not touch the set.
    r.press(Control::Delete);
    r.tap(pad(kRow2 + 1));
    r.release(Control::Delete);
    CHECK(r.count(Cmd::SetListRemove) == 0 && r.count(Cmd::ProjectLoad) == 0);
    // SET LIST page: DELETE + an entry removes it (one press); COPY there does nothing.
    r.tap(pad(4));
    r.cmds.clear();
    r.press(Control::Delete);
    r.tap(pad(kRow2 + 2));
    r.release(Control::Delete);
    const Command* rm = r.last(Cmd::SetListRemove);
    CHECK(rm != nullptr && rm->a == 2 && r.count(Cmd::SetListGo) == 0);
    r.cmds.clear();
    r.press(Control::Copy);
    r.tap(pad(kRow2 + 1));
    r.release(Control::Copy);
    CHECK(r.cmds.empty());
}

void test_edit_ending() {
    Rig r;
    r.tap(Control::Menu);
    r.tap(pad(4));
    r.jog(1);
    r.ev(Control::Qlink1, EventKind::Turn, 2);
    const Command* end = r.last(Cmd::SetListEnd);
    CHECK(end && end->a == 1 && end->b == 3 && end->param == kSetEndFade && end->step == 1);
    CHECK(r.last(Cmd::SetListGo) == nullptr);
    r.v->setlist_end[1] = kSetEndFade;
    r.v->setlist_end_bars[1] = 4;
    ++r.v->setlist_gen;
    r.sync();
    r.ev(Control::Qlink1, EventKind::Turn, -1);
    end = r.last(Cmd::SetListEnd);
    CHECK(end && end->a == 1 && end->b == 4 && end->param == kSetEndFade && end->step == 2);
    r.render();
    CHECK(r.oled_lit(1));
}

void test_empty() {
    Rig r;
    r.v->setlist_count = 0;
    r.v->setlist_pos = r.v->setlist_at = r.v->setlist_next = 255;
    r.v->setlist_preload = 0;
    r.sync();
    r.tap(Control::Menu);
    r.tap(pad(4));
    r.render();
    CHECK(r.sv.menu_page == 4 && r.oled_lit(0) && r.oled_lit(1) && !r.oled_lit(4));
    r.cmds.clear();
    r.tap(pad(kRow2));
    r.tap(Control::JogPush);
    r.jog(1);
    CHECK(r.cmds.empty());
}

}  // namespace

int main() {
    test_shift_menu_is_next();
    test_page();
    test_waiting_pulses();
    test_jog();
    test_edit();
    test_edit_ending();
    test_empty();
    std::printf("test_surface_setlist: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
