// kern-vsurface: the Akai Force panel in a window, for the desktop build (05 §3).
//
// It speaks the panel's raw MIDI bytes: every click, key, wheel or drag becomes the Force message the
// hardware would send (surface/force_protocol encode_input), and what KERN sends back (pad SysEx, LED
// CCs, OLED bitmaps) is decoded into the panel drawn here. So the protocol layer runs on the desktop
// exactly as on the Force.
//
//   kern-vsurface                 attach to kern-engine through /dev/shm/kern-vmidi-<build id>
//   kern-vsurface --screen        also show kern-ui's touchscreen left of the panel (kern-ui --embed,
//                                 platform/posix/screen_shm.hpp): the whole Force in one window
//   kern-vsurface --demo          run the STEP control map in-process against a simulated engine
//   --screenshot FILE.png         render one frame offscreen-friendly (e.g. under Xvfb), save, exit
//   --scene NAME                  with --demo: home | lock | matrix | clip | mixer | pan | quantize | xy | note
//   --size WxH                    window size (default: fits the display)
//
// What KERN sends to the panel's MIDI port (DIN; the MIDI machine, MIDI clock out) is not panel
// traffic: it goes to the MIDI monitor box instead of the panel decoder.
//
// Owner: surface agent.
#include <SDL3/SDL.h>
#include <GLES2/gl2.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>
#include "../ipc/shm.hpp"
#include "../platform/platform.hpp"
#include "../platform/posix/screen_shm.hpp"
#include "../surface/core.hpp"
#include "../surface/force_map.hpp"
#include "../surface/force_protocol.hpp"
#include "../surface/sim_engine.hpp"
#include "nanovg.h"
#define NANOVG_GLES2
#include "nanovg_gl.h"
#include "midi_monitor.hpp"
#include "panel.hpp"
#include "png_write.hpp"

using namespace kern;
using namespace kern::vs;

namespace {

// ---------------------------------------------------------------- the byte link to KERN

class Link {
public:
    virtual ~Link() = default;
    virtual void send(int port, const uint8_t* b, int n) = 0;               // panel -> KERN
    // Bytes from KERN: ports Public and Private each through their own decoder into the panel,
    // the MIDI port into the monitor.
    virtual void pump(double dt, uint64_t now_ns, ForceOutputDecoder* dec, SurfaceOut& panel, MidiMonitor& mon) = 0;
    virtual const char* status() const = 0;
};

class VmidiLink final : public Link {
public:
    bool open() { v_ = vmidi_create_or_attach(); return v_ != nullptr; }
    void send(int port, const uint8_t* b, int n) override {
        for (int i = 0; i < n; ++i) v_->to_engine[port].push(b[i]);
    }
    void pump(double dt, uint64_t, ForceOutputDecoder* dec, SurfaceOut& panel, MidiMonitor& mon) override {
        uint8_t buf[4096];
        int total = 0;
        for (int p = 0; p < 3; ++p) {
            int n = 0;
            while (true) {
                n = 0;
                while (n < int(sizeof buf) && v_->to_surface[p].pop(buf[n])) ++n;
                if (!n) break;
                total += n;
                if (p == fmap::kPortDin) mon.feed(buf, n);
                else dec[p].feed(buf, n, panel);
            }
        }
        // The MCU answers an identity request on Public and on Private [V:S18]; kern-engine holds its
        // panel output until it sees the answer.
        for (; idreq_ < dec[0].identity_requests() + dec[1].identity_requests(); ++idreq_)
            for (int p : {fmap::kPortPublic, fmap::kPortPrivate}) send(p, fmap::kIdentityReply, int(sizeof fmap::kIdentityReply));
        since_ = total ? 0.0 : since_ + dt;
        rate_ = rate_ * 0.95 + (dt > 0 ? double(total) / dt : 0.0) * 0.05;
        std::snprintf(status_, sizeof status_, "vmidi: %s  %.1f KB/s from KERN",
                      since_ < 2.0 ? "kern-engine connected" : "waiting for kern-engine", rate_ / 1024.0);
    }
    const char* status() const override { return status_; }

private:
    VmidiLayout* v_ = nullptr;
    uint32_t idreq_ = 0;
    double since_ = 1e9, rate_ = 0;
    char status_[128] = "vmidi";
};

class DemoLink final : public Link {
public:
    DemoLink() {
        core_.set_sink({this, [](void* u, const Command& c) { static_cast<DemoLink*>(u)->eng_.apply(c); return true; }});
        eng_.load_demo();
    }
    void send(int port, const uint8_t* b, int n) override { core_.input_bytes(port, b, n, now_); }
    void pump(double dt, uint64_t now_ns, ForceOutputDecoder* decs, SurfaceOut& panel, MidiMonitor&) override {
        ForceOutputDecoder& dec = decs[0];
        now_ = now_ns;
        eng_.advance(dt);
        core_.view(eng_.view(), now_);
        static uint8_t buf[16384];
        const int n = core_.frame(now_, buf, int(sizeof buf));
        bytes_ = bytes_ * 0.95 + double(n) / (dt > 0 ? dt : 1.0 / 60) * 0.05;
        dec.feed(buf, n, panel);
        std::snprintf(status_, sizeof status_, "demo: STEP control map + simulated engine  %.1f KB/s panel traffic",
                      bytes_ / 1024.0);
    }
    const char* status() const override { return status_; }
    SimEngine& engine() { return eng_; }
    SurfaceCore& core() { return core_; }

private:
    SimEngine eng_;
    SurfaceCore core_;
    uint64_t now_ = 0;
    double bytes_ = 0;
    char status_[160] = "demo";
};

// ---------------------------------------------------------------- the window's state

struct App {
    std::vector<Element> els;
    Link* link = nullptr;
    DemoLink* demo = nullptr;
    ForceOutputDecoder dec[2];   // Public, Private
    ForceInputEncoder enc;       // what the panel sends; keeps the Q-Link counters as the MCU does
    SurfaceOut panel{};
    MidiMonitor midi;
    // --screen: kern-ui's touchscreen in this window (screen_shm.hpp)
    ScreenLayout* screen = nullptr;
    int screen_img = -1;
    uint32_t screen_seen = 0;
    bool screen_touch = false;   // left button went down on the screen: it is a finger until release
    bool screen_live = false;
    float panel_x0 = 0;          // the panel's offset in the canvas (the screen sits left of it)
    float canvas_w = kCanvasW;
    bool pad_keys = false;       // ` toggles: three letter rows play the bottom three pad rows
    Control key_held[SDL_SCANCODE_COUNT];   // what each key pressed, so its release lets go of it
    bool fullscreen = false;
    // who holds each control: mouse, keys, sticky (right click); press/release on 0 <-> 1
    uint8_t holders[uint16_t(Control::kControlCount)] = {};
    bool sticky[uint16_t(Control::kControlCount)] = {};
    Control mouse_ctl = Control::kControlCount;
    int mouse_pressure = -1;   // last aftertouch sent for the pad under the left button
    int hover_knob = -1;
    int drag_knob = -1;      // 0..7 Q-Links, 8 jog
    float drag_acc = 0, wheel_acc[9] = {};
    float knob_angle[9] = {};
    bool fader_drag = false;
    int fader = 0;
    float sx = 1, ox = 0, oy = 0;   // canvas -> window
    uint64_t now = 0;
    int font = -1, mono = -1;
    std::string shot_request;
};

const Element* hit(const App& a, float x, float y) {
    for (const auto& e : a.els) {
        if (e.shape == Shape::Jog) continue;   // the push button sits on top of it: test it first
        if (x >= e.x && x < e.x + e.w && y >= e.y && y < e.y + e.h) return &e;
    }
    for (const auto& e : a.els)
        if (e.shape == Shape::Jog) {
            const float dx = x - (e.x + e.w / 2), dy = y - (e.y + e.h / 2);
            if (dx * dx + dy * dy <= e.w * e.w / 4) return &e;
        }
    return nullptr;
}

void emit(App& a, Control c, EventKind k, int v) {
    ControlEvent e{};
    e.control = c;
    e.kind = k;
    e.value = int16_t(v);
    // What the panel sends on each port: PLAY / STOP / REC also on Private [V:S18].
    for (int p : {fmap::kPortPublic, fmap::kPortPrivate}) {
        uint8_t b[64];
        const int n = a.enc.encode(e, p, b, sizeof b);
        if (n) a.link->send(p, b, n);
    }
    // A control with no known Force message (XYFX) sends nothing: exactly what the hardware would do.
}

void hold(App& a, Control c, int vel = 127) {
    uint8_t& h = a.holders[uint16_t(c)];
    if (h++ == 0) emit(a, c, EventKind::Press, vel);
}
void unhold(App& a, Control c) {
    uint8_t& h = a.holders[uint16_t(c)];
    if (!h) return;
    if (--h == 0) emit(a, c, EventKind::Release, 0);
}

void turn(App& a, int k, int detents) {
    if (!detents) return;
    a.knob_angle[k] += float(detents) * 0.22f;
    emit(a, k < 8 ? qlink(k) : Control::Jog, EventKind::Turn, detents);
}

// SHIFT, DELETE and KNOBS give a Q-Link touch a meaning (reset on the lift, clear its moves, pick
// a bank): while one of them is held, passing the mouse over the knobs must not touch them. A left
// click on a knob touches it then (and a drag or the wheel turns it).
bool touch_mod_held(const App& a) {
    for (Control c : {Control::Shift, Control::Delete, Control::Knobs})
        if (a.holders[uint16_t(c)] > 0) return true;
    return false;
}

void set_hover(App& a, int k) {
    if (k == a.hover_knob) return;
    if (a.hover_knob >= 0 && a.hover_knob < 8) emit(a, qlink(a.hover_knob), EventKind::Untouch, 0);
    a.hover_knob = k;
    if (k >= 0 && k < 8) emit(a, qlink(k), EventKind::Touch, 0);
}

int knob_index(const Element& e) {
    if (e.shape == Shape::Jog) return 8;
    const int q = index_in_group(e.control, Control::Qlink1);
    return e.shape == Shape::Knob && q >= 0 && q < 8 ? q : -1;
}

// Pad keys (` toggles): three letter rows are the bottom three pad rows, as on a drum keyboard.
Control pad_key(SDL_Scancode s) {
    static const SDL_Scancode rows[3][8] = {
        {SDL_SCANCODE_Q, SDL_SCANCODE_W, SDL_SCANCODE_E, SDL_SCANCODE_R, SDL_SCANCODE_T, SDL_SCANCODE_Y, SDL_SCANCODE_U, SDL_SCANCODE_I},
        {SDL_SCANCODE_A, SDL_SCANCODE_S, SDL_SCANCODE_D, SDL_SCANCODE_F, SDL_SCANCODE_G, SDL_SCANCODE_H, SDL_SCANCODE_J, SDL_SCANCODE_K},
        {SDL_SCANCODE_Z, SDL_SCANCODE_X, SDL_SCANCODE_C, SDL_SCANCODE_V, SDL_SCANCODE_B, SDL_SCANCODE_N, SDL_SCANCODE_M, SDL_SCANCODE_COMMA},
    };
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 8; ++c)
            if (rows[r][c] == s) return pad(5 + r, c);
    return Control::kControlCount;
}

