// MASTERING, SIDECHAIN and CHOKE (SN10 / SN11, core/mastering.hpp): the defaults are what the engine always
// did (the very floats), the commands move the bytes and the view names them, the duck fires from the chosen
// track and runs the times asked (milliseconds or a note value), a choke group cuts its other tracks, and the
// file keeps all of it only when it is off its defaults.
#include <cmath>
#include <cstring>

#include "core/factory.hpp"
#include "core/mastering.hpp"
#include "engine_check.hpp"
#include "ipc/fx_panel.hpp"
#include "machines/buses.hpp"

using namespace kern;
using namespace kern::test;

namespace {

uint8_t* g_buf = new uint8_t[kProjectFileMax];
EngineView* g_v = new EngineView;

bool has_chunk(const uint8_t* b, size_t n, const char* tag) {
    for (size_t i = 12; i + 8 <= n;) {
        if (std::memcmp(b + i, tag, 4) == 0) return true;
        const uint32_t len = uint32_t(b[i + 4]) | uint32_t(b[i + 5]) << 8 | uint32_t(b[i + 6]) << 16 | uint32_t(b[i + 7]) << 24;
        i += 8 + len;
    }
    return false;
}
const EngineView& view(Engine& e) {
    run_blocks(e, 1);
    e.build_view(*g_v);
    return *g_v;
}
Command mg(int bank, int knob, int a, int b = 0, float f = 0.f) { return cmd(Cmd::MasteringSet, 0, knob, bank, a, b, f); }

void test_defaults_are_the_old_constants() {
    CHECK(sc_attack_s(kSidechainDefault[kScByteAttack]) == 0.002f);
    CHECK(sc_hold_s(kSidechainDefault[kScByteHold]) == 0.020f);
    CHECK(sc_release_ms_s(kSidechainDefault[kScByteRelease]) == 0.160f);
    CHECK(sc_rev_duck(kSidechainDefault[kScByteRevDuck]) == 0.35f);
    CHECK(float(kMasteringDefault[kMgDrumDrive]) / 127.0f == 24.0f / 127.0f);
    CHECK(float(kMasteringDefault[kMgDrumGlue]) / 127.0f == 40.0f / 127.0f);
    CHECK(float(kMasteringDefault[kMgDrumLow]) / 127.0f == 20.0f / 127.0f);
    CHECK(kSidechainDefault[kScByteReleaseDiv] == mach::delay_division_byte(4));   // 1/8
    Engine* e = make_engine(true);
    const Project& p = e->project();
    CHECK(std::memcmp(p.mastering, kMasteringDefault, 8) == 0 && std::memcmp(p.sidechain, kSidechainDefault, 8) == 0);
    for (int t = 0; t < kMaxTracks; t++) CHECK(p.choke_group[t] == 0);
    // Nothing off its defaults: the file has neither chunk (and so is the file it was).
    const size_t n = project_write(p, g_buf, kProjectFileMax);
    CHECK(n > 0 && !has_chunk(g_buf, n, "MSTR") && !has_chunk(g_buf, n, "CHOK"));
    delete e;
}

void test_commands_and_view() {
    Engine* e = make_engine(true);
    const Project& p = e->project();
    e->command(mg(kMgBankMastering, kMgPush, 100));
    CHECK(p.mastering[kMgPush] == 100);
    e->command(mg(kMgBankMastering, kMgClip, 3, 2, 0.1f));   // a turn: 0.1 of the travel is 13 counts
    CHECK(p.mastering[kMgClip] == 16 + 13);
    e->command(mg(kMgBankMastering, kMgMono, 0));
    const EngineView& v = view(*e);
    CHECK(std::strcmp(v.mg_knob[0][kMgPush].name, "PSH") == 0 && std::strcmp(v.mg_knob[0][kMgMono].text, "OFF") == 0);
    CHECK(std::strcmp(v.mg_knob[0][kMgPush].text, "+9.4dB") == 0);
    CHECK(v.mg_knob[0][7].name[0] == 0 && v.mg_knob[1][7].name[0] == 0);   // no knob there
    e->command(mg(kMgBankMastering, 7, 55));                                // none: ignored
    CHECK(p.mastering[7] == 0);
    // SIDECHAIN: SOURCE steps through KICKS, T1 ...; ATTACK is never 0; SYNC is a switch; RELEASE follows it.
    e->command(mg(kMgBankSidechain, kScSource, 1, 1));
    e->command(mg(kMgBankSidechain, kScSource, 1, 1));
    CHECK(p.sidechain[kScByteSource] == 2);
    CHECK(std::strcmp(view(*e).mg_knob[1][kScSource].text, "T2") == 0);
    e->command(mg(kMgBankSidechain, kScSource, -9, 1));
    CHECK(p.sidechain[kScByteSource] == 0 && std::strcmp(view(*e).mg_knob[1][kScSource].text, "KICKS") == 0);
    e->command(mg(kMgBankSidechain, kScAttack, 0));
    CHECK(p.sidechain[kScByteAttack] == 1);
    e->command(mg(kMgBankSidechain, kScRelease, 64));
    CHECK(p.sidechain[kScByteRelease] == 64 && std::strcmp(view(*e).mg_knob[1][kScRelease].text, "320ms") == 0);
    e->command(mg(kMgBankSidechain, kScSync, 1, 1));
    CHECK(p.sidechain[kScByteSync] == 1);
    CHECK(std::strcmp(view(*e).mg_knob[1][kScRelease].text, "1/8") == 0);   // the note value now
    e->command(mg(kMgBankSidechain, kScRelease, 1, 1));
    CHECK(std::strcmp(view(*e).mg_knob[1][kScRelease].text, "1/8D") == 0 && p.sidechain[kScByteRelease] == 64);
    e->command(mg(kMgBankSidechain, kScSync, -1, 1));
    CHECK(p.sidechain[kScByteSync] == 0);
    e->command(mg(kMgBankSidechain, kScRevDuck, 127));
    CHECK(std::strcmp(view(*e).mg_knob[1][kScRevDuck].text, "100%") == 0);
    // Out of range banks, knobs: nothing.
    e->command(mg(5, 0, 1));
    e->command(mg(0, 9, 1));
    // Off the defaults: both chunks' first is written, and read back.
    e->command(cmd(Cmd::ChokeSet, 2, 0, 0, 1));
    e->command(cmd(Cmd::ChokeSet, 3, 0, 0, 1));
    e->command(cmd(Cmd::ChokeSet, 3, 0, 0, 1, 1));   // a turn up: group 2
    e->command(cmd(Cmd::ChokeSet, 70, 0, 0, 1));     // past the track count
    CHECK(p.choke_group[2] == 1 && p.choke_group[3] == 2);
    const size_t n = project_write(p, g_buf, kProjectFileMax);
    CHECK(has_chunk(g_buf, n, "MSTR") && has_chunk(g_buf, n, "CHOK"));
    Project* q = new Project;
    CHECK(project_read(*q, g_buf, n, nullptr));
    CHECK(std::memcmp(q->mastering, p.mastering, 8) == 0 && std::memcmp(q->sidechain, p.sidechain, 8) == 0);
    CHECK(q->choke_group[2] == 1 && q->choke_group[3] == 2 && q->choke_group[4] == 0);
    CHECK(view(*e).choke_of[3] == 2);
    delete q;
    delete e;
}

// Blocks the duck stays active for after one trigger, to the nearest.
int duck_blocks(Engine& e, int track) {
    e.command(cmd(Cmd::NoteOn, track, 0, 0, 36, 127));
    run_blocks(e, 1);
    int n = 1;
    while (e.mixer().duck().active() && n < 2000) {
        run_blocks(e, 1);
        n++;
    }
    return n;
}

void test_duck_source_and_times() {
    Engine* e = make_engine(true);
    // KICKS (the default): the kick fires it, the clap does not.
    e->command(cmd(Cmd::NoteOn, kFClap, 0, 0, 60, 120));
    run_blocks(*e, 2);
    CHECK(!e->mixer().duck().active());
    const int base = duck_blocks(*e, kFKick);
    const int expect = int((0.002 + 0.020 + 0.160) * 44100.0 / 64.0);   // 125
    std::printf("    duck: %d blocks (about %d)\n", base, expect);
    CHECK(base > expect - 6 && base < expect + 8);
    // A longer release lengthens it; a note value follows the tempo.
    e->command(mg(kMgBankSidechain, kScRelease, 64));
    const int longer = duck_blocks(*e, kFKick);
    CHECK(longer > base + 100);
    e->command(mg(kMgBankSidechain, kScSync, 1, 1));   // 1/8 at 124 BPM is 242 ms
    const int sync = duck_blocks(*e, kFKick);
    const int want = int((0.002 + 0.020 + 60.0 / 124.0 * 0.5) * 44100.0 / 64.0);
    std::printf("    duck: ms 320 -> %d blocks, 1/8 -> %d (about %d)\n", longer, sync, want);
    CHECK(sync > want - 8 && sync < want + 8);
    // The clap as the source: it fires, the kick does not.
    e->command(mg(kMgBankSidechain, kScSource, kFClap + 1));
    run_blocks(*e, 400);
    e->command(cmd(Cmd::NoteOn, kFKick, 0, 0, 36, 127));
    run_blocks(*e, 2);
    CHECK(!e->mixer().duck().active());
    e->command(cmd(Cmd::NoteOn, kFClap, 0, 0, 60, 120));
    run_blocks(*e, 2);
    CHECK(e->mixer().duck().active());
    delete e;
}

void test_choke_group() {
    // Bass and lead (two VA tracks): the bass rings; the lead's trig cuts it only when both share a group.
    float bass_after[2];
    for (int g = 0; g < 2; g++) {
        Engine* e = make_engine(true);
        auto meter = [&](int t) {
            run_blocks(*e, 1);
            e->build_view(*g_v);
            return g_v->tracks[t].meter;
        };
        if (g) {
            e->command(cmd(Cmd::ChokeSet, kFBass, 0, 0, 1));
            e->command(cmd(Cmd::ChokeSet, kFLead, 0, 0, 1));
        }
        e->command(cmd(Cmd::NoteOn, kFBass, 0, 0, 48, 120));
        run_blocks(*e, 4);
        const float before = meter(kFBass);
        e->command(cmd(Cmd::NoteOn, kFLead, 0, 0, 60, 120));
        run_blocks(*e, 8);   // the fade is two blocks; the meter holds the peak since the last view
        e->build_view(*g_v);
        bass_after[g] = meter(kFBass);
        std::printf("    choke group %d: bass meter %.3f -> %.3f\n", g, double(before), double(bass_after[g]));
        CHECK(before > 0.05f);
        delete e;
    }
    CHECK(bass_after[0] > 0.02f);
    CHECK(bass_after[1] < 0.2f * bass_after[0]);
}

void test_mastering_changes_the_sound() {
    // PSH 127 pushes the limiter harder than 0: the mix is louder (RMS), the peak is held by the ceiling.
    double rms[2];
    for (int k = 0; k < 2; k++) {
        Engine* e = make_engine(true);
        e->command(mg(kMgBankMastering, kMgPush, k == 0 ? 0 : 127));
        e->command(cmd(Cmd::NoteOn, kFBass, 0, 0, 48, 127));
        float buf[2 * Engine::kBlock];
        double sum = 0;
        long n = 0;
        for (int i = 0; i < 600; i++) {
            e->render(buf, Engine::kBlock);
            for (float x : buf) {
                sum += double(x) * double(x);
                n++;
            }
        }
        rms[k] = std::sqrt(sum / double(n));
        delete e;
    }
    std::printf("    PSH 0 rms %.4f, PSH 127 rms %.4f\n", rms[0], rms[1]);
    CHECK(rms[1] > 1.15 * rms[0]);
}

}  // namespace

int main() {
    test_defaults_are_the_old_constants();
    test_commands_and_view();
    test_duck_source_and_times();
    test_choke_group();
    test_mastering_changes_the_sound();
    return finish("mastering");
}
