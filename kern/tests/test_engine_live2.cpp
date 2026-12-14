// Live pass 2 on the engine side: pattern identity (names, colours) in the view and the project
// file, the published switch point (the frame a queued pattern lands on), the step detail of the
// selected track, and the click's level and sound.
#include <cmath>

#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_v = new EngineView;

void test_identity_in_view_and_file() {
    Project* p = new Project;
    factory_project(*p);
    name_factory_patterns(*p);
    CHECK(std::strcmp(p->pattern_name[0], "GROOVE") == 0);
    CHECK(std::strcmp(p->pattern_name[3], "DROP") == 0);
    CHECK(std::strcmp(p->pattern_name[4], "A5") == 0);
    CHECK(std::strcmp(p->pattern_name[15], "B8") == 0);
    CHECK(p->tracks[1].colour == 6);           // CLAP: the screen's cyan in the shared palette
    name_factory_patterns(*p);                 // applying it again changes nothing
    CHECK(p->tracks[1].colour == 6);

    pattern_set_name(*p, 9, "  verylongname");
    CHECK(std::strcmp(p->pattern_name[9], "  VERYLO") == 0);
    pattern_set_name(*p, 10, "   ");
    CHECK(std::strcmp(p->pattern_name[10], "B3") == 0);   // empty: back to the slot's name
    p->pattern_colour[9] = 11;
    p->click_level = 0.5f;
    p->click_sound = 1;

    // Round trip through the file.
    uint8_t* a = new uint8_t[kProjectFileMax];
    uint8_t* b = new uint8_t[kProjectFileMax];
    const size_t n = project_write(*p, a, kProjectFileMax);
    Project* q = new Project;
    CHECK(project_read(*q, a, n));
    CHECK(std::strcmp(q->pattern_name[1], "BREAK") == 0);
    CHECK(std::strcmp(q->pattern_name[9], "  VERYLO") == 0);
    CHECK(q->pattern_colour[9] == 11 && q->pattern_colour[2] == 1);
    CHECK(q->click_level == 0.5f && q->click_sound == 1);
    CHECK(project_write(*q, b, kProjectFileMax) == n && std::memcmp(a, b, n) == 0);

    // In the view, and renamed / recoloured by command.
    Engine* e = new Engine;
    e->init(44100.0f);
    e->set_project(*p);
    char nm[8] = "INTRO";
    uint32_t lo = 0, hi = 0;
    std::memcpy(&lo, nm, 4);
    std::memcpy(&hi, nm + 4, 4);
    float hf;
    std::memcpy(&hf, &hi, 4);
    e->command(cmd(Cmd::SetPatternName, 0, 0, 0, 5, int32_t(lo), hf));
    e->command(cmd(Cmd::SetPatternColour, 0, 0, 0, 5, 13));
    run_blocks(*e, 1);
    e->build_view(*g_v);
    CHECK(std::strcmp(g_v->pattern_name[0], "GROOVE") == 0);
    CHECK(std::strcmp(g_v->pattern_name[5], "INTRO") == 0);
    CHECK(g_v->pattern_colour[5] == 13 && g_v->pattern_colour[3] == 12);
    CHECK(g_v->click_level == 0.5f && g_v->click_sound == 1);
    delete e;
    delete q;
    delete p;
    delete[] a;
    delete[] b;
}

// The view's switch_frame says where a queued pattern lands: render until the engine switches and
// compare (one block of tolerance: the switch is applied inside the block that crosses it).
void test_switch_point() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 200);
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 2));
    run_blocks(*e, 1);
    e->build_view(*g_v);
    CHECK(g_v->queued_pattern == 2);
    CHECK(g_v->cycle_len == pattern_master_length(e->project(), 0));
    CHECK(g_v->switch_steps > 0.f && g_v->switch_steps <= float(g_v->cycle_len));
    const uint64_t predicted = g_v->switch_frame;
    // switch_steps and switch_frame agree at this tempo
    const double step_frames = 44100.0 * 60.0 / double(e->project().bpm) / 4.0;
    CHECK(std::fabs(double(predicted - e->frame()) - double(g_v->switch_steps) * step_frames) < 2.0);
    int guard = 0;
    while (e->pattern() != 2 && guard++ < 10000) run_blocks(*e, 1);
    CHECK(e->pattern() == 2);
    const double err = double(e->frame()) - double(predicted);
    CHECK(err >= 0.0 && err <= double(Engine::kBlock));
    e->build_view(*g_v);
    CHECK(g_v->queued_pattern == 255);
    CHECK(g_v->switch_steps > float(g_v->cycle_len) - 1.f);   // a new cycle just began
    delete e;
}