Control key_control(SDL_Scancode s, bool ctrl) {
    switch (s) {
    case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: return Control::Shift;
    case SDL_SCANCODE_SPACE: return Control::Play;
    case SDL_SCANCODE_BACKSPACE: return Control::Stop;
    case SDL_SCANCODE_R: return Control::Rec;
    case SDL_SCANCODE_O: return Control::StopAll;   // no OVERDUB button [V:S18]
    case SDL_SCANCODE_Z: return Control::Undo;
    case SDL_SCANCODE_D: return Control::Delete;
    case SDL_SCANCODE_C: return Control::Copy;
    case SDL_SCANCODE_V: return Control::Select;
    case SDL_SCANCODE_E: return Control::Edit;
    case SDL_SCANCODE_T: return Control::TapTempo;
    case SDL_SCANCODE_K: return Control::Knobs;
    case SDL_SCANCODE_TAB: return Control::Menu;
    case SDL_SCANCODE_F1: return Control::StepSeq;
    case SDL_SCANCODE_F2: return Control::Matrix;
    case SDL_SCANCODE_F3: return Control::Note;
    case SDL_SCANCODE_F4: return Control::Clip;
    case SDL_SCANCODE_F5: return Control::LaunchMode;   // no XYFX button [V:S18]: SHIFT + F8
    case SDL_SCANCODE_F6: return Control::Mixer;
    case SDL_SCANCODE_F7: return Control::Master;
    case SDL_SCANCODE_F8: return Control::Navigate;
    case SDL_SCANCODE_LEFTBRACKET: return launch(0);
    case SDL_SCANCODE_RIGHTBRACKET: return launch(1);
    case SDL_SCANCODE_F: return launch(2);
    case SDL_SCANCODE_A: return launch(3);
    case SDL_SCANCODE_B: return launch(4);
    case SDL_SCANCODE_G: return launch(5);
    case SDL_SCANCODE_H: return launch(6);
    case SDL_SCANCODE_J: return launch(7);
    case SDL_SCANCODE_UP: return Control::Up;
    case SDL_SCANCODE_DOWN: return Control::Down;
    case SDL_SCANCODE_LEFT: return Control::Left;
    case SDL_SCANCODE_RIGHT: return Control::Right;
    case SDL_SCANCODE_L: return Control::Load;
    case SDL_SCANCODE_S: return Control::Save;
    case SDL_SCANCODE_M: return Control::Mute;
    case SDL_SCANCODE_N: return Control::Solo;
    case SDL_SCANCODE_W: return Control::RecArm;
    case SDL_SCANCODE_X: return Control::ClipStop;
    case SDL_SCANCODE_P: return Control::Arp;
    case SDL_SCANCODE_9: return Control::AssignA;
    case SDL_SCANCODE_0: return Control::AssignB;
    case SDL_SCANCODE_MINUS: return Control::Minus;
    case SDL_SCANCODE_EQUALS: return Control::Plus;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return Control::JogPush;
    // REC, UNDO and DELETE outside the letter rows, so they work with pad keys on too (PL21)
    case SDL_SCANCODE_SEMICOLON: return Control::Rec;
    case SDL_SCANCODE_APOSTROPHE: return Control::Undo;
    case SDL_SCANCODE_SLASH: return Control::Delete;
    default: break;
    }
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_8) {
        const int i = int(s - SDL_SCANCODE_1);
        return ctrl ? track_assign(i) : track_sel(i);
    }
    return Control::kControlCount;
}

