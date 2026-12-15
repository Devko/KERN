// The machine registry (core/machines.hpp, docs/concept/14-machines.md): every machine has a
// sane descriptor, keys are the frozen names files store, and the facts the descriptors took over
// from per-machine switches (params.hpp's tests, presets.cpp's voice and masks, energy.cpp's
// tiers) are exactly what those switches said (14 MR1: no behaviour change).
#include <cstdio>
#include <cstring>

#include "core/energy.hpp"
#include "core/machines.hpp"
#include "core/presets.hpp"
#include "engine_check.hpp"
#include "machines/werk/polywerk.hpp"
#include "machines/werk/subwerk.hpp"

using namespace kern;
using namespace kern::test;

namespace {

// The switches as they were before the registry (PC main 9b4cf9b), kept here as the reference.
bool old_is_drum(MachineId m) { return m <= MachineId::Perc; }
// The WAVE pair came with the registry (19): VA MONO and VA POLY's voice, so the VA family.
bool old_is_va(MachineId m) {
    return m == MachineId::Va || m == MachineId::VaPoly || m == MachineId::Wave || m == MachineId::WavePoly;
}
bool old_own_filter(MachineId m) {
    return old_is_va(m) || m == MachineId::PolyWerk || m == MachineId::SubWerk || m == MachineId::Acid;
}
uint32_t old_mask(MachineId m) {
    uint32_t mask = (1u << kPresetParams) - 1u;
    if (old_is_drum(m)) mask &= ~(1u << 13);
    if (m == MachineId::Hat) mask &= ~(1u << 6);
    if (m == MachineId::Midi) mask &= ~(1u << 12);   // came with the registry: PORT is the rig's wiring
    return mask;
}
bool old_voice_allowed(MachineId m, int byte) {
    switch (m) {
        case MachineId::Kick: return byte >= 25 && byte <= 31;
        case MachineId::Snare: return byte >= 24 && byte <= 26;
        case MachineId::Hat: return byte >= 24 && byte <= 26;
        case MachineId::Va: return byte == 5 || byte == 11;
        case MachineId::VaPoly: return byte == 5 || byte == 11 || byte == 30;
        // Came with the registry (19): what no knob reaches on each.
        case MachineId::Wave: return byte == 4 || byte == 5 || byte == 10 || byte == 11 || byte == 26 || byte == 43;
        case MachineId::WavePoly:
            return byte == 4 || byte == 5 || byte == 10 || byte == 11 || byte == 30 || byte == 31 || byte == 43;
        case MachineId::Fm4: return byte == 11 || byte == 27 || byte == 28 || byte == 30 || byte == 31 || byte == 40 || byte == 41;
        // The keys and ACID (27, 28).
        case MachineId::Epiano:
        case MachineId::Strings: return byte == 11;
        case MachineId::Organ: return byte == 11 || byte == 42 || byte == 43;
        case MachineId::Acid: return byte == 5 || byte == 11;
        default: return false;
    }
}
uint8_t old_hidden(MachineId m, int byte) {
    switch (m) {
        case MachineId::Kick: return byte == 24 ? 110 : byte == 25 ? 50 : byte == 26 ? 40 : 0;
        case MachineId::Snare: return byte == 25 ? 50 : 0;
        case MachineId::Va: return byte == 5 ? 72 : byte == 11 ? 120 : 0;
        case MachineId::VaPoly: return byte == 5 ? 78 : byte == 11 ? 105 : 0;
        case MachineId::PolyWerk:
        case MachineId::SubWerk: return byte == 5 ? 64 : 0;
        case MachineId::Wave: return byte == 5 ? 72 : byte == 10 ? 64 : byte == 11 ? 118 : byte == 43 ? 64 : 0;
        case MachineId::WavePoly: return byte == 5 ? 78 : byte == 10 ? 64 : byte == 11 ? 81 : byte == 43 ? 64 : 0;
        case MachineId::Fm4: return byte == 11 ? 98 : byte == 31 ? 64 : byte == 40 ? 48 : 0;
        case MachineId::Epiano: return byte == 11 ? 100 : 0;
        case MachineId::Strings: return byte == 11 ? 79 : 0;
        case MachineId::Organ: return byte == 11 ? 100 : byte == 5 ? 127 : byte == 6 ? 20 : 0;
        case MachineId::Acid: return byte == 5 ? 72 : byte == 11 ? 82 : 0;
        default: return 0;
    }
}
EnergyTier old_tier(MachineId m) {
    switch (m) {
        case MachineId::Hat: return EnergyTier::hats;
        case MachineId::Perc: return EnergyTier::perc;
        case MachineId::Snare: return EnergyTier::mid;
        case MachineId::Sampler: return EnergyTier::mid;   // came with the registry (15): no old switch
        case MachineId::Loop: return EnergyTier::mid;      // the same (17)
        case MachineId::Rack: return EnergyTier::mid;      // the SAMPLER's (55)
        case MachineId::Grain: return EnergyTier::pad;     // energy.hpp named GRAIN pad before it came (18)
        case MachineId::Midi: return EnergyTier::midi;     // the MID tier energy.hpp kept for it
        case MachineId::Va:
        case MachineId::Wave: return EnergyTier::line;
        case MachineId::VaPoly:
        case MachineId::WavePoly:   // energy.hpp named WAVE POLY and FM4 pad before they came (19)
        case MachineId::Fm4:
        case MachineId::Epiano:     // the keys are pads (27)
        case MachineId::Organ:
        case MachineId::Strings:
        case MachineId::PolyWerk: return EnergyTier::pad;
        case MachineId::Kick: return EnergyTier::kick;
        default: return EnergyTier::line;
    }
}

}  // namespace

