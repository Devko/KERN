// The clip indicator (LV42, engine/over_flags.hpp): the flags on their own, then the engine: a loud
// factory set flags the master (and some tracks), a quiet one nothing, Cmd::OverClear forgets, and the
// view carries them (EngineView over_*).
#include "engine_check.hpp"
#include "engine/over_flags.hpp"
#include "machines/buses.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;

void test_flags() {
    OverFlags o;
    CHECK(o.age_ms(1000, 44100.f) == 65535);   // never
    o.track(2, 44100);
    o.track(5, 44200);
    CHECK((o.tracks == ((1ull << 2) | (1ull << 5))) && o.last_kind == OverFlags::kTrack && o.last_idx == 5);
    CHECK(o.age_ms(44200 + 4410, 44100.f) == 100);
    CHECK(o.age_ms(44200 + 44100ull * 1000, 44100.f) == 65534);   // saturates, never the "none" value
    o.group(1, 44300);
    o.master_over(44400);
    CHECK(o.groups == 2 && o.master == 1 && o.last_kind == OverFlags::kMaster);
    o.clear(OverFlags::kTrack, 2);   // not the newest: the chip stays
    CHECK(o.tracks == (1ull << 5) && o.last_kind == OverFlags::kMaster);
    o.clear(OverFlags::kMaster, 0);  // the newest: the chip goes with it
    CHECK(o.master == 0 && o.last_kind == OverFlags::kNone && o.age_ms(50000, 44100.f) == 65535);
    CHECK(o.tracks != 0 && o.groups == 2);
    o.clear(OverFlags::kNone, 0);
    CHECK(o.tracks == 0 && o.groups == 0 && o.master == 0);
    o.track(-1, 1);   // out of range: ignored
    o.track(64, 1);
    o.group(8, 1);
    CHECK(o.tracks == 0 && o.groups == 0 && o.last_kind == OverFlags::kNone);
}

float g_gr = 0.f;   // the highest block gain reduction of the last run
void run_bars(Engine& e, int blocks) {
    g_gr = 0.f;
    for (int b = 0; b < blocks; b++) {
        run_blocks(e, 1);
        if (e.mixer().gain_reduction_db() > g_gr) g_gr = e.mixer().gain_reduction_db();
    }
    e.build_view(*g_view);
}

void test_engine() {
    Engine* e = make_engine(true);
    e->command(cmd(Cmd::Play));
    run_bars(*e, 2000);
    std::printf("  factory set: tracks %llx groups %x master %d kind %d idx %d age %d\n", (unsigned long long)g_view->over_tracks,
                g_view->over_groups, g_view->over_master, g_view->over_kind, g_view->over_idx, g_view->over_age_ms);
    // A set at ease flags nothing.
    for (int t = 0; t < e->project().track_count; t++) e->command(cmd(Cmd::SetLevel, t, 0, 0, 0, 0, 0.3f));
    e->command(cmd(Cmd::OverClear));
    run_bars(*e, 2000);
    CHECK(g_view->over_master == 0 && g_view->over_tracks == 0 && g_view->over_kind == 0 && g_view->over_age_ms == 65535);
    // Every fader up and the master up: the mix is hot.
    for (int t = 0; t < e->project().track_count; t++) e->command(cmd(Cmd::SetLevel, t, 0, 0, 0, 0, 1.0f));
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMVolume, 0, 0, 1.0f));
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMComp, 0, 0, -1.0f));   // the glue compressor off
    e->command(cmd(Cmd::MasteringSet, 0, kMgPush, kMgBankMastering, 127, 0));   // PSH all the way (+12 dB): into the limiter
    for (int k = kM2Low; k <= kM2High; k++) e->command(cmd(Cmd::Master2Set, 0, 0, k, 0, 0, 1.0f));   // and the kill EQ's +6 dB
    run_bars(*e, 3000);
    std::printf("  faders up: tracks %llx master %d kind %d age %d, GR up to %.2f dB\n", (unsigned long long)g_view->over_tracks,
                g_view->over_master, g_view->over_kind, g_view->over_age_ms, double(g_gr));
    CHECK(g_view->over_kind != 0 && g_view->over_age_ms < 1500 && g_view->over_tracks != 0);
    CHECK(g_view->over_master == 1 && g_gr >= OverFlags::kMasterGrDb);   // the gain reduction decides it (the factory set peaks at 5 dB)
    // Touching the master forgets it; a track's flag goes alone.
    const uint64_t tr = g_view->over_tracks;
    e->command(cmd(Cmd::OverClear, 0, 0, kOverMaster));
    e->build_view(*g_view);
    CHECK(g_view->over_master == 0 && g_view->over_tracks == tr);
    if (tr != 0) {
        int t = 0;
        while (!(tr >> t & 1u)) t++;
        e->command(cmd(Cmd::OverClear, t, 0, kOverTrack));
        e->build_view(*g_view);
        CHECK(g_view->over_tracks == (tr & ~(1ull << t)));
    }
    e->command(cmd(Cmd::OverClear, 0, 0, kOverAll));
    e->build_view(*g_view);
    CHECK(g_view->over_tracks == 0 && g_view->over_master == 0 && g_view->over_kind == 0);
    delete e;
}

// The mixer alone: a loud sound through a group bus and the master's limiter (a track's chain holds one
// sound to about 1.2, so the master's GR takes four of them).
void test_mixer() {
    mach::Mixer* m = new mach::Mixer;
    m->init(44100.0f);
    mach::TrackParams p{};
    p.v[13] = 64;   // PAN centre
    mach::ChainMix mix;
    static float out[2 * 64];
    auto run = [&](float amp, int group, int tracks = 1) {
        uint8_t of[mach::Mixer::kTracks] = {};
        of[0] = uint8_t(group);
        m->set_track_groups(of);
        for (int b = 0; b < 40; b++) {   // the faders glide: let them settle
            m->begin_block(64);
            for (int t = 0; t < tracks; t++) {   // each track the same sound
                m->chain(t).prepare(p, mix);
                float* x = m->scratch();
                for (int i = 0; i < 64; i++) x[i] = (i & 1 ? -amp : amp);
                m->add_track(t, x);
            }
            m->finish_block(out, 64);
        }
    };
    m->prepare(mach::SendSettings{}, mach::MasterSettings{});
    run(0.0f, 0);
    CHECK(m->group_peak(0) == 0.0f && m->gain_reduction_db() == 0.0f);
    run(0.5f, 0);
    CHECK(m->gain_reduction_db() == 0.0f);   // a quiet master takes nothing off
    run(4.0f, 0, 4);   // four tracks, each as loud as a chain lets one be
    std::printf("  mixer, 4 tracks of 4.0 in: GR %.2f dB\n", double(m->gain_reduction_db()));
    CHECK(m->gain_reduction_db() > 3.0f);
    CHECK(m->group_peak(0) == 0.0f);   // not grouped
    m->set_group(0, 1.0f, nullptr, 0.5f);
    run(2.0f, 1);   // grouped on bus 1 (index 0)
    std::printf("  mixer, 2.0 in on a bus: group peak %.3f\n", double(m->group_peak(0)));
    CHECK(m->group_peak(0) > 1.0f && m->group_peak(1) == 0.0f);
    m->set_group(0, 0.25f, nullptr, 0.5f);   // the fader pulls it under 0 dBFS
    run(2.0f, 1);
    CHECK(m->group_peak(0) < 1.0f && m->group_peak(0) > 0.0f);
    delete m;
}

}  // namespace

int main() {
    test_flags();
    test_mixer();
    test_engine();
    return finish("test_engine_over");
}
