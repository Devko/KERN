// ENERGY and TRANSPOSE (engine/moves.cpp, core/energy.hpp): the arithmetic, then the engine.
//   - ENERGY's turn stops at rest, thins hats before the kick, lifts probabilities only above rest,
//     never fills a pad, and lends a ghost only a plain trig's sound;
//   - in the engine, 0 is the programmed part to the bit, -64 is a breakdown, +64 adds hits;
//   - TRANSPOSE moves a VA an octave up and leaves a KICK alone, and a key held across a change is
//     released at the pitch it started at.
#include <cmath>
#include <cstring>
#include <algorithm>
#include <vector>

#include "core/energy.hpp"
#include "core/scales.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;
constexpr int kB = Engine::kBlock;

double rms(Engine& e, int blocks, int* crossings = nullptr) {
    static float buf[2 * kB];
    double sum = 0.0;
    float prev = 0.0f;
    for (int b = 0; b < blocks; b++) {
        e.render(buf, kB);
        for (int i = 0; i < kB; i++) {
            const float x = buf[2 * i];
            sum += double(x) * double(x);
            if (crossings && ((prev < 0.0f && x >= 0.0f) || (prev >= 0.0f && x < 0.0f))) ++*crossings;
            prev = x;
        }
    }
    return std::sqrt(sum / double(kB * blocks));
}

void test_arithmetic() {
    CHECK(energy_turn(0, 1) == 2 && energy_turn(0, -1) == -2);
    CHECK(energy_turn(4, -5) == 0);                   // a turn that crosses rest stops on it
    CHECK(energy_turn(60, 10) == 64 && energy_turn(-60, -10) == -64);
    CHECK(energy_cut(-8, EnergyTier::hats) > 0 && energy_cut(-8, EnergyTier::kick) == 0);
    CHECK(energy_cut(-64, EnergyTier::kick) == 100 && energy_cut(-64, EnergyTier::pad) == 60);
    CHECK(energy_cut(10, EnergyTier::hats) == 0);
    CHECK(energy_probability(50, 0) == 50 && energy_probability(50, -20) == 50);
    CHECK(energy_probability(50, 64) == 100 && energy_probability(0, 64) == 0);
    CHECK(energy_ghost_chance(64, EnergyTier::pad, 2) == 0 && energy_ghost_chance(64, EnergyTier::hats, 2) > 0);
    CHECK(energy_ghost_chance(0, EnergyTier::hats, 2) == 0);
    CHECK(energy_tier(MachineId::Hat) == EnergyTier::hats && energy_tier(MachineId::Kick) == EnergyTier::kick);
    CHECK(energy_tier(MachineId::VaPoly) == EnergyTier::pad && energy_tier(MachineId::Va) == EnergyTier::line);
    // The source of a ghost: the plain trig before, wrapping; a conditional or 0 % trig lends nothing.
    TrackPattern tp{};
    tp.length = 16;
    CHECK(energy_source_step(tp, 16, 5) == -1);
    tp.steps[2].flags = kStepTrig;
    tp.steps[2].prob = 100;
    CHECK(energy_source_step(tp, 16, 5) == 2 && energy_source_step(tp, 16, 1) == 2);
    tp.steps[4].flags = kStepTrig;
    tp.steps[4].prob = 100;
    tp.steps[4].cond = 1;   // FILL
    CHECK(energy_source_step(tp, 16, 5) == 2);
    tp.steps[3].flags = kStepTrig;
    tp.steps[3].prob = 0;
    CHECK(energy_source_step(tp, 16, 5) == 2);
}

