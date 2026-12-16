// Samples from the panel (BACKLOG WM8, 15 SP7's panel part; personalities/step/browse_samples.cpp):
// SHIFT + LOAD on a SAMPLER, LOOP or GRAIN track opens the browser on its SAMPLES level; the jog
// moves through the folder and a file under it is heard (SampleAudition); push opens a folder or
// assigns a file (SampleAssign a = -1), SHIFT + push a folder as zones (SAMPLER only); LEFT goes up
// a folder and, at the top, back to the presets; RIGHT comes back; LOAD and a mode button close
// and stop what is heard. On another machine the jog stays the presets' and LEFT / RIGHT the
// arrows. OLEDs 1 and 3 say the entry and the folder; SurfaceView publishes the level and cursor.
#include <cstdio>
#include <cstring>
#include <vector>
#include "core/favourites.hpp"
#include "core/machines.hpp"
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
        v->version = kViewVersion;
        v->track_count = 8;
        v->queued_pattern = 255;
        v->tracks[0].machine = uint8_t(MachineId::Sampler);
        v->tracks[1].machine = uint8_t(MachineId::Loop);
        v->tracks[2].machine = uint8_t(MachineId::Kick);
        v->preset_count = 3;
        v->preset_gen = 7;
        v->preset_current = 0;
        v->preset_cursor = 0;
        for (int i = 0; i < 3; i++) std::snprintf(v->preset[i].name, kPresetNameLen, "P%d", i);
        v->sample_audition_entry = -1;
        list("", {"DRUMS/", "KEYS/", "Kick.wav", "Snare.wav"});
        std::memset(v->machine_recent, kRecentNone, sizeof v->machine_recent);
        sync();
    }
    ~Rig() { delete v; }
    void list(const char* dir, std::initializer_list<const char*> names) {
        std::snprintf(v->sample_dir, sizeof v->sample_dir, "%s", dir);
        v->sample_gen++;
        v->sample_count = 0;
        for (const char* n : names) {
            SampleEntry& e = v->sample[v->sample_count++];
            const size_t l = std::strlen(n);
            const bool dir_entry = n[l - 1] == '/';
            std::snprintf(e.name, sizeof e.name, "%.*s", int(dir_entry ? l - 1 : l), n);
            e.flags = dir_entry ? kSampleEntryDir : 0;
        }
    }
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
    void jog(int d) { ev(Control::Jog, EventKind::Turn, d); }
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
    bool oled_lit(int k) const {
        for (int y = 0; y < kOledH; y++)
            for (int x = 0; x < kOledW / 8; x++)
                if (out.oled[k][y][x]) return true;
        return false;
    }
    void open(int track) {
        v->selected_track = uint8_t(track);
        v->preset_track = uint8_t(track);
        sync();
        const Control ts = Control(uint16_t(Control::TrackSel1) + track);
        ev(ts, EventKind::Press, 127);
        ev(ts, EventKind::Release);
        shift_tap(Control::Load);
        v->preset_browsing = 1;
        sync();
        render();
    }
};

void test_expansion() {
    Rig r;
    r.open(0);
    r.v->sample[2].flags = kSampleEntryKit | kSampleEntryReadOnly;
    r.sync();
    r.cmds.clear();
    r.jog(2);
    CHECK(r.count(Cmd::SampleAudition) == 0);
    r.tap(Control::JogPush);
    const Command* c = r.last(Cmd::SampleAssign);
    CHECK(c && c->track == 0 && c->param == 2 && c->a == -1);
    // The visible list owns expansion selection. Never assign the folder cursor.
    r.v->xp_filter = 4;
    r.sync();
    r.cmds.clear();
    r.jog(1);
    r.tap(Control::JogPush);
    r.render();
    CHECK(!r.count(Cmd::SampleAssign) && !r.count(Cmd::SampleAudition));
    CHECK(r.sv.xp_turn == 1 && r.sv.xp_push == 1);
    CHECK(r.sv.xp_wheel_gen == r.v->sample_gen && r.sv.xp_wheel_track == 0);
    r.v->xp_filter = 0;
    r.sync();

    // The indexed browser owns its own cursor. No hidden file audition or assignment,
    // even if the surface had been on PRESETS when the touchscreen opened it.
    r.tap(Control::Left);
    r.v->xp_filter = 4;
    r.sync();
    r.cmds.clear();
    r.jog(7);
    r.ev(Control::Shift, EventKind::Press, 127);
    r.jog(-2);
    r.ev(Control::Shift, EventKind::Release);
    r.tap(Control::JogPush);
    r.tap(Control::Right);
    r.tap(Control::Left);
    r.render();
    CHECK(r.sv.xp_turn == uint16_t(-8) && r.sv.xp_push == 2);
    CHECK(r.sv.sample_cursor == -1 && r.sv.browse_samples);
    CHECK(r.cmds.empty());
    r.v->xp_filter = 0;
    r.sync();
    r.jog(1);
    r.render();
    CHECK(r.sv.sample_cursor == 3 && r.count(Cmd::SampleAudition) == 1);
}