// ---------------------------------------------------------------- drawing

NVGcolor rgb(int r, int g, int b, int a = 255) { return nvgRGBA(uint8_t(r), uint8_t(g), uint8_t(b), uint8_t(a)); }

// Pad LED drive (linear) -> screen colour (sRGB-ish): the inverse of the pad brightness curve, so a
// pad that reads "dim" on the hardware reads dim here too.
NVGcolor pad_screen(Rgb c, float* lum) {
    auto f = [](uint8_t v) { return std::pow(float(v) / 255.f, 1.f / 2.2f); };
    const float r = f(c.r), g = f(c.g), b = f(c.b);
    *lum = std::fmax(r, std::fmax(g, b));
    return nvgRGBAf(r, g, b, 1.f);
}

NVGcolor led_colour(Accent a, Led l) {
    const float k = l == Led::On ? 1.f : l == Led::Dim ? 0.38f : 0.f;
    switch (a) {
    case Accent::Red: return nvgRGBAf(1.f * k, 0.16f * k, 0.14f * k, 1);
    case Accent::Green: return nvgRGBAf(0.25f * k, 1.f * k, 0.45f * k, 1);
    case Accent::Amber: return nvgRGBAf(1.f * k, 0.66f * k, 0.12f * k, 1);
    default: return nvgRGBAf(0.92f * k, 0.95f * k, 1.f * k, 1);
    }
}

void text(App& a, NVGcontext* vg, float x, float y, float size, NVGcolor c, int align, const char* s, bool mono = false) {
    if (a.font < 0) return;
    nvgFontFaceId(vg, mono && a.mono >= 0 ? a.mono : a.font);
    nvgFontSize(vg, size);
    nvgFillColor(vg, c);
    nvgTextAlign(vg, align);
    nvgText(vg, x, y, s, nullptr);
}

void draw_glow(NVGcontext* vg, float x, float y, float w, float h, float r, NVGcolor c, float spread) {
    NVGpaint p = nvgBoxGradient(vg, x, y, w, h, r + spread * 0.5f, spread, c, nvgRGBA(0, 0, 0, 0));
    nvgBeginPath(vg);
    nvgRect(vg, x - spread, y - spread, w + 2 * spread, h + 2 * spread);
    nvgFillPaint(vg, p);
    nvgFill(vg);
}

void draw_pad(App& a, NVGcontext* vg, const Element& e) {
    const int n = index_in_group(e.control, Control::Pad0);
    float lum = 0;
    const NVGcolor c = pad_screen(a.panel.pads[n], &lum);
    const bool held = a.holders[uint16_t(e.control)] > 0;
    if (lum > 0.02f) {
        NVGcolor g = c;
        g.a = 0.55f * lum;
        draw_glow(vg, e.x, e.y, e.w, e.h, 8, g, 14);
    }
    // rubber body
    nvgBeginPath(vg);
    nvgRoundedRect(vg, e.x, e.y, e.w, e.h, 7);
    nvgFillColor(vg, rgb(26, 28, 33));
    nvgFill(vg);
    if (lum > 0.005f) {
        // lit: colour with a soft centre, the way a diffused LED behind rubber looks
        NVGcolor inner = c, outer = c;
        outer.r *= 0.72f; outer.g *= 0.72f; outer.b *= 0.72f;
        NVGpaint p = nvgRadialGradient(vg, e.x + e.w / 2, e.y + e.h / 2, 4, e.w * 0.62f, inner, outer);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, e.x + 1, e.y + 1, e.w - 2, e.h - 2, 6);
        nvgFillPaint(vg, p);
        nvgFill(vg);
    }
    // bevel
    nvgBeginPath(vg);
    nvgRoundedRect(vg, e.x + 0.5f, e.y + 0.5f, e.w - 1, e.h - 1, 7);
    nvgStrokeColor(vg, held ? rgb(255, 255, 255, 230) : rgb(255, 255, 255, 22));
    nvgStrokeWidth(vg, held ? 2.5f : 1.f);
    nvgStroke(vg);
    if (a.sticky[uint16_t(e.control)]) {
        nvgBeginPath(vg);
        nvgCircle(vg, e.x + e.w - 9, e.y + 9, 3.5f);
        nvgFillColor(vg, rgb(255, 255, 255));
        nvgFill(vg);
    }
}

void draw_button(App& a, NVGcontext* vg, const Element& e) {
    // The track rows are RGB buttons (SurfaceOut::rows, check 12): their colour, its brightness as the level.
    const int row = surface_row(e.control);
    float rlum = 0.f;
    const NVGcolor rc = row >= 0 ? pad_screen(a.panel.rows[row], &rlum) : NVGcolor{};
    const Led l = row < 0 ? a.panel.leds[uint16_t(e.control)] : rlum > 0.6f ? Led::On : rlum > 0.02f ? Led::Dim : Led::Off;
    const bool held = a.holders[uint16_t(e.control)] > 0;
    const bool known = force_reachable(e.control);
    const NVGcolor lc = row >= 0 ? rc : led_colour(e.accent, l);
    if (l == Led::On) {
        NVGcolor g = lc;
        g.a = 0.45f;
        draw_glow(vg, e.x, e.y, e.w, e.h, 5, g, 12);
    }
    nvgBeginPath(vg);
    nvgRoundedRect(vg, e.x, e.y + (held ? 1.5f : 0), e.w, e.h, 5);
    nvgFillColor(vg, held ? rgb(20, 22, 26) : rgb(34, 37, 43));
    nvgFill(vg);
    // the LED: a light bar along the top edge, plus the label lit in the LED colour
    if (l != Led::Off) {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, e.x + 6, e.y + 4 + (held ? 1.5f : 0), e.w - 12, 3, 1.5f);
        nvgFillColor(vg, lc);
        nvgFill(vg);
    }
    nvgBeginPath(vg);
    nvgRoundedRect(vg, e.x + 0.5f, e.y + 0.5f + (held ? 1.5f : 0), e.w - 1, e.h - 1, 5);
    nvgStrokeColor(vg, held ? rgb(255, 255, 255, 200) : rgb(255, 255, 255, 18));
    nvgStrokeWidth(vg, held ? 2.f : 1.f);
    nvgStroke(vg);
    NVGcolor tc = l == Led::On ? lc : l == Led::Dim ? rgb(200, 205, 212) : rgb(118, 124, 132);
    if (!known) tc = rgb(90, 70, 70);
    const float cy = e.y + e.h / 2 + 2 + (held ? 1.5f : 0);
    if (e.label && e.label[0]) text(a, vg, e.x + e.w / 2, cy, e.h < 34 ? 11.f : 12.5f, tc, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, e.label);
    // the printed SHIFT label under the button (08 §4), lit while SHIFT is held
    if (e.shift && e.shift[0]) {
        const bool sh = a.holders[uint16_t(Control::Shift)] > 0 || a.sticky[uint16_t(Control::Shift)] ||
                        a.panel.leds[uint16_t(Control::Shift)] == Led::On;
        text(a, vg, e.x + e.w / 2, e.y + e.h + 7, 8.5f, sh ? rgb(255, 190, 80) : rgb(150, 120, 70),
             NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, e.shift);
    }
    if (e.key && e.key[0] && e.h >= 34)
        text(a, vg, e.x + e.w - 5, e.y + e.h - 5, 9.f, rgb(110, 118, 128), NVG_ALIGN_RIGHT | NVG_ALIGN_BOTTOM, e.key, true);
    if (!known && e.h >= 34) text(a, vg, e.x + 5, e.y + e.h - 5, 8.5f, rgb(150, 90, 90), NVG_ALIGN_LEFT | NVG_ALIGN_BOTTOM, "no msg");
    if (a.sticky[uint16_t(e.control)]) {
        nvgBeginPath(vg);
        nvgCircle(vg, e.x + 7, e.y + e.h - 7, 2.5f);
        nvgFillColor(vg, rgb(255, 255, 255));
        nvgFill(vg);
    }
}

