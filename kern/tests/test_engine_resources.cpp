// Exercise partial teardown at each fallible allocation in Engine::init.
#include <cmath>
#include <new>
#include "engine_check.hpp"
#include "engine/storage.hpp"
#include "machines/wavetable.hpp"
#include "engine/jamrec.hpp"
#include "engine/resample.hpp"
#include "engine/render_memory.hpp"

using namespace kern;
using namespace kern::test;

static int allocation = 0, fail_at = 0;
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    return ++allocation == fail_at ? nullptr : ::operator new(n);
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
    return ++allocation == fail_at ? nullptr : ::operator new[](n);
}

static void test_initialization() {
    auto* e = new Engine;
    allocation = 0;
    CHECK(e->init(44100));
    const int count = allocation;
    CHECK(count > 0);
    CHECK(e->jam().capacity() && e->take().capacity());
    delete e;

    int optional = 0;
    for (int i = 1; i <= count; ++i) {
        e = new Engine;
        allocation = 0;
        fail_at = i;
        const bool ok = e->init(44100);
        fail_at = 0;
        CHECK(allocation >= i);
        if (ok) {
            ++optional;
            run_blocks(*e, 2);
        }
        delete e;
    }
    // InputLooper, its audio pool, and track freeze may be unavailable.
    CHECK(optional == 3);

    e = new Engine;
    CHECK(e->init(44100, Engine::Role::Offline));
    CHECK(!e->jam().capacity() && !e->take().capacity());
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 1));
    float buf[2 * Engine::kBlock];
    e->render(buf, Engine::kBlock);
    CHECK(e->jam().state.load() == JamRing::Idle);
    for (float sample : buf) CHECK(std::isfinite(sample));
    delete e;
}

static void test_storage_initialization() {
    char dir[] = "/tmp/kern-storage-init-XXXXXX";
    CHECK(mkdtemp(dir));
    int count = 0;
    {
        Storage st;
        allocation = 0;
        CHECK(st.init(dir));
        count = allocation;
    }
    CHECK(count > 0);
    for (int i = 1; i <= count; ++i) {
        Storage st;
        allocation = 0;
        fail_at = i;
        CHECK(!st.init(dir));
        fail_at = 0;
    }
}

int main() {
    using namespace render_memory;
    uint64_t limit = 0;
    CHECK(!preview_fits(0, true));
    CHECK(!preview_fits(128ull << 20, false));
    CHECK(preview_fits(kHeadroom + kPreviewSamples, true));
    CHECK(preview_fits(kHeadroom + kPreviewSamples + kRenderer, false));
    CHECK(!export_fits(0, false, limit));
    const auto both = kHeadroom + 2 * kRenderer + kPreviewSamples;
    CHECK(!export_fits(both - 1, true, limit));
    CHECK(export_fits(both, true, limit) && limit == 0);
    CHECK(export_fits(both, false, limit) && limit == kRenderer + kPreviewSamples);
    for (int i = 1; i <= 2; ++i) {
        mach::WaveLibrary waves;
        allocation = 0;
        fail_at = i;
        CHECK(!waves.reserve(1));
        fail_at = 0;
        CHECK(waves.reserve(1));  // a failed attempt must leave no partially installed slots
    }
    test_storage_initialization();
    test_initialization();
    return finish("test_engine_resources");
}