// Step detail of the selected track: notes, probability, locks and scene values.
void test_step_detail() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::SelectTrack, 0));
    e->command(cmd(Cmd::SetStep, 0, 5, 0, 1));
    e->command(cmd(Cmd::NudgeLock, 0, 5, 1, 0, 0, 0.2f));
    e->command(cmd(Cmd::NudgeLock, 0, 5, 12, 0, 0, -0.1f));
    e->command(cmd(Cmd::SceneEditParam, 0, 0, 2, 1, 0, 0.1f));
    run_blocks(*e, 1);
    e->build_view(*g_v);
    CHECK((g_v->detail_flags & (kDetailScenes | kDetailSteps)) == (kDetailScenes | kDetailSteps));
    int found = 0;
    for (int l = 0; l < kMaxLocks; l++) {
        if (g_v->lock_param[5][l] == 1) { found++; CHECK(g_v->lock_value[5][l] > e->project().tracks[0].params[1]); }
        if (g_v->lock_param[5][l] == 12) found++;
    }
    CHECK(found == 2);
    CHECK(g_v->scene_value[1][2] >= 0.f && g_v->scene_value[0][2] < 0.f);
    CHECK(g_v->step_prob[5] <= 100);
    delete e;
}

// The click: level 0 silences it, LOW sounds lower (fewer zero crossings in the same time).
float click_energy(float level, int sound, int* crossings) {
    Engine* e = new Engine;
    e->init(44100.0f);
    Project* p = new Project;
    project_init(*p);   // no trigs: only the click sounds
    p->metronome = 1;
    p->click_level = level;
    p->click_sound = uint8_t(sound);
    e->set_project(*p);
    delete p;
    e->command(cmd(Cmd::PlayFromTop));
    float buf[2 * Engine::kBlock];
    double energy = 0.0;
    float prev = 0.f;
    *crossings = 0;
    for (int b = 0; b < 20; b++) {   // the first beat's click (~30 ms)
        e->render(buf, Engine::kBlock);
        for (int i = 0; i < Engine::kBlock; i++) {
            const float x = buf[2 * i];
            energy += double(x) * double(x);
            if ((x > 0.f) != (prev > 0.f) && std::fabs(x - prev) > 1e-4f) (*crossings)++;
            prev = x;
        }
    }
    delete e;
    return float(energy);
}

void test_click() {
    int zc_hi = 0, zc_lo = 0, zc0 = 0;
    const float unity = click_energy(0.7071f, 0, &zc_hi);
    const float quiet = click_energy(0.35355f, 0, &zc0);
    const float off = click_energy(0.f, 0, &zc0);
    const float low = click_energy(0.7071f, 1, &zc_lo);
    CHECK(unity > 0.01f);
    CHECK(std::fabs(quiet / unity - 1.f / 16.f) < 0.01f);   // half the level = gain / 4 = energy / 16
    CHECK(off < 1e-9f);
    CHECK(low > 0.01f);
    CHECK(zc_lo < zc_hi);
}

// The CPU guard (09 §1): a bank is not added while the audio thread's peak load is above
// Engine::kCpuGuard; the peak falls back, and then it is.
void test_cpu_guard() {
    Engine* e = make_engine(false);
    const int n = e->project().track_count;
    e->set_cpu_load(0.9f);
    e->command(cmd(Cmd::AddBank));
    CHECK(e->project().track_count == n);
    for (int i = 0; i < 2000; i++) e->set_cpu_load(0.2f);
    e->command(cmd(Cmd::AddBank));
    CHECK(e->project().track_count == n + kBankTracks);
    delete e;
}

}  // namespace

int main() {
    test_identity_in_view_and_file();
    test_switch_point();
    test_step_detail();
    test_click();
    test_cpu_guard();
    return finish("test_engine_live2");
}
