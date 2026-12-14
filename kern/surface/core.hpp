// KERN: the surface thread's work without the thread: bytes in -> control map -> commands; engine
// view in; panel state and bytes out. SurfaceRuntime (runtime.cpp) drives it from the real ports;
// tests and `kern-vsurface --demo` drive it directly.
//
// Owner: surface agent.
#pragma once
#include <cstdint>
#include "../ipc/surface_out.hpp"
#include "../ipc/views.hpp"
#include "../personalities/step/step_map.hpp"
#include "force_protocol.hpp"

namespace kern {

class SurfaceCore {
public:
    SurfaceCore();
    void set_sink(step::CommandSink s) { map_.set_sink(s); }
    step::StepMap& map() { return map_; }

    void input_bytes(int port, const uint8_t* b, int n, uint64_t now_ns);   // panel MIDI
    void control(const ControlEvent& e, uint64_t now_ns);                   // on-screen presses, replay
    // The panel port failed (read or write error, the device gone): every control the panel holds
    // is released into the map, so nothing stays held while it is away (review SF-3).
    void panel_lost(uint64_t now_ns);
    // kern-ui went away or restarted: the same for what the screen holds (review SF-4).
    void screen_lost(uint64_t now_ns);
    void view(const EngineView& v, uint64_t now_ns) { map_.on_view(v, now_ns); }

    // Renders the panel for now_ns and encodes what changed. Returns the byte count in out.
    int frame(uint64_t now_ns, uint8_t* out, int cap);
    // Everything dark: pads black, LEDs off, OLEDs blank. Returns the byte count.
    int clear(uint8_t* out, int cap);
    void repaint_all() { enc_.invalidate(); }
    // The panel port (re)opened: Q-Link references restart (no jump from a value reached while
    // closed) and the next frames repaint everything.
    void port_opened() { in_.reset_references(); enc_.invalidate(); }
    void resend_all() { enc_.invalidate(); }   // next frames repaint pads, LEDs and OLEDs in full
    void set_oled_limit(int frames_per_s) { enc_.set_oled_limit(frames_per_s); }   // A47; 0 = none

    const SurfaceOut& panel() const { return out_; }
    const SurfaceView& surface_view() const { return sv_; }
    const ForceInputDecoder& decoder() const { return in_; }
    uint32_t events() const { return events_; }

private:
    step::StepMap map_;
    ForceInputDecoder in_;
    ForceOutputEncoder enc_;
    SurfaceOut out_;
    SurfaceView sv_;
    uint32_t events_ = 0;
    // What each source holds down (Press .. Release, Touch .. Untouch), so one control held from
    // both the panel and the screen is one hold to the map: the second press and the first
    // release are not passed on (a panel + screen double press left XY FX on, review SF-4).
    static constexpr int kWords = (int(Control::kControlCount) + 63) / 64;
    struct Held {
        uint64_t press[kWords] = {}, touch[kWords] = {};
    };
    Held panel_held_, screen_held_;
    void route(const ControlEvent& e, uint64_t now_ns, Held& mine, const Held& other);
    void release_all(Held& h, const Held& other, uint64_t now_ns);
};

}  // namespace kern
