// The clip indicator on the panel (LV42, personalities/step/feedback.cpp render_over): while the engine
// says something clipped in the last 2 s, the top right pad flashes red (and only that pad changes);
// older, or none, or a view from before the indicator: nothing.
#include <cstdio>
#include <vector>
#include "personalities/step/step_map.hpp"

static int g_fail = 0, g_checks = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        ++g_checks;                                                                      \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using namespace kern;
using kern::step::kMs;

namespace {

constexpr int kCorner = 7;   // pad n = row * 8 + col, row 0 the top

bool red(const Rgb& c) { return c.r > 100 && c.g < 80 && c.b < 80; }
bool dark(const Rgb& c) { return c.r == 0 && c.g == 0 && c.b == 0; }

}  // namespace

int main() {
    step::StepMap map;
    std::vector<Command> cmds;
    EngineView* v = new EngineView{};
    v->version = kViewVersion;
    v->track_count = 8;
    v->queued_pattern = 255;
    v->bpm = 120.f;
    SurfaceOut calm{}, out{};
    SurfaceView sv{};
    uint64_t t = 1000 * kMs;
    map.on_view(*v, t);
    map.render(calm, sv, t);
    CHECK(!red(calm.pads[kCorner]));   // nothing clipped: the pad is what the page says

    v->over_kind = 1;   // a track clipped just now
    v->over_idx = 2;
    v->over_age_ms = 100;
    v->over_tracks = 1ull << 2;
    map.on_view(*v, t);
    int reds = 0, darks = 0;
    for (int i = 0; i < 20; ++i) {   // 20 frames over 0.5 s: the pad alternates red and dark
        t += 25 * kMs;
        map.render(out, sv, t);
        reds += red(out.pads[kCorner]);
        darks += dark(out.pads[kCorner]);
        for (int p = 0; p < 64; ++p)   // no other pad is touched
            if (p != kCorner) CHECK(out.pads[p].r == calm.pads[p].r && out.pads[p].g == calm.pads[p].g && out.pads[p].b == calm.pads[p].b);
    }
    CHECK(reds >= 6 && darks >= 6);

    v->over_age_ms = 2000;   // held 2 s, no more
    map.on_view(*v, t);
    for (int i = 0; i < 8; ++i) {
        t += 25 * kMs;
        map.render(out, sv, t);
        CHECK(!red(out.pads[kCorner]));
    }
    v->over_age_ms = 100;
    v->version = 66;   // a view from before the indicator
    map.on_view(*v, t);
    for (int i = 0; i < 8; ++i) {
        t += 25 * kMs;
        map.render(out, sv, t);
        CHECK(!red(out.pads[kCorner]));
    }
    std::printf("test_surface_over: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
