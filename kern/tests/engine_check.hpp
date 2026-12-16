// Shared bits of the engine tests (tests/test_engine_*.cpp): a non-aborting CHECK and helpers to
// drive an Engine block by block. Each test file is its own binary with its own main().
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstdlib>
#include <cstring>

#include "core/factory.hpp"
#include "core/projfile.hpp"
#include "engine/engine.hpp"

namespace kern::test {

inline int g_fail = 0;
inline int g_checks = 0;

#define CHECK(c)                                                                       \
    do {                                                                               \
        ::kern::test::g_checks++;                                                      \
        if (!(c)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
            ++::kern::test::g_fail;                                                    \
        }                                                                              \
    } while (0)

inline Command cmd(Cmd type, int track = 0, int step = 0, int param = 0, int a = 0, int32_t b = 0, float f = 0.0f) {
    Command c{};
    c.type = type;
    c.track = uint8_t(track);
    c.step = uint8_t(step);
    c.param = int16_t(param);
    c.a = int16_t(a);
    c.b = b;
    c.f = f;
    return c;
}

// Sharding (make test, TEST_SHARDS): KERN_TEST_SHARD=i/n runs every n-th unit of work, starting at
// the i-th; each call is one unit. Unset or 0/1: everything.
inline bool shard_take() {
    static int i = -1, n = 1, next = 0;
    if (i < 0) {
        i = 0;
        if (const char* s = std::getenv("KERN_TEST_SHARD")) {
            int a = 0, b = 1;
            if (std::sscanf(s, "%d/%d", &a, &b) == 2 && b > 0 && a >= 0 && a < b) { i = a; n = b; }
        }
    }
    return next++ % n == i;
}

// An engine on the factory project (or an empty one).
inline Engine* make_engine(bool factory = true) {
    Engine* e = new Engine;
    e->init(44100.0f);
    Project* p = new Project;
    if (factory) factory_project(*p);
    else project_init(*p);
    e->set_project(*p);
    delete p;
    return e;
}

inline void run_blocks(Engine& e, int blocks) {
    static float buf[2 * Engine::kBlock];
    for (int i = 0; i < blocks; i++) e.render(buf, Engine::kBlock);
}

// Existing preset/undo tests isolate model behavior from the separately tested background meter.
[[gnu::noinline]] inline void acknowledge_preview(Engine& e) {
    PreviewRequest request;
    while (e.to_preview.pop(request))
        CHECK(e.from_preview.push(PreviewResult{request.token, request.candidate_seq, request.track, true, 0.f}));
}

// The project as bytes: the comparison that ignores struct padding.
inline size_t project_bytes(const Project& p, uint8_t* buf) { return project_write(p, buf, kProjectFileMax); }

inline int finish(const char* name) {
    std::printf("%s: %d checks, %d failed\n", name, g_checks, g_fail);
    return g_fail ? 1 : 0;
}

}  // namespace kern::test