void test_energy_in_the_engine() {
    // Rest is a wire: an engine sent ENERGY 0 plays what an untouched one does.
    {
        Engine* a = make_engine();
        Engine* b = make_engine();
        b->command(cmd(Cmd::Energy, 0, 0, 0, 0, 0));
        a->command(cmd(Cmd::PlayFromTop));
        b->command(cmd(Cmd::PlayFromTop));
        static float x[2 * kB], y[2 * kB];
        bool same = true;
        for (int i = 0; i < 2000 && same; i++) {
            a->render(x, kB);
            b->render(y, kB);
            same = std::memcmp(x, y, sizeof x) == 0;
        }
        CHECK(same);
        delete a;
        delete b;
    }
    Engine* e = make_engine();
    e->command(cmd(Cmd::PlayFromTop));
    rms(*e, 300);
    const double rest = rms(*e, 2000);
    e->command(cmd(Cmd::Energy, 0, 0, 0, 0, -64));   // a breakdown: drums and lines gone
    e->build_view(*g_view);
    CHECK(g_view->energy == -64);
    rms(*e, 1500);   // the tails of what was playing
    const double down = rms(*e, 2000);
    CHECK(down < 0.6 * rest);
    e->command(cmd(Cmd::Energy, 0, 0, 2));            // back to rest
    rms(*e, 300);
    const double back = rms(*e, 2000);
    CHECK(back > 0.7 * rest);
    e->command(cmd(Cmd::Energy, 0, 0, 0, 1, 40));     // 40 clicks up: the top, ghosts and all
    e->build_view(*g_view);
    CHECK(g_view->energy == 64);
    rms(*e, 300);
    const double up = rms(*e, 2000);
    CHECK(up == up && up > 0.9 * rest && up < 1.0);
    // ENERGY is never an edit and never saved.
    static uint8_t buf1[kProjectFileMax], buf2[kProjectFileMax];
    Engine* fresh = make_engine();
    const size_t n1 = project_bytes(e->project(), buf1), n2 = project_bytes(fresh->project(), buf2);
    CHECK(n1 == n2 && std::memcmp(buf1, buf2, n1) == 0);
    delete fresh;
    delete e;
}

// An empty project: track 4 is a VA (core/project.cpp kDefault), track 0 a KICK.
void test_transpose() {
    auto take = [](int transpose, int track, int* crossings) {
        Engine* e = make_engine(false);
        e->command(cmd(Cmd::KeySet, 0, 0, 1, 0));   // WM1: SEMI (a new project is IN KEY)
        if (transpose) e->command(cmd(Cmd::Transpose, 0, 0, 0, 0, transpose));
        e->command(cmd(Cmd::NoteOn, track, 0, 0, 45, 100));
        rms(*e, 20);
        const double r = rms(*e, 200, crossings);
        e->command(cmd(Cmd::NoteOff, track, 0, 0, 45));
        delete e;
        return r;
    };
    int c0 = 0, c12 = 0;
    take(0, 4, &c0);
    take(12, 4, &c12);
    CHECK(c0 > 20);
    CHECK(c12 > int(1.7 * c0) && c12 < int(2.3 * c0));   // an octave up
    int k0 = 0, k12 = 0;
    const double r0 = take(0, 0, &k0), r12 = take(12, 0, &k12);
    CHECK(r0 == r12 && k0 == k12);                      // the kick is a drum: untouched

    // A key held across a change lets go at the pitch it started at.
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::NoteOn, 4, 0, 0, 45, 100));
    rms(*e, 40);
    e->command(cmd(Cmd::Transpose, 0, 0, 0, 1, 5));
    e->build_view(*g_view);
    CHECK(g_view->transpose == 5);
    e->command(cmd(Cmd::NoteOff, 4, 0, 0, 45));
    rms(*e, 3000);
    CHECK(rms(*e, 100) < 1e-4);
    e->command(cmd(Cmd::Transpose, 0, 0, 0, 0, 40));   // held to the range
    e->build_view(*g_view);
    CHECK(g_view->transpose == 12);
    e->command(cmd(Cmd::Transpose, 0, 0, 0, 2));
    e->build_view(*g_view);
    CHECK(g_view->transpose == 0);
    delete e;
}

