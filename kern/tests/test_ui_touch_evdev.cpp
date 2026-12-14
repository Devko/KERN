// Force touchscreen: raw evdev -> panel -> logical mapping (ranges, rotation 270, swap/flips) and
// the event parser (type-B slots, single-touch fallback, SYN_DROPPED).
#include "tests/ui_check.hpp"
#include "ui/kit/touch_evdev.hpp"

using namespace kern::ui;

namespace {
// linux/input-event-codes.h
constexpr int SYN = 0, KEY = 1, ABS = 3, REPORT = 0, DROPPED = 3, BTN_TOUCH = 0x14a;
constexpr int ABS_X = 0, ABS_Y = 1, SLOT = 0x2f, MTX = 0x35, MTY = 0x36, TID = 0x39;

struct Feed {
    TouchParser p;
    TouchEvent out[64];
    int n = 0;
    void ev(int t, int c, int v) { n += p.feed(t, c, v, out + n); }
    void sync() { ev(SYN, REPORT, 0); }
    void reset() { n = 0; }
};

bool is(const TouchEvent& e, TouchEvent::Kind k, int slot, int x, int y) {
    return e.kind == k && e.slot == slot && e.x == x && e.y == y;
}

void maps(const TouchAxes& a, int rx, int ry, float lx, float ly) {
    float x, y;
    touch_raw_to_logical(a, rx, ry, 800, 1280, 270, x, y);
    UNEAR(x, lx, 0.5);
    UNEAR(y, ly, 0.5);
}
}  // namespace

