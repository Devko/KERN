#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

#include "core/presets.hpp"
#include "core/settings.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

inline void settle(Engine& e, Storage& st, EngineView& v) {
    for (int k = 0; k < 4; k++) {
        run_blocks(e, 1);
        while (st.preset_poll(e)) {}
        acknowledge_preview(e);
    }
    run_blocks(e, 1);
    e.build_view(v);
}

inline void send(Engine& e, Storage& st, EngineView& v, const Command& c) {
    e.command(c);
    settle(e, st, v);
}

inline int track_of(const Project& p, MachineId m) {
    for (int t = 0; t < p.track_count; t++)
        if (p.tracks[t].machine == uint8_t(m)) return t;
    return -1;
}

inline float peak(Engine& e, int blocks) {
    static float buf[2 * Engine::kBlock];
    float pk = 0;
    for (int i = 0; i < blocks; i++) {
        e.render(buf, Engine::kBlock);
        for (float x : buf) pk = std::fmax(pk, std::fabs(x));
    }
    return pk;
}

// The tails of what came before are gone.
inline void quiet(Engine& e) {
    peak(e, 1500);
    const float tail = peak(e, 20);
    if (tail >= 1e-4f) std::printf("tail %g\n", tail);
    CHECK(tail < 1e-4f);
}

}  // namespace
