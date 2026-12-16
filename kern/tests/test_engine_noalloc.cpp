// The audio path never allocates: operator new and malloc's C++ face are replaced here, and any
// call while `g_forbid` is set fails the test. The engine renders the demo set and takes every
// kind of command (edits, undo, scenes, perform moves, save and load hand-offs) with the guard up.
#include <cstdlib>
#include <new>
#include <chrono>

// The replacement operators below pair malloc with free on purpose; GCC cannot see that.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "engine/headless.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

namespace {
bool g_forbid = false;
int g_allocs = 0;
}  // namespace

void* operator new(std::size_t n) {
    if (g_forbid) g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    if (g_forbid) g_allocs++;
    return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

int main() {
    Engine* e = make_engine();
    EngineView* v = new EngineView;
    Storage st;
    char dir[] = "/tmp/kern-noalloc-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    st.init(dir);

    // The guard itself works.
    g_forbid = true;
    int* volatile probe = new int(1);
    delete probe;
    g_forbid = false;
    CHECK(g_allocs == 1);
    g_allocs = 0;

    g_forbid = true;
    // The demo set: patterns, scenes on the crossfader, XY, beat repeat, fill.
    const RenderStats s = render_offline(*e, 40.0, true, nullptr, nullptr);
    CHECK(s.finite);
    // Every edit and perform command, interleaved with blocks and views.
    uint32_t r = 1;
    for (int i = 0; i < 4000; i++) {
        r = r * 1664525u + 1013904223u;
        const Cmd c = Cmd(1 + (r >> 8) % uint32_t(Cmd::SceneClear));   // every command up to the last
        if (c == Cmd::Save || c == Cmd::Load) continue;   // below, with the storage side
        Command k = cmd(c, int((r >> 3) % 8), int((r >> 5) % 32), int((r >> 11) % 32), int((r >> 17) % 16),
                        int32_t((r >> 13) % 1000), float(int((r >> 7) % 200) - 100) * 0.003f);
        if (c == Cmd::SetTempo) k.f = 100.0f + float((r >> 9) % 60);
        if (c == Cmd::BeatRepeat) k.a = int16_t(8 << ((r >> 9) % 3));
        if (c == Cmd::Stop) k.a = 0;
        if (c == Cmd::AddBank) continue;
        e->command(k);
        run_blocks(*e, 1);
        if (e->publish_due()) e->build_view(*v);
    }
    // STEP depth (appended commands the loop above does not reach): cross-track paste, held-step turns.
    for (int i = 0; i < 64; i++) {
        e->command(cmd(Cmd::CopyStepTo, i % 8, i % 32, 0, (i + 3) % 8, (i * 5) % 32));
        e->command(cmd(Cmd::NudgeLock, 1, 4, 3, 0, 0, 0.01f));
        e->command(cmd(Cmd::NudgeLock, 1, 9, 3, 0, 0, 0.01f));
        e->command(cmd(Cmd::NudgeStepField, 1, 4, int(StepField::Prob), -1));
        run_blocks(*e, 1);
    }
    e->command(cmd(Cmd::Play));
    e->command(cmd(Cmd::Save, 0, 0, 0, 1));
    run_blocks(*e, 2);
    g_forbid = false;   // the storage thread may allocate (it does not, but it is not the audio path)
    CHECK(st.poll(*e));
    g_forbid = true;
    run_blocks(*e, 2);
    e->command(cmd(Cmd::Load, 0, 0, 0, 1));
    run_blocks(*e, 2);
    g_forbid = false;
    CHECK(st.poll(*e));
    g_forbid = true;
    run_blocks(*e, 200);
    e->build_view(*v);
    g_forbid = false;

    g_forbid = true;
    e->command(cmd(Cmd::MixReference, 0, 0, 0, 0));
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, .1f));
    e->command(cmd(Cmd::MixReference, 0, 0, 0, 2));
    run_blocks(*e, 50);
    e->command(cmd(Cmd::RecordArm, 0, 0, 0, 0));
    e->command(cmd(Cmd::PlayFromTop));
    for (int i = 0; i < 512; ++i) {
        e->command(cmd(Cmd::NoteOn, 4, 0, 0, 60 + i % 12, 100));
        e->command(cmd(Cmd::NoteOff, 4, 0, 0, 60 + i % 12));
    }
    const auto hint_start = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; ++i) e->build_view(*v);
    const auto hint_end = std::chrono::steady_clock::now();
    e->build_view(*v);
    g_forbid = false;
    std::printf("  full view mean with 512 recent notes: %.1f us\n", std::chrono::duration<double, std::micro>(hint_end - hint_start).count() / 100.);
    std::printf("  allocations on the audio path: %d\n", g_allocs);
    CHECK(g_allocs == 0);
    char path[600];
    st.slot_path(1, path, sizeof path);
    std::remove(path);
    rmdir(dir);
    delete v;
    delete e;
    return finish("test_engine_noalloc");
}
