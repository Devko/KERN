// Touch robustness (code review 2026-12-12, docs/reviews/2026-12-12-code-review.md): no lift is
// lost when many events arrive in one frame (UI-1), a second down on a live pointer releases the
// old target (UI-2), a lift plus a new contact in one evdev report is Up then Down (UI-10), a stiff spring
// stays finite (UI-11), and the model never shows a torn engine view (UI-8). A leaving page takes
// no touch (UI-3), fingers 1 and 5 are two fingers (UI-4), a screen Q-Link touch is undone as it
// was made (UI-5), a context-menu item commits on the lift over it (UI-6).
#include "tests/ui_check.hpp"
#include <atomic>
#include <cstring>
#include <thread>
#include "ui/app/app.hpp"
#include "ui/app/theme.hpp"
#include "ui/app/touch.hpp"
#include "ui/data/demo.hpp"
#include "ui/data/link.hpp"
#include "ui/data/model.hpp"
#include "ui/kit/anim.hpp"
#include "ui/kit/touch_evdev.hpp"
#include "ui/kit/widget.hpp"

using namespace kern;
using namespace kern::ui;

namespace {
constexpr int SYN = 0, ABS = 3, REPORT = 0, SLOT = 0x2f, MTX = 0x35, MTY = 0x36, TID = 0x39;

int count(const TouchEvent* e, int n, TouchEvent::Kind k) {
    int c = 0;
    for (int i = 0; i < n; ++i) c += e[i].kind == k;
    return c;
}

// UI-1: two fingers dragging through a UI stall (20 reports each at 100 Hz), then lifting, into
// main.cpp's 32-entry buffer: the lifts were dropped and both controls stayed held.
void test_full_buffer_keeps_lifts() {
    TouchParser p;
    TouchEvent tmp[TouchParser::kMaxOut], out[32];
    int n = 0;
    auto feed = [&](int t, int c, int v) {
        const int k = p.feed(t, c, v, tmp);
        for (int j = 0; j < k; ++j) n = touch_append(out, n, 32, tmp[j]);
    };
    for (int s = 0; s < 2; ++s) { feed(ABS, SLOT, s); feed(ABS, TID, 10 + s); feed(ABS, MTX, 100); feed(ABS, MTY, 100); }
    feed(SYN, REPORT, 0);
    for (int r = 0; r < 20; ++r) {
        for (int s = 0; s < 2; ++s) { feed(ABS, SLOT, s); feed(ABS, MTX, 100 + r); }
        feed(SYN, REPORT, 0);
    }
    for (int s = 0; s < 2; ++s) { feed(ABS, SLOT, s); feed(ABS, TID, -1); }
    feed(SYN, REPORT, 0);
    UCHECK(count(out, n, TouchEvent::Down) == 2);
    UCHECK(count(out, n, TouchEvent::Up) == 2);
    UCHECK(n <= 32);
    // The last Move of each finger is its last position, before its Up.
    for (int i = 0; i < n; ++i)
        if (out[i].kind == TouchEvent::Move) UCHECK(out[i].x == 119);

    // Full of other events, a Down or an Up still gets in by pushing out the oldest Move.
    TouchEvent q[4] = {{TouchEvent::Move, 0, 1, 1}, {TouchEvent::Move, 1, 1, 1}, {TouchEvent::Move, 2, 1, 1},
                       {TouchEvent::Move, 3, 1, 1}};
    int m = touch_append(q, 4, 4, {TouchEvent::Up, 0, 5, 5});
    UCHECK(m == 4 && q[3].kind == TouchEvent::Up && q[0].slot == 1);
}

// UI-10a: lift and a new contact in the same report on one slot.
void test_lift_and_new_contact_in_one_report() {
    TouchParser p;
    TouchEvent out[TouchParser::kMaxOut];
    p.feed(ABS, SLOT, 0, out);
    p.feed(ABS, TID, 5, out);
    p.feed(ABS, MTX, 10, out);
    p.feed(ABS, MTY, 10, out);
    UCHECK(p.feed(SYN, REPORT, 0, out) == 1 && out[0].kind == TouchEvent::Down);
    p.feed(ABS, TID, -1, out);
    p.feed(ABS, TID, 6, out);
    p.feed(ABS, MTX, 700, out);
    const int n = p.feed(SYN, REPORT, 0, out);
    UCHECK(n == 2);
    UCHECK(n == 2 && out[0].kind == TouchEvent::Up && out[1].kind == TouchEvent::Down && out[1].x == 700);
    // The same id again is just a move.
    p.feed(ABS, TID, 6, out);
    p.feed(ABS, MTX, 710, out);
    UCHECK(p.feed(SYN, REPORT, 0, out) == 1 && out[0].kind == TouchEvent::Move);
}

struct Counter : Widget {
    int presses = 0, releases = 0;
    Counter() { rect = {0, 0, 100, 100}; }
    bool hittable() const override { return true; }
    bool press(Frame&, Pointer&) override { ++presses; return true; }
    void release(Frame&, Pointer&) override { ++releases; }
};

// UI-2: a second down for an id whose up never came overwrote the pointer without a release.
void test_second_down_releases_first() {
    Gfx g;
    static Model model;
    alignas(16) static unsigned char actions[256];   // never touched by Counter
    bool alive = false;
    Frame f{g, nullptr, model, *reinterpret_cast<Actions*>(actions), 0.0, 0.016f, &alive};
    Widget root;
    root.rect = {0, 0, 100, 100};
    Counter* c = root.add<Counter>();
    PointerRouter r;
    r.down(f, &root, 1, 10, 10);
    r.down(f, &root, 1, 20, 20);   // the up for the first was lost
    UCHECK(c->presses == 2 && c->releases == 1);
    r.up(f, 1, 20, 20);
    UCHECK(c->releases == 2);
    UCHECK(!r.any_down());
}
// UI-11: a stiff spring (theme omega 600+) or a negative dt went to NaN / overshot.
void test_spring_stays_finite() {
    const float omegas[] = {36.f, 400.f, 700.f, 2000.f};
    for (float om : omegas) {
        Spring s(0.f, om, 1.f);
        s.set(1.f);
        for (int i = 0; i < 60; ++i) s.step(1.f / 60.f);
        UCHECK(std::isfinite(s.value()));
        UNEAR(s.value(), 1.f, 0.01);
    }
    Spring b(0.f, 36.f, 1.f);
    b.set(1.f);
    b.step(-1.f);
    UCHECK(std::isfinite(b.value()) && std::fabs(b.value()) <= 1.f);
}
// UI-8 / MS-7: a seqlock read that collided with the writer 64 times left a half-copied view in
// the model. Each view the model shows must be one whole version: a or b as the link shows it
// alone (counts and indices clamped, UI-12).
void test_link_never_shows_a_torn_view() {
    Demo demo;
    demo.set_scripted(false);
    Link link;
    link.attach_local(demo.shm());
    Model m;
    static EngineView a, b, ra, rb;
    std::memset(&a, 0x11, sizeof a);
    std::memset(&b, 0x22, sizeof b);
    demo.shm()->engine.write(a);
    link.read(m, 0.5);
    ra = m.ev;
    demo.shm()->engine.write(b);
    link.read(m, 0.6);
    rb = m.ev;
    UCHECK(std::memcmp(&ra, &rb, sizeof ra) != 0);
    std::atomic<bool> stop{false};
    std::thread w([&] {
        for (int i = 0; !stop.load(std::memory_order_relaxed); ++i) demo.shm()->engine.write(i & 1 ? a : b);
    });
    int torn = 0;
    for (int i = 0; i < 20000; ++i) {
        link.read(m, 1.0 + i * 1e-4);
        torn += std::memcmp(&m.ev, &ra, sizeof ra) != 0 && std::memcmp(&m.ev, &rb, sizeof rb) != 0;
    }
    stop = true;
    w.join();
    UCHECK(torn == 0);
}
// UI-3: during a peek the leaving page, veiled, still won hit(): a STEP tap fired mute or solo on
// the hidden MIXER. A page's slot is inert unless it is the current page.
void test_inert_slot_takes_no_touch() {
    Gfx g;
    static Model model;
    alignas(16) static unsigned char actions[256];
    bool alive = false;
    Frame f{g, nullptr, model, *reinterpret_cast<Actions*>(actions), 0.0, 0.016f, &alive};
    Widget root;
    root.rect = {0, 0, 100, 100};
    Widget* in = root.add<Widget>();
    Widget* out = root.add<Widget>();   // added later: frontmost, as a higher page
    in->rect = out->rect = root.rect;
    Counter* a = in->add<Counter>();
    Counter* b = out->add<Counter>();
    out->inert = true;
    PointerRouter r;
    r.down(f, &root, 1, 10, 10);
    r.up(f, 1, 10, 10);
    UCHECK(a->presses == 1 && b->presses == 0);
    // An id outside the range per-finger state is sized for is not routed.
    r.down(f, &root, kPointerIds, 10, 10);
    UCHECK(a->presses == 1 && !r.any_down());
}

// The App on the demo's segment, nothing ticking it: what the screen sends stays in the rings. No
// NanoVG context, so no App::update (the header measures text): input only.
struct Rig {
    Demo demo;
    Link link;
    Gfx g;
    App* app = nullptr;
    double t = 1.0;
    Rig() {
        demo.set_scripted(false);
        demo.tick(t);
        link.attach_local(demo.shm());
        app = new App(g, link, true);
        link.read(app->model(), t);
        drain();
    }
    ~Rig() { delete app; }
    void drain() {
        Command c;
        ControlEvent e;
        while (demo.shm()->ui_to_engine.pop(c)) {}
        while (demo.shm()->ui_controls.pop(e)) {}
    }
    int commands(Cmd type) {
        int n = 0;
        Command c;
        while (demo.shm()->ui_to_engine.pop(c)) n += c.type == type;
        return n;
    }
    // Q-Link control events, in order: +1 + q for a Touch, -(1 + q) for an Untouch.
    int qlinks(int* out, int max) {
        int n = 0;
        ControlEvent e;
        while (demo.shm()->ui_controls.pop(e)) {
            for (int q = 0; q < 8; ++q)
                if (e.control == qlink(q) && n < max && (e.kind == EventKind::Touch || e.kind == EventKind::Untouch))
                    out[n++] = e.kind == EventKind::Touch ? 1 + q : -(1 + q);
        }
        return n;
    }
};

// UI-4: per-finger state by `id & 3`: fingers 1 and 5 shared a slot; the second press untouched
// the first finger's Q-Link and the first lift untouched the second's.
void test_fingers_1_and_5_are_two() {
    Rig r;
    bool alive = false;
    Frame f{r.g, nullptr, r.app->model(), r.app->actions(), r.t, 0.016f, &alive};
    ValueDrags vd;
    DragTarget a, b;
    a.kind = b.kind = DragKind::Param;
    a.index = 1, b.index = 2;
    a.qlink = 1, b.qlink = 2;
    Pointer p1, p5;
    p1.id = 1, p5.id = 5;
    vd.press(f, p1, a);
    vd.press(f, p5, b);
    UCHECK(vd.target(1) && vd.target(1)->qlink == 1);
    UCHECK(vd.target(5) && vd.target(5)->qlink == 2);
    vd.release(f, p1);
    UCHECK(vd.target(5) && vd.any());
    vd.release(f, p5);
    UCHECK(!vd.any());
    int q[8];
    const int n = r.qlinks(q, 8);
    UCHECK(n == 4);
    UCHECK(n == 4 && q[0] == 2 && q[1] == 3 && q[2] == -2 && q[3] == -3);
}

// UI-5: a screen Q-Link touch is undone the way it was made: whether the strip touched the Q-Link
// is decided at the press, not again at the lift (the screen's step hold may come or go between).
void test_strip_untouch_matches_touch() {
    Rig r;
    App& app = *r.app;
    app.model().sv.held_step = 255;
    app.model().sv.knob_page = 0;
    const float x = th::W / 16, y = th::H - 4;   // the first Q-Link cell, low in the strip
    int q[8];
    // Pressed under the screen's own step hold: no Touch; the hold ends; the lift sends no Untouch.
    app.set_screen_hold(0, 3);
    app.pointer_down(2, x, y);
    app.set_screen_hold(-1, -1);
    app.pointer_up(2, x, y);
    UCHECK(r.qlinks(q, 8) == 0);
    // Pressed without it: Touch; a hold starts; the lift still sends the Untouch.
    app.pointer_down(2, x, y);
    app.set_screen_hold(0, 3);
    app.pointer_up(2, x, y);
    app.set_screen_hold(-1, -1);
    const int n = r.qlinks(q, 8);
    UCHECK(n == 2 && q[0] > 0 && q[1] == -q[0]);
}

// UI-6: Clear track / Delete slot fired on the touch-down. An item commits on the lift over the
// row it went down on; a lift elsewhere cancels, and the menu closes either way.
void test_menu_commits_on_lift() {
    Rig r;
    App& app = *r.app;
    const MenuItem items[] = {
        {"Select", Command{Cmd::SelectTrack, 2, 0, 0, 0, 0, 0}},
        {"Clear track", Command{Cmd::ClearTrack, 2, 0, 0, 0, 0, 0}, true},
    };
    // The menu's rows: 64 px from 52 px under its top, which is 30 px above where it opened.
    const float mx = th::W / 2, my = th::H / 2, row1 = my - 30 + 52 + 64 + 32, row0 = row1 - 64;
    app.open_menu(mx, my, "T", items, 2);
    app.pointer_down(4, mx, row1);
    UCHECK(r.commands(Cmd::ClearTrack) == 0);
    app.pointer_up(4, mx, row0);   // slid off onto Select: nothing
    UCHECK(r.commands(Cmd::ClearTrack) == 0 && r.commands(Cmd::SelectTrack) == 0);
    app.pointer_down(4, mx, row1);   // the menu has closed: this one goes to the page
    app.pointer_up(4, mx, row1);
    r.drain();
    app.open_menu(mx, my, "T", items, 2);
    app.pointer_down(4, mx, row1);
    app.pointer_down(6, mx, row0);   // a second finger on the open menu does nothing
    app.pointer_up(6, mx, row0);
    UCHECK(r.commands(Cmd::ClearTrack) == 0 && r.commands(Cmd::SelectTrack) == 0);
    app.pointer_up(4, mx, row1 + 10);
    UCHECK(r.commands(Cmd::ClearTrack) == 1);
}
}  // namespace

int main() {
    test_full_buffer_keeps_lifts();
    test_lift_and_new_contact_in_one_report();
    test_second_down_releases_first();
    test_spring_stays_finite();
    test_link_never_shows_a_torn_view();
    test_inert_slot_takes_no_touch();
    test_fingers_1_and_5_are_two();
    test_strip_untouch_matches_touch();
    test_menu_commits_on_lift();
    return uitest_result("test_ui_touch_robust");
}