void test_sampler() {
    Rig r;
    r.cmds.clear();
    r.open(0);
    CHECK(r.count(Cmd::PresetBrowse) == 1);
    CHECK(r.sv.browse_samples == 1 && r.sv.sample_cursor == 0);
    CHECK(r.oled_lit(0) && r.oled_lit(2));
    // The jog: a folder is quiet, a file is heard once.
    r.cmds.clear();
    r.jog(1);   // KEYS/
    CHECK(r.count(Cmd::SampleAudition) == 0 && r.count(Cmd::PresetStep) == 0);
    r.jog(1);   // Kick.wav
    const Command* c = r.last(Cmd::SampleAudition);
    CHECK(c && c->a == 1 && c->param == 2 && c->b == int(r.v->sample_gen));
    r.render();
    CHECK(r.sv.sample_cursor == 2);
    // Push on a file: it becomes the track's sound.
    r.v->sample_audition = 2;
    r.v->sample_audition_entry = 2;
    r.sync();
    r.tap(Control::JogPush);
    c = r.last(Cmd::SampleAssign);
    CHECK(c && c->track == 0 && c->param == 2 && c->a == -1 && c->b == int(r.v->sample_gen));
    CHECK(r.count(Cmd::PresetBrowse) == 0);   // the browser stays open
    // Back to a folder: the audition stops; push opens it.
    r.cmds.clear();
    r.jog(-2);
    CHECK(r.last(Cmd::SampleAudition) && r.last(Cmd::SampleAudition)->a == 0);
    r.v->sample_audition = 0;
    r.sync();
    r.tap(Control::JogPush);
    c = r.last(Cmd::SampleBrowse);
    CHECK(c && c->a == 1 && c->param == 0);
    CHECK(r.count(Cmd::SampleAssign) == 0);
    // SHIFT + push on a folder: the folder as zones.
    r.cmds.clear();
    r.ev(Control::Shift, EventKind::Press, 127);
    r.tap(Control::JogPush);
    r.ev(Control::Shift, EventKind::Release);
    c = r.last(Cmd::SampleAssign);
    CHECK(c && c->param == 0 && c->a == -1 && r.count(Cmd::SampleBrowse) == 0);
    // The engine opened DRUMS: the cursor starts at its top; LEFT goes up.
    r.list("DRUMS", {"808/", "Clap.wav"});
    r.sync();
    r.render();
    CHECK(r.sv.sample_cursor == 0);
    r.cmds.clear();
    r.tap(Control::Left);
    c = r.last(Cmd::SampleBrowse);
    CHECK(c && c->a == 2);
    // At the top LEFT is the presets: the jog browses presets again; RIGHT comes back.
    r.list("", {"DRUMS/", "KEYS/", "Kick.wav", "Snare.wav"});
    r.sync();
    r.tap(Control::Left);
    r.render();
    CHECK(r.sv.browse_samples == 0 && r.sv.sample_cursor == -1);
    r.cmds.clear();
    r.jog(1);
    CHECK(r.count(Cmd::PresetStep) == 1 && r.count(Cmd::SampleAudition) == 0);
    r.tap(Control::Right);
    r.render();
    CHECK(r.sv.browse_samples == 1);
    // RIGHT on a folder opens it.
    r.cmds.clear();
    r.tap(Control::Right);
    c = r.last(Cmd::SampleBrowse);
    CHECK(c && c->a == 1 && c->param == 0);
    // A mode button cancels and stops what is heard.
    r.v->sample_audition = 2;
    r.sync();
    r.cmds.clear();
    r.tap(Control::StepSeq);
    c = r.last(Cmd::PresetBrowse);
    CHECK(c && c->a == -1);
    CHECK(r.last(Cmd::SampleAudition) && r.last(Cmd::SampleAudition)->a == 0);
}

void test_loop_and_other() {
    Rig r;
    r.open(1);   // LOOP: one file; a folder push opens, SHIFT too
    CHECK(r.sv.browse_samples == 1);
    r.cmds.clear();
    r.ev(Control::Shift, EventKind::Press, 127);
    r.tap(Control::JogPush);
    r.ev(Control::Shift, EventKind::Release);
    CHECK(r.count(Cmd::SampleAssign) == 0 && r.last(Cmd::SampleBrowse) && r.last(Cmd::SampleBrowse)->a == 1);
    // LOAD keeps and closes.
    r.cmds.clear();
    r.tap(Control::Load);
    const Command* c = r.last(Cmd::PresetBrowse);
    CHECK(c && c->a == 0);
    r.render();
    CHECK(r.sv.browse_samples == 0);
    // KICK: the presets, and LEFT / RIGHT are the arrows (no sample command).
    Rig k;
    k.open(2);
    CHECK(k.sv.browse_samples == 0);
    k.cmds.clear();
    k.jog(1);
    CHECK(k.count(Cmd::PresetStep) == 1);
    k.tap(Control::Right);
    k.tap(Control::Left);
    CHECK(k.count(Cmd::SampleBrowse) == 0 && k.count(Cmd::SampleAudition) == 0);
    // A machine change to SAMPLER while browsing moves the panel to the samples.
    k.v->tracks[2].machine = uint8_t(MachineId::Sampler);
    k.sync();
    k.render();
    CHECK(k.sv.browse_samples == 1);
}

void test_unread() {
    Rig r;
    r.v->sample_gen = 0;
    r.v->sample_count = 0;
    r.sync();
    r.cmds.clear();
    r.open(0);
    const Command* c = r.last(Cmd::SampleBrowse);
    CHECK(c && c->a == 0);   // nothing read yet: the folder is read
    CHECK(r.oled_lit(0));
    r.cmds.clear();
    r.jog(1);
    r.tap(Control::JogPush);
    CHECK(r.count(Cmd::SampleAssign) == 0 && r.count(Cmd::SampleAudition) == 0);
}

}  // namespace

int main() {
    test_sampler();
    test_expansion();
    test_loop_and_other();
    test_unread();
    std::printf("test_surface_browse_samples: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