// WM1: the project key and TRANSPOSE IN KEY (core/scales.hpp key_move).
void test_key() {
    // F minor (root 5, scale 1): F G Ab Bb C Db Eb.
    CHECK(key_move(5, kScaleMinor, 65, 2) == 68);    // F +2 degrees: Ab
    CHECK(key_move(5, kScaleMinor, 72, 2) == 75);    // C +2: Eb
    CHECK(key_move(5, kScaleMinor, 75, 1) == 77);    // Eb +1: F an octave up
    CHECK(key_move(5, kScaleMinor, 65, -1) == 63);   // F -1: Eb below
    CHECK(key_move(5, kScaleMinor, 65, 7) == 77 && key_move(5, kScaleMinor, 65, -7) == 53);
    CHECK(key_move(5, kScaleMinor, 66, 1) == 68);    // F# (outside): G + its semitone = Ab
    CHECK(key_move(0, 0, 0, -1) == -1);              // below note 0: moved_note clamps
    CHECK(key_mask(5, kScaleMinor) == ((1u << 5) | (1u << 7) | (1u << 8) | (1u << 10) | (1u << 0) | (1u << 1) | (1u << 3)));
    // The engine: a new project is C MAJOR, IN KEY; KeySet sets both; the view says so.
    Engine* e = make_engine(false);
    e->build_view(*g_view);
    CHECK(g_view->key_root == 0 && g_view->key_scale == 0 && g_view->key_follow == 1);
    e->command(cmd(Cmd::KeySet, 0, 0, 0, 5, kScaleMinor));
    e->command(cmd(Cmd::KeySet, 0, 0, 0, 17, 99));       // root wraps, an unknown scale is MAJOR
    e->build_view(*g_view);
    CHECK(g_view->key_root == 5 && g_view->key_scale == 0);
    e->command(cmd(Cmd::KeySet, 0, 0, 0, 5, kScaleMinor));
    e->command(cmd(Cmd::KeySet, 0, 0, 1, 2));
    e->build_view(*g_view);
    CHECK(g_view->key_follow == kKeyClose);
    e->command(cmd(Cmd::KeySet, 0, 0, 1, 0));
    e->build_view(*g_view);
    CHECK(g_view->key_root == 5 && g_view->key_scale == kScaleMinor && g_view->key_follow == 0);
    CHECK(e->key_last() == (5u | (uint32_t(kScaleMinor) << 8)));
    // WM2: chords stacked in thirds of the key.
    int iv[4] = {};
    CHECK(key_chord(5, kScaleMinor, 61, 4, iv) == 3 && iv[0] == 4 && iv[1] == 7 && iv[2] == 11);   // Dbmaj7
    CHECK(key_chord(5, kScaleMinor, 65, 5, iv) == 4 && iv[0] == 3 && iv[1] == 7 && iv[2] == 10 && iv[3] == 14);   // Fm9
    CHECK(key_chord(5, kScaleMinor, 72, 4, iv) == 3 && iv[0] == 3 && iv[1] == 7 && iv[2] == 10);   // Cm7
    CHECK(key_chord(5, kScaleMinor, 66, 3, iv) < 0);       // F#: outside the key, the fixed shape plays
    CHECK(key_chord(5, 7, 65, 3, iv) < 0);                 // PENT MIN: no thirds to stack
    CHECK(chord_stack(1) == 3 && chord_stack(4) == 4 && chord_stack(7) == 5 && chord_stack(5) == 0);
    // VOICING CLOSE: Fm7 on F3, then Dbmaj7 on Db3: the upper notes stay near (Ab3 C4 F4), the bass moves.
    int fm7[3] = {3, 7, 10}, db[3] = {4, 7, 11};
    float c = close_voicing(53, fm7, 3, -1.f);                 // the first chord as written
    CHECK(fm7[0] == 3 && fm7[2] == 10 && c > 59.6f && c < 59.7f);
    c = close_voicing(49, db, 3, c);
    std::sort(db, db + 3);
    CHECK(db[0] == 7 && db[1] == 11 && db[2] == 16);           // Ab3, C4, F4 over Db3
    int low[2] = {4, 7};
    close_voicing(30, low, 2, 90.f);                           // far below the centre: up, never past 127
    CHECK(30 + low[0] <= 127 && 30 + low[1] <= 127 && low[0] > 0);
    CHECK(key_follow_of(2) == kKeyClose && key_in(kKeyClose) && key_close(kKeyClose) && !key_close(kKeyIn));
    // Saved: the bytes read back with the key; a file without KEY reads C MAJOR, SEMI.
    static uint8_t buf[kProjectFileMax];
    const size_t n = project_bytes(e->project(), buf);
    static Project back;
    CHECK(project_read(back, buf, n));
    CHECK(back.key_root == 5 && back.key_scale == kScaleMinor && back.key_follow == 0);
    delete e;
}

