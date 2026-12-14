// Presets (core/presets.hpp, docs/concept/13-presets.md): the factory lists, apply / capture /
// matches, the text format, and that a preset never touches the mix (VOLUME, FX, TRIG banks).
#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/presets.hpp"
#include "core/projfile.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

constexpr MachineId kBuiltin[] = {MachineId::Kick, MachineId::Snare, MachineId::Hat,
                                  MachineId::Perc, MachineId::Va, MachineId::VaPoly};

int voice_of(const Preset& p, int byte) {
    for (int k = 0; k < p.nvoice; k++)
        if (p.voice[k].index == byte) return p.voice[k].value;
    return -1;
}

int find(MachineId m, const char* name) {
    for (int i = 0; i < factory_preset_count(m); i++)
        if (std::strcmp(factory_preset_name(m, i), name) == 0) return i;
    return -1;
}

uint8_t byte_of(const Preset& p, int param) {
    return param_byte(param_def(MachineId(p.machine), param), p.params[param]);
}

}  // namespace

int main() {
    // Every machine: a list, INIT-like first entry equal to the machine's defaults, sane names.
    for (int mi = 0; mi < kMachineCount; mi++) {
        const MachineId m = MachineId(mi);
        const int n = factory_preset_count(m);
        CHECK(n >= 10);
        // The text format names params: within a preset's mask the names must be unique.
        const uint32_t mask = preset_mask(m);
        for (int a = 0; a < kPresetParams; a++)
            for (int b = a + 1; b < kPresetParams; b++)
                if (((mask >> a) & (mask >> b) & 1u) && param_def(m, a).name[0])
                    CHECK(std::strcmp(param_def(m, a).name, param_def(m, b).name) != 0);
        const char* cats[kPresetCategoriesMax];
        const int nc = preset_categories(m, cats, kPresetCategoriesMax);
        CHECK(nc >= 1 && nc <= kPresetCategoriesMax);
        for (int i = 0; i < n; i++) {
            Preset p;
            CHECK(factory_preset(m, i, p));
            CHECK(p.machine == mi);
            CHECK(p.name[0] != 0 && std::strlen(p.name) < size_t(kPresetNameLen));
            CHECK(p.category[0] != 0);
            CHECK(std::strcmp(p.name, factory_preset_name(m, i)) == 0);
            for (int k = 0; k < kPresetParams; k++) CHECK(p.params[k] >= 0.0f && p.params[k] <= 1.0f);
            CHECK(p.nvoice <= kVoiceBytes);
            for (int k = 0; k < p.nvoice; k++) CHECK(voice_byte_allowed(m, p.voice[k].index) && p.voice[k].value < 128);
            for (int j = 0; j < i; j++) CHECK(std::strcmp(factory_preset_name(m, j), p.name) != 0);

            // Applied to a track, the track matches it; its mix, FX and TRIG banks stay.
            Track t;
            track_init(t, m, 3);
            t.params[kPVolume] = 0.33f;
            t.params[kPDelay] = 0.41f;
            t.params[kPPan] = 0.2f;
            t.params[kPNote] = 0.7f;
            if (machine_is_drum(m)) t.params[13] = 0.37f;   // WIDTH
            const float group = t.params[6];
            CHECK(preset_apply(p, t));
            CHECK(preset_matches(p, t));
            CHECK(std::strcmp(t.preset, p.name) == 0);
            CHECK(t.params[kPVolume] == 0.33f && t.params[kPDelay] == 0.41f && t.params[kPPan] == 0.2f && t.params[kPNote] == 0.7f);
            if (machine_is_drum(m)) CHECK(t.params[13] == 0.37f);
            if (m == MachineId::Hat) CHECK(t.params[6] == group);
            // Captured back, it is the same sound.
            Preset c;
            preset_capture(t, c);
            CHECK(preset_matches(c, t));
            // A knob moved: modified.
            Track t2 = t;
            t2.params[1] = t2.params[1] > 0.5f ? 0.1f : 0.9f;
            if (((mask >> 1) & 1u)) CHECK(!preset_matches(p, t2));

            // Text round trip.
            char buf[2048];
            const size_t len = preset_write_text(p, buf, sizeof buf);
            CHECK(len > 0);
            Preset r;
            CHECK(preset_read_text(r, m, buf, len));
            std::memcpy(r.name, p.name, sizeof r.name);
            Track t3;
            track_init(t3, m, 0);
            CHECK(preset_apply(r, t3));
            CHECK(preset_matches(p, t3));
            CHECK(std::strcmp(r.category, p.category) == 0);
            // Another machine's folder refuses it.
            CHECK(!preset_read_text(r, MachineId((mi + 1) % kMachineCount), buf, len));
            // Another machine's track refuses it.
            Track other;
            track_init(other, MachineId((mi + 1) % kMachineCount), 0);
            CHECK(!preset_apply(p, other));
        }
    }

    // The first preset of a built-in machine is what a new track of it is.
    for (MachineId m : kBuiltin) {
        Track t;
        track_init(t, m, 0);
        Preset p;
        CHECK(factory_preset(m, 0, p));
        CHECK(p.nvoice == 0);
        CHECK(preset_matches(p, t));
    }

    // Spot checks against STRATA's bytes (core/presets_factory.cpp).
    {
        Preset p;
        CHECK(factory_preset(MachineId::Va, find(MachineId::Va, "ACID"), p));
        CHECK(param_index(param_def(MachineId::Va, 8), p.params[8]) == 0);   // F.MODE LP24
        CHECK(byte_of(p, 10) == 90);                                         // DRIVE
        CHECK(byte_of(p, 4) == 40 && byte_of(p, 5) == 90);                   // CUTOFF, RESO
        CHECK(voice_of(p, 11) == 69 && voice_of(p, 5) == 64);                // LVL (levelled), TON flat
        CHECK(byte_of(p, 13) == 100);                                        // SUSTAIN
        CHECK(factory_preset(MachineId::Kick, find(MachineId::Kick, "RUMBLE"), p));
        CHECK(voice_of(p, 27) == 60 && voice_of(p, 25) == 0 && voice_of(p, 26) == 0);
        CHECK(param_index(param_def(MachineId::Kick, 11), p.params[11]) == 2);   // chain F.MODE LP24
        CHECK(factory_preset(MachineId::Kick, find(MachineId::Kick, "TECHNO"), p));
        CHECK(voice_of(p, 28) == 90 && voice_of(p, 31) == 41 && voice_of(p, 27) == 30);
        CHECK(factory_preset(MachineId::VaPoly, find(MachineId::VaPoly, "RAVE"), p));
        CHECK(param_index(param_def(MachineId::VaPoly, 3), p.params[3]) == 8);   // CHORD FIFTH
        CHECK(factory_preset(MachineId::VaPoly, find(MachineId::VaPoly, "ORGAN"), p));
        CHECK(voice_of(p, 30) == 80);                                        // the organ's sub
        CHECK(factory_preset(MachineId::Snare, find(MachineId::Snare, "CLAP"), p));
        CHECK(param_index(param_def(MachineId::Snare, 3), p.params[3]) == 1);    // CLAP 3
        CHECK(voice_of(p, 25) == -1);                                        // HUM 50 is the default
        CHECK(factory_preset(MachineId::Hat, find(MachineId::Hat, "RIDE"), p));
        CHECK(voice_of(p, 24) == 80 && voice_of(p, 25) == 60 && voice_of(p, 26) == 40);
        // TUNE at its centre stays exactly at the default (no "+0.2st").
        CHECK(p.params[0] == param_def(MachineId::Hat, 0).def || byte_of(p, 0) == 50);
        CHECK(factory_preset(MachineId::Va, find(MachineId::Va, "REESE"), p));
        CHECK(p.params[0] == param_def(MachineId::Va, 0).def);
    }

    // POLYWERK: factory preset i is the PRESET knob at i, every other knob at its default.
    {
        const MachineId m = MachineId::PolyWerk;
        CHECK(factory_preset_count(m) == polywerk_preset_count());
        Preset p;
        CHECK(factory_preset(m, 17, p));
        CHECK(param_index(param_def(m, 0), p.params[0]) == 17);
        for (int i = 1; i < kPresetParams; i++) CHECK(p.params[i] == param_def(m, i).def);
        CHECK(std::strcmp(p.category, polywerk_preset_category(17)) == 0);
        // Its text stores the PRESET by name.
        char buf[2048];
        const size_t len = preset_write_text(p, buf, sizeof buf);
        char want[64];
        std::snprintf(want, sizeof want, "PRESET = %s\n", polywerk_preset_name(17));
        CHECK(std::strstr(buf, want) != nullptr);
        CHECK(len > 0);
    }

    // Parsing is tolerant: CRLF, comments, unknown keys, missing params keep defaults, case.
    {
        const char* txt = "KERN PRESET 1\r\n# a comment\r\nMACHINE va\r\nCATEGORY BASS\r\nCUTOFF = 0.25\r\n"
                          "F.MODE = hp12\r\nWOBBLE = 0.9\r\nVOICE 11 = 99\r\nVOICE 3 = 50\r\nVOICE 11 = 12\r\nRESO = 7\r\n";
        Preset p;
        CHECK(preset_read_text(p, MachineId::Va, txt, std::strlen(txt)));
        CHECK(std::fabs(p.params[4] - 0.25f) < 1e-6f);
        CHECK(param_index(param_def(MachineId::Va, 8), p.params[8]) == 3);   // HP12
        CHECK(p.params[5] == param_def(MachineId::Va, 5).def);              // RESO 7: out of range, default
        CHECK(p.nvoice == 1 && p.voice[0].index == 11 && p.voice[0].value == 99);   // VOICE 3 refused, dup ignored
        CHECK(std::strcmp(p.category, "BASS") == 0);
        CHECK(!preset_read_text(p, MachineId::Va, "hello\n", 6));
        CHECK(!preset_read_text(p, MachineId::Va, "KERN PRESET 1\nCUTOFF = 0.2\n", 27));   // no MACHINE
    }

    // Names.
    CHECK(preset_name_valid("ACID 2"));
    CHECK(!preset_name_valid(""));
    CHECK(!preset_name_valid("A NAME LONGER THAN 17"));
    CHECK(!preset_name_valid("CON"));
    CHECK(!preset_name_valid("A/B"));

    // A machine change clears the voice and the name; the project file keeps both.
    {
        Project* pr = new Project;
        project_init(*pr);
        Preset p;
        CHECK(factory_preset(MachineId::Kick, find(MachineId::Kick, "HEAVY"), p));
        CHECK(preset_apply(p, pr->tracks[0]));
        static uint8_t buf[kProjectFileMax];
        const size_t n = project_write(*pr, buf, sizeof buf);
        CHECK(n > 0);
        Project* back = new Project;
        CHECK(project_read(*back, buf, n));
        CHECK(preset_matches(p, back->tracks[0]));
        CHECK(std::strcmp(back->tracks[0].preset, "HEAVY") == 0);
        CHECK(back->tracks[0].nvoice == pr->tracks[0].nvoice);
        track_set_machine(back->tracks[0], MachineId::Snare);
        CHECK(back->tracks[0].nvoice == 0 && back->tracks[0].preset[0] == 0);
        delete back;
        delete pr;
    }

    // In the engine: the voice reaches the machine (HEAVY's held body is louder than the 909's).
    {
        auto render_kick = [](int preset) {
            Project* pr = new Project;
            project_init(*pr);
            Preset p;
            factory_preset(MachineId::Kick, preset, p);
            preset_apply(p, pr->tracks[0], false);   // the voice alone: the inserts are another test
            for (int s = 0; s < 16; s += 4) {
                Step& st = step_at(*pr, 0, 0, s);
                step_make_trig(*pr, 0, st);
            }
            Engine* e = new Engine;
            e->init(44100.0f);
            e->set_project(*pr);
            e->command(cmd(Cmd::Play));
            static float buf[2 * Engine::kBlock];
            double sum = 0;
            for (int b = 0; b < 400; b++) {
                e->render(buf, Engine::kBlock);
                for (int i = 0; i < 2 * Engine::kBlock; i++) sum += double(buf[i]) * buf[i];
            }
            delete e;
            delete pr;
            return sum;
        };
        const double e909 = render_kick(0), heavy = render_kick(find(MachineId::Kick, "HEAVY"));
        std::printf("  energy 909 %.1f, HEAVY %.1f\n", e909, heavy);
        CHECK(e909 > 0.0 && heavy > e909);
    }
    return finish("test_presets");
}
