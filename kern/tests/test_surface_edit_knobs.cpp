// EDIT over MIXER / MASTER (G8): the SOUND page shows, so the Q-Links and KNOBS address the track's
// banks, not the mixer or master page behind it (the owner, 2026-12-15: after EDIT on the mix screen the
// knobs did nothing useful). A second EDIT tap closes the editor and the mixer page is back as it was.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "core/params.hpp"
#include "surface/core.hpp"
#include "surface/force_map.hpp"
#include "surface/sim_engine.hpp"
#include "personalities/step/open_map.hpp"
#include "ui/app/routing.hpp"

static int g_fail = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using namespace kern;
constexpr uint64_t kMs = 1000000ull;

struct Rig {
    SimEngine eng;
    SurfaceCore core;
    std::vector<Command> cmds;
    uint64_t t = 1000 * kMs;
    uint8_t buf[16384];

    Rig() {
        core.set_sink({this, &Rig::push});
        sync();
    }
    static bool push(void* u, const Command& c) {
        auto* r = static_cast<Rig*>(u);
        r->cmds.push_back(c);
        r->eng.apply(c);
        return true;
    }
    void sync() { core.view(eng.view(), t); }
    void send(Control c, EventKind k, int v, uint64_t dt = 30) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(v);
        uint8_t b[32];
        const int n = encode_input(e, b, sizeof b);
        if (n) core.input_bytes(fmap::kInputPort, b, n, t);
        else core.control(e, t);                       // no Force message (XYFX): on-screen path
        sync();
        t += dt * kMs;
    }
    void press(Control c, int vel = 100) { send(c, EventKind::Press, vel); }
    void release(Control c) { send(c, EventKind::Release, 0); }
    void tap(Control c, int vel = 100) { press(c, vel); release(c); }
    void turn(Control c, int d, uint64_t dt = 200) { send(c, EventKind::Turn, d, dt); }
    void wait(uint64_t ms) { t += ms * kMs; }
    void clear() { cmds.clear(); }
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
    const SurfaceOut& frame() {
        encode_input_panel_output(buf, core.frame(t, buf, sizeof buf));   // the panel takes Q-Link sets
        return core.panel();
    }
    Mode mode() { return core.map().mode(); }
    const SurfaceView& sv() { frame(); return core.surface_view(); }   // as of the last frame
};



static void test_edit_over(Control mode_btn, int page_before, bool master) {
    Rig r;
    r.tap(mode_btn);
    CHECK(r.sv().knob_page == page_before);
    r.tap(Control::Knobs);                       // a bank of the mode's own: SEND A on MIXER, MASTER 2 on MASTER
    const int mix_page = int(r.core.map().mix_page());
    r.tap(Control::Edit);
    CHECK(r.core.map().editor_open());
    CHECK(r.sv().edit && r.sv().knob_page == 0);   // the track's SOUND bank
    CHECK(ui::knob_target(r.sv()) == ui::KnobTarget::TrackParams);   // and the screen's knobs say so too (peek is still MIXER / MASTER)
    r.clear();
    r.turn(qlink(2), 1);
    CHECK(r.count(Cmd::NudgeParam) == 1);          // a sound parameter ...
    CHECK(r.count(Cmd::NudgeLevel) + r.count(Cmd::NudgePan) + r.count(Cmd::NudgeSend) == 0);   // ... not a mixer value
    const int bank = r.core.map().qlink_bank();
    r.tap(Control::Knobs);                         // KNOBS steps the track's banks, not the mixer pages
    CHECK(r.core.map().qlink_bank() != bank);
    CHECK(int(r.core.map().mix_page()) == mix_page);
    CHECK(r.sv().knob_page == 0);
    r.tap(Control::Edit);                          // closes the editor: the mode's own page is back
    CHECK(!r.core.map().editor_open());
    CHECK(r.sv().knob_page == page_before);
    CHECK(ui::knob_target(r.sv()) == (master ? ui::KnobTarget::Master : ui::KnobTarget::Mixer));
}

static void test_edit_over_mixer() { test_edit_over(Control::Mixer, 1, false); }
static void test_edit_over_master() { test_edit_over(Control::Master, 2, true); }

// A tap on the button of the page that is up: MIXER back to LEVEL, MASTER into the effect banks and out.
static void test_tap_again() {
    Rig r;
    r.tap(Control::Mixer);
    r.tap(Control::Knobs);
    r.tap(Control::Knobs);
    CHECK(int(r.core.map().mix_page()) == 2);   // SEND A
    r.tap(Control::Mixer);
    CHECK(r.mode() == Mode::Mixer && int(r.core.map().mix_page()) == 0);
    r.tap(Control::Master);
    CHECK(r.sv().knob_page == 2);
    r.tap(Control::Master);                      // again: RETURN A
    CHECK(r.sv().knob_page == 14 && r.sv().fx_bank == 2);
    r.tap(Control::Master);                      // and out
    CHECK(r.sv().knob_page == 2);
    r.tap(Control::Mixer);                       // a different mode button: no again
    CHECK(r.mode() == Mode::Mixer && r.sv().knob_page == 1);
    r.tap(Control::Edit);                        // the editor up: MIXER only closes it
    r.tap(Control::Knobs);
    r.tap(Control::Mixer);
    CHECK(!r.core.map().editor_open() && int(r.core.map().mix_page()) == 0);
}

static void test_mod_page(Control mode_btn) {
    Rig r;
    if (mode_btn != Control::StepSeq) r.tap(mode_btn);
    r.press(Control::Shift);
    r.tap(Control::Mixer);
    r.release(Control::Shift);
    CHECK(r.sv().knob_page == 16);
}

int main() {
    test_edit_over_mixer();
    test_edit_over_master();
    test_tap_again();
    test_mod_page(Control::StepSeq);
    test_mod_page(Control::Mixer);
    test_mod_page(Control::Master);
    std::printf("test_surface_edit_knobs: %s\n", g_fail ? "FAILED" : "ok");
    return g_fail ? 1 : 0;
}
