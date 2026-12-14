// KERN UI: the demo source (`kern-ui --demo`). Synthesizes a believable EngineView / SurfaceView /
// SurfaceOut into a private ShmLayout: a 124 bpm groove on 8 tracks, a pattern queued every 8 bars,
// Q-Links touched and turned, mutes, a held step with a lock, SHIFT, mode changes and a scene morph,
// on a 117 s script (64 s of performance, the cancels, the panel pages' blocks) that loops. It also consumes the UI's Commands and ControlEvents, so tapping
// the screen in the demo does what it would do with the engine. Deterministic in `t`, so
// screenshots at a given time are reproducible.
#pragma once
#include <cstdint>
#include "ipc/shm.hpp"

namespace kern::ui {

class Demo {
public:
    Demo();
    ~Demo();
    ShmLayout* shm() { return shm_; }
    // Pins the hardware mode (and EDIT) so one page stays up: "perform", "step", "sound", "mixer",
    // "chain". "start", "recover" and "restart" are the power-on variants instead: stopped, the start
    // card, PLAY at 3.2 s ("recover": after an unclean end, an autosave on offer; "restart": the engine
    // came back after a crash, the restart card). False for an unknown name.
    bool pin_page(const char* name);
    void set_scripted(bool on) { scripted_ = on; }
    // Advances the synthetic engine and surface to time t (seconds, monotonic) and publishes.
    void tick(double t);
    struct State;   // demo.cpp (public: its helpers there take it)

private:
    void script(double t0, double t1);
    void apply_command(const Command& c);
    void apply_control(const ControlEvent& e);
    void publish(double t);
    void live_rows(const State& s, EngineView& ev, double t);
    ShmLayout* shm_ = nullptr;
    State* s_ = nullptr;
    bool scripted_ = true;
    int pinned_ = -1;
    int boot_ = 0;         // 1 start, 2 recover, 3 restart (pin_page)
    bool booted_ = false;  // PLAY pressed
    double boot_t0_ = 0;
};

}  // namespace kern::ui
