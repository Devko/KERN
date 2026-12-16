#include "engine_check.hpp"
#include "engine/audio_callback.hpp"
#include "engine/command_effects.hpp"
#include <algorithm>
#include <array>
#include <memory>

using namespace kern;
using namespace kern::test;

namespace {
void test_effects() {
    struct Case { Command command; int mode; bool invalidate, keep; };
    const Case cases[] = {
        {cmd(Cmd::MidiClockIn), kClockInternal, false, true},
        {cmd(Cmd::MidiClockIn), kClockSend, false, true},
        {cmd(Cmd::MidiClockIn), kClockFollow, false, false},
        {cmd(Cmd::MidiClockIn), kClockFollowSend, false, false},
        {cmd(Cmd::NoteOff, 1), 0, false, false},
        {cmd(Cmd::NoteOn, 0), 0, false, true},
        {cmd(Cmd::PadPressure, 1, 0, 0, 1), 0, true, true},
        {cmd(Cmd::SetParam, 0), 0, true, true},
        {cmd(Cmd::SetParam, 1), 0, true, false},
        {cmd(Cmd::FxSet, 1, 0, kFxTgtSendD), 0, true, true},
        {cmd(Cmd::FxSet, 1, 0, kFxTgtInsert1), 0, true, false},
        {cmd(Cmd::ProjectLoad), 0, true, true},
        {cmd(Cmd::PlayFromTop), 0, true, false},
    };
    for (const auto& test : cases) {
        const auto effects = command_effects(test.command, 1, test.mode);
        CHECK(effects.invalidate_resolve == test.invalidate);
        CHECK(effects.keep_freeze == test.keep);
    }
}

using Queue = SpscRing<Command, 1024>;
void test_refill() {
    Queue surface{}, ui{};
    for (int i = 0; i < 1024; ++i) {
        CHECK(surface.push(cmd(Cmd::NoteOff, 0, 0, 0, i)));
        CHECK(ui.push(cmd(Cmd::Panic, 0, 0, 0, i)));
    }
    int seen = 0;
    for (int pass = 0; pass < 2; ++pass) {
        CHECK(dispatch_queued(surface, ui, [&](const Command& c) {
            CHECK(c.type == (seen % 2048 < 1024 ? Cmd::NoteOff : Cmd::Panic));
            CHECK(c.a == seen % 1024 + pass * 1024);
            ++seen;
            if (!pass && seen <= 2048) {
                auto next = c;
                next.a += 1024;
                CHECK((c.type == Cmd::NoteOff ? surface : ui).push(next));
            }
        }) == 2048);
        CHECK(seen == (pass + 1) * 2048);
    }
    CHECK(!surface.size() && !ui.size());
    CHECK(surface.push(cmd(Cmd::Nop)));
    CHECK(dispatch_queued(surface, ui, [&](const Command&) { CHECK(ui.push(cmd(Cmd::Panic))); }) == 1);
    CHECK(ui.size() == 1);
}

struct Device : AudioDevice {
    AudioConfig cfg{};
    bool open(const AudioConfig&) override { return true; }
    bool start(AudioCallback, void*) override { return true; }
    void stop() override {}
    const AudioConfig& config() const override { return cfg; }
    uint32_t xruns() const override { return 0; }
    const char* name() const override { return "test"; }
};

// Keep GCC's object-size analysis from treating a nested ring as its atomic head.
[[gnu::noinline]] bool enqueue(Queue& queue, const Command& command) {
    return queue.push(command);
}

void test_callback() {
    Device device;
    RenderPool pool;
    std::unique_ptr<Engine> e(make_engine());
    auto shm = std::make_unique<ShmLayout>();
    auto view = std::make_unique<EngineView>();
    Queue surface{};
    AudioCtx ctx{};
    ctx.engine = e.get();
    ctx.shm = shm.get();
    ctx.surface_ring = &surface;
    ctx.device = &device;
    ctx.view = view.get();
    ctx.block_seconds = 1.f / 44100;
    float out[2 * Engine::kBlock]{};
    auto render = [&] { audio_cb(&ctx, out, 2, nullptr, 0, Engine::kBlock); };
    CHECK(enqueue(surface, cmd(Cmd::PlayFromTop)));
    render();
    CHECK(ctx.phases.take().commands == 0);
    ctx.profile_pool = &pool;
    CHECK(pool.start(1, nullptr, 0, 100) == 1);
    e->set_render_pool(&pool, 2);
    constexpr int n = 512;
    std::array<uint32_t, n> total{}, dispatch{}, publish{}, wait{};
    unsigned late = 0;
    int views = 0;
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < 32; ++j) {
            CHECK(enqueue(surface, cmd(Cmd::SetLevel, j % 4, 0, 0, 0, 0, float(j) / 32)));
            CHECK(enqueue(shm->ui_to_engine, cmd(Cmd::SetPan, j % 4, 0, 0, 0, 0, float(j) / 32)));
        }
        ctx.busy_ns.store(0);
        render();
        auto stats = ctx.phases.take();
        CHECK(stats.commands == 64);
        total[i] = uint32_t(ctx.busy_ns.load());
        dispatch[i] = stats.dispatch_ns;
        if (stats.publish_ns) publish[views++] = stats.publish_ns;
        wait[i] = stats.wait_ns;
        late += stats.late;
    }
    CHECK(views > 0);
    CHECK(shm->header.heartbeat.load() == n + 1);
    CHECK(!surface.size() && !shm->ui_to_engine.size());
    auto p99 = [](auto& a, int count) {
        std::sort(a.begin(), a.begin() + count);
        return double(a[count * 99 / 100]) / 1000;
    };
    std::printf("64 commands/callback, p99 us: total %.1f dispatch %.1f publish %.1f wait %.1f, late %u/%d\n",
                p99(total, n), p99(dispatch, n), p99(publish, views), p99(wait, n), late, n);
    pool.stop();
}
}  // namespace

int main() {
    test_effects();
    test_refill();
    test_callback();
    return finish("test_engine_callback");
}
