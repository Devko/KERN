// The drum rack (docs/concept/55-drum-rack.md): a kit from a folder of unnamed hits, the pad fields on the
// SAMPLER's voice (tune, level, pan, decay, start, play, choke), the project file's pad trailer, and the
// engine's folder-to-pads assign, RackPad command and its undo.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "core/machines.hpp"
#include "core/params.hpp"
#include "core/project_samples.hpp"
#include "core/projfile.hpp"
#include "core/sample_data.hpp"
#include "core/sample_zones.hpp"
#include "core/undo.hpp"
#include "engine/machine_bank.hpp"
#include "engine/samples.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"
#include "ipc/views.hpp"
#include "machines/sampler.hpp"

using namespace kern;
using namespace kern::test;

namespace {

bool near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

std::vector<uint8_t> wav16(const std::vector<float>& v, int rate = 44100) {
    std::vector<uint8_t> b;
    auto u16 = [&](uint32_t x) { b.push_back(uint8_t(x)); b.push_back(uint8_t(x >> 8)); };
    auto u32 = [&](uint32_t x) { u16(x & 0xFFFF); u16(x >> 16); };
    auto id = [&](const char* s) { for (int i = 0; i < 4; i++) b.push_back(uint8_t(s[i])); };
    const uint32_t n = uint32_t(v.size());
    id("RIFF"); u32(36 + 2 * n); id("WAVE");
    id("fmt "); u32(16); u16(1); u16(1); u32(uint32_t(rate)); u32(uint32_t(rate) * 2); u16(2); u16(16);
    id("data"); u32(2 * n);
    for (float x : v) u16(uint16_t(int16_t(std::lround(x * 32767.0f))));
    return b;
}

std::vector<float> sine(int frames, float w, float amp = 0.5f) {
    std::vector<float> v;
    for (int i = 0; i < frames; i++) v.push_back(amp * std::sin(float(i) * w));
    return v;
}

// A SAMPLER voice as a rack, with `pads` samples in the bank at slots 0.. and notes 36...
struct Rig {
    SampleStore store;
    mach::Sampler sm;
    mach::TrackParams p{};
    SampleMap map{};
    Rig() {
        sm.set_rack(true);
        sm.init(44100.0f);
        sm.set_table(&store.table());
        p.v[0] = 64; p.v[1] = 64; p.v[11] = 0; p.v[26] = 127; p.v[27] = 0;
        sm.prepare(p);
    }
    void pad(int n, const std::vector<float>& v) {
        const std::vector<uint8_t> f = wav16(v);
        CHECK(store.load_memory(n, f.data(), f.size(), "t") == SampleLoad::Ok);
        SampleZone z = kZoneDefault;
        z.slot = uint8_t(n);
        z.root = uint8_t(kRackFirstNote + n);
        z.key_lo = z.key_hi = z.root;
        map.zones[map.nzones++] = z;
        sm.set_map(map);
    }
    void edit(int n, int field, int value) {
        CHECK(pad_field_set(map.zones[n], field, value));
        sm.set_map(map);
    }
    void note(int n, int vel = 127, uint32_t gate = 0) {
        mach::Trig t;
        t.note = uint8_t(n);
        t.velocity = uint8_t(vel);
        t.gate_frames = gate;
        sm.trigger(t);
    }
    void run(std::vector<float>& l, std::vector<float>& r, int n) {
        l.assign(size_t(n), 0.0f);
        r.assign(size_t(n), 0.0f);
        for (int at = 0; at < n; at += 64) {
            const int k = n - at < 64 ? n - at : 64;
            sm.render_add_stereo(l.data() + at, r.data() + at, k);
        }
    }
};

float rms(const std::vector<float>& v, int from, int to) {
    double s = 0;
    for (int i = from; i < to; i++) s += double(v[size_t(i)]) * double(v[size_t(i)]);
    return float(std::sqrt(s / double(to - from)));
}
int last_nonzero(const std::vector<float>& v) {
    int last = -1;
    for (size_t i = 0; i < v.size(); i++) if (v[i] != 0.0f) last = int(i);
    return last;
}

void test_kit_zones() {
    static const char* names[] = {"01 Kick.wav", "02 Snare.wav", "03 Clap.wav", "04 Hat Closed.wav",
                                  "05 Hat Open.wav", "06 Tom.wav", "07 Rim.wav", "08 Perc.wav"};
    ZoneFile f[8];
    for (int i = 0; i < 8; i++) f[i] = ZoneFile{uint8_t(10 + i), -1, names[i]};
    SampleMap m;
    CHECK(sample_zones_from_files(f, 8, m) == 0 && m.nzones == 8);
    for (int i = 0; i < 8; i++) {
        const SampleZone& z = m.zones[i];
        CHECK(z.slot == 10 + i && z.root == kRackFirstNote + i && z.key_lo == z.root && z.key_hi == z.root);
        CHECK(z.vel_lo == 1 && z.vel_hi == 127);
        CHECK(sample_zone_pad(m, kRackFirstNote + i) == i);
    }
    CHECK(sample_zone_pad(m, 60) == -1 && sample_zone_pad(m, kRackFirstNote + 8) == -1);
    // The two hats share choke group 1, the rest none.
    for (int i = 0; i < 8; i++) CHECK(pad_field_get(m.zones[i], kPadFChoke) == (i == 3 || i == 4 ? 1 : 0));
    // 20 files: 16 pads, 4 left out. One file: the old behaviour (C3, every key). Named files: the old behaviour.
    ZoneFile many[20];
    static char nm[20][16];
    for (int i = 0; i < 20; i++) {
        std::snprintf(nm[i], sizeof nm[i], "hit %02d.wav", i);
        many[i] = ZoneFile{uint8_t(i), -1, nm[i]};
    }
    CHECK(sample_zones_from_files(many, 20, m) == 4 && m.nzones == 16 && m.zones[15].root == kRackFirstNote + 15);
    const ZoneFile one[] = {{3, -1, "break.wav"}};
    CHECK(sample_zones_from_files(one, 1, m) == 0 && m.zones[0].root == 60 && m.zones[0].key_hi == 127);
    const ZoneFile named[] = {{1, -1, "Keys C3.wav"}, {2, -1, "Keys C4.wav"}, {3, -1, "noise.wav"}};
    CHECK(sample_zones_from_files(named, 3, m) == 1 && m.nzones == 2 && m.zones[0].root == 60);
}

void test_labels() {
    char o[8];
    rack_pad_label("KERN Factory/Kit/03 Hat Closed.wav", o);
    CHECK(std::strcmp(o, "HAT CL") == 0);
    rack_pad_label("01 Kick.wav", o);
    CHECK(std::strcmp(o, "KICK") == 0);
    rack_pad_label("Kit/08-Perc 2.WAV", o);
    CHECK(std::strcmp(o, "PERC 2") == 0);
    rack_pad_label("Kit/12.wav", o);   // nothing but a number: no name
    CHECK(o[0] == 0);
}

void test_pad_fields() {
    SampleZone z = kZoneDefault;
    CHECK(pad_is_default(z));
    CHECK(pad_field_set(z, kPadFTune, 99) && z.pad.tune == 24);
    CHECK(pad_field_set(z, kPadFFine, -99) && z.pad.fine == -50);
    CHECK(pad_field_set(z, kPadFLevel, -99) && z.pad.level == -24);
    CHECK(pad_field_set(z, kPadFPan, 99) && z.pad.pan == 63);
    CHECK(pad_field_set(z, kPadFDecay, 500) && z.pad.decay == 127);
    CHECK(pad_field_set(z, kPadFChoke, 3) && pad_field_get(z, kPadFChoke) == 3);
    CHECK(pad_field_set(z, kPadFChoke, 99) && pad_field_get(z, kPadFChoke) == kPadChokeGroups);
    CHECK(pad_field_set(z, kPadFPlay, 2) && pad_field_get(z, kPadFPlay) == 2 && pad_field_get(z, kPadFChoke) == kPadChokeGroups);
    CHECK(pad_field_set(z, kPadFPlay, 1) && pad_field_get(z, kPadFPlay) == 1);
    CHECK(!pad_field_set(z, 99, 0) && !pad_is_default(z));
    z.pad = PadVoice{};
    CHECK(pad_is_default(z));
}

void test_voice() {
    Rig g;
    g.pad(0, sine(2000, 0.05f));   // note 36
    g.pad(1, sine(2000, 0.05f));   // note 37
    std::vector<float> l, r;
    // A pad plays at its own pitch whatever the note's number, and only its own note.
    g.note(36);
    g.run(l, r, 2100);
    CHECK(last_nonzero(l) > 1990 && last_nonzero(l) < 2010);
    CHECK(near(l[100], 0.5f * std::sin(100 * 0.05f), 0.01f) && l[100] == r[100]);
    g.note(50);   // no pad on it
    CHECK(!g.sm.active());
    const float base = rms(l, 0, 1500);

    // TUNE +12: twice as fast, half as long.
    g.edit(0, kPadFTune, 12);
    g.note(36);
    g.run(l, r, 2100);
    CHECK(last_nonzero(l) > 980 && last_nonzero(l) < 1010);
    // FINE alone moves it less than a semitone.
    g.edit(0, kPadFTune, 0);
    g.edit(0, kPadFFine, 50);
    g.note(36);
    g.run(l, r, 2100);
    CHECK(last_nonzero(l) > 1900 && last_nonzero(l) < 1990);
    g.edit(0, kPadFFine, 0);

    // LEVEL -6 dB about halves it, +6 doubles it.
    g.edit(0, kPadFLevel, -6);
    g.note(36);
    g.run(l, r, 2100);
    CHECK(near(rms(l, 0, 1500) / base, 0.5f, 0.02f));
    g.edit(0, kPadFLevel, 6);
    g.note(36);
    g.run(l, r, 2100);
    CHECK(near(rms(l, 0, 1500) / base, 2.0f, 0.04f));
    g.edit(0, kPadFLevel, 0);

    // PAN: hard left leaves the right side silent, the middle keeps both sides equal and at level.
    g.edit(0, kPadFPan, -63);
    g.note(36);
    g.run(l, r, 2100);
    CHECK(rms(r, 0, 1500) < 1e-4f && rms(l, 0, 1500) > 1.3f * base);
    g.edit(0, kPadFPan, 63);
    g.note(36);
    g.run(l, r, 2100);
    CHECK(rms(l, 0, 1500) < 1e-4f && rms(r, 0, 1500) > 1.3f * base);
    g.edit(0, kPadFPan, 0);
    g.note(36);
    g.run(l, r, 2100);
    CHECK(near(rms(l, 0, 1500), base, 1e-4f) && near(rms(r, 0, 1500), base, 1e-4f));

    // DECAY shortens the hit: about 10 ms .. 2.6 s to -60 dB; 1 is the fastest.
    g.edit(0, kPadFDecay, 1);
    g.note(36);
    g.run(l, r, 2100);
    CHECK(rms(l, 0, 200) > 0.05f && rms(l, 1000, 2000) < 0.001f);
    g.edit(0, kPadFDecay, 0);

    // START: begins half way in.
    g.edit(0, kPadFStart, 64);
    g.note(36);
    g.run(l, r, 2100);
    CHECK(last_nonzero(l) > 980 && last_nonzero(l) < 1020);
    g.edit(0, kPadFStart, 0);

    // REVERSE plays it backwards: the first frame heard is the sample's last.
    g.edit(0, kPadFPlay, 2);
    g.note(36);
    g.run(l, r, 2100);
    CHECK(near(l[200], 0.5f * std::sin(float(1999 - 200) * 0.05f), 0.02f));
    g.edit(0, kPadFPlay, 0);

    // A one-shot pad ignores the note's end, a GATE pad stops with it.
    g.note(36, 127, 100);
    g.run(l, r, 64);
    g.sm.release(36);
    g.run(l, r, 2100);
    CHECK(last_nonzero(l) > 1900);
    g.edit(0, kPadFPlay, 1);
    g.note(36, 127, 100);
    g.run(l, r, 64);
    g.sm.release(36);
    g.run(l, r, 2100);
    CHECK(last_nonzero(l) < 600);
    g.edit(0, kPadFPlay, 0);

    // CHOKE: pad 2 (the open hat) is cut by pad 1 (the closed one) in the same group, not by a pad in no group.
    g.edit(0, kPadFChoke, 2);
    g.edit(1, kPadFChoke, 2);
    g.note(37);
    g.run(l, r, 256);
    CHECK(rms(l, 100, 256) > 0.1f);
    g.note(36);
    g.run(l, r, 1000);   // pad 2 fades in 2 ms and is gone; pad 1 plays on
    CHECK(g.sm.budget_voices() == 1);
    g.edit(1, kPadFChoke, 0);
    g.note(37);
    g.note(36);   // pad 2 is in no group: pad 1 cuts nothing
    g.run(l, r, 64);
    CHECK(g.sm.budget_voices() == 2);
    g.edit(0, kPadFChoke, 0);

    // A chord of pads plays them together; the track's knobs do not move the pads' own fields.
    g.sm.kill_all();
    g.note(36);
    g.note(37);
    CHECK(g.sm.budget_voices() == 2);
    // The SAMPLER (not a rack) is untouched by all of it: its zones' pad fields are ignored.
    mach::Sampler plain;
    plain.init(44100.0f);
    plain.set_table(&g.store.table());
    mach::TrackParams tp{};
    tp.v[0] = 64; tp.v[1] = 64; tp.v[9] = 127; tp.v[11] = 0; tp.v[26] = 127;
    plain.prepare(tp);
    SampleMap pm{};
    pm.nzones = 1;
    pm.zones[0] = kZoneDefault;
    pm.zones[0].slot = 0;
    pm.zones[0].pad.level = -24;
    pm.zones[0].pad.pan = -63;
    pm.zones[0].pad.tune = 12;
    plain.set_map(pm);
    mach::Trig t;
    t.note = 60;
    t.velocity = 127;
    plain.trigger(t);
    std::vector<float> pl(2100, 0.0f), pr(2100, 0.0f);
    for (int at = 0; at < 2100; at += 64) plain.render_add_stereo(pl.data() + at, pr.data() + at, 2100 - at < 64 ? 2100 - at : 64);
    CHECK(last_nonzero(pl) > 1990 && near(rms(pl, 0, 1500), base, 1e-4f) && near(rms(pr, 0, 1500), base, 1e-4f));
}

void test_file() {
    Project* p = new Project;
    Project* q = new Project;
    project_init(*p);
    track_init(p->tracks[0], MachineId::Rack, 0);
    for (int i = 0; i < 3; i++) {
        SampleZone z = kZoneDefault;
        char path[32];
        std::snprintf(path, sizeof path, "Kit/%d.wav", i);
        z.slot = uint8_t(project_sample_add(*p, path));
        z.root = uint8_t(kRackFirstNote + i);
        z.key_lo = z.key_hi = z.root;
        p->tracks[0].smap.zones[p->tracks[0].smap.nzones++] = z;
    }
    std::vector<uint8_t> a(kProjectFileMax), b(kProjectFileMax);
    const size_t plain = project_write(*p, a.data(), a.size());
    SampleZone& z = p->tracks[0].smap.zones[1];
    pad_field_set(z, kPadFTune, -7);
    pad_field_set(z, kPadFFine, 20);
    pad_field_set(z, kPadFLevel, -3);
    pad_field_set(z, kPadFPan, 30);
    pad_field_set(z, kPadFDecay, 55);
    pad_field_set(z, kPadFChoke, 4);
    pad_field_set(z, kPadFPlay, 1);
    pad_field_set(z, kPadFStart, 9);
    const size_t n = project_write(*p, b.data(), b.size());
    CHECK(plain > 0 && n > plain);   // the trailer only where a pad is not at its defaults
    CHECK(project_read(*q, b.data(), n, nullptr));
    const SampleMap& m = q->tracks[0].smap;
    CHECK(m.nzones == 3 && m.zones[1].root == kRackFirstNote + 1);
    CHECK(pad_is_default(m.zones[0]) && pad_is_default(m.zones[2]));
    const PadVoice& v = m.zones[1].pad;
    CHECK(v.tune == -7 && v.fine == 20 && v.level == -3 && v.pan == 30 && v.decay == 55 && v.start == 9);
    CHECK(pad_field_get(m.zones[1], kPadFChoke) == 4 && pad_field_get(m.zones[1], kPadFPlay) == 1);
    CHECK(q->tracks[0].machine == uint8_t(MachineId::Rack));
    // The same project written again is the same file; a file with no pad data has no trailer's bytes.
    std::vector<uint8_t> c(kProjectFileMax);
    CHECK(project_write(*q, c.data(), c.size()) == n && std::memcmp(b.data(), c.data(), n) == 0);
    project_init(*q);
    CHECK(project_read(*q, a.data(), plain, nullptr) && pad_is_default(q->tracks[0].smap.zones[1]));
    // Cut anywhere: what is whole is kept, nothing breaks.
    for (size_t cut = n - 30; cut < n; cut += 3) CHECK(project_read(*q, b.data(), cut, nullptr) || true);
    delete p;
    delete q;
}

void write_file(const char* path, const std::vector<uint8_t>& b) {
    if (std::FILE* f = std::fopen(path, "wb")) {
        std::fwrite(b.data(), 1, b.size(), f);
        std::fclose(f);
    }
}

int find_entry(const EngineView& v, const char* name) {
    for (int i = 0; i < v.sample_count; i++)
        if (std::strcmp(v.sample[i].name, name) == 0) return i;
    return -1;
}

void test_engine() {
    char dir[] = "/tmp/kern-rack-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    char p[700];
    std::snprintf(p, sizeof p, "%s/Samples/Kit", dir);
    CHECK(::mkdir(p, 0755) == 0);
    const char* kit[] = {"01 Kick.wav", "02 Snare.wav", "03 Hat Closed.wav", "04 Hat Open.wav"};
    for (const char* f : kit) {
        std::snprintf(p, sizeof p, "%s/Samples/Kit/%s", dir, f);
        write_file(p, wav16(sine(3000, 0.04f)));
    }
    std::snprintf(p, sizeof p, "%s/Samples/extra.wav", dir);
    write_file(p, wav16(sine(1000, 0.1f)));
    Engine* e = make_engine(false);
    static EngineView v;
    auto serve = [&]() {
        run_blocks(*e, 1);
        while (st.sample_poll(*e)) {}
        run_blocks(*e, 2);
        e->build_view(v);
    };
    serve();
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Rack)));
    run_blocks(*e, 2);
    CHECK(e->project().tracks[0].machine == uint8_t(MachineId::Rack));
    // The folder fills pads 1-4.
    e->command(cmd(Cmd::SampleAssign, 0, 0, find_entry(v, "Kit"), -1, int32_t(v.sample_gen)));
    serve();
    const SampleMap& m = e->project().tracks[0].smap;
    CHECK(m.nzones == 4);
    for (int i = 0; i < 4; i++) CHECK(m.zones[i].root == kRackFirstNote + i && m.zones[i].key_lo == m.zones[i].key_hi);
    CHECK(pad_field_get(m.zones[2], kPadFChoke) == 1 && pad_field_get(m.zones[3], kPadFChoke) == 1);
    CHECK(v.rack_name[0][0] != 0 && v.rack_name[3][0] != 0 && v.rack_name[4][0] == 0);   // the view names the pads that have a sample
    // A pad plays; the others' notes and a note with no pad do not.
    static float buf[2 * Engine::kBlock];
    auto peak = [&](int note) {
        e->command(cmd(Cmd::NoteOn, 0, 0, 0, note, 120));
        float pk = 0.0f;
        for (int b = 0; b < 8; b++) {
            e->render(buf, Engine::kBlock);
            for (float x : buf) pk = std::fmax(pk, std::fabs(x));
        }
        e->command(cmd(Cmd::NoteOff, 0, 0, 0, note));
        run_blocks(*e, 80);
        return pk;
    };
    const float p37 = peak(37), p60 = peak(60);
    CHECK(p37 > 0.02f && p60 < 0.002f);
    const float full = peak(36);
    // RackPad: a pad with no sample is refused, one with is changed; edits in a row are one undo step.
    e->command(cmd(Cmd::RackPad, 0, kPadFLevel, 50, 0, -6));
    run_blocks(*e, 2);
    CHECK(pad_field_get(e->project().tracks[0].smap.zones[0], kPadFLevel) == 0);   // pad 15 has no sample
    e->command(cmd(Cmd::RackPad, 0, kPadFLevel, kRackFirstNote, 0, -6));
    e->command(cmd(Cmd::RackPad, 0, kPadFLevel, kRackFirstNote, 1, -2));
    e->command(cmd(Cmd::RackPad, 0, kPadFTune, kRackFirstNote, 1, 3));
    run_blocks(*e, 2);
    CHECK(pad_field_get(e->project().tracks[0].smap.zones[0], kPadFLevel) == -8);
    CHECK(pad_field_get(e->project().tracks[0].smap.zones[0], kPadFTune) == 3);
    const float soft = peak(36);
    CHECK(soft < 0.55f * full && soft > 0.2f * full);
    // A field turned past its end does not move (and makes no undo step).
    e->command(cmd(Cmd::RackPad, 0, kPadFLevel, kRackFirstNote + 1, 0, 12));
    e->command(cmd(Cmd::RackPad, 0, kPadFLevel, kRackFirstNote + 1, 1, 5));
    run_blocks(*e, 2);
    CHECK(pad_field_get(e->project().tracks[0].smap.zones[1], kPadFLevel) == 12);
    // One undo step a pad and field turned: pad 2's level (two commands), pad 1's tune, pad 1's level (two).
    e->command(cmd(Cmd::Undo));
    serve();
    std::printf("rack undo: \"%s\"\n", v.toast);
    CHECK(std::strstr(v.toast, "rack pad") != nullptr);
    CHECK(pad_field_get(e->project().tracks[0].smap.zones[1], kPadFLevel) == 0);
    CHECK(pad_field_get(e->project().tracks[0].smap.zones[0], kPadFLevel) == -8 &&
          pad_field_get(e->project().tracks[0].smap.zones[0], kPadFTune) == 3);
    e->command(cmd(Cmd::Undo));
    serve();
    CHECK(pad_field_get(e->project().tracks[0].smap.zones[0], kPadFTune) == 0 &&
          pad_field_get(e->project().tracks[0].smap.zones[0], kPadFLevel) == -8);
    e->command(cmd(Cmd::Undo));
    serve();
    CHECK(pad_field_get(e->project().tracks[0].smap.zones[0], kPadFLevel) == 0);
    e->command(cmd(Cmd::Redo));
    e->command(cmd(Cmd::Redo));
    serve();
    CHECK(pad_field_get(e->project().tracks[0].smap.zones[0], kPadFLevel) == -8 &&
          pad_field_get(e->project().tracks[0].smap.zones[0], kPadFTune) == 3);
    // Reset and clear a pad.
    e->command(cmd(Cmd::RackPad, 0, 0, kRackFirstNote, 2));
    serve();
    CHECK(pad_is_default(e->project().tracks[0].smap.zones[0]));
    e->command(cmd(Cmd::RackPad, 0, 0, kRackFirstNote + 1, 3));
    serve();
    CHECK(e->project().tracks[0].smap.nzones == 3 && sample_zone_pad(e->project().tracks[0].smap, kRackFirstNote + 1) < 0);
    // A file onto an empty pad index (pad 6 = note 41), then one with no pad given: the first free pad (note 37).
    e->command(cmd(Cmd::SampleAssign, 0, 0, find_entry(v, "extra.wav"), 5, int32_t(v.sample_gen)));
    serve();
    CHECK(sample_zone_pad(e->project().tracks[0].smap, kRackFirstNote + 5) >= 0);
    e->command(cmd(Cmd::SampleAssign, 0, 0, find_entry(v, "extra.wav"), -1, int32_t(v.sample_gen)));
    serve();
    CHECK(e->project().tracks[0].smap.nzones == 5 && sample_zone_pad(e->project().tracks[0].smap, kRackFirstNote + 1) >= 0);
    // RackStep (the drum input): a pad toggled in a step, the last pad takes the trig with it, 5 pads fill a step,
    // a pad outside 36..51 and a track that is no rack are refused, one undo step each.
    auto stp = [&](int t, int st) { return step_get(e->project(), e->project().pattern, t, st); };
    e->command(cmd(Cmd::RackStep, 0, 2, kRackFirstNote + 3));
    run_blocks(*e, 1);
    CHECK(stp(0, 2).trig() && stp(0, 2).note == kRackFirstNote + 3 && stp(0, 2).chord[0] == 0);
    e->command(cmd(Cmd::RackStep, 0, 2, kRackFirstNote + 1));
    e->command(cmd(Cmd::RackStep, 0, 2, kRackFirstNote + 9));
    run_blocks(*e, 1);
    CHECK(stp(0, 2).note == kRackFirstNote + 1 && step_has_note(stp(0, 2), kRackFirstNote + 3) &&
          step_has_note(stp(0, 2), kRackFirstNote + 9));
    e->command(cmd(Cmd::RackStep, 0, 2, kRackFirstNote + 3));   // off again
    run_blocks(*e, 1);
    CHECK(!step_has_note(stp(0, 2), kRackFirstNote + 3) && step_has_note(stp(0, 2), kRackFirstNote + 9));
    e->command(cmd(Cmd::RackStep, 0, 2, kRackFirstNote + 1));
    e->command(cmd(Cmd::RackStep, 0, 2, kRackFirstNote + 9));   // the last pad: the trig goes
    run_blocks(*e, 1);
    CHECK(!stp(0, 2).trig());
    for (int n : {0, 2, 4, 6, 8, 10}) e->command(cmd(Cmd::RackStep, 0, 5, kRackFirstNote + n));
    run_blocks(*e, 1);
    CHECK(step_chord_size(stp(0, 5)) == 4 && !step_has_note(stp(0, 5), kRackFirstNote + 10));   // 5 pads, the sixth refused
    e->command(cmd(Cmd::RackStep, 0, 6, 60));   // not a pad
    e->command(cmd(Cmd::RackStep, 1, 6, kRackFirstNote));   // track 2 is no rack yet
    run_blocks(*e, 1);
    CHECK(!stp(0, 6).trig() && !stp(1, 6).trig());
    e->command(cmd(Cmd::Undo));
    run_blocks(*e, 1);
    CHECK(!step_has_note(stp(0, 5), kRackFirstNote + 8));
    // RK4b: a user preset keeps the pads' values (PAD lines): saved, changed, loaded back.
    {
        auto serve_p = [&]() {
            for (int k = 0; k < 4; k++) {
                run_blocks(*e, 1);
                while (st.preset_poll(*e)) {}
            }
            run_blocks(*e, 1);
            e->build_view(v);
        };
        serve_p();
        e->command(cmd(Cmd::SelectTrack, 0));
        serve_p();
        e->command(cmd(Cmd::RackPad, 0, kPadFTune, kRackFirstNote + 5, 0, 3));
        e->command(cmd(Cmd::RackPad, 0, kPadFLevel, kRackFirstNote + 5, 0, -6));
        serve_p();
        const int zi = sample_zone_pad(e->project().tracks[0].smap, kRackFirstNote + 5);
        CHECK(zi >= 0 && pad_field_get(e->project().tracks[0].smap.zones[zi], kPadFLevel) == -6);
        e->command(cmd(Cmd::PresetSave, 0, 0, 0, 1));
        serve_p();
        char pth[400];
        std::snprintf(pth, sizeof pth, "%s/Presets/RACK", dir);
        std::snprintf(p, sizeof p, "grep -q 'PAD 6 = 3 0 -6' %s/*.kpre", pth);
        CHECK(std::system(p) == 0);
        e->command(cmd(Cmd::RackPad, 0, kPadFLevel, kRackFirstNote + 5, 0, 4));
        e->command(cmd(Cmd::RackPad, 0, kPadFTune, kRackFirstNote + 5, 0, -7));
        serve_p();
        CHECK(pad_field_get(e->project().tracks[0].smap.zones[zi], kPadFLevel) == 4);
        int user = -1;
        for (int i = 0; i < v.preset_count; i++)
            if (v.preset[i].flags & kPresetEntryUser) user = i;
        CHECK(user >= 0);
        e->command(cmd(Cmd::PresetLoad, 0, 0, 0, user, int32_t(v.preset_gen)));
        serve_p();
        const SampleZone& zz = e->project().tracks[0].smap.zones[sample_zone_pad(e->project().tracks[0].smap, kRackFirstNote + 5)];
        CHECK(pad_field_get(zz, kPadFLevel) == -6 && pad_field_get(zz, kPadFTune) == 3);
        e->command(cmd(Cmd::Undo));
        serve_p();
        const SampleZone& z2 = e->project().tracks[0].smap.zones[sample_zone_pad(e->project().tracks[0].smap, kRackFirstNote + 5)];
        CHECK(pad_field_get(z2, kPadFLevel) == 4 && pad_field_get(z2, kPadFTune) == -7);   // the load was one step
    }
    // RK6: a pad and its steps go to a track of its own, one undo step.
    {
        const int note = kRackFirstNote + 5;   // the pad given a file earlier (extra.wav)
        CHECK(sample_zone_pad(e->project().tracks[0].smap, note) >= 0);
        e->command(cmd(Cmd::RackStep, 0, 8, note));
        e->command(cmd(Cmd::RackStep, 0, 9, note));
        e->command(cmd(Cmd::RackStep, 0, 9, kRackFirstNote));   // step 10 holds two pads
        run_blocks(*e, 1);
        const int zones_before = e->project().tracks[0].smap.nzones;
        e->command(cmd(Cmd::RackSplit, 0, 0, kRackFirstNote + 12));   // a pad with no sample: refused
        run_blocks(*e, 1);
        CHECK(e->project().tracks[0].smap.nzones == zones_before);
        e->command(cmd(Cmd::RackSplit, 0, 0, note, -1));
        run_blocks(*e, 2);
        const Project& pr = e->project();
        int dst = -1;
        for (int d = 1; d < pr.track_count; d++)
            if (pr.tracks[d].machine == uint8_t(MachineId::Rack) && pr.tracks[d].smap.nzones == 1) dst = d;
        CHECK(dst > 0);
        if (dst > 0) {
            CHECK(pr.tracks[0].smap.nzones == zones_before - 1 && sample_zone_pad(pr.tracks[0].smap, note) < 0);
            CHECK(pr.tracks[dst].smap.zones[0].root == note);
            const Step a = step_get(pr, pr.pattern, dst, 8), b = step_get(pr, pr.pattern, dst, 9);
            CHECK(a.trig() && a.note == note && b.trig() && b.note == note && step_chord_size(b) == 0);
            CHECK(!step_get(pr, pr.pattern, 0, 8).trig());                                   // the lone pad's trig went
            const Step left = step_get(pr, pr.pattern, 0, 9);
            CHECK(left.trig() && left.note == kRackFirstNote && step_chord_size(left) == 0);   // the other pad stays
            e->command(cmd(Cmd::Undo));
            run_blocks(*e, 2);
            CHECK(e->project().tracks[0].smap.nzones == zones_before && e->project().tracks[dst].smap.nzones == 0);
            CHECK(step_get(e->project(), e->project().pattern, 0, 8).trig() && !step_get(e->project(), e->project().pattern, dst, 8).trig());
            CHECK(step_has_note(step_get(e->project(), e->project().pattern, 0, 9), note));
            e->command(cmd(Cmd::Redo));
            run_blocks(*e, 2);
            CHECK(e->project().tracks[dst].smap.nzones == 1 && step_get(e->project(), e->project().pattern, dst, 9).trig());
            // A destination in use is refused.
            e->command(cmd(Cmd::RackSplit, 0, 0, kRackFirstNote + 1, dst));
            run_blocks(*e, 1);
            CHECK(e->project().tracks[dst].smap.nzones == 1);
        }
    }
    // RackPad on a track that is no rack is refused.
    e->command(cmd(Cmd::SetMachine, 6, 0, 0, int(MachineId::Sampler)));
    run_blocks(*e, 2);
    e->command(cmd(Cmd::RackPad, 6, kPadFLevel, kRackFirstNote, 0, -6));
    run_blocks(*e, 2);
    CHECK(e->project().tracks[6].smap.nzones == 0);
    delete e;
    std::snprintf(p, sizeof p, "rm -rf %s", dir);
    CHECK(std::system(p) == 0);
}

}  // namespace

int main() {
    test_kit_zones();
    test_labels();
    test_pad_fields();
    test_voice();
    test_file();
    test_engine();
    std::printf("test_machines_rack: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
