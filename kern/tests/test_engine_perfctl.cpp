#include <cstring>
// Performance controls (PERF pass): what the launch quantization times (08 §4) beyond the pattern
// queue and STOP ALL (test_engine_sequencer): mutes and solos from any sender with b = -1, and
// scene recall (a scene tap snaps the crossfader at the line, SHIFT now); and WARMTH, the master
// saturation on the master page's second Q-Link bank: command, view, project file, sound.
#include <cmath>

#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;

double step_frames(float bpm) { return 44100.0 * 60.0 / (double(bpm) * 4.0); }

void run_to(Engine& e, double frame) {
    while (double(e.frame()) < frame) run_blocks(e, 1);
}

// QueueMute / QueueSolo with b = -1 follow the project's launch quantization: 1/4 here.
void test_mutes_on_launch_quantize() {
    Engine* e = make_engine();
    const double sf = step_frames(e->project().bpm);
    e->command(cmd(Cmd::SetLaunchQuantize, 0, 0, 0, 5));   // 1/4
    e->command(cmd(Cmd::PlayFromTop));
    run_to(*e, 1.5 * sf);                                   // inside step 2
    e->command(cmd(Cmd::QueueMute, 2, 0, 0, 1, -1));
    e->command(cmd(Cmd::QueueSolo, 3, 0, 0, 1, -1));
    e->build_view(*g_view);
    CHECK(g_view->pending_mute == (1ull << 2) && g_view->pending_solo == (1ull << 3));
    CHECK(e->project().tracks[2].mute == 0);
    run_to(*e, 4.0 * sf - 64.0);                            // just before the next quarter
    CHECK(e->project().tracks[2].mute == 0 && e->project().tracks[3].solo == 0);
    run_blocks(*e, 2);
    CHECK(e->project().tracks[2].mute == 1 && e->project().tracks[3].solo == 1);
    // "None": at once.
    e->command(cmd(Cmd::SetLaunchQuantize, 0, 0, 0, 0));
    e->command(cmd(Cmd::QueueMute, 2, 0, 0, 0, -1));
    CHECK(e->project().tracks[2].mute == 0);
    e->build_view(*g_view);
    CHECK(g_view->launch_quantize == 0 && g_view->pending_mute == 0);
    delete e;
}

// A scene tap: at the next launch-quantize line while playing; at once when stopped, on "none",
// or with b = 0 (SHIFT). A crossfader move cancels a pending recall; STOP lands it.
void test_scene_recall() {
    Engine* e = make_engine();
    const double bar = 16.0 * step_frames(e->project().bpm);
    e->command(cmd(Cmd::SceneRecall, 0, 0, 0, 1, -1));      // stopped: at once
    CHECK(e->crossfader() == 1.0f);
    e->command(cmd(Cmd::PlayFromTop));
    run_to(*e, 0.25 * bar);
    e->command(cmd(Cmd::SceneRecall, 0, 0, 0, 0, -1));      // 1 bar (the default): waits
    e->build_view(*g_view);
    CHECK(e->crossfader() == 1.0f && g_view->scene_pending == 0);
    run_to(*e, bar - 64.0);
    CHECK(e->crossfader() == 1.0f);
    run_blocks(*e, 2);
    CHECK(e->crossfader() == 0.0f);
    e->build_view(*g_view);
    CHECK(g_view->scene_pending == 255);
    // SHIFT (b = 0): now.
    e->command(cmd(Cmd::SceneRecall, 0, 0, 0, 1, 0));
    CHECK(e->crossfader() == 1.0f);
    // The fader moved by hand cancels a pending recall.
    e->command(cmd(Cmd::SceneRecall, 0, 0, 0, 0, -1));
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 0.6f));
    run_to(*e, 3.0 * bar + 128.0);
    CHECK(std::fabs(e->crossfader() - 0.6f) < 1e-6f);
    // a = -1 cancels; STOP lands a pending one (like a pending mute).
    e->command(cmd(Cmd::SceneRecall, 0, 0, 0, 1, -1));
    e->command(cmd(Cmd::SceneRecall, 0, 0, 0, -1, -1));
    e->build_view(*g_view);
    CHECK(g_view->scene_pending == 255);
    e->command(cmd(Cmd::SceneRecall, 0, 0, 0, 1, -1));
    e->command(cmd(Cmd::Stop));
    CHECK(e->crossfader() == 1.0f);
    // A recall is a performance move: not an edit, not undoable.
    CHECK(e->undo_depth() == 0);
    delete e;
}

