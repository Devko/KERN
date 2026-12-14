// The machine browser on the panel (docs/concept/14-machines.md §7, MR6; browse_pads.hpp): while the
// browser is open the pads are its category and machine levels. Row 1 = FAV, RECENT and the six
// categories; rows 2-8 = the open list's machines (a tap sends BrowseMachine, SHIFT + tap
// FavMachine); the pads open on the track's machine's category, opened from the screen too; LOOP
// is on the SAMPLE pads; SHIFT + jog push stars the preset under the cursor; the pads light the
// track's machine white, a full pool dark; OLED 2 names the machine; a mode button still cancels.
#include <cstdio>
#include <cstring>
#include <vector>
#include "core/machines.hpp"
#include "personalities/step/browse_pads.hpp"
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
namespace bp = kern::step::bpads;

namespace {

Control pad(int n) { return Control(uint16_t(Control::Pad0) + n); }
int cat(MachineId m) { return int(machine_desc(m).category); }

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
        v->tracks[0].machine = uint8_t(MachineId::Kick);
        v->tracks[2].machine = uint8_t(MachineId::Loop);
        v->preset_machine = 0;
        v->preset_count = 3;
        v->preset_factory = 3;
        v->preset_gen = 7;
        v->preset_current = 1;
        v->preset_cursor = 1;
        for (int i = 0; i < 3; i++) std::snprintf(v->preset[i].name, kPresetNameLen, "P%d", i);
        std::memset(v->machine_recent, kRecentNone, sizeof v->machine_recent);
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
    void tap(Control c) { ev(c, EventKind::Press, 100); ev(c, EventKind::Release); }
    void shift_tap(Control c) {
        ev(Control::Shift, EventKind::Press, 127);
        tap(c);
        ev(Control::Shift, EventKind::Release);
    }
    void render() { map.render(out, sv, t); }
    const Command* last(Cmd type) const {
        for (auto it = cmds.rbegin(); it != cmds.rend(); ++it)
            if (it->type == type) return &*it;
        return nullptr;
    }
    int count(Cmd type) const {
        int n = 0;
        for (const Command& c : cmds) n += c.type == type;
        return n;
    }
    int lum(int n) const { return int(out.pads[n].r) + out.pads[n].g + out.pads[n].b; }
    bool oled_lit(int k) const {
        for (int y = 0; y < kOledH; y++)
            for (int x = 0; x < kOledW / 8; x++)
                if (out.oled[k][y][x]) return true;
        return false;
    }
};

void test_logic() {
    bp::Lists l;
    CHECK(bp::tab_of_pad(0) == bp::kTabFav && bp::tab_of_pad(1) == bp::kTabRecent);
    CHECK(bp::tab_of_pad(2) == 0 && bp::tab_of_pad(7) == 5 && bp::tab_of_pad(8) == bp::kNoTab);
    for (int t = -2; t < kMachineCategories; ++t) CHECK(bp::tab_of_pad(bp::pad_of_tab(t)) == t);
    // Every machine is on its category's pads, once, in id order; LOOP and SAMPLER on SAMPLE's.
    int seen[64] = {};
    for (int c = 0; c < kMachineCategories; ++c) {
        uint8_t ms[64];
        const int n = bp::machines_of(c, l, ms, 64);
        CHECK(n <= bp::kMachinePads);
        for (int i = 0; i < n; ++i) {
            seen[ms[i]]++;
            CHECK(cat(MachineId(ms[i])) == c);
            if (i) CHECK(ms[i] > ms[i - 1]);
        }
    }
    for (int m = 0; m < kMachineCount; ++m) CHECK(seen[m] == 1);
    const int smp = cat(MachineId::Loop);
    CHECK(smp == cat(MachineId::Sampler));
    bool loop_found = false;
    for (int p = 8; p < 64; ++p) loop_found |= bp::machine_at(smp, l, p) == int(MachineId::Loop);
    CHECK(loop_found);
    CHECK(bp::machine_at(smp, l, 3) == -1 && bp::machine_at(smp, l, 63) == -1);
    // FAV: starred machines and those with a starred preset; RECENT: newest first.
    CHECK(bp::tab_size(bp::kTabFav, l) == 0 && bp::tab_size(bp::kTabRecent, l) == 0);
    l.fav = 1ull << int(MachineId::Loop);
    l.fav_presets = 1ull << int(MachineId::Kick);
    uint8_t ms[64];
    CHECK(bp::machines_of(bp::kTabFav, l, ms, 64) == 2 && ms[0] == uint8_t(MachineId::Kick) && ms[1] == uint8_t(MachineId::Loop));
    l.recent[0] = uint8_t(MachineId::Midi);
    l.recent[1] = uint8_t(MachineId::Hat);
    CHECK(bp::machines_of(bp::kTabRecent, l, ms, 64) == 2 && ms[0] == uint8_t(MachineId::Midi));
    // Taps: a tab, a pick, a star, nothing on an empty pad.
    bp::TapResult r = bp::tap(0, l, 5, false);
    CHECK(r.what == bp::Tap::Tab && r.tab == 3);
    r = bp::tap(bp::kTabRecent, l, 8, false);
    CHECK(r.what == bp::Tap::Pick && r.machine == int(MachineId::Midi));
    r = bp::tap(bp::kTabRecent, l, 9, true);
    CHECK(r.what == bp::Tap::Star && r.machine == int(MachineId::Hat));
    r = bp::tap(bp::kTabRecent, l, 10, false);
    CHECK(r.what == bp::Tap::None);
    // A view older than v33: no FAV, no RECENT.
    EngineView* old = new EngineView{};
    old->version = 32;
    old->machine_fav = ~0ull;
    CHECK(bp::lists_of(*old).fav == 0);
    delete old;
}

