// A minute of the factory set rendered offline, the demo performance included: no NaN or inf,
// no denormals, peaks below 0 dBFS, and a level that is music rather than silence.
#include <cmath>

#include "engine/headless.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

int main() {
    Engine* e = make_engine();
    const RenderStats s = render_offline(*e, 60.0, true, nullptr, nullptr);
    const double peak_db = 20.0 * std::log10(double(s.peak) + 1e-12);
    const double rms_db = 20.0 * std::log10(s.rms + 1e-12);
    std::printf("  60 s: peak %.2f dBFS, RMS %.2f dBFS, denormals %llu, cpu mean %.1f%% max %.1f%% (host)\n",
                peak_db, rms_db, static_cast<unsigned long long>(s.denormals), 100.0 * s.cpu_mean, 100.0 * s.cpu_max);
    CHECK(s.frames == 60u * 44100u);
    CHECK(s.finite);
    CHECK(s.denormals == 0);
    CHECK(s.peak < 1.0f);
    CHECK(rms_db > -30.0 && rms_db < -8.0);
    delete e;

    // The performance-depth set (factory-demo-4): the chain, conditions, retrigs, micro, the arp.
    e = make_engine();
    const RenderStats d = render_offline(*e, 60.0, kDemoDepth, nullptr, nullptr);
    const double drms = 20.0 * std::log10(d.rms + 1e-12);
    std::printf("  depth 60 s: peak %.2f dBFS, RMS %.2f dBFS, pattern %d, chain %d slots\n",
                20.0 * std::log10(double(d.peak) + 1e-12), drms, e->pattern(), e->project().chain_len);
    CHECK(d.finite && d.denormals == 0 && d.peak < 1.0f && drms > -30.0 && drms < -8.0);
    CHECK(e->project().chain_on && e->project().chain_len == 26);
    CHECK(step_at(e->project(), 2, 1, 31).retrig == 6);
    CHECK(e->pattern() == 0);   // the song ends in GROOVE
    delete e;
    return finish("test_engine_render");
}