// WM2 in the engine: VA POLY (track 5) with CHORD MINOR in C major. On D the key's triad is D minor
// too: IN KEY and FREE play the same. On C the key says C major: they differ. The CHORD knob says KEY 3.
void test_chords_in_key() {
    auto take = [](int follow, int note) {
        Engine* e = make_engine(false);
        e->command(cmd(Cmd::KeySet, 0, 0, 1, follow));
        e->command(cmd(Cmd::SetParam, 5, 0, 3, 0, 0, param_value_of_index(param_def(MachineId::VaPoly, 3), 1)));
        e->command(cmd(Cmd::NoteOn, 5, 0, 0, note, 100));
        static float buf[2 * kB * 200];
        for (int b = 0; b < 200; b++) e->render(buf + 2 * kB * b, kB);
        std::vector<float> out(buf, buf + 2 * kB * 200);
        delete e;
        return out;
    };
    CHECK(take(1, 50) == take(0, 50));
    CHECK(take(1, 48) != take(0, 48));
    // CLOSE: the first chord is as written; the second is voiced near it.
    auto prog = [](int follow) {
        Engine* e = make_engine(false);
        e->command(cmd(Cmd::KeySet, 0, 0, 0, 5, kScaleMinor));
        e->command(cmd(Cmd::KeySet, 0, 0, 1, follow));
        e->command(cmd(Cmd::SetParam, 5, 0, 3, 0, 0, param_value_of_index(param_def(MachineId::VaPoly, 3), 3)));
        static float buf[2 * kB * 400];
        e->command(cmd(Cmd::NoteOn, 5, 0, 0, 53, 100));
        for (int b = 0; b < 200; b++) e->render(buf + 2 * kB * b, kB);
        e->command(cmd(Cmd::NoteOff, 5, 0, 0, 53));
        e->command(cmd(Cmd::NoteOn, 5, 0, 0, 49, 100));
        for (int b = 200; b < 400; b++) e->render(buf + 2 * kB * b, kB);
        std::vector<float> out(buf, buf + 2 * kB * 400);
        delete e;
        return out;
    };
    const std::vector<float> in_key = prog(1), close = prog(2);
    CHECK(std::equal(in_key.begin(), in_key.begin() + 2 * kB * 200, close.begin()));
    CHECK(!std::equal(in_key.begin() + 2 * kB * 200, in_key.end(), close.begin() + 2 * kB * 200));
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SelectTrack, 5));
    e->command(cmd(Cmd::SetParam, 5, 0, 3, 0, 0, param_value_of_index(param_def(MachineId::VaPoly, 3), 3)));
    rms(*e, 1);   // the knob resolves at the block
    e->build_view(*g_view);
    CHECK(std::strcmp(g_view->params[3].text, "KEY 7") == 0);
    e->command(cmd(Cmd::KeySet, 0, 0, 1, 0));
    e->build_view(*g_view);
    CHECK(std::strcmp(g_view->params[3].text, "MIN7") == 0);
    delete e;
}

}  // namespace

int main() {
    test_chords_in_key();
    test_key();
    test_arithmetic();
    test_energy_in_the_engine();
    test_transpose();
    return finish("test_engine_moves");
}
