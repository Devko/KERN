// SM32: path-only project round trip, in-place samples, atomic failure and removal.
#include <ftw.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string>
#include <memory>
#include <cmath>
#include <vector>
#include "core/project_samples.hpp"
#include "engine/kit_phrase.hpp"
#include "engine/machine_bank.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {
// A 16-bit mono WAV of `frames` frames at 0.5.
std::vector<uint8_t> wav16(int frames) {
    std::vector<uint8_t> b;
    auto u16 = [&](uint32_t v) {
        b.push_back(uint8_t(v));
        b.push_back(uint8_t(v >> 8));
    };
    auto u32 = [&](uint32_t v) {
        u16(v & 0xFFFF);
        u16(v >> 16);
    };
    auto id = [&](const char* s) {
        for (int i = 0; i < 4; i++)
            b.push_back(uint8_t(s[i]));
    };
    id("RIFF");
    u32(uint32_t(36 + 2 * frames));
    id("WAVE");
    id("fmt ");
    u32(16);
    u16(1);
    u16(1);
    u32(44100);
    u32(88200);
    u16(2);
    u16(16);
    id("data");
    u32(uint32_t(2 * frames));
    for (int i = 0; i < frames; i++)
        u16(uint16_t(16384));
    return b;
}

void add_zone(Project& p, int t, const char* path, int root, int lo, int hi) {
    SampleMap& m = p.tracks[t].smap;
    SampleZone z = kZoneDefault;
    const int i = project_sample_add(p, path);
    z.slot = uint8_t(i);
    z.root = uint8_t(root);
    z.key_lo = uint8_t(lo);
    z.key_hi = uint8_t(hi);
    m.zones[m.nzones++] = z;
}