void render_into(Engine& e, float* out, int blocks) {
    for (int b = 0; b < blocks; b++) e.render(out + 2 * Engine::kBlock * b, Engine::kBlock);
}

void test_warmth() {
    Engine* e = make_engine();
    e->build_view(*g_view);
    CHECK(std::strcmp(g_view->master2[0].name, "WARMTH") == 0);
    CHECK(std::fabs(g_view->master2[0].value - 0.3f) < 1e-6f);   // as WRM was fixed before
    CHECK(std::strcmp(g_view->master2[0].text, "30%") == 0);
    CHECK(std::strcmp(g_view->master2[1].name, "LOW") == 0);       // the kill EQ's knobs (STRATA port)
    CHECK(std::strcmp(g_view->master2[1].text, "0 dB") == 0);
    CHECK(g_view->master2[4].name[0] == 0);                         // unused knobs have no name
    e->command(cmd(Cmd::Master2Nudge, 0, 0, kM2Warmth, 0, 0, 0.2f));
    CHECK(std::fabs(e->project().master2[kM2Warmth] - 0.5f) < 1e-6f);
    e->command(cmd(Cmd::Master2Set, 0, 0, kM2Warmth, 0, 0, -1.0f));
    e->build_view(*g_view);
    CHECK(e->project().master2[kM2Warmth] == 0.0f && std::strcmp(g_view->master2[0].text, "OFF") == 0);
    e->command(cmd(Cmd::Master2Set, 0, 0, 7, 0, 0, 1.0f));          // no such param: ignored
    CHECK(e->project().master2[kM2Warmth] == 0.0f);
    // The project file keeps it; a file without MST2 opens at the old fixed 0.3.
    e->command(cmd(Cmd::Master2Set, 0, 0, kM2Warmth, 0, 0, 0.8f));
    static uint8_t buf[kProjectFileMax];
    const size_t n = project_bytes(e->project(), buf);
    CHECK(n > 0);
    Project* q = new Project;
    CHECK(project_read(*q, buf, n));
    CHECK(std::fabs(q->master2[kM2Warmth] - 0.8f) < 1e-6f);
    size_t at = 12;   // past the header: find MST2 and rename it, as an older writer's file
    bool found = false;
    while (at + 8 <= n) {
        uint32_t len;
        std::memcpy(&len, buf + at + 4, 4);
        if (std::memcmp(buf + at, "MST2", 4) == 0) { std::memcpy(buf + at, "XXXX", 4); found = true; break; }
        at += 8 + len;
    }
    CHECK(found);
    CHECK(project_read(*q, buf, n));
    CHECK(std::fabs(q->master2[kM2Warmth] - 0.3f) < 1e-6f);
    delete q;
    delete e;

    // The sound: the same take with WARMTH off and full differs, and off is not the default.
    constexpr int kBlocks = 600;   // ~0.9 s
    static float a[2 * Engine::kBlock * kBlocks], b[2 * Engine::kBlock * kBlocks], c[2 * Engine::kBlock * kBlocks];
    float* outs[3] = {a, b, c};
    const float w[3] = {0.0f, 1.0f, 0.3f};
    for (int i = 0; i < 3; i++) {
        Engine* x = make_engine();
        x->command(cmd(Cmd::Master2Set, 0, 0, kM2Warmth, 0, 0, w[i]));
        x->command(cmd(Cmd::PlayFromTop));
        render_into(*x, outs[i], kBlocks);
        delete x;
    }
    double d01 = 0.0, d02 = 0.0;
    for (int i = 0; i < 2 * Engine::kBlock * kBlocks; i++) {
        d01 += std::fabs(double(a[i] - b[i]));
        d02 += std::fabs(double(a[i] - c[i]));
    }
    CHECK(d01 > d02 && d02 > 0.0);
    std::printf("  warmth: |off - full| %.2f, |off - 0.3| %.2f\n", d01, d02);
}

}  // namespace

