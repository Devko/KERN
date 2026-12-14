// The template machine (machines/sdk/template_machine.hpp) against the machine contract
// (tests/machine_contract.hpp): the shortest test a machine needs. Copy this file for a machine of your own.
#include "machine_contract.hpp"
#include "machines/sdk/template_machine.hpp"

using namespace kern;
using namespace kern::test;

int main() {
    contract::Spec spec;
    spec.name = "TEMPLATE";
    for (int i = 0; i < mach::kTrackParams; i++) spec.defaults.v[i] = 64;
    contract::run(
        spec,
        [] {
            auto* m = new mach::TemplateMachine;
            m->init(44100.0f);
            return static_cast<mach::Machine*>(m);
        },
        [](mach::Machine* m) { delete m; },
        [](mach::Machine* m) { return static_cast<mach::PolyMachine*>(static_cast<mach::TemplateMachine*>(m)); });

    // What the template promises beyond the contract: the pitch is the note's, the cutoff byte is a curve.
    {
        mach::TemplateMachine m;
        m.init(44100.0f);
        mach::TrackParams p{};
        for (int i = 0; i < mach::kTrackParams; i++) p.v[i] = 64;
        p.v[mach::kTmTone] = 127;
        p.v[mach::kTmWave] = 0;
        p.v[mach::kTmSustain] = 127;
        m.prepare(p);
        m.trigger(contract::trig(57, 110, 0, 0, true));   // A3, 220 Hz
        std::vector<float> v;
        for (int b = 0; b < 400; b++) {
            float out[contract::kBlock] = {};
            m.render_add(out, contract::kBlock);
            v.insert(v.end(), out, out + contract::kBlock);
        }
        size_t first = 0, last = 0;
        int n = 0;
        for (size_t i = 4000; i + 1 < v.size(); i++)
            if (v[i - 1] <= 0.0f && v[i] > 0.0f) {
                if (n == 0) first = i;
                last = i;
                n++;
            }
        const double hz = n > 1 ? double(n - 1) * 44100.0 / double(last - first) : 0.0;
        CHECK(std::fabs(hz - 220.0) < 2.0);
        CHECK(mach::tm_cutoff_hz(0) > 79.0f && mach::tm_cutoff_hz(0) < 81.0f);
        CHECK(mach::tm_cutoff_hz(127) > 11000.0f && mach::tm_cutoff_hz(127) < 13000.0f);
    }
    if (g_fail != 0) {
        std::fprintf(stderr, "%d of %d checks failed\n", g_fail, g_checks);
        return 1;
    }
    std::printf("test_machine_template: %d checks ok\n", g_checks);
    return 0;
}
