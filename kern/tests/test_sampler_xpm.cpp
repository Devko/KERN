// SM32. Hand-built kit metadata and PCM only. No expansion files.
#include <cmath>
#include "engine_check.hpp"
#include "machines/sampler.hpp"

using namespace kern;
using namespace kern::test;

int main() {
    float a[128]{}, b[128]{};
    for (int i = 0; i < 128; ++i) {
        a[i] = float(i) / 128.f;
        b[i] = .125f;
    }
    SampleData ramp{}, flat{};
    ramp.data = a;
    flat.data = b;
    ramp.frames = flat.frames = 128;
    SampleKit kit{};
    auto& pad = kit.notes[43];
    pad.count = 2;
    pad.layers[0] = {&flat, 1, 63, 0.f, 1.f, -1.f};
    pad.layers[1] = {&ramp, 64, 127, 12.f, .5f, 1.f};
    for (int n = 70; n <= 72; ++n) {
        kit.notes[n].count = 4;
        for (auto& layer : kit.notes[n].layers) layer = {&flat, 1, 127, 0.f, .5f, 0.f};
    }
    SampleData parent = flat;
    parent.kit = &kit;
    parent.serial = 28;
    SampleTable table;
    table.slot[7].store(&parent);
    SampleMap map{};
    map.nzones = 1;
    map.zones[0] = kZoneDefault;
    map.zones[0].slot = 7;
    map.zones[0].serial = 28;
    mach::Sampler sampler;
    sampler.init(44100.f);
    sampler.set_table(&table);
    sampler.set_map(map);
    mach::Trig t;
    t.note = 44;
    sampler.trigger(t);
    CHECK(!sampler.active()); // no fallback to the first child
    t.note = 43;
    t.velocity = 63;
    sampler.trigger(t);
    SampleUse use{};
    sampler.add_use(use);
    CHECK(use.has(7));
    float l[128]{}, r[128]{};
    sampler.render_add_stereo(l, r, 16);
    CHECK(l[8] > .05f && std::fabs(r[8]) < 1.e-6f);
    sampler.kill_all();
    t.velocity = 127;
    t.frame = 2;
    sampler.trigger(t);
    sampler.render_add_stereo(l + 16, r + 16, 80);
    CHECK(r[17] == 0.f && std::fabs(l[26]) < 1.e-6f);
    CHECK(std::fabs(r[26] - a[16] * .5f * std::sqrt(2.f)) < 1.e-5f);
    CHECK(!sampler.active()); // one octave up, no transposition by pad number
    t.frame = 0;
    for (t.note = 70; t.note <= 72; ++t.note) {
        sampler.trigger(t);
        CHECK(sampler.budget_voices() == (t.note == 70 ? 4 : 8));
        sampler.render_add_stereo(l + 96 + t.note - 70, r + 96 + t.note - 70, 1);
    }
    CHECK(std::fabs(l[96] - .25f) < 1.e-5f);
    sampler.kill_all();
    PadVoice edits[128]{};
    edits[43].tune = -12;
    edits[43].pan = -63;
    edits[43].flags = 3;
    sampler.kit_pads(edits);
    sampler.kit_trim(.5f);
    t.note = 43;
    t.velocity = 127;
    sampler.trigger(t);
    float pl[128]{}, pr[128]{};
    sampler.render_add_stereo(pl, pr, 32);
    CHECK(std::fabs(pl[16] - a[16] * .25f) < 1.e-5f && std::fabs(pl[16] - pr[16]) < 1.e-5f);
    kit.notes[44].count = 1;
    kit.notes[44].layers[0] = {&flat, 1, 127, 0.f, 1.f, 0.f};
    kit.notes[44].layers[0].choke = 3;
    t.note = 44;
    sampler.trigger(t);
    CHECK(sampler.budget_voices() == 1);
    sampler.kill_all();
    KitSwap swaps[128]{};
    swaps[43] = {8, 90, 127, 123};
    ramp.serial = 123;
    table.slot[8].store(&ramp);
    sampler.kit_swaps(swaps);
    t.note = 43;
    sampler.trigger(t);
    use.clear();
    sampler.add_use(use);
    CHECK(use.has(8) && !use.has(7));
    sampler.kill_all();
    t.velocity = 63;
    sampler.trigger(t);
    use.clear();
    sampler.add_use(use);
    CHECK(!use.has(8) && use.has(7));
    sampler.kill_all();
    t.note = 44;
    kit.keygroup = true;
    flat.has_loop = true;
    flat.loop_start = 8;
    flat.loop_end = 63;
    auto& env = kit.notes[44].layers[0].env;
    env.attack = .25f;
    env.release = 0.f;
    t.held = true;
    sampler.trigger(t);
    sampler.render_add_stereo(pl, pr, 128);
    CHECK(pl[64] > 0 && pl[64] < pl[127]);
    sampler.render_add_stereo(pl, pr, 128);
    CHECK(sampler.active());
    sampler.release(44);
    for (int i = 0; i < 6; ++i) sampler.render_add_stereo(pl, pr, 128);
    CHECK(!sampler.active());
    kit.keygroup = false;
    XpadShape shapes[129]{};
    auto& shape = shapes[70];
    shape.set(7, 9);
    CHECK(shape.mode == 2 && shape.get(7) == 2);
    shape.mode = 1;
    shape.send = 127;
    sampler.kit_shapes(shapes);
    sampler.kit_trim(1.f);
    t.note = 70;
    t.velocity = 127;
    kit.notes[70].count = 2;
    kit.notes[70].layers[1].gain = 1.f;
    float left[128]{}, right[128]{};
    for (int i = 0; i < 3; ++i) {
        sampler.trigger(t);
        CHECK(sampler.budget_voices() == 1);
        sampler.render_add_stereo(left+i, right+i, 1);
        CHECK(sampler.kit_send() && std::fabs(sampler.kit_send()[0] - left[i]) < 1.e-6f);
        sampler.kill_all();
    }
    CHECK(left[0] == left[2] && left[1] > left[0]);
    shape.mode = 2;
    shape.send = 0;
    shape.filter = 127;
    shape.attack = 70;
    shape.release = 1;
    shape.start = 10;
    shape.loop_start = 32;
    shape.loop_end = 96;
    sampler.trigger(t);
    CHECK(sampler.budget_voices() == 1);
    sampler.render_add_stereo(left, right, 128);
    CHECK(!sampler.kit_send() && sampler.active() && left[4] < left[100]);
    sampler.release(70);
    for (int i=0; i<6; i++) sampler.render_add_stereo(left, right, 128);
    CHECK(!sampler.active());
    kit.keygroup = true;
    shapes[128].articulation = 2;
    shapes[128].expression = 127;
    t.velocity = 32;
    sampler.trigger(t);
    sampler.render_add_stereo(left, right, 128);
    CHECK(sampler.active());
    sampler.release_all();
    sampler.kill_all();
    parent.serial++;
    t.note = 43;
    sampler.trigger(t);
    CHECK(!sampler.active());
    return finish("test_sampler_xpm");
}
