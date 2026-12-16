// Host-only diagnostic. Run in an isolated tree as described in audio-live.md.
#include <cmath>
#include <memory>
#include "engine_check.hpp"
#include "machines/sampler.hpp"
using namespace kern;
using namespace kern::test;

static void saved(const Project& p, const char* label) {
    auto buf = std::make_unique<uint8_t[]>(kProjectFileMax);
    auto q = std::make_unique<Project>();
    const auto n = project_bytes(p, buf.get());
    CHECK(n && project_read(*q, buf.get(), n));
    auto& sc = q->scenes[0];
    std::printf("%s kit=%d insert=%d side=%d autoPoints=%d sceneFX=%d/%d/%d\n", label,
        q->kit_live, q->tracks[0].fx[0].type, q->xf_side[0], q->song_auto.lane[0].n,
        sc.fx_mask[0], sc.fx_type[0][0], sc.fx_val[0][0]);
}

static void snapshot() {
    auto p = std::make_unique<Project>();
    factory_project(*p);
    p->kit_live = 3;
    p->bank_kit[0] = 3;
    p->xf_side[0] = 2;
    p->chain_len = 1;
    p->chain[0] = 0;
    CHECK(auto_put(*auto_take(p->song_auto, 0), 0, 150));
    auto& sc = p->scenes[0];
    p->tracks[0].fx[0].type = sc.fx_type[0][0] = uint8_t(mach::FxType::drive);
    sc.fx_mask[0] = 1;
    sc.fx_val[0][0] = 95;
    auto e = std::unique_ptr<Engine>(make_engine());
    e->set_project(*p);
    run_blocks(*e, 1);
    saved(e->project(), "direct");
    e->command(cmd(Cmd::Save, 0, 0, 0, 2));
    run_blocks(*e, 40);
    StorageRequest req{};
    CHECK(e->to_storage.pop(req) && req.op == StorageOp::Save);
    saved(e->storage_project(), "engine");
    std::printf("tracks=%d kits=%d slots=%zu nonlive-kits=%zu motion=%zu pool-run=%zu\n",
        kMaxTracks, kKits, sizeof(TrackSlot)*kMaxTracks*kPatternSlots,
        sizeof(Track)*kMaxTracks*(kKits-1), sizeof(MotionStore), sizeof(StepPage)*kStepPages/16);
}

static void clock_guard(int wait) {
    auto e = std::unique_ptr<Engine>(make_engine());
    e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockFollow));
    for (int i = 0; i < 10; ++i) {
        run_blocks(*e, 14);
        e->command(cmd(Cmd::MidiClockIn, 0, 0, 0, 0xF8, 1000000+i*20833));
    }
    run_blocks(*e, wait);
    e->command(cmd(Cmd::Play));
    run_blocks(*e, 1);
    std::printf("FOLLOW: PLAY after %d blocks -> playing=%d\n", wait, int(e->playing()));
}

static void panic_ring() {
    auto e = std::unique_ptr<Engine>(make_engine());
    MidiMsg m{{0x90, 60, 127}, 3};
    int queued = 0, panic_cc = 0;
    while (e->midi_out.push(m)) ++queued;
    e->command(cmd(Cmd::Panic));
    while (e->midi_out.pop(m)) if ((m.b[0] & 0xf0) == 0xb0) ++panic_cc;
    std::printf("queue=%d panic-CC=%d dropped=%u\n", queued, panic_cc, e->midi_dropped());
}

static void sampler_alias() {
    float source[4096];
    for (int i = 0; i < 4096; ++i) source[i] = .5f * std::sin(6.283185307179586*16000*i/44100.);
    SampleData s{};
    s.data = source;
    s.frames = 4096;
    s.rate = 44100;
    s.serial = 9;
    SampleTable table;
    table.slot[1].store(&s);
    SampleMap map{};
    map.nzones = 1;
    map.zones[0] = kZoneDefault;
    map.zones[0].slot = 1;
    map.zones[0].serial = 9;
    map.zones[0].root = 60;
    mach::Sampler sampler;
    sampler.init(44100.f);
    sampler.set_table(&table);
    sampler.set_map(map);
    for (int note : {60,72}) {
        sampler.kill_all();
        mach::Trig t;
        t.note = uint8_t(note);
        t.velocity = 127;
        sampler.trigger(t);
        float audio[1024]{};
        for (int i = 0; i < 1024; i += 64) sampler.render_add(audio+i,64);
        double x = 0, y = 0;
        const int hz = note == 60 ? 16000 : 12100;
        for (int i = 128; i < 1010; ++i) {
            double phase = 6.283185307179586*hz*i/44100.;
            x += audio[i]*std::sin(phase);
            y += audio[i]*std::cos(phase);
        }
        std::printf("note=%d frequency=%d amplitude=%.5f\n", note, hz, 2.*std::hypot(x,y)/882.);
    }
}

int main() {
    snapshot();
    clock_guard(0);
    clock_guard(1);
    panic_ring();
    sampler_alias();
    return finish("audio-live-probe");
}