int main() {
    // Keys are frozen: projects and .kpre folders carry them. Never edit this list, only append.
    static const char* const kFrozen[] = {"KICK", "SNARE", "HAT", "PERC", "VA", "VA POLY", "POLYWERK", "SUBWERK", "SAMPLER", "MIDI", "LOOP", "GRAIN", "WAVE", "WAVE POLY", "FM4", "EPIANO", "ORGAN", "STRINGS", "ACID", "PLUCK", "SUPER", "NOISE", "RACK"};
    static_assert(sizeof(kFrozen) / sizeof(kFrozen[0]) <= size_t(kMachineCount), "a key was removed");
    CHECK(machine_count() == kMachineCount);
    for (int i = 0; i < kMachineCount; i++) {
        const MachineId m = MachineId(i);
        const MachineDesc& d = machine_desc(m);
        CHECK(int(d.id) == i);
        if (i < int(sizeof(kFrozen) / sizeof(kFrozen[0]))) CHECK(std::strcmp(d.key, kFrozen[i]) == 0);
        CHECK(d.key[0] != 0 && std::strlen(d.key) <= 23);
        CHECK(d.name[0] != 0 && std::strlen(d.name) <= 10);
        CHECK(d.short_name[0] != 0 && std::strlen(d.short_name) <= 4);
        CHECK(d.category < MachineCategory::Count);
        CHECK(std::strcmp(machine_category_name(d.category), "?") != 0);
        CHECK(d.params != nullptr);
        CHECK(d.energy < uint8_t(EnergyTier::count));
        CHECK((d.preset_skip >> kPresetParams) == 0);
        CHECK(d.voice.ndefaults == 0 || d.voice.defaults != nullptr);
        CHECK((d.presets.count == nullptr) == (d.presets.name == nullptr));
        CHECK((d.presets.count == nullptr) == (d.presets.category == nullptr));
        // A PRESET-knob machine brings its list, and param 0 is the knob.
        CHECK(((d.flags & kMachPresetKnob) != 0) == (d.presets.count != nullptr));
        if (d.flags & kMachPresetKnob) CHECK(d.params[0].target == kTgtPreset);
        if (d.flags & kMachChokeGroup) {
            CHECK(d.choke_param >= 0 && d.choke_param < kPresetParams);
            CHECK(std::strcmp(d.params[d.choke_param].name, "GROUP") == 0);
        } else {
            CHECK(d.choke_param == -1);
        }
        if (d.flags & kMachChord) {   // one of SOUND's eight (ORGAN's is 7, after its drawbars)
            int found = 0;
            for (int i = 0; i < 8; i++) found += d.params[i].target == kTgtChord ? 1 : 0;
            CHECK(found == 1);
        }
        // Keys are unique, found again, case-insensitively.
        CHECK(machine_by_key(d.key) == &d);
        char lower[32];
        std::snprintf(lower, sizeof lower, "%s", d.key);
        for (char& c : lower) c = (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c;
        CHECK(machine_by_key(lower) == &d);
        for (int k = 0; k < kMachineCount; k++)
            if (k != i) CHECK(std::strcmp(machine_desc(MachineId(k)).key, d.key) != 0);

        // What the switches said.
        // The machines that came after the registry (PLUCK, SUPER, NOISE: doc 53) have no old switch;
        // they are checked against their descriptor below.
        const bool legacy = m < MachineId::Pluck || m == MachineId::Rack;   // RACK: the SAMPLER's rules (no voice bytes, MID tier)
        CHECK(machine_is_drum(m) == (legacy && old_is_drum(m)));
        CHECK(machine_is_va(m) == (legacy && old_is_va(m)));
        CHECK(machine_own_filter(m) == (legacy ? old_own_filter(m) : (m == MachineId::Super || m == MachineId::Noise)));
        // Display names equal the keys, except VA and WAVE: MONO said on screen, as STRATA did.
        CHECK(std::strcmp(machine_name(m), m == MachineId::Va     ? "VA MONO"
                                           : m == MachineId::Wave ? "WAVE MONO"
                                           : m == MachineId::Epiano ? "E-PIANO"
                                           : m == MachineId::Super ? "SUPERSAW"
                                           : m == MachineId::Rack ? "DRUM RACK"
                                                                  : kFrozen[i]) == 0);
        CHECK(preset_mask(m) == old_mask(m));
        for (int b = -1; b <= 64; b++) {
            if (legacy) {
                CHECK(voice_byte_allowed(m, b) == old_voice_allowed(m, b));
                CHECK(hidden_byte_default(m, b) == old_hidden(m, b));
            } else {
                const bool lvl = b == 11, filt = b == 5 && m != MachineId::Pluck;
                CHECK(voice_byte_allowed(m, b) == (lvl || filt));
                const uint8_t want = m == MachineId::Pluck ? (b == 11 ? 83 : 0)
                                     : m == MachineId::Super ? (b == 5 ? 72 : b == 11 ? 88 : 0)
                                                             : (b == 5 ? 72 : b == 11 ? 55 : 0);
                CHECK(hidden_byte_default(m, b) == want);
            }
        }
        CHECK(energy_tier(m) == (legacy ? old_tier(m) : EnergyTier::pad));
        CHECK(std::strcmp(preset_folder(m), kFrozen[i]) == 0);
        CHECK(machine_has(m, kMachDucks) == (m == MachineId::Kick));
        CHECK(machine_has(m, kMachChord) ==
              (m == MachineId::VaPoly || m == MachineId::WavePoly || m == MachineId::Fm4 ||
               m == MachineId::Epiano || m == MachineId::Organ || m == MachineId::Strings || m == MachineId::Pluck ||
               m == MachineId::Super));
        CHECK(machine_has(m, kMachChokeGroup) == (m == MachineId::Hat));
    }
    // Out of range: a "?" machine with nothing, never a crash.
    const MachineId bad = MachineId(kMachineCount + 3);
    CHECK(std::strcmp(machine_name(bad), "?") == 0);
    CHECK(machine_desc(bad).params == nullptr);
    CHECK(param_def(bad, 0).fmt == Fmt::None);
    CHECK(!machine_is_drum(bad) && !machine_own_filter(bad));
    CHECK(preset_mask(bad) == 0);
    CHECK(std::strcmp(preset_folder(bad), "?") == 0);
    CHECK(energy_tier(bad) == EnergyTier::line);
    CHECK(machine_by_key("NO SUCH") == nullptr);
    CHECK(machine_by_key("KIC") == nullptr);
    CHECK(machine_by_key("KICKS") == nullptr);
    CHECK(machine_by_key(nullptr) == nullptr);
    // Pools: the engine's pool sizes.
    CHECK(machine_desc(MachineId::PolyWerk).pool == mach::PolyWerkPool::kSize);
    CHECK(machine_desc(MachineId::SubWerk).pool == mach::SubWerkPool::kSize);
    for (int bit = 0; bit < kMachineTags; bit++) CHECK(machine_tag_name(bit)[0] != 0);

    // The catalogue kern-ui reads (ipc/catalog.hpp): every descriptor, in id order, terminated.
    static MachineCatalog cat;
    std::memset(&cat, 0x5A, sizeof cat);
    machine_catalog(cat);
    CHECK(cat.generation != 0);
    CHECK(cat.count == kMachineCount);
    for (int c = 0; c < kMachineCategories; c++)
        CHECK(std::strcmp(cat.category_name[c], machine_category_name(MachineCategory(c))) == 0);
    for (int i = 0; i < kMaxMachines; i++) {
        const MachineEntry& e = cat.entries[i];
        if (i >= kMachineCount) {
            CHECK(e.key[0] == 0 && e.name[0] == 0);
            continue;
        }
        const MachineDesc& d = machine_desc(MachineId(i));
        CHECK(std::strcmp(e.key, d.key) == 0);
        CHECK(std::strcmp(e.name, d.name) == 0);
        CHECK(std::strcmp(e.short_name, d.short_name) == 0);
        CHECK(e.category == uint8_t(d.category) && e.flags == d.flags && e.tags == d.tags);
        CHECK(e.pool == d.pool && e.cost == d.cost);
    }

    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
