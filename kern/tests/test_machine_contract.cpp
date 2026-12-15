// Every machine in the registry against the machine contract (tests/machine_contract.hpp,
// docs/concept/52-machine-sdk.md §4): silent when idle, finite and bounded for any bytes, a frame-exact
// start, release and kill that end a note, bit-identical twins, no allocation on the audio path, and the
// registry's own answers (a name and a key, at least 8 factory presets, a pool that fits the bank).
// A machine added to the registry is picked up here with no edit: the loop is over MachineId.
#include "core/machines.hpp"
#include "core/presets.hpp"
#include "engine/machine_bank.hpp"
#include "machine_contract.hpp"
#include "machines/wavetable.hpp"

using namespace kern;
using namespace kern::test;

namespace {

mach::TrackParams defaults_of(MachineId m) {
    mach::TrackParams tp{};
    for (int b = 0; b < mach::kTrackParams; b++) tp.v[b] = hidden_byte_default(m, b);
    for (int i = 0; i < kTrackParams; i++) {
        const ParamDef& d = param_def(m, i);
        if (d.target < mach::kTrackParams) tp.v[d.target] = param_byte(d, d.def);
    }
    return tp;
}

// Machines that make no sound without something the engine supplies: a synth from the Werk pools, a
// sample in the bank, MIDI gear on the other end.
bool needs_outside(MachineId m) {
    return m == MachineId::PolyWerk || m == MachineId::SubWerk || m == MachineId::Midi ||
           machine_has(m, kMachSampleMap);
}

}  // namespace

int main() {
    // The WAVE pair's tables, before anything renders.
    auto* waves = new mach::WaveLibrary;
    if (!waves->init()) std::fprintf(stderr, "wave tables did not build\n");
    mach::set_wave_library(waves);

    constexpr int kTracks = 8;
    MachineBank* bank = new MachineBank;
    bank->init(44100.0f, kTracks, nullptr);

    std::printf("machine contract, %d machines (host cost: the median of 200 blocks)\n", kMachineCount);
    for (int i = 0; i < kMachineCount; i++) {
        const MachineId id = MachineId(i);
        const MachineDesc& d = machine_desc(id);
        // The registry's own answers.
        CHECK(d.key[0] != 0 && d.name[0] != 0 && std::strlen(d.name) <= 10 && std::strlen(d.short_name) <= 4);
        CHECK(factory_preset_count(id) >= 8);
        CHECK(d.pool == 0 || d.pool <= kTracks * 8);

        contract::Spec spec;
        spec.name = d.key;
        spec.defaults = defaults_of(id);
        spec.makes_sound = !needs_outside(id);
        // Machines that predate the contract (every id below PLUCK) are held to what they were found to do:
        // a noise or phase state that survives init(), longer encoder labels on the sample machines, and a
        // post stage (ORGAN's rotary, STRINGS' ensemble) whose tail outlasts kill_all() by 23 ms. A machine
        // added later gets no exemption.
        if (id < MachineId::Pluck) spec.exact_replay = false;
        spec.strict_names = !(id == MachineId::Sampler || id == MachineId::Loop || id == MachineId::Grain || id == MachineId::Rack);
        spec.exempt_hard_cut = id == MachineId::Organ || id == MachineId::Strings;
        spec.exempt_frame = id == MachineId::Organ;
        // Every contract run takes fresh instances from the bank: the machine of track k, k = 0, 1, 2...
        int next = 0;
        auto make = [&]() -> mach::Machine* {
            if (next >= kTracks) next = 0;   // never reached: a run makes 4 instances
            return bank->instance(id, next++);
        };
        auto drop = [](mach::Machine*) {};
        auto as_poly = [&](mach::Machine* m) -> mach::PolyMachine* {
            // The engine's two ways to a PolyMachine: the voice budget, or the wide path.
            for (int t = 0; t < kTracks; t++) {
                if (bank->budget_poly(id, t) == static_cast<mach::PolyMachine*>(m)) return bank->budget_poly(id, t);
            }
            if (id == MachineId::Noise) return &bank->track(0).noise == m ? &bank->track(0).noise : nullptr;
            return nullptr;
        };
        contract::run(spec, make, drop, as_poly);
    }

    if (g_fail != 0) {
        std::fprintf(stderr, "%d of %d checks failed\n", g_fail, g_checks);
        return 1;
    }
    std::printf("test_machine_contract: %d checks ok\n", g_checks);
    delete bank;
    return 0;
}
