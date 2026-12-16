// For the separate sampler studio tree only. One sample shared by overlapping notes.
#include <cstdio>
#include <initializer_list>
#include "machines/sampler.hpp"
using namespace kern;

static float strike(int offset) {
    float source[1024];
    for (auto& f : source) f = .25f;
    SampleData s{};
    s.data = source;
    s.frames = 1024;
    s.rate = 44100;
    SampleKit kit{};
    kit.keygroup = true;
    for (int n : {60,61}) {
        auto& pad = kit.notes[n];
        pad.count = 1;
        pad.layers[0] = {&s, 1, 127, float(n-60), 1.f, 0.f};
        pad.layers[0].env.attack = .4f;
    }
    SampleData parent = s;
    parent.kit = &kit;
    parent.serial = 9;
    SampleTable table;
    table.slot[1].store(&parent);
    SampleMap map{};
    map.nzones = 1;
    map.zones[0] = kZoneDefault;
    map.zones[0].slot = 1;
    map.zones[0].serial = 9;
    mach::Sampler sampler;
    sampler.init(44100.f);
    sampler.set_table(&table);
    sampler.set_map(map);
    KeyPerformance perf{};
    perf.mode = 2;
    sampler.key_performance(&perf);
    mach::Trig t;
    t.note = 60;
    t.velocity = 127;
    sampler.trigger(t);
    float block[64]{};
    for (int i = 0; i < 6; ++i) sampler.render_add(block,64);
    ++t.note;
    t.frame = offset;
    sampler.trigger(t);
    sampler.render_add(block,64);
    float tail[64]{};
    sampler.render_add(tail,64);
    return tail[48+offset]; // same elapsed time from the second strike
}
int main() {
    std::printf("legato: frame 0 = %.5f, frame 1 = %.5f\n", strike(0), strike(1));
}
