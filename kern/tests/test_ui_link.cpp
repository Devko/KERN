// The data path through shared memory, with the demo as the engine: views arrive through the
// seqlocks, touch commands and on-screen control events reach the other side, and an idle engine
// (stopped, nothing moving) does not make the screen redraw. A gone engine detaches at once (UI-7);
// counts and indices are clamped (UI-12). The machine catalogue (14 MR5) is read after attaching and
// when it changes, clamped, and the pages' names fall back to their table without one.
#include <sys/wait.h>
#include <unistd.h>
#include <cstring>
#include "core/machines.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/machines.hpp"
#include "ui/data/demo.hpp"
#include "ui/data/link.hpp"

using namespace kern;
using namespace kern::ui;

namespace {

// UI-7: a crashed engine left ~2 s of dead touch with no overlay (the link waited out a heartbeat
// stall). With the segment's engine process gone it detaches on the first stalled frame, and a
// segment attached after that is read afresh (the surface counter was kept across the detach).
void test_detach_when_the_engine_is_gone() {
    Demo demo;
    demo.set_scripted(false);
    Link link;
    link.attach_local(demo.shm());
    Model m;
    double t = 1.0;
    demo.tick(t);
    link.read(m, t);
    UCHECK(m.engine && m.online);
    const pid_t gone = fork();
    if (gone == 0) _exit(0);
    waitpid(gone, nullptr, 0);
    demo.shm()->header.engine_pid = uint32_t(gone);
    t += 1.0 / 60;
    link.read(m, t);   // no heartbeat since the last frame, and its pid is gone
    UCHECK(!link.attached() && !m.engine && !m.online);

    // The same segment back (a new engine, same surface counter): the surface view is read again.
    demo.shm()->header.engine_pid = 0;
    std::memset(&m.sv, 0x5a, sizeof m.sv);
    link.attach_local(demo.shm());
    link.read(m, t + 1.0 / 60);
    UCHECK(m.engine);
    SurfaceView expected{};
    UCHECK(demo.shm()->surface.read(expected));
    UCHECK(std::memcmp(&m.sv, &expected, sizeof m.sv) == 0);
}

// UI-12: counts and indices from the segment are held to their arrays once, after a good read.
void test_counts_are_clamped() {
    Demo demo;
    demo.set_scripted(false);
    Link link;
    link.attach_local(demo.shm());
    static EngineView v;
    std::memset(&v, 0, sizeof v);
    v.track_count = 200;
    v.selected_track = 250;
    v.tracks[3].length = 99;
    v.proj_count = 200;
    v.proj_current = 120;
    v.chain_len = 255;
    v.arp_held_count = 40;
    v.preset_count = 9999;
    v.preset_current = 4000;
    demo.shm()->engine.write(v);
    SurfaceView sv{};
    v.cycle_steps = 9999;
    v.track_speed[2] = 77;
    v.pattern = 200;
    sv.held_step = 70;          // SQ3: steps 0-63 are real, past that nothing is held
    sv.held_track = 7;
    sv.held_steps_track = 255;
    sv.step_page = 5;
    sv.pattern_bank = 12;
    demo.shm()->surface.write(sv);
    Model m;
    link.read(m, 1.0);
    UCHECK(m.ev.track_count == kMaxTracks && m.ev.selected_track == kMaxTracks - 1);
    UCHECK(m.ev.tracks[3].length == kTrackSteps);
    UCHECK(m.ev.cycle_steps <= kMaxCycle && m.speed(2) == kSpeedX1 && m.ev.pattern < kPatternSlots);
    UCHECK(m.sv.step_page <= 1 && m.sv.pattern_bank < kPatternBanks);
    UCHECK(m.ev.proj_count == kProjectListMax && m.ev.proj_current == 255);
    UCHECK(m.ev.chain_len == kChainLen && m.ev.arp_held_count == sizeof m.ev.arp_notes);
    UCHECK(m.ev.preset_count == kPresetListMax && m.ev.preset_current == -1);
    UCHECK(m.sv.held_step == 255 && m.sv.held_track == 7 && m.sv.held_steps_track == 255);
    v.track_count = 16;
    v.selected_track = 3;
    v.proj_count = 5;
    v.proj_current = 2;
    demo.shm()->engine.write(v);
    link.read(m, 1.1);
    UCHECK(m.ev.selected_track == 3 && m.ev.proj_count == 5 && m.ev.proj_current == 2);
}

// 14 MR5: the demo publishes the registry's catalogue as the engine does; the link reads it once
// after attaching and the pages name machines from it.
void test_catalogue_is_read() {
    Demo demo;
    demo.set_scripted(false);
    Link link;
    link.attach_local(demo.shm());
    Model m;
    UCHECK(m.catalog.generation == 0);
    demo.tick(1.0);
    link.read(m, 1.0);
    UCHECK(m.catalog.generation == 1 && m.catalog.count == kMachineCount);
    for (int i = 0; i < kMachineCount; ++i) {
        const MachineDesc& d = machine_desc(MachineId(i));
        UCHECK(std::strcmp(m.catalog.entries[i].name, d.name) == 0);
        UCHECK(std::strcmp(m.catalog.entries[i].short_name, d.short_name) == 0);
    }
    set_machine_catalog(&m.catalog);
    UCHECK(std::strcmp(machine_label(int(MachineId::Va)), machine_desc(MachineId::Va).name) == 0);   // the engine's name
    UCHECK(std::strcmp(machine_short(int(MachineId::VaPoly)), "VAPL") == 0);
    UCHECK(machines_known() == kMachineCount);
    UCHECK(machine_category(int(MachineId::Sampler)) == int(machine_desc(MachineId::Sampler).category));
    UCHECK(std::strcmp(category_label(machine_category(int(MachineId::Midi))), "SYNTH") == 0);
    UCHECK(machine_tags(int(MachineId::Midi)) == machine_desc(MachineId::Midi).tags);
    UCHECK(std::strcmp(machine_label(200), "?") == 0);
    set_machine_catalog(nullptr);
}

// A new generation is read on the next frame (and reported as a change); an unchanged catalogue
// is not read again. The count is held to the array and every string is terminated.
void test_catalogue_generation_and_clamp() {
    Demo demo;
    demo.set_scripted(false);
    Link link;
    link.attach_local(demo.shm());
    Model m;
    demo.tick(1.0);
    link.read(m, 1.0);
    UCHECK(m.catalog.generation == 1);
    set_machine_catalog(&m.catalog);

    // The consumer cache is not refreshed until a new snapshot is published.
    std::memcpy(m.catalog.entries[0].name, "KEPT", 5);
    link.read(m, 1.0 + 1.0 / 60);
    UCHECK(std::strcmp(machine_label(0), "KEPT") == 0);

    // Generation 2: one more machine, a name renamed.
    static MachineCatalog c;
    machine_catalog(c);
    c.generation = 2;
    std::snprintf(c.entries[kMachineCount].name, kMachineNameLen, "%s", "FM4");
    std::snprintf(c.entries[kMachineCount].short_name, kMachineShortLen, "%s", "FM4");
    std::snprintf(c.entries[0].name, kMachineNameLen, "%s", "BOOM");
    c.count = uint8_t(kMachineCount + 1);
    demo.shm()->catalog.write(c);
    UCHECK(link.read(m, 1.0 + 2.0 / 60));
    UCHECK(m.catalog.generation == 2 && m.catalog.count == kMachineCount + 1);
    UCHECK(std::strcmp(machine_label(0), "BOOM") == 0 && std::strcmp(machine_label(kMachineCount), "FM4") == 0);
    UCHECK(machines_known() == kMachineCount + 1);   // the browser shows them all (14 §7, MR6)

    // A broken or newer engine: a count past the array, names without their terminator.
    c.generation = 3;
    c.count = 200;
    std::memset(c.entries[1].name, 'A', sizeof c.entries[1].name);
    std::memset(c.entries[1].short_name, 'B', sizeof c.entries[1].short_name);
    std::memset(c.category_name[0], 'C', sizeof c.category_name[0]);
    demo.shm()->catalog.write(c);
    link.read(m, 1.0 + 3.0 / 60);
    UCHECK(m.catalog.count == kMaxMachines);
    UCHECK(std::strlen(m.catalog.entries[1].name) == sizeof m.catalog.entries[1].name - 1);
    UCHECK(std::strlen(m.catalog.entries[1].short_name) == sizeof m.catalog.entries[1].short_name - 1);
    UCHECK(std::strlen(m.catalog.category_name[0]) == sizeof m.catalog.category_name[0] - 1);
    UCHECK(machines_known() == kMaxMachines);
    UCHECK(std::strcmp(machine_label(kMachineCount + 3), "?") == 0);
    set_machine_catalog(nullptr);
}

// Without a catalogue (an engine before layout 20, or one still starting: generation 0) the pages
// use the compiled table; attaching to such a segment drops the previous engine's catalogue.
void test_catalogue_fallback() {
    Model m;
    set_machine_catalog(&m.catalog);
    UCHECK(std::strcmp(machine_label(int(MachineId::Va)), "VA MONO") == 0);
    UCHECK(std::strcmp(machine_short(int(MachineId::Va)), "VA MONO") == 0);
    UCHECK(machines_known() == kMachineCount);
    UCHECK(machine_category(int(MachineId::Kick)) == 0 && machine_category(int(MachineId::Sampler)) == 5 && machine_tags(0) == 0);
    UCHECK(std::strcmp(category_label(5), "SAMPLE") == 0 && std::strcmp(category_label(6), "?") == 0);
    m.catalog.count = 3;   // entries but generation 0: not written yet
    std::snprintf(m.catalog.entries[4].name, kMachineNameLen, "%s", "NOPE");
    UCHECK(std::strcmp(machine_label(4), "VA MONO") == 0 && machines_known() == kMachineCount);
    m.catalog = MachineCatalog{};

    Demo demo;
    demo.set_scripted(false);
    Link link;
    link.attach_local(demo.shm());
    demo.tick(1.0);
    link.read(m, 1.0);
    UCHECK(m.catalog.generation == 1 && std::strcmp(machine_label(int(MachineId::Va)), "VA MONO") == 0);

    // Another segment whose engine has not written its catalogue: back to the table.
    Demo old;
    old.set_scripted(false);
    static MachineCatalog empty{};
    old.shm()->catalog.write(empty);
    old.shm()->catalog.seq.store(0);   // simulate the never-published catalogue counter
    link.attach_local(old.shm());
    old.tick(2.0);
    UCHECK(link.read(m, 2.0));
    UCHECK(m.catalog.generation == 0 && std::strcmp(machine_label(int(MachineId::Va)), "VA MONO") == 0);
    // ... and once it writes one, it is read.
    static MachineCatalog c;
    machine_catalog(c);
    old.shm()->catalog.write(c);
    link.read(m, 2.0 + 1.0 / 60);
    UCHECK(m.catalog.generation == 1 && std::strcmp(machine_label(int(MachineId::Va)), "VA MONO") == 0);
    set_machine_catalog(nullptr);
}

}  // namespace