void draw_oled(App& a, NVGcontext* vg, int k) {
    const float x0 = oled_x(k), y0 = kOledY, w = kOledW * kOledPx, h = kOledH * kOledPx;
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x0 - 5, y0 - 5, w + 10, h + 10, 4);
    nvgFillColor(vg, rgb(4, 5, 7));
    nvgFill(vg);
    nvgBeginPath(vg);
    for (int y = 0; y < kOledH; ++y)
        for (int x = 0; x < kOledW; ++x)
            if (a.panel.oled[k][y][x >> 3] & (0x80u >> (x & 7)))
                nvgRect(vg, x0 + float(x) * kOledPx, y0 + float(y) * kOledPx, kOledPx * 0.92f, kOledPx * 0.92f);
    nvgFillColor(vg, rgb(214, 236, 255));
    nvgFill(vg);
}

void draw_knob(App& a, NVGcontext* vg, const Element& e, int k) {
    const float cx = e.x + e.w / 2, cy = e.y + e.h / 2, r = e.w / 2;
    const bool touched = a.hover_knob == k || a.drag_knob == k;
    if (touched) draw_glow(vg, e.x, e.y, e.w, e.h, r, rgb(120, 190, 255, 90), 12);
    NVGpaint body = nvgLinearGradient(vg, cx, cy - r, cx, cy + r, rgb(70, 74, 82), rgb(28, 30, 35));
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy, r);
    nvgFillPaint(vg, body);
    nvgFill(vg);
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy, r - 6);
    nvgFillColor(vg, rgb(44, 47, 54));
    nvgFill(vg);
    const float ang = a.knob_angle[k] - 1.5708f;
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx + std::cos(ang) * (r - 16), cy + std::sin(ang) * (r - 16));
    nvgLineTo(vg, cx + std::cos(ang) * (r - 4), cy + std::sin(ang) * (r - 4));
    nvgStrokeColor(vg, touched ? rgb(160, 210, 255) : rgb(230, 232, 236));
    nvgStrokeWidth(vg, 3);
    nvgLineCap(vg, NVG_ROUND);
    nvgStroke(vg);
    char lbl[8];
    std::snprintf(lbl, sizeof lbl, "Q%d", k + 1);
    text(a, vg, cx, e.y + e.h + 12, 10.f, rgb(110, 118, 128), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, lbl);
}

void draw_jog(App& a, NVGcontext* vg, const Element& e) {
    const float cx = e.x + e.w / 2, cy = e.y + e.h / 2, r = e.w / 2;
    const bool touched = a.hover_knob == 8 || a.drag_knob == 8;
    if (touched) draw_glow(vg, e.x, e.y, e.w, e.h, r, rgb(120, 190, 255, 60), 14);
    NVGpaint body = nvgLinearGradient(vg, cx, cy - r, cx, cy + r, rgb(64, 68, 76), rgb(22, 24, 28));
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy, r);
    nvgFillPaint(vg, body);
    nvgFill(vg);
    for (int i = 0; i < 24; ++i) {   // grip notches, rotating with the wheel
        const float t = a.knob_angle[8] * 0.5f + float(i) * 6.2831853f / 24.f;
        nvgBeginPath(vg);
        nvgMoveTo(vg, cx + std::cos(t) * (r - 12), cy + std::sin(t) * (r - 12));
        nvgLineTo(vg, cx + std::cos(t) * (r - 4), cy + std::sin(t) * (r - 4));
        nvgStrokeColor(vg, rgb(255, 255, 255, 40));
        nvgStrokeWidth(vg, 2);
        nvgStroke(vg);
    }
    text(a, vg, cx, e.y - 12, 11.f, rgb(130, 138, 148), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, "JOG (wheel / drag / , .; hold TAP = tempo)");
}

void draw_jog_push(App& a, NVGcontext* vg, const Element& e) {
    const bool held = a.holders[uint16_t(e.control)] > 0;
    nvgBeginPath(vg);
    nvgCircle(vg, e.x + e.w / 2, e.y + e.h / 2, e.w / 2);
    nvgFillColor(vg, held ? rgb(24, 26, 30) : rgb(40, 43, 50));
    nvgFill(vg);
    nvgStrokeColor(vg, rgb(255, 255, 255, held ? 160 : 25));
    nvgStroke(vg);
    text(a, vg, e.x + e.w / 2, e.y + e.h / 2, 10.f, rgb(150, 156, 166), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, "PUSH");
}

void draw_fader(App& a, NVGcontext* vg, const Element& e) {
    const float cy = e.y + e.h / 2;
    nvgBeginPath(vg);
    nvgRoundedRect(vg, e.x, cy - 4, e.w, 8, 4);
    nvgFillColor(vg, rgb(8, 9, 11));
    nvgFill(vg);
    text(a, vg, e.x, e.y - 8, 11.f, rgb(130, 138, 148), NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, "A");
    text(a, vg, e.x + e.w, e.y - 8, 11.f, rgb(130, 138, 148), NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, "B");
    text(a, vg, e.x + e.w / 2, e.y - 8, 11.f, rgb(130, 138, 148), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, "CROSSFADER");
    const float x = e.x + float(a.fader) / 127.f * e.w;
    NVGpaint p = nvgLinearGradient(vg, x - 20, e.y, x + 20, e.y, rgb(90, 94, 102), rgb(46, 49, 56));
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x - 20, e.y, 40, e.h, 5);
    nvgFillPaint(vg, p);
    nvgFill(vg);
    nvgBeginPath(vg);
    nvgRect(vg, x - 1, e.y + 6, 2, e.h - 12);
    nvgFillColor(vg, rgb(240, 240, 240));
    nvgFill(vg);
}