int main() {
    // ---- mapping: ranges to panel pixels
    TouchAxes a;
    a.x_min = 0; a.x_max = 4095; a.y_min = 0; a.y_max = 4095;
    float px, py;
    touch_raw_to_panel(a, 0, 0, 800, 1280, px, py);
    UNEAR(px, 0, 1e-3); UNEAR(py, 0, 1e-3);
    touch_raw_to_panel(a, 4095, 4095, 800, 1280, px, py);
    UNEAR(px, 800, 1e-3); UNEAR(py, 1280, 1e-3);
    touch_raw_to_panel(a, 4095 / 2, 4095 / 4, 800, 1280, px, py);
    UNEAR(px, 400, 0.2); UNEAR(py, 320, 0.4);
    // Non-zero minimum and out-of-range values clamp.
    TouchAxes b = a;
    b.x_min = 100; b.x_max = 900; b.y_min = -50; b.y_max = 1230;
    touch_raw_to_panel(b, 500, 590, 800, 1280, px, py);
    UNEAR(px, 400, 1e-3); UNEAR(py, 640, 1e-3);
    touch_raw_to_panel(b, 0, 5000, 800, 1280, px, py);
    UNEAR(px, 0, 1e-3); UNEAR(py, 1280, 1e-3);
    // Degenerate range: no division by zero.
    TouchAxes z;
    touch_raw_to_panel(z, 7, 7, 800, 1280, px, py);
    UNEAR(px, 0, 1e-3);

    // ---- raw -> logical on the Force (panel 800x1280, rotate 270: logical top-left at the panel's
    // bottom-left, logical top-right at the panel's top-left; see test_ui_xform).
    TouchAxes p;   // a panel-native digitizer 0..799 x 0..1279
    p.x_max = 799; p.y_max = 1279;
    // Note the ranges are inclusive (0..799 -> 0..800 px), so corners map exactly.
    maps(p, 0, 1279, 0, 0);          // panel bottom-left -> logical top-left
    maps(p, 0, 0, 1280, 0);          // panel top-left -> logical top-right
    maps(p, 799, 0, 1280, 800);      // panel top-right -> logical bottom-right
    maps(p, 799, 1279, 0, 800);      // panel bottom-right -> logical bottom-left
    maps(p, 399, 639, 640.5f, 399.5f);   // centre
    // Flips: flip_y mirrors logical x, flip_x mirrors logical y (under rotation 270).
    TouchAxes f = p;
    f.flip_y = true;
    maps(f, 0, 1279, 1280, 0);
    f = p; f.flip_x = true;
    maps(f, 0, 1279, 0, 800);
    // Swap: a digitizer reporting landscape-wise (raw x along panel y).
    TouchAxes s;
    s.x_max = 1279; s.y_max = 799; s.swap_xy = true;
    maps(s, 1279, 0, 0, 0);          // raw (1279,0) -> panel (0,1280) -> logical top-left
    maps(s, 0, 799, 1280, 800);
    // Swap + flip_y: raw x == logical x, raw y == logical y (a digitizer already in logical space).
    s.flip_y = true;
    maps(s, 0, 0, 0, 0);
    maps(s, 1279, 799, 1280, 800);
    maps(s, 640, 200, 640.5f, 200.25f);

    // ---- parser: type-B multitouch
    Feed t;
    t.ev(ABS, TID, 17); t.ev(ABS, MTX, 100); t.ev(ABS, MTY, 200);
    t.ev(KEY, BTN_TOUCH, 1); t.ev(ABS, ABS_X, 100); t.ev(ABS, ABS_Y, 200);   // emulation: ignored
    UCHECK(t.n == 0);   // nothing before SYN_REPORT
    t.sync();
    UCHECK(t.n == 1 && is(t.out[0], TouchEvent::Down, 0, 100, 200));
    t.reset();
    // Second finger in slot 1 while the first moves.
    t.ev(ABS, MTX, 110);
    t.ev(ABS, SLOT, 1); t.ev(ABS, TID, 18); t.ev(ABS, MTX, 500); t.ev(ABS, MTY, 600);
    t.sync();
    UCHECK(t.n == 2 && is(t.out[0], TouchEvent::Move, 0, 110, 200) && is(t.out[1], TouchEvent::Down, 1, 500, 600));
    t.reset();
    // A frame with no change for slot 0 and a y-only move on slot 1.
    t.ev(ABS, MTY, 610);
    t.sync();
    UCHECK(t.n == 1 && is(t.out[0], TouchEvent::Move, 1, 500, 610));
    t.reset();
    // Slot 0 lifts (tracking id -1), slot 1 keeps.
    t.ev(ABS, SLOT, 0); t.ev(ABS, TID, -1);
    t.sync();
    UCHECK(t.n == 1 && is(t.out[0], TouchEvent::Up, 0, 110, 200));
    t.reset();
    // Empty report: nothing.
    t.sync();
    UCHECK(t.n == 0);
    // Slot 1 lifts; a slot beyond the parser's range is ignored.
    t.ev(ABS, SLOT, 1); t.ev(ABS, TID, -1);
    t.ev(ABS, SLOT, 40); t.ev(ABS, TID, 99); t.ev(ABS, MTX, 1);
    t.sync();
    UCHECK(t.n == 1 && is(t.out[0], TouchEvent::Up, 1, 500, 610));
    t.reset();

    // ---- SYN_DROPPED: a held contact is lifted, the dropped frame is discarded.
    Feed d;
    d.ev(ABS, TID, 1); d.ev(ABS, MTX, 10); d.ev(ABS, MTY, 20); d.sync();
    d.reset();
    d.ev(ABS, MTX, 30); d.ev(SYN, DROPPED, 0); d.ev(ABS, MTX, 40); d.sync();
    UCHECK(d.n == 1 && is(d.out[0], TouchEvent::Up, 0, 30, 20));   // last position before the drop
    d.reset();
    d.ev(ABS, TID, 2); d.ev(ABS, MTX, 50); d.sync();
    UCHECK(d.n == 1 && is(d.out[0], TouchEvent::Down, 0, 50, 20));

    // ---- single-touch device (no ABS_MT_*)
    Feed st;
    st.ev(KEY, BTN_TOUCH, 1); st.ev(ABS, ABS_X, 300); st.ev(ABS, ABS_Y, 400); st.sync();
    UCHECK(st.n == 1 && is(st.out[0], TouchEvent::Down, 0, 300, 400));
    st.reset();
    st.ev(ABS, ABS_X, 310); st.sync();
    UCHECK(st.n == 1 && is(st.out[0], TouchEvent::Move, 0, 310, 400));
    st.reset();
    st.ev(KEY, BTN_TOUCH, 0); st.sync();
    UCHECK(st.n == 1 && is(st.out[0], TouchEvent::Up, 0, 310, 400));

    // ---- starting slot from EVIOCGABS(ABS_MT_SLOT)
    Feed ss;
    ss.p.set_slot(3);
    ss.ev(ABS, TID, 5); ss.ev(ABS, MTX, 1); ss.ev(ABS, MTY, 2); ss.sync();
    UCHECK(ss.n == 1 && is(ss.out[0], TouchEvent::Down, 3, 1, 2));

    return uitest_result("test_ui_touch_evdev");
}