// 11 §4 item 3 (D3): the physical crossfader (b = 1) picks up after a snap: it moves nothing until
// it reaches or crosses the morph; the screen (b = 0) and a scene recall are snaps.
void test_fader_pickup() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 1, 0.3f));      // first move: no snap yet, it acts
    CHECK(std::fabs(e->crossfader() - 0.3f) < 1e-6f);
    e->build_view(*g_view);
    CHECK(std::fabs(g_view->fader_pos - 0.3f) < 1e-6f && !g_view->fader_held_off);
    e->command(cmd(Cmd::SceneRecall, 0, 0, 0, 1, 0));           // snap to B; the fader is at 30 %
    CHECK(e->crossfader() == 1.0f);
    e->build_view(*g_view);
    CHECK(g_view->fader_held_off);
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 1, 0.4f));      // still below: nothing moves
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 1, 0.9f));
    CHECK(e->crossfader() == 1.0f);
    e->build_view(*g_view);
    CHECK(std::strstr(g_view->toast, "100%") != nullptr);
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 1, 0.99f));     // within reach: picked up
    CHECK(std::fabs(e->crossfader() - 0.99f) < 1e-6f);
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 1, 0.5f));      // and follows from then on
    CHECK(std::fabs(e->crossfader() - 0.5f) < 1e-6f);
    // A crossing picks up too (a fast move jumps over the morph between two readings).
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 0.2f));      // the screen sets 20 %
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 1, 0.45f));
    CHECK(std::fabs(e->crossfader() - 0.2f) < 1e-6f);
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 1, 0.1f));      // crossed 20 %
    CHECK(std::fabs(e->crossfader() - 0.1f) < 1e-6f);
    e->build_view(*g_view);
    CHECK(!g_view->fader_held_off);
    // A snap to where the fader already is needs no pickup.
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 1, 0.0f));
    e->command(cmd(Cmd::SceneRecall, 0, 0, 0, 0, 0));
    e->build_view(*g_view);
    CHECK(!g_view->fader_held_off);
    delete e;
}

// DELETE + MUTE / SOLO is one command with one toast (11 §4 item 11): every mute off at the line,
// a pending mute cancelled; stopped, at once; nothing on: says so.
static void test_clear_mutes() {
    Engine* e = make_engine();
    const double sf = step_frames(e->project().bpm);
    e->command(cmd(Cmd::SetMute, 1, 0, 0, 1));
    e->command(cmd(Cmd::SetMute, 4, 0, 0, 1));
    e->command(cmd(Cmd::PlayFromTop));
    run_to(*e, 2.5 * sf);
    e->command(cmd(Cmd::QueueMute, 6, 0, 0, 1, -1));   // waits for bar 2
    e->command(cmd(Cmd::ClearMutes, 0, 0, 0, 0, -1));
    e->build_view(*g_view);
    CHECK(std::strcmp(g_view->toast, "3 mutes clear at bar 2") == 0);
    CHECK(g_view->pending_mute == ((1ull << 1) | (1ull << 4)));
    run_to(*e, 16.0 * sf + 128.0);
    CHECK(!e->project().tracks[1].mute && !e->project().tracks[4].mute && !e->project().tracks[6].mute);
    e->command(cmd(Cmd::ClearMutes, 0, 0, 0, 0, -1));
    e->build_view(*g_view);
    CHECK(std::strcmp(g_view->toast, "No mutes to clear") == 0);
    e->command(cmd(Cmd::Stop));
    e->command(cmd(Cmd::SetSolo, 2, 0, 0, 1));
    e->command(cmd(Cmd::ClearMutes, 0, 0, 0, 1, -1));
    e->build_view(*g_view);
    CHECK(std::strcmp(g_view->toast, "1 solo cleared") == 0 && !e->project().tracks[2].solo);
    delete e;
}

int main() {
    test_clear_mutes();
    test_mutes_on_launch_quantize();
    test_scene_recall();
    test_warmth();
    test_fader_pickup();
    return finish("test_engine_perfctl");
}