void test_pads() {
    Rig r;
    // Closed: a pad is a step as always.
    r.tap(pad(9));
    CHECK(r.count(Cmd::BrowseMachine) == 0);
    // SHIFT + LOAD opens the browser: the pads open on KICK's category (DRUM).
    r.shift_tap(Control::Load);
    CHECK(r.last(Cmd::PresetBrowse) && r.last(Cmd::PresetBrowse)->a == 1);
    const int toggles = r.count(Cmd::ToggleStep);
    r.render();
    CHECK(r.lum(bp::pad_of_tab(cat(MachineId::Kick))) > r.lum(bp::pad_of_tab(cat(MachineId::Va))));
    CHECK(r.lum(8) > 2 * r.lum(9) && r.lum(9) > 0);   // KICK, the track's: full white; SNARE in DRUM's colour
    CHECK(r.oled_lit(1));   // OLED 2: the machine
    // A machine pad picks: SNARE is DRUM's second.
    r.tap(pad(9));
    const Command* c = r.last(Cmd::BrowseMachine);
    CHECK(c && c->track == 0 && c->a == int(MachineId::Snare));
    CHECK(r.count(Cmd::ToggleStep) == toggles);   // not a step
    // SAMPLE's tab: LOOP is on its pads; a tap picks it.
    r.tap(pad(bp::pad_of_tab(cat(MachineId::Loop))));
    int loop_pad = -1;
    for (int p = 8; p < 64; ++p)
        if (bp::machine_at(cat(MachineId::Loop), bp::Lists{}, p) == int(MachineId::Loop)) loop_pad = p;
    CHECK(loop_pad >= 8);
    r.tap(pad(loop_pad));
    c = r.last(Cmd::BrowseMachine);
    CHECK(c && c->a == int(MachineId::Loop));
    // SHIFT + a machine pad stars it.
    r.shift_tap(pad(loop_pad));
    c = r.last(Cmd::FavMachine);
    CHECK(c && c->a == int(MachineId::Loop));
    // The engine says so: FAV lights, its pad lists LOOP.
    r.v->machine_fav = 1ull << int(MachineId::Loop);
    r.v->machine_full = 1ull << int(MachineId::PolyWerk);
    r.sync();
    r.tap(pad(0));
    r.render();
    CHECK(r.lum(0) > 0 && r.lum(8) > 0 && r.lum(9) == 0);
    r.tap(pad(8));
    CHECK(r.last(Cmd::BrowseMachine)->a == int(MachineId::Loop));
    // A full pool lights dark (POLYWERK on POLY's pads).
    r.tap(pad(bp::pad_of_tab(cat(MachineId::PolyWerk))));
    r.render();
    int pw = -1, vp = -1;
    for (int p = 8; p < 64; ++p) {
        const int m = bp::machine_at(cat(MachineId::PolyWerk), bp::lists_of(*r.v), p);
        if (m == int(MachineId::PolyWerk)) pw = p;
        if (m == int(MachineId::VaPoly)) vp = p;
    }
    CHECK(pw >= 8 && vp >= 8 && r.lum(pw) < r.lum(vp));
    // SHIFT + jog push stars the cursor's preset; the browse stays.
    const int keeps = r.count(Cmd::PresetBrowse);
    r.shift_tap(Control::JogPush);
    c = r.last(Cmd::FavPreset);
    CHECK(c && c->track == 0 && c->a == 1 && c->b == 7);
    CHECK(r.count(Cmd::PresetBrowse) == keeps);
    // A mode button cancels; the pads are steps again.
    r.tap(Control::StepSeq);
    CHECK(r.last(Cmd::PresetBrowse)->a == -1);
    const int picks = r.count(Cmd::BrowseMachine);
    r.tap(pad(9));
    CHECK(r.count(Cmd::BrowseMachine) == picks);
}

void test_from_screen() {
    // Opened on the screen on a LOOP track: the pads open on SAMPLE.
    Rig r;
    r.tap(track_sel(2));
    r.v->selected_track = 2;
    r.v->preset_track = 2;
    r.v->preset_browsing = 1;
    r.sync();
    r.render();
    CHECK(r.lum(bp::pad_of_tab(cat(MachineId::Loop))) > r.lum(bp::pad_of_tab(cat(MachineId::Kick))));
    r.tap(pad(8));   // SAMPLE's first machine: SAMPLER
    const Command* c = r.last(Cmd::BrowseMachine);
    CHECK(c && c->track == 2 && c->a == int(MachineId::Sampler));
    // The engine ends it (KEEP on the screen): pads are the mode's again.
    r.v->preset_browsing = 0;
    r.sync();
    const int picks = r.count(Cmd::BrowseMachine);
    r.tap(pad(8));
    CHECK(r.count(Cmd::BrowseMachine) == picks);
}

}  // namespace

int main() {
    test_logic();
    test_pads();
    test_from_screen();
    std::printf("test_surface_browser: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