static void test_idle_panel_publications() {
    auto* shm = new ShmLayout{};
    Link link;
    link.attach_local(shm);
    Model m;
    SurfaceView sv{};
    SurfaceOut so{};
    EngineView ev{};
    double now = 1;
    auto publish = [&] {
        shm->header.heartbeat.fetch_add(1);
        ++sv.seq_publish;
        sv.qlink_last_turn_s[0] = float(now + 2);
        ++so.frame;
        so.oled_dirty ^= 1;
        ++ev.viz_seq;
        ++ev.seq_publish;
        shm->surface.write(sv);
        shm->surface_out.write(so);
        shm->engine.write(ev);
        now += 1.0 / 60;
        return link.read(m, now);
    };
    UCHECK(publish());
    for (int i = 0; i < 30; ++i) UCHECK(!publish());
    sv.shift = 1;
    UCHECK(publish() && m.sv.shift);
    so.pads[1].r = 123;
    UCHECK(publish() && m.so.pads[1].r == 123);
    ev.viz_band[0] = -12;
    UCHECK(publish() && m.ev.viz_band[0] == -12);
    delete shm;
}

int main() {
    test_idle_panel_publications();
    test_detach_when_the_engine_is_gone();
    test_counts_are_clamped();
    test_catalogue_is_read();
    test_catalogue_generation_and_clamp();
    test_catalogue_fallback();
    Demo demo;
    demo.set_scripted(false);
    Link link;
    link.attach_local(demo.shm());
    Model m;
    double t = 0;
    auto step = [&](int n) {
        bool ch = false;
        for (int i = 0; i < n; ++i) { t += 1.0 / 60; demo.tick(t); ch = link.read(m, t); }
        return ch;
    };
    step(30);
    UCHECK(m.engine && m.online);
    UCHECK(m.ev.track_count == 16);   // two banks
    UCHECK(m.ev.playing == 1);
    UNEAR(m.ev.bpm, 124, 1e-3);
    UCHECK(std::strcmp(m.ev.tracks[0].name, "KICK") == 0);

    // Touch edit: ToggleStep through ui_to_engine.
    const uint32_t before = m.ev.tracks[2].trig_mask;
    Command c{};
    c.type = Cmd::ToggleStep;
    c.track = 2;
    c.step = 5;
    UCHECK(link.send(c));
    step(2);
    UCHECK((m.ev.tracks[2].trig_mask ^ before) == (1u << 5));

    // On-screen hardware equivalent: Q-Link touch through ui_controls shows in the surface view.
    UCHECK(link.control(qlink(3), EventKind::Touch));
    step(2);
    UCHECK(m.sv.qlink_touched == (1u << 3));
    UCHECK(link.control(qlink(3), EventKind::Untouch));
    UCHECK(link.control(Control::Mixer, EventKind::Press, 127));
    step(2);
    UCHECK(m.sv.qlink_touched == 0);
    UCHECK(m.sv.mode == Mode::Mixer);

    // The playhead advances while playing.
    const double p0 = m.ph.pos();
    step(30);
    UCHECK(m.ph.pos() > p0 + 3.0);

    // Stopped and silent: after the tails decay, reads report no change -> the UI may sleep.
    c = Command{};
    c.type = Cmd::Stop;
    link.send(c);
    step(240);
    int changes = 0;
    for (int i = 0; i < 30; ++i) changes += step(1);
    UCHECK(changes <= 2);   // the CPU figure may tick once
    std::printf("idle frames with changes: %d / 30\n", changes);
    return uitest_result("test_ui_link");
}
