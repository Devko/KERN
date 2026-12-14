// KERN UI kit: the Force's touchscreen read straight from evdev (ADR-0004, 02 §2).
// The bundled SDL3 is built without libudev, so on KMSDRM SDL finds no input devices; kern-ui reads
// the panel itself. The parser (TouchParser) is pure and host-tested; EvdevTouch adds the device
// scan and the non-blocking reads (Linux only).
//
// Coordinates: raw ABS values -> the panel's native framebuffer pixels (portrait 800x1280 on the
// Force) -> kern-ui's existing rotation inverse (panel_transform) -> logical 1280x800. How the
// digitizer's axes sit relative to the framebuffer is A31: KERN_TOUCH_SWAP_XY, KERN_TOUCH_FLIP_X and
// KERN_TOUCH_FLIP_Y (=1) correct it; the defaults assume raw x/y run along framebuffer x/y.
#pragma once
#include <cstdint>
#include "ui/kit/xform.hpp"

namespace kern::ui {

struct TouchAxes {
    int x_min = 0, x_max = 0, y_min = 0, y_max = 0;   // EVIOCGABS ranges of the raw x / y axes
    bool swap_xy = false, flip_x = false, flip_y = false;
};

// Raw device coordinates -> panel pixels (panel_w x panel_h, the framebuffer's native orientation).
// Swap and flips apply after normalisation, in panel space: swap first, then flip panel x / y.
inline void touch_raw_to_panel(const TouchAxes& a, int rx, int ry, float panel_w, float panel_h,
                               float& px, float& py) {
    auto norm = [](int v, int lo, int hi) {
        if (hi <= lo) return 0.f;
        const float u = float(v - lo) / float(hi - lo);
        return u < 0.f ? 0.f : u > 1.f ? 1.f : u;
    };
    float u = norm(rx, a.x_min, a.x_max), v = norm(ry, a.y_min, a.y_max);
    if (a.swap_xy) { const float t = u; u = v; v = t; }
    if (a.flip_x) u = 1.f - u;
    if (a.flip_y) v = 1.f - v;
    px = u * panel_w;
    py = v * panel_h;
}

// Raw -> logical canvas through the frame transform's inverse (rotation 0/90/180/270).
inline void touch_raw_to_logical(const TouchAxes& a, int rx, int ry, int fb_w, int fb_h, int rotate,
                                 float& lx, float& ly) {
    float px, py;
    touch_raw_to_panel(a, rx, ry, float(fb_w), float(fb_h), px, py);
    panel_transform(fb_w, fb_h, rotate).inverse().apply(px, py, lx, ly);
}

struct TouchEvent {
    enum Kind : uint8_t { Down, Move, Up } kind;
    int slot;      // 0..TouchParser::kSlots-1; kern-ui uses 1 + slot as the pointer id
    int x, y;      // raw device coordinates
};

// evdev event stream -> per-contact down/move/up, emitted at SYN_REPORT. Handles type-B multitouch
// (ABS_MT_SLOT, ABS_MT_TRACKING_ID -1 = lift) and, for a device that never sends ABS_MT_*, single
// touch (BTN_TOUCH + ABS_X/ABS_Y as slot 0). SYN_DROPPED: events up to the next SYN_REPORT are
// discarded and every active contact is lifted, so no pointer stays stuck after an overrun.
class TouchParser {
public:
    static constexpr int kSlots = 9;     // pointer ids 1..9, as SDL fingers on the desktop
    static constexpr int kMaxOut = 2 * kSlots;

    // One evdev event (type, code, value as in struct input_event). Returns the number of
    // TouchEvents written to out (only at SYN_REPORT; out holds kMaxOut).
    int feed(int type, int code, int value, TouchEvent* out);
    void set_slot(int s) { cur_ = s; }   // the device's current ABS_MT_SLOT at open
    // After a SYN_DROPPED the ABS_MT_SLOT events may be gone: true once, so the reader re-reads
    // the device's current slot (EVIOCGABS) and calls set_slot.
    bool take_resync() { const bool r = resync_; resync_ = false; return r; }

private:
    struct Slot {
        int x = 0, y = 0;
        bool active = false;      // pending state (tracking id >= 0)
        bool reported = false;    // state the consumer has seen
        bool moved = false;
        bool lifted = false;      // a lift seen since the last report (a new contact may follow)
        int id = -1;              // tracking id
    };
    Slot s_[kSlots];
    int cur_ = 0;
    bool mt_ = false;        // device speaks ABS_MT_*: ignore the single-touch emulation
    bool dropped_ = false;
    bool resync_ = false;
    int report(TouchEvent* out);
};

// Adds e to out[0..n) (cap entries) and returns the new count. Down and Up are never dropped: a
// Move right after the same slot's Move replaces it, and when out is full the oldest Move makes
// room. Before this, a full buffer threw away the lifts and controls stayed held.
int touch_append(TouchEvent* out, int n, int cap, const TouchEvent& e);

#if defined(__linux__)
// The touchscreen device: found by scanning /dev/input (by-path *i2c-event first, then event*) for
// a node with BTN_TOUCH and ABS_MT_POSITION_X (or ABS_X). Never grabs: kern-ui only reads, and no
// other process on the Force reads the touch node while MPC is stopped. Other nodes (gpio-keys,
// held by an Akai daemon) are opened read-only for the capability query and closed at once.
class EvdevTouch {
public:
    ~EvdevTouch();
    // Scans and opens; env knobs: KERN_TOUCH_DEV (explicit node), KERN_TOUCH_SWAP_XY,
    // KERN_TOUCH_FLIP_X, KERN_TOUCH_FLIP_Y. Logs the device, its ranges and the knobs to stderr.
    bool open();
    bool is_open() const { return fd_ >= 0; }
    // Drains pending events without blocking; returns events written to out (cap entries).
    int poll(TouchEvent* out, int cap);
    const TouchAxes& axes() const { return axes_; }
    char name[128] = {};
    char path[256] = {};

private:
    int fd_ = -1;
    TouchAxes axes_;
    TouchParser parser_;
};
#endif

}  // namespace kern::ui