const char* mode_name(Mode m) {
    static const char* const n[] = {"STEP SEQ", "MATRIX", "NOTE", "CLIP", "XYFX", "MIXER", "MASTER", "MENU"};
    return n[int(m) & 7];
}

// ---------------------------------------------------------------- the touchscreen (--screen)

// Where kern-ui's screen sits, in panel coordinates (it is left of the panel: negative x).
constexpr float kScrX = -kScreenAreaW + 30.f, kScrY = 58.f, kScrW = 1000.f, kScrH = 625.f;

uint64_t mono_ns() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
}

// The left button on the screen is a finger: down inside it, then moves and the lift go to kern-ui
// wherever the mouse is. Returns true if the event was the screen's.
bool screen_pointer(App& a, ScreenPointer::Kind kind, float x, float y) {
    if (!a.screen) return false;
    const bool inside = x >= kScrX && x < kScrX + kScrW && y >= kScrY && y < kScrY + kScrH;
    if (kind == ScreenPointer::Down && !inside) return false;
    if (kind != ScreenPointer::Down && !a.screen_touch) return false;
    a.screen_touch = kind != ScreenPointer::Up;
    ScreenPointer p{};
    p.kind = kind;
    p.id = 0;
    p.x = std::fmin(float(kScreenW) - 0.5f, std::fmax(0.f, (x - kScrX) / kScrW * float(kScreenW)));
    p.y = std::fmin(float(kScreenH) - 0.5f, std::fmax(0.f, (y - kScrY) / kScrH * float(kScreenH)));
    a.screen->pointer.push(p);
    return true;
}

void update_screen(App& a, NVGcontext* vg) {
    const uint64_t alive = a.screen->ui_alive_ns.load(std::memory_order_relaxed);
    a.screen_live = alive && mono_ns() - alive < 2000000000ull;
    const uint32_t f = a.screen->frames.load(std::memory_order_acquire);
    if (f == a.screen_seen || f == 0) return;
    a.screen_seen = f;
    const uint8_t* px = a.screen->px[a.screen->front.load(std::memory_order_acquire) & 1u];
    if (a.screen_img < 0) a.screen_img = nvgCreateImageRGBA(vg, int(kScreenW), int(kScreenH), NVG_IMAGE_FLIPY, px);
    else nvgUpdateImage(vg, a.screen_img, px);
}

void draw_screen(App& a, NVGcontext* vg) {
    // bezel
    nvgBeginPath(vg);
    nvgRoundedRect(vg, kScrX - 12, kScrY - 12, kScrW + 24, kScrH + 24, 10);
    nvgFillColor(vg, rgb(6, 7, 9));
    nvgFill(vg);
    nvgStrokeColor(vg, rgb(255, 255, 255, 16));
    nvgStroke(vg);
    if (a.screen_img >= 0 && a.screen_seen) {
        NVGpaint p = nvgImagePattern(vg, kScrX, kScrY, kScrW, kScrH, 0, a.screen_img, a.screen_live ? 1.f : 0.35f);
        nvgBeginPath(vg);
        nvgRect(vg, kScrX, kScrY, kScrW, kScrH);
        nvgFillPaint(vg, p);
        nvgFill(vg);
    }
    if (!a.screen_live)
        text(a, vg, kScrX + kScrW / 2, kScrY + kScrH / 2, 16.f, rgb(150, 156, 166), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
             a.screen_seen ? "kern-ui stopped: restarting" : "waiting for kern-ui");
    text(a, vg, kScrX, kScrY + kScrH + 26, 10.f, rgb(100, 108, 118), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
         "TOUCHSCREEN  (left click = finger: tap, hold, drag)");
}

// What KERN sends out of the MIDI port, in panel coordinates under the crossfader.
void draw_midi(App& a, NVGcontext* vg) {
    const float x = 950, y = 712, w = 500, h = 158;
    const MidiMonitor& m = a.midi;
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, 6);
    nvgFillColor(vg, rgb(8, 9, 11));
    nvgFill(vg);
    text(a, vg, x, y - 8, 10.f, rgb(100, 108, 118), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, "MIDI OUT  (the Force's MIDI port: MIDI machine, clock)");
    char s[64];
    const double bpm = m.bpm();
    if (bpm > 0) std::snprintf(s, sizeof s, "CLOCK %.1f BPM%s", bpm, m.running ? "  RUN" : "");
    else std::snprintf(s, sizeof s, "%s", m.clocks ? "CLOCK stopped" : "no clock");
    text(a, vg, x + w - 10, y + 18, 11.f, bpm > 0 ? rgb(120, 230, 150) : rgb(110, 118, 128), NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, s, true);
    // channel activity
    for (int c = 0; c < 16; ++c) {
        const float cx = x + 14 + float(c) * 15.f, cy = y + 14;
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, 4.5f);
        const float l = m.note_lit[c];
        nvgFillColor(vg, nvgRGBAf(0.25f + 0.75f * l, 0.27f + 0.6f * l, 0.3f, 1));
        nvgFill(vg);
    }
    text(a, vg, x + 10, y + 34, 9.f, rgb(100, 108, 118), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, "channels 1-16", true);
    if (!m.messages && !m.clocks) {
        text(a, vg, x + 10, y + 62, 11.f, rgb(110, 118, 128), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
             "nothing sent yet: a MIDI track plays here", true);
        return;
    }
    for (int i = 0; i < 6; ++i) {
        const char* l = m.lines[(m.next + 5 - i) % 6];
        if (!l[0]) continue;
        text(a, vg, x + 10, y + 56 + float(i) * 17.f, 11.f, i == 0 ? rgb(220, 230, 240) : rgb(130, 138, 148),
             NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, l, true);
    }
}

void draw_legend(App& a, NVGcontext* vg, float x0, float y0, int rows, float colw, float rowh) {
    const auto& sc = shortcuts(a.pad_keys);
    text(a, vg, x0, y0 - 12, 10.f, rgb(100, 108, 118), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
         a.pad_keys ? "KEYBOARD  (pad keys ON: ` turns them off)" : "KEYBOARD  (` turns pad keys on)");
    for (size_t i = 0; i < sc.size(); ++i) {
        const float x = x0 + float(int(i) / rows) * colw, y = y0 + float(int(i) % rows) * rowh;
        text(a, vg, x, y + 10, 10.5f, rgb(170, 200, 230), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, sc[i].key, true);
        text(a, vg, x + 78, y + 10, 10.5f, rgb(150, 156, 166), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, sc[i].what);
    }
}