void test_expansion() {
    char dir[] = "/tmp/kern-expansion-XXXXXX";
    if (!mkdtemp(dir)) {
        CHECK(false);
        return;
    }
    Storage st;
    st.init(dir);
    const std::string samples = std::string(dir) + "/Samples";
    const std::string name = "USB/drive/Expansions/Pack/Programs/Kit.XPM";
    const auto file = samples + "/" + name;
    const auto pack = samples + "/USB/drive/Expansions/Pack";
    const auto sounds = pack + "/Wavs/" + std::string(68, 'q');
    for (const auto& p : {samples + "/USB", samples + "/USB/drive", samples + "/USB/drive/Expansions",
                          pack, pack + "/Programs", pack + "/Wavs", sounds})
        CHECK(::mkdir(p.c_str(), 0755) == 0);
    const auto write_bytes = [](const std::string& path, const void* data, size_t length) {
        auto f = std::fopen(path.c_str(), "wb");
        CHECK(f);
        if (!f) return;
        CHECK(std::fwrite(data, 1, length, f) == length);
        CHECK(std::fclose(f) == 0);
    };
    const auto program = [&](const std::string& text) { write_bytes(file, text.data(), text.size()); };
    const auto wav = wav16(4410);
    const auto write = [&](const std::string& path) { write_bytes(path, wav.data(), wav.size()); };
    const auto rename_file = [](const std::string& a, const std::string& b) {
        CHECK(std::rename(a.c_str(), b.c_str()) == 0);
    };
    const auto audio = sounds + "/Soft.WAV";
    const auto high = pack + "/Programs/Hard.wav";
    write(audio);
    write(high);
    const std::string xml = R"(<MPCVObject><Program type="Drum"><Instruments>
        <Instrument number="1"><Layers>
        <Layer number="1"><SampleName>soft</SampleName><SampleFile/><VelEnd>65</VelEnd></Layer>
        <Layer number="2"><SampleFile>Hard.wav</SampleFile><VelStart>66</VelStart></Layer>
        </Layers></Instrument></Instruments>
        <PadNoteMap><PadNote number="1"><Note>36</Note></PadNote></PadNoteMap>
        </Program></MPCVObject>)";
    {
        SampleStore keys;
        SampleLoad why;
        program(R"(<Program type="Keygroup"><Instruments>
            <Instrument number="1"><LowNote>24</LowNote><HighNote>48</HighNote>
            <Layers><Layer><SampleName>soft</SampleName><RootNote>37</RootNote></Layer></Layers></Instrument>
            <Instrument number="2"><LowNote>49</LowNote><HighNote>72</HighNote>
            <Layers><Layer><SampleName>soft</SampleName><KeyTrack>False</KeyTrack></Layer></Layers></Instrument>
            </Instruments></Program>)");
        const int index = keys.acquire(samples.c_str(), name.c_str(), why);
        const auto* entry = keys.table().get(index);
        CHECK(entry && entry->kit && entry->kit->keygroup);
        if (entry && entry->kit) {
            const auto* notes = entry->kit->notes;
            CHECK(notes[23].count == 0 && notes[73].count == 0);
            CHECK(notes[24].layers[0].semis == -12.f && notes[36].layers[0].semis == 0.f);
            CHECK(notes[48].layers[0].semis == 12.f && notes[49].layers[0].semis == 0.f);
            CHECK(notes[24].layers[0].sample == notes[72].layers[0].sample);
            CHECK(std::fabs(entry->kit->rms - .5f) < .001f);
        }
    }
    program(xml);
    {
        SampleStore bank;
        SampleLoad why;
        auto load = [&] { return bank.acquire(samples.c_str(), name.c_str(), why); };
        write(pack + "/soft.wav");
        CHECK(load() < 0 && bank.bytes() == 0);
        CHECK(::unlink((pack + "/soft.wav").c_str()) == 0);
        rename_file(high, samples + "/outside.wav");
        CHECK(::symlink((samples + "/outside.wav").c_str(), high.c_str()) == 0);
        CHECK(load() < 0 && bank.bytes() == 0);
        CHECK(::unlink((high).c_str()) == 0);
        rename_file(samples + "/outside.wav", high);
        auto bad = xml;
        bad.replace(bad.find("Hard.wav"), 8, "../outside.wav");
        program(bad);
        CHECK(load() < 0 && bank.bytes() == 0);
        program("not a program");
        CHECK(load() < 0 && bank.bytes() == 0);
        program(xml);
        int s = load();
        CHECK(s >= 0);
        if (s >= 0) {
            CHECK(bank.bytes() >= 4410 * 2 * sizeof(float));
            CHECK(load() == s);
            rename_file(audio, sounds + "/Gone.wav");
            CHECK(load() < 0 && why == SampleLoad::NoFile);
            rename_file(sounds + "/Gone.wav", audio);
            bank.retire(s);
            SampleUse use{};
            use.set(s);
            for (int i = 0; i < 4; i++)
                bank.publish_use(use);
            bank.collect();
            CHECK(bank.bytes() > 0);
            use.clear();
            bank.publish_use(use);
            bank.collect();
            CHECK(bank.bytes() == 0);
        }
    }
    auto e = std::unique_ptr<Engine>(make_engine(false));
    auto p = std::make_unique<Project>();
    project_init(*p);
    track_init(p->tracks[0], MachineId::Sampler, 0);
    add_zone(*p, 0, name.c_str(), 60, 0, 127);
    e->set_project(*p);
    auto op = [&](Cmd c) {
        e->command(cmd(c, 0, 0, 0, 1));
        run_blocks(*e, 2);
        CHECK(st.poll(*e));
        run_blocks(*e, 100);
    };
    op(Cmd::Save);
    op(Cmd::Load);
    static EngineView loaded;
    e->build_view(loaded);
    CHECK(loaded.smp_frames == 0); // never present an arbitrary kit child as an editable recording
    CHECK(e->project().sample_path[0] == name && !e->project().sample_path[1][0]);
    CHECK(e->machine_bank().samples().find(name.c_str()) >= 0);
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 36, 110));
    float buf[2 * Engine::kBlock]{}, peak = 0;
    for (int b = 0; b < 12; ++b) {
        e->render(buf, Engine::kBlock);
        for (auto v : buf)
            peak = std::fmax(peak, std::fabs(v));
    }
    CHECK(peak > .01f);
    auto view_now = [&] { run_blocks(*e, 2); e->build_view(loaded); };
    auto serve = [&] {
        view_now();
        for (int i=0; i<100 && st.sample_poll(*e); ++i) view_now();
        view_now();
    };
    view_now();
    CHECK(loaded.xpm_kind == 1 && loaded.xpm_notes[0] == 36 && loaded.xpm_note == 36);
    e->command(cmd(Cmd::Expansion, 0, kPadFTune, kXpPad, 36, 4));
    view_now();
    CHECK(loaded.xpm_mix[0] == 4);
    e->command(cmd(Cmd::SampleBrowse,0,0,0,6));
    serve();
    CHECK(loaded.xp_filter == 6 && loaded.sample_count == 2);
    CHECK(loaded.sample[1].name == audio.substr(samples.size()+1));
    CHECK(std::strlen(loaded.sample[1].name)>95);
    e->command(cmd(Cmd::Expansion,0,0,kXpHear,0,int(loaded.sample_gen)));
    e->command(cmd(Cmd::Expansion,0,0,kXpCancel));
    serve();
    CHECK(!loaded.xpm_preview && !loaded.xpm_loading && loaded.xpm_mix[0] == 4);
    e->command(cmd(Cmd::Expansion,0,0,kXpHear,0,int(loaded.sample_gen)));
    serve();
    CHECK(loaded.xpm_preview && e->project().sample_path[0] == name);
    CHECK(loaded.xpm_trim >= -12.f && loaded.xpm_trim <= 6.f);
    e->command(cmd(Cmd::Expansion,0,0,kXpCancel));
    serve();
    CHECK(!loaded.xpm_preview && loaded.xpm_kind == 1 && loaded.xpm_mix[0] == 4);
    // Both kits share the exact same program serial. A late swap still belongs to the old kit.
    e->command(cmd(Cmd::Expansion,0,36,kXpSwap,0,int(loaded.sample_gen),80.f));
    view_now();
    CHECK(loaded.sample_busy);
    e->command(cmd(Cmd::KitSet,0,0,0,0,1));
    serve();
    CHECK(!loaded.sample_busy && e->project().kit_live == 1 && !loaded.xpm_swap);
    CHECK(!e->project().sample_path[1][0]);
    e->command(cmd(Cmd::KitSet,0,0,0,0,0));
    serve();
    e->command(cmd(Cmd::Expansion,0,36,kXpSwap,0,int(loaded.sample_gen),80.f));
    serve();
    CHECK(loaded.xpm_swap == 80);
    e->command(cmd(Cmd::Expansion,0,0,kXpShape,36,65));
    e->command(cmd(Cmd::Expansion,0,7,kXpShape,36,1));
    e->command(cmd(Cmd::Expansion,0,0,kXpSave,1));
    serve();
    CHECK(loaded.xp_slots & 1);
    CHECK(loaded.xp_slot_names[0][0]);
    op(Cmd::Save);
    op(Cmd::Load);
    view_now();
    CHECK(loaded.xpm_swap == 80 && loaded.xpm_mix[0] == 4);
    CHECK(loaded.xpm_shape[0] == 65 && loaded.xpm_shape[7] == 1);
    CHECK(std::strstr(e->project().sample_path[1], "Hard.wav") != nullptr);
    e->command(cmd(Cmd::Expansion,0,0,kXpReset,36));
    view_now();
    CHECK(!loaded.xpm_swap && loaded.xpm_mix[0] == 0);
    CHECK(!loaded.xpm_shape[0]);
    e->command(cmd(Cmd::Expansion,0,0,kXpLoad,1));
    e->command(cmd(Cmd::Expansion,0,0,kXpCancel));
    serve();
    CHECK(!loaded.xpm_shape[0] && !loaded.xpm_swap);
    e->command(cmd(Cmd::Expansion,0,0,kXpLoad,1));
    serve();
    CHECK(loaded.xpm_swap == 80 && loaded.xpm_mix[0] == 4 && loaded.xpm_shape[0] == 65);
    // Recalling the same program changes pad edits independently of the zone map.
    e->command(cmd(Cmd::Undo));
    serve();
    CHECK(!loaded.xpm_shape[0] && !loaded.xpm_swap && loaded.xpm_mix[0] == 0);
    e->command(cmd(Cmd::Redo));
    serve();
    CHECK(loaded.xpm_swap == 80 && loaded.xpm_mix[0] == 4 && loaded.xpm_shape[0] == 65);
    CHECK(loaded.xpm_shape[7] == 1);
    // A keygroup above the usual bass register. Switching sounds keeps the rhythm.
    const std::string keys_path = pack + "/Programs/Piano.xpm";
    const std::string keys_xml = R"(<Program type="Keygroup"><Instruments>
        <Instrument number="1"><LowNote>60</LowNote><HighNote>71</HighNote>
        <Layers><Layer><SampleName>Hard</SampleName><RootNote>61</RootNote></Layer></Layers></Instrument>
        </Instruments></Program>)";
    write_bytes(keys_path, keys_xml.data(), keys_xml.size());
    write_bytes(pack + "/Programs/Second.xpm", keys_xml.data(), keys_xml.size());
    e->command(cmd(Cmd::SetStepNote, 0, 3, 0, 36));
    e->command(cmd(Cmd::SetStepNote, 1, 0, 0, 60));
    e->command(cmd(Cmd::SampleBrowse,0,0,0,10));
    serve();
    e->command(cmd(Cmd::SampleBrowse,0,0,0,5));
    serve();
    CHECK(loaded.xp_filter == 5 && loaded.sample_count == 2);
    e->command(cmd(Cmd::Play));
    e->command(cmd(Cmd::Expansion,0,0,kXpHear,0,int(loaded.sample_gen)));
    serve();
    CHECK(loaded.xpm_preview && loaded.xpm_kind == 2 && e->project().sample_path[0] == name);
    // A wheel push with a different cursor must not overwrite the audible selection.
    e->command(cmd(Cmd::SampleAssign,0,1,1,-1,int(loaded.sample_gen)));
    view_now();
    CHECK(!loaded.sample_busy && !loaded.xp_pending && loaded.xpm_preview);
    CHECK(std::strstr(loaded.toast, "preview"));
    for (int attempt=0;attempt<2;++attempt) {
        e->command(cmd(Cmd::SampleAssign,0,1,0,-1,int(loaded.sample_gen)));
        serve();
        CHECK(loaded.xp_pending && loaded.xpm_kind == 1);
        if (!attempt) {
            e->command(cmd(Cmd::Expansion,0,0,kXpCancel));
            serve();
            CHECK(!loaded.xp_pending && loaded.xpm_kind == 1);
        }
    }
    run_blocks(*e, 2200);
    serve();
    CHECK(!loaded.xpm_preview && loaded.xpm_kind == 2);
    CHECK(step_get(e->project(), 0, 0, 3).note == 36);
    e->command(cmd(Cmd::MusicCreate, 0, 100, kMusicBass, 1));
    view_now();
    const auto bass = step_get(e->project(), 0, 0, 3);
    CHECK(bass.trig() && bass.note >= 60 && bass.note <= 71);
    e->command(cmd(Cmd::Stop));
    e->command(cmd(Cmd::Expansion,0,8,kXpShape,128,2));
    view_now();
    CHECK(loaded.xpm_shape[8] == 2);
    e->command(cmd(Cmd::Expansion,0,4,kXpPerformance,128,2));
    e->command(cmd(Cmd::Expansion,0,5,kXpPerformance,128,87));
    view_now();
    CHECK(loaded.xp_perf[4]==2 && loaded.xp_perf[5]==87);
    op(Cmd::Save);
    op(Cmd::Load);
    view_now();
    CHECK(loaded.xpm_kind == 2 && loaded.xpm_shape[8] == 2);
    CHECK(loaded.xp_perf[4]==2 && loaded.xp_perf[5]==87);
    // A rack can use the same index to preview and assign a WAV to a specific pad.
    // Keep the saved sampler project intact for the missing-media checks below.
    project_init(*p);
    track_init(p->tracks[0], MachineId::Rack, 0);
    e->set_project(*p);
    e->command(cmd(Cmd::SampleBrowse,0,0,0,6));
    serve();
    CHECK(loaded.xp_filter == 6 && loaded.sample_count == 2);
    CHECK(loaded.sample[1].name == audio.substr(samples.size()+1));
    e->command(cmd(Cmd::SampleAudition,0,0,0,1,int(loaded.sample_gen)));
    serve();
    CHECK(loaded.sample_audition == 2 && !loaded.rack_have);
    e->command(cmd(Cmd::SampleAudition,0,0,0,0));
    e->command(cmd(Cmd::SampleAssign,0,0,0,15,int(loaded.sample_gen)));
    serve();
    CHECK(!loaded.sample_audition && loaded.rack_have == (1u << 15));
    CHECK(e->project().tracks[0].smap.zones[0].root == kRackFirstNote + 15);
    e->command(cmd(Cmd::SampleAssign,0,0,0,0,int(loaded.sample_gen)));
    serve();
    CHECK(loaded.rack_have == 0x8001 && loaded.sample_nzones == 2);
    e->command(cmd(Cmd::RackPad,0,kPadFTune,kRackFirstNote + 15,0,3));
    serve();
    // Replace pad 16 with the second WAV, beyond the old 95-byte path limit.
    e->command(cmd(Cmd::SampleAssign,0,0,1,15,int(loaded.sample_gen)));
    serve();
    CHECK(loaded.rack_have == 0x8001 && loaded.sample_nzones == 2 && loaded.rack_pad[15][0] == 3);
    const auto& rack = e->project().tracks[0].smap;
    for (int i = 0; i < rack.nzones; ++i) {
        const auto& zone = rack.zones[i];
        const auto& expected = zone.root == kRackFirstNote + 15 ? audio : high;
        CHECK(e->project().sample_path[zone.slot] == expected.substr(samples.size()+1));
    }
    e->command(cmd(Cmd::SampleBrowse,0,0,0,4));
    serve();
    e->command(cmd(Cmd::SampleAssign,0,0,0,-1,int(loaded.sample_gen)));
    serve();
    CHECK(loaded.rack_have == 0x8001 && !loaded.sample_busy);
    op(Cmd::Load);
    view_now();
    CHECK(loaded.xpm_kind == 2 && loaded.xpm_shape[8] == 2);
    rename_file(pack, pack + "-removed");
    e->command(cmd(Cmd::Expansion,0,0,kXpLoad,1));
    serve();
    CHECK(loaded.xpm_kind == 2 && loaded.xpm_shape[8] == 2);
    op(Cmd::Load);
    static EngineView view;
    e->build_view(view);
    CHECK(std::strstr(view.toast, "MISSING") != nullptr);
    const auto missing = e->project().tracks[0].smap.zones[0].slot;
    CHECK(!e->project().sample_serial[missing]);
    CHECK(::nftw(dir, [](const char* path, const struct stat*, int, struct FTW*) { return std::remove(path); },
                 16, FTW_DEPTH | FTW_PHYS) == 0);
}
} // namespace
int main() {
    CHECK(kit_phrase(1,4,false,0,0).mask == 3);
    CHECK(kit_phrase(2,4,false,0,0).mask == 2);
    CHECK(kit_phrase(3,3,false,0,0).mask != kit_phrase(1,3,false,0,0).mask);
    const auto chord = kit_phrase(4,0,true,0,1);
    CHECK(chord.n == 3 && chord.notes[0] == 60 && chord.notes[1] == 63 && chord.notes[2] == 67);
    CHECK(kit_phrase(5,0,true,2,0).notes[0] == 38);
    CHECK(kit_phrase(6,2,true,2,0).notes[0] == 66);
    test_expansion();
    return finish("test_engine_expansion");
}
