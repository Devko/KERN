// Presets on the panel (docs/concept/13-presets.md §5): - / + step the selected track's presets
// (SHIFT: categories) in every mode; SHIFT + LOAD opens the browser, where the jog loads, jog push or
// LOAD keeps, a mode button cancels and SAVE saves a user preset; the browser follows the engine
// (opened on the screen, ended by a track change); OLED 1 names the preset while browsing.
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
        v->preset_machine = 0;
        v->preset_count = 3;
        v->preset_factory = 2;
        v->preset_ncat = 2;
        v->preset_gen = 5;
        v->preset_current = 1;
        std::snprintf(v->preset_cat[0], kPresetCatLen, "CLASSIC");
        std::snprintf(v->preset_cat[1], kPresetCatLen, "TECHNO");
        const char* names[3] = {"909", "TECHNO", "MY KICK"};
        for (int i = 0; i < 3; i++) {
            std::snprintf(v->preset[i].name, kPresetNameLen, "%s", names[i]);
            v->preset[i].category = uint8_t(i == 0 ? 0 : 1);
        }
        v->preset[2].flags = kPresetEntryUser;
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
    void shift_tap(Control c) {
        ev(Control::Shift, EventKind::Press, 127);
        tap(c);
        ev(Control::Shift, EventKind::Release);
    }
    void jog(int d) { ev(Control::Jog, EventKind::Turn, d); }
    void render() { map.render(out, sv, t); }
    int count(Cmd type) const {
        int n = 0;
        for (const Command& c : cmds) n += c.type == type;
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
};

void test_minus_plus() {
    Rig r;
    r.tap(track_sel(2));   // select track 3
    r.tap(Control::Plus);
    const Command* c = r.last(Cmd::PresetStep);
    CHECK(c && c->track == 2 && c->a == 1 && c->param == 0);
    r.tap(Control::Minus);
    c = r.last(Cmd::PresetStep);
    CHECK(c && c->a == -1 && c->param == 0);
    r.shift_tap(Control::Plus);
    c = r.last(Cmd::PresetStep);
    CHECK(c && c->a == 1 && c->param == 1);
    // The same in another mode, and LOAD alone still opens the project list.
    r.tap(Control::Mixer);
    r.tap(Control::Plus);
    CHECK(r.count(Cmd::PresetStep) == 4);
    r.tap(Control::Load);
    CHECK(r.map.mode() == Mode::Menu);
    CHECK(r.count(Cmd::PresetBrowse) == 0);
}

void test_browser() {
    Rig r;
    r.shift_tap(Control::Load);
    const Command* c = r.last(Cmd::PresetBrowse);
    CHECK(c && c->a == 1 && c->track == 0);
    CHECK(r.map.mode() == Mode::StepSeq);
    // The engine has not answered yet: the jog already browses.
    r.jog(2);
    CHECK(r.count(Cmd::PresetStep) == 2 && r.count(Cmd::SelectTrack) == 0);
    r.jog(-1);
    c = r.last(Cmd::PresetStep);
    CHECK(c && c->a == -1 && c->param == 0 && c->step == 1);   // the browser's jog (LV27)
    r.v->preset_browsing = 1;
    r.sync();
    // OLED 1 names the preset; the others keep their knobs.
    r.render();
    CHECK(r.oled_lit(0));
    // SAVE while browsing: a user preset, not the project.
    r.tap(Control::Save);
    c = r.last(Cmd::PresetSave);
    CHECK(c && c->a == 1 && c->track == 0);
    CHECK(r.count(Cmd::ProjectSave) == 0);
    // Jog push loads the cursor's preset (LV27), or keeps on the loaded one; the engine closes the
    // browser and the jog selects tracks again.
    r.tap(Control::JogPush);
    c = r.last(Cmd::PresetBrowse);
    CHECK(c && c->a == 2);
    r.v->preset_browsing = 0;
    r.sync();
    r.jog(1);
    CHECK(r.count(Cmd::SelectTrack) == 1);
    // A mode button cancels, and stays in the mode it was.
    r.shift_tap(Control::Load);
    r.v->preset_browsing = 1;
    r.sync();
    r.tap(Control::Mixer);
    c = r.last(Cmd::PresetBrowse);
    CHECK(c && c->a == -1);
    CHECK(r.map.mode() == Mode::StepSeq);
    // LAUNCH is a mode button too (binding review 2026-12-13: it switched to CLIP with the browser open).
    r.v->preset_browsing = 0;
    r.sync();
    r.shift_tap(Control::Load);
    r.v->preset_browsing = 1;
    r.sync();
    const int cancels = int(r.count(Cmd::PresetBrowse));
    r.tap(Control::LaunchMode);
    c = r.last(Cmd::PresetBrowse);
    CHECK(c && c->a == -1 && int(r.count(Cmd::PresetBrowse)) == cancels + 1);
    CHECK(r.map.mode() == Mode::StepSeq);
    // LOAD loads the cursor's preset and keeps.
    r.v->preset_browsing = 0;
    r.sync();
    r.shift_tap(Control::Load);
    const size_t before = r.cmds.size();
    r.tap(Control::Load);
    CHECK(r.cmds.size() == before + 2 && r.cmds[before].type == Cmd::PresetBrowse && r.cmds[before].a == 2);
    c = r.last(Cmd::PresetBrowse);
    CHECK(c && c->a == 0);
    // While playing on a heard track OLED 1 shows the cursor (a PUSH chip).
    r.v->preset_browsing = 1;
    r.v->preset_quiet = 1;
    r.v->preset_cursor = 2;
    r.sync();
    r.render();
    CHECK(r.oled_lit(0));
    CHECK(r.map.mode() == Mode::StepSeq);
}

void test_follows_engine() {
    Rig r;
    // Opened from the screen: the jog browses.
    r.v->preset_browsing = 1;
    r.sync();
    r.jog(1);
    CHECK(r.count(Cmd::PresetStep) == 1);
    // Ended by the engine (another track selected): the jog selects tracks again.
    r.v->preset_browsing = 0;
    r.sync();
    r.jog(1);
    CHECK(r.count(Cmd::PresetStep) == 1 && r.count(Cmd::SelectTrack) == 1);
}

}  // namespace

int main() {
    test_minus_plus();
    test_browser();
    test_follows_engine();
    std::printf("test_surface_presets: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