void draw(App& a, NVGcontext* vg, int fbw, int fbh, float px_ratio) {
    glViewport(0, 0, fbw, fbh);
    glClearColor(0.043f, 0.051f, 0.063f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    const float ww = float(fbw) / px_ratio, wh = float(fbh) / px_ratio;
    nvgBeginFrame(vg, ww, wh, px_ratio);
    a.sx = std::fmin(ww / a.canvas_w, wh / kCanvasH);
    a.ox = (ww - a.canvas_w * a.sx) / 2;
    a.oy = (wh - kCanvasH * a.sx) / 2;
    nvgTranslate(vg, a.ox, a.oy);
    nvgScale(vg, a.sx, a.sx);

    // chassis
    NVGpaint bg = nvgLinearGradient(vg, 0, 0, 0, kCanvasH, rgb(22, 24, 28), rgb(13, 14, 17));
    nvgBeginPath(vg);
    nvgRoundedRect(vg, 8, 8, a.canvas_w - 16, kCanvasH - 16, 16);
    nvgFillPaint(vg, bg);
    nvgFill(vg);
    nvgStrokeColor(vg, rgb(255, 255, 255, 14));
    nvgStroke(vg);
    // header
    text(a, vg, 30, 34, 20.f, rgb(232, 234, 237), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, "KERN");
    text(a, vg, 90, 34, 13.f, rgb(138, 146, 156), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
         a.screen ? "desktop: virtual Force panel and touchscreen" : "virtual Force panel");
    text(a, vg, a.canvas_w - 30, 34, 12.f, rgb(138, 146, 156), NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, a.link->status(), true);
    if (a.pad_keys)
        text(a, vg, a.canvas_w - 30, 50, 11.f, rgb(255, 190, 80), NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE,
             "PAD KEYS: Q-I, A-K, Z-, play the bottom three pad rows", true);

    nvgTranslate(vg, a.panel_x0, 0);
    if (a.screen) {
        draw_screen(a, vg);
        draw_legend(a, vg, kScrX, 756, 10, 250, 16);
    } else {
        draw_legend(a, vg, 24, 892, 7, 236, 14);
    }
    if (a.demo) {
        const auto& m = a.demo->core().map();
        char s[96];
        static const char* const kMix[4] = {"LEVEL", "PAN", "SEND A", "SEND B"};
        char knobs[24];
        if (m.knob_page() == step::KnobPage::Mixer) std::snprintf(knobs, sizeof knobs, "mixer %s", kMix[int(m.mix_page()) & 3]);
        else std::snprintf(knobs, sizeof knobs, "Q-Link bank %d", m.qlink_bank() + 1);
        std::snprintf(s, sizeof s, "%s%s   track %d   bank %d   %s", mode_name(m.mode()),
                      m.mode() != m.latched_mode() ? " (peek)" : "", m.selected_track() + 1, m.track_bank() + 1, knobs);
        text(a, vg, kCanvasW / 2, 34, 14.f, rgb(232, 234, 237), NVG_ALIGN_CENTER | NVG_ALIGN_BASELINE, s);
    }
    for (int k = 0; k < 8; ++k) draw_oled(a, vg, k);
    for (const auto& e : a.els) {
        switch (e.shape) {
        case Shape::Pad: draw_pad(a, vg, e); break;
        case Shape::Button: draw_button(a, vg, e); break;
        case Shape::Knob: draw_knob(a, vg, e, knob_index(e)); break;
        case Shape::Jog: draw_jog(a, vg, e); break;
        case Shape::JogPush: draw_jog_push(a, vg, e); break;
        case Shape::Fader: draw_fader(a, vg, e); break;
        }
    }
    // section captions
    text(a, vg, 270, 216, 10.f, rgb(100, 108, 118), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, "PADS  (click: press, height = velocity; drag: pressure; right-click: latch)");
    text(a, vg, 838, 216, 10.f, rgb(100, 108, 118), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, "LAUNCH");
    text(a, vg, 24, 216, 10.f, rgb(100, 108, 118), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, "EDIT / TEMPO / TRANSPORT");
    text(a, vg, 930, 216, 10.f, rgb(100, 108, 118), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, "MODES");
    if (!a.demo) draw_midi(a, vg);
    nvgEndFrame(vg);
}

int load_font(NVGcontext* vg, const char* name, const char* file) {
    const char* env = std::getenv("KERN_ASSETS");
    const char* base = SDL_GetBasePath();
    std::vector<std::string> dirs;
    if (env) dirs.push_back(std::string(env) + "/fonts/");
    if (base) {
        dirs.push_back(std::string(base) + "../../ui/assets/fonts/");     // build/desktop-gcc/
        dirs.push_back(std::string(base) + "../share/assets/fonts/");     // card layout
        dirs.push_back(std::string(base) + "../../../ui/assets/fonts/");
    }
    dirs.push_back("kern/ui/assets/fonts/");
    dirs.push_back("ui/assets/fonts/");
    for (const auto& d : dirs) {
        const int f = nvgCreateFont(vg, name, (d + file).c_str());
        if (f >= 0) return f;
    }
    const int f = nvgCreateFont(vg, name, "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
    if (f < 0) std::fprintf(stderr, "kern-vsurface: no font found for %s; labels are not drawn\n", file);
    return f;
}

// ---------------------------------------------------------------- scripted scenes (--demo)

struct Step { int frame; Control c; EventKind k; int v; bool sticky; };

std::vector<Step> scene(const std::string& name) {
    using C = Control;
    using K = EventKind;
    std::vector<Step> s;
    if (name == "lock") {
        s = {{4, track_sel(5), K::Press, 127, false}, {6, track_sel(5), K::Release, 0, false},
             {10, pad(0, 3), K::Press, 100, true}, {14, qlink(1), K::Touch, 0, false},
             {16, qlink(1), K::Turn, 6, false}, {20, qlink(1), K::Turn, 4, false}};
    } else if (name == "matrix") {
        s = {{4, C::Matrix, K::Press, 127, false}, {6, C::Matrix, K::Release, 0, false},
             {8, C::Mute, K::Press, 127, false}, {9, C::Mute, K::Release, 0, false},
             {10, track_assign(3), K::Press, 127, false}, {11, track_assign(3), K::Release, 0, false}};
    } else if (name == "clip") {
        s = {{4, C::Clip, K::Press, 127, false}, {6, C::Clip, K::Release, 0, false},
             {8, pad(1, 0), K::Press, 100, false}, {10, pad(1, 0), K::Release, 0, false}};
    } else if (name == "mixer") {
        s = {{4, C::Mixer, K::Press, 127, false}, {6, C::Mixer, K::Release, 0, false},
             {8, pad(2, 2), K::Press, 100, false}, {10, pad(2, 2), K::Release, 0, false},
             {12, pad(4, 5), K::Press, 100, false}, {14, pad(4, 5), K::Release, 0, false}};
    } else if (name == "pan") {   // MIXER, KNOBS to the pan page, two tracks panned
        s = {{4, C::Mixer, K::Press, 127, false}, {6, C::Mixer, K::Release, 0, false},
             {8, C::Knobs, K::Press, 127, false}, {9, C::Knobs, K::Release, 0, false},
             {12, qlink(1), K::Turn, -20, false}, {14, qlink(6), K::Turn, 24, false}};
    } else if (name == "quantize") {   // SHIFT held + track select 5 = 1 bar (launch quantize), two mutes pending
        s = {{2, C::Play, K::Press, 127, false}, {3, C::Play, K::Release, 0, false},
             {4, C::Shift, K::Press, 127, false}, {5, track_sel(4), K::Press, 127, false},
             {6, track_sel(4), K::Release, 0, false}, {9, C::Shift, K::Release, 0, false},
             {12, track_assign(2), K::Press, 127, false}, {13, track_assign(2), K::Release, 0, false},
             {14, track_assign(5), K::Press, 127, false}, {15, track_assign(5), K::Release, 0, false}};
    } else if (name == "xy") {
        s = {{2, C::Shift, K::Press, 127, false}, {4, C::Navigate, K::Press, 127, false},
             {5, C::Navigate, K::Release, 0, false}, {6, C::Shift, K::Release, 0, false},
             {10, pad(2, 5), K::Press, 100, false}, {12, pad(2, 5), K::Release, 0, false}};
    } else if (name == "note") {
        s = {{4, C::Note, K::Press, 127, false}, {6, C::Note, K::Release, 0, false},
             {10, pad(5, 2), K::Press, 100, true}};
    }
    return s;
}

}  // namespace

int main(int argc, char** argv) {
    bool demo = false, with_screen = false;
    std::string shot, scene_name = "home";
    int win_w = 0, win_h = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--demo") demo = true;
        else if (a == "--screen") with_screen = true;
        else if (a == "--screenshot" && i + 1 < argc) shot = argv[++i];
        else if (a == "--scene" && i + 1 < argc) scene_name = argv[++i];
        else if (a == "--size" && i + 1 < argc) std::sscanf(argv[++i], "%dx%d", &win_w, &win_h);
        else {
            std::fprintf(stderr, "usage: kern-vsurface [--screen] [--demo] [--screenshot FILE.png] [--scene NAME] [--size WxH]\n");
            return 2;
        }
    }

    App app;
    app.els = build_layout();
    for (Control& c : app.key_held) c = Control::kControlCount;
    VmidiLink vlink;
    DemoLink* dlink = nullptr;
    if (demo) {
        dlink = new DemoLink();
        app.link = dlink;
        app.demo = dlink;
    } else {
        if (!vlink.open()) { std::fprintf(stderr, "kern-vsurface: no vmidi shared memory\n"); return 1; }
        app.link = &vlink;
    }

    if (with_screen) {
        app.screen = screen_create_or_attach();
        if (!app.screen) std::fprintf(stderr, "kern-vsurface: no screen segment; the panel only\n");
    }
    if (app.screen) {
        app.panel_x0 = kScreenAreaW;
        app.canvas_w = kScreenAreaW + kCanvasW;
    }

    if (!SDL_Init(SDL_INIT_VIDEO)) { std::fprintf(stderr, "kern-vsurface: SDL_Init: %s\n", SDL_GetError()); return 1; }
    if (!win_w || !win_h) {
        // Fit the display's usable area (taskbar off), keeping the canvas's proportions.
        SDL_Rect r{0, 0, 1600, 900};
        if (!SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &r) || r.w < 200 || r.h < 200) r = {0, 0, 1600, 900};
        const float k = std::fmin(float(r.w) * 0.96f / app.canvas_w, float(r.h) * 0.92f / kCanvasH);
        win_w = int(app.canvas_w * k);
        win_h = int(kCanvasH * k);
        if (!shot.empty()) { win_w = int(app.canvas_w); win_h = int(kCanvasH); }
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_Window* win = SDL_CreateWindow(app.screen ? "KERN (desktop)" : "KERN virtual surface", win_w, win_h,
                                       SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!win) { std::fprintf(stderr, "kern-vsurface: window: %s\n", SDL_GetError()); return 1; }
    SDL_GLContext gl = SDL_GL_CreateContext(win);
    if (!gl) { std::fprintf(stderr, "kern-vsurface: GL context: %s\n", SDL_GetError()); return 1; }
    SDL_GL_MakeCurrent(win, gl);
    SDL_GL_SetSwapInterval(shot.empty() ? 1 : 0);
    NVGcontext* vg = nvgCreateGLES2(NVG_ANTIALIAS | NVG_STENCIL_STROKES);
    if (!vg) { std::fprintf(stderr, "kern-vsurface: nvgCreateGLES2 failed\n"); return 1; }
    app.font = load_font(vg, "sans", "Inter-SemiBold.ttf");
    app.mono = load_font(vg, "mono", "JetBrainsMono-Medium.ttf");

    const std::vector<Step> script = demo ? scene(scene_name) : std::vector<Step>{};
    const int shot_frame = 90;
    uint64_t t_prev = SDL_GetTicksNS();
    uint64_t virt = 1000000000ull;
    bool run = true;
    for (int frame = 0; run; ++frame) {
        // Screenshot runs use a fixed 60 Hz clock, so the picture does not depend on machine speed.
        const uint64_t t_now = SDL_GetTicksNS();
        double dt = double(t_now - t_prev) / 1e9;
        t_prev = t_now;
        if (!shot.empty()) dt = 1.0 / 60.0;
        if (dt > 0.1) dt = 0.1;
        virt += uint64_t(dt * 1e9);
        app.now = virt;

        for (const auto& s : script)
            if (s.frame == frame) {
                if (s.k == EventKind::Press) { hold(app, s.c, s.v); if (s.sticky) app.sticky[uint16_t(s.c)] = true; }
                else if (s.k == EventKind::Release) unhold(app, s.c);
                else if (s.k == EventKind::Touch) set_hover(app, index_in_group(s.c, Control::Qlink1));
                else if (s.k == EventKind::Turn) turn(app, index_in_group(s.c, Control::Qlink1), s.v);
            }

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            // Window -> panel coordinates (the screen, if shown, is left of the panel: negative x).
            auto to_canvas = [&](float x, float y, float& cx, float& cy) {
                cx = (x - app.ox) / app.sx - app.panel_x0;
                cy = (y - app.oy) / app.sx;
            };
            switch (ev.type) {
            case SDL_EVENT_QUIT: run = false; break;
            case SDL_EVENT_KEY_DOWN: {
                const SDL_Scancode sc = ev.key.scancode;
                // The jog turns on , and . with key repeat (outside pad keys, where , is a pad).
                if ((sc == SDL_SCANCODE_COMMA && !app.pad_keys) || sc == SDL_SCANCODE_PERIOD) {
                    turn(app, 8, sc == SDL_SCANCODE_PERIOD ? 1 : -1);
                    break;
                }
                if (ev.key.repeat) break;
                if (sc == SDL_SCANCODE_F12) { app.shot_request = "kern-vsurface.png"; break; }
                if (sc == SDL_SCANCODE_F11) {
                    app.fullscreen = !app.fullscreen;
                    SDL_SetWindowFullscreen(win, app.fullscreen);
                    break;
                }
                if (sc == SDL_SCANCODE_ESCAPE && (ev.key.mod & SDL_KMOD_CTRL)) { run = false; break; }
                if (sc == SDL_SCANCODE_GRAVE) { app.pad_keys = !app.pad_keys; break; }
                Control c = app.pad_keys ? pad_key(sc) : Control::kControlCount;
                if (c == Control::kControlCount) c = key_control(sc, ev.key.mod & SDL_KMOD_CTRL);
                if (c != Control::kControlCount && app.key_held[sc] == Control::kControlCount) {
                    app.key_held[sc] = c;
                    hold(app, c, is_pad(c) ? 100 : 127);
                }
                break;
            }
            case SDL_EVENT_KEY_UP: {
                // Whatever the key pressed is let go, even if Ctrl or the pad keys changed since.
                Control& c = app.key_held[ev.key.scancode];
                if (c != Control::kControlCount) unhold(app, c);
                c = Control::kControlCount;
                break;
            }
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                // Keys released in another window never arrive here: let go of every key now, so
                // SHIFT or a pad does not stay held.
                for (Control& c : app.key_held)
                    if (c != Control::kControlCount) { unhold(app, c); c = Control::kControlCount; }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                float x, y;
                to_canvas(ev.button.x, ev.button.y, x, y);
                if (ev.button.button == SDL_BUTTON_LEFT && screen_pointer(app, ScreenPointer::Down, x, y)) break;
                const Element* e = hit(app, x, y);
                if (!e) break;
                if (e->shape == Shape::Knob || e->shape == Shape::Jog) {
                    app.drag_knob = knob_index(*e);
                    app.drag_acc = 0;
                    if (e->shape == Shape::Knob) set_hover(app, app.drag_knob);   // the click touches it
                    break;
                }
                if (e->shape == Shape::Fader) {
                    app.fader_drag = true;
                    app.fader = int(std::fmin(127.f, std::fmax(0.f, (x - e->x) / e->w * 127.f)));
                    emit(app, Control::Crossfader, EventKind::Position, app.fader);
                    break;
                }
                const int vel = e->shape == Shape::Pad ? int(127.f - (y - e->y) / e->h * 97.f) : 127;
                if (ev.button.button == SDL_BUTTON_RIGHT) {
                    bool& st = app.sticky[uint16_t(e->control)];
                    st = !st;
                    if (st) hold(app, e->control, vel);
                    else unhold(app, e->control);
                } else if (ev.button.button == SDL_BUTTON_LEFT) {
                    app.mouse_ctl = e->control;
                    app.mouse_pressure = -1;
                    hold(app, e->control, vel);
                }
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (ev.button.button == SDL_BUTTON_LEFT && app.screen_touch) {
                    float x, y;
                    to_canvas(ev.button.x, ev.button.y, x, y);
                    screen_pointer(app, ScreenPointer::Up, x, y);
                    break;
                }
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    if (app.mouse_ctl != Control::kControlCount) unhold(app, app.mouse_ctl);
                    app.mouse_ctl = Control::kControlCount;
                    if (app.drag_knob >= 0 && touch_mod_held(app)) set_hover(app, -1);   // the click's touch ends
                    app.drag_knob = -1;
                    app.fader_drag = false;
                }
                break;
            case SDL_EVENT_MOUSE_MOTION: {
                float x, y;
                to_canvas(ev.motion.x, ev.motion.y, x, y);
                if (app.screen_touch) { screen_pointer(app, ScreenPointer::Move, x, y); break; }
                if (app.drag_knob >= 0) {
                    app.drag_acc += -ev.motion.yrel / app.sx + ev.motion.xrel / app.sx * (app.drag_knob == 8 ? 1.f : 0.f);
                    const int d = int(app.drag_acc / 5.f);
                    if (d) { app.drag_acc -= float(d) * 5.f; turn(app, app.drag_knob, d); }
                    break;
                }
                if (app.fader_drag) {
                    for (const auto& e : app.els)
                        if (e.shape == Shape::Fader) {
                            const int v = int(std::fmin(127.f, std::fmax(0.f, (x - e.x) / e.w * 127.f)));
                            if (v != app.fader) { app.fader = v; emit(app, Control::Crossfader, EventKind::Position, v); }
                        }
                    break;
                }
                if (is_pad(app.mouse_ctl)) {
                    // Dragging on a held pad = poly aftertouch, as the Force sends it (top = 127).
                    for (const auto& el : app.els)
                        if (el.control == app.mouse_ctl) {
                            const int p = int(std::fmin(127.f, std::fmax(0.f, 127.f - (y - el.y) / el.h * 127.f)));
                            if (p != app.mouse_pressure) { app.mouse_pressure = p; emit(app, app.mouse_ctl, EventKind::Pressure, p); }
                        }
                    break;
                }
                const Element* e = hit(app, x, y);
                const int k = e && e->shape == Shape::Knob ? knob_index(*e) : -1;
                // With SHIFT, DELETE or KNOBS held a pass over the knobs touches none; a knob touched
                // before is let go when the mouse leaves it.
                set_hover(app, touch_mod_held(app) && k != app.hover_knob ? -1 : k);
                break;
            }
            case SDL_EVENT_MOUSE_WHEEL: {
                float x, y;
                to_canvas(ev.wheel.mouse_x, ev.wheel.mouse_y, x, y);
                const Element* e = hit(app, x, y);
                if (!e || (e->shape != Shape::Knob && e->shape != Shape::Jog)) break;
                const int k = knob_index(*e);
                app.wheel_acc[k] += ev.wheel.y;
                const int d = int(app.wheel_acc[k]);
                if (d) { app.wheel_acc[k] -= float(d); turn(app, k, d); }
                break;
            }
            default: break;
            }
        }

        app.midi.tick(dt);
        app.link->pump(dt, app.now, app.dec, app.panel, app.midi);
        for (auto& d : app.dec)   // KERN set a Q-Link's counter (PL22): the virtual MCU takes it
            for (int q = 0; q < 8; ++q)
                if (const int v = d.take_qlink_set(q); v >= 0) app.enc.set_qlink(q, uint8_t(v));
        if (app.screen) update_screen(app, vg);
        int fbw, fbh, ww, wh;
        SDL_GetWindowSizeInPixels(win, &fbw, &fbh);
        SDL_GetWindowSize(win, &ww, &wh);
        draw(app, vg, fbw, fbh, ww > 0 ? float(fbw) / float(ww) : 1.f);

        const bool take = (!shot.empty() && frame == shot_frame) || !app.shot_request.empty();
        if (take) {
            const std::string path = !shot.empty() ? shot : app.shot_request;
            std::vector<uint8_t> px(size_t(fbw) * size_t(fbh) * 4), flip(px.size());
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(0, 0, fbw, fbh, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            for (int y = 0; y < fbh; ++y)
                std::memcpy(&flip[size_t(y) * fbw * 4], &px[size_t(fbh - 1 - y) * fbw * 4], size_t(fbw) * 4);
            for (size_t i = 3; i < flip.size(); i += 4) flip[i] = 255;
            if (write_png(path.c_str(), flip.data(), fbw, fbh)) std::printf("kern-vsurface: saved %s (%dx%d)\n", path.c_str(), fbw, fbh);
            else std::fprintf(stderr, "kern-vsurface: could not write %s\n", path.c_str());
            app.shot_request.clear();
            if (!shot.empty()) run = false;
        }
        SDL_GL_SwapWindow(win);
    }
    // Let go of everything still held, so the engine does not keep a stuck hold.
    for (int c = 0; c < int(Control::kControlCount); ++c)
        if (app.holders[c]) { app.holders[c] = 1; unhold(app, Control(c)); }
    set_hover(app, -1);
    nvgDeleteGLES2(vg);
    SDL_GL_DestroyContext(gl);
    SDL_DestroyWindow(win);
    SDL_Quit();
    delete dlink;
    return 0;
}
