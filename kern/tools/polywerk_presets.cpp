// Writes PolyWerk's factory presets as KERN source (docs/concept/12 section 4, W3):
//
//   kern/machines/werk/polywerk_presets.inc   each preset's pf::Patch, as the fields that differ
//                                             from pf::Patch{}, and its two oscillators' built-in
//                                             tables (machines/werk/polywerk_presets.cpp)
//   kern/core/polywerk_presets.inc            their categories and names, for the PRESET knob
//                                             (core/params.cpp; core includes no machine header)
//
// The patches are what PolyWerk itself makes of each preset: its own state rules (a preset starts
// from every parameter's default; o1_table / o2_table name a built-in) and its own
// patchFromParams. So it builds against a PolyWerk checkout at the version third_party/polywerk
// holds (0.0.7, 17acd01), whose surface.py has written surface/build/{param_ids,factory_presets}.h:
//
//   PW=/path/to/PolyWerk; python3 $PW/surface/surface.py
//   g++ -std=c++17 -O1 -I$PW/surface/build -I$PW kern/tools/polywerk_presets.cpp \
//       $PW/plugin/patch_map.cpp $PW/dsp/synth.cpp $PW/dsp/wavetable.cpp $PW/dsp/notegen.cpp \
//       $PW/dsp/tuning.cpp -o /tmp/polywerk_presets
//   /tmp/polywerk_presets kern/machines/werk/polywerk_presets.inc kern/core/polywerk_presets.inc
//
// Host tool: not part of the KERN build. Presets that use PolyWerk's arpeggiator or sequencers keep
// only their sound; KERN's own arp plays them.
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "factory_presets.h"
#include "plugin/patch_map.h"

namespace {

std::string num(float v) {
    char b[48];
    std::snprintf(b, sizeof b, "%.9g", double(v));
    std::string s = b;
    if (s.find_first_of(".e") == std::string::npos) s += ".0";
    return s + "f";
}

struct Out {
    std::FILE* f;
    std::string body;
    void line(const std::string& lhs, const std::string& rhs) { body += "        " + lhs + " = " + rhs + ";\n"; }
    void f32(const std::string& lhs, float v, float def) {
        if (v != def) line(lhs, num(v));
    }
    void i32(const std::string& lhs, int v, int def) {
        if (v != def) line(lhs, std::to_string(v));
    }
    void b(const std::string& lhs, bool v, bool def) {
        if (v != def) line(lhs, v ? "true" : "false");
    }
};

void emit(Out& o, const pf::Patch& p) {
    const pf::Patch d{};
    o.f32("p.volumeDb", p.volumeDb, d.volumeDb);
    o.i32("p.voices", p.voices, d.voices);
    o.i32("p.voiceMode", p.voiceMode, d.voiceMode);
    o.i32("p.steal", p.steal, d.steal);
    o.b("p.sameNoteNew", p.sameNoteNew, d.sameNoteNew);
    o.i32("p.glideMode", p.glideMode, d.glideMode);
    o.b("p.glideRate", p.glideRate, d.glideRate);
    o.f32("p.glideTime", p.glideTime, d.glideTime);
    o.f32("p.bendUp", p.bendUp, d.bendUp);
    o.f32("p.bendDown", p.bendDown, d.bendDown);
    o.f32("p.velCurve", p.velCurve, d.velCurve);
    o.i32("p.engine", p.engine, d.engine);
    o.b("p.parallel", p.parallel, d.parallel);
    for (int i = 0; i < 2; i++) {
        const std::string s = "p.osc[" + std::to_string(i) + "].";
        const pf::OscPatch &a = p.osc[i], &z = d.osc[i];
        o.i32(s + "wave", a.wave, z.wave);
        o.f32(s + "pos", a.pos, z.pos);
        o.f32(s + "pitch", a.pitch, z.pitch);
        o.i32(s + "unison", a.unison, z.unison);
        o.f32(s + "detune", a.detune, z.detune);
        o.f32(s + "width", a.width, z.width);
        o.f32(s + "level", a.level, z.level);
        o.f32(s + "pan", a.pan, z.pan);
        o.f32(s + "phase", a.phase, z.phase);
        o.i32(s + "phaseMode", a.phaseMode, z.phaseMode);
        o.i32(s + "route", a.route, z.route);
        o.i32(s + "subWave", a.subWave, z.subWave);
        o.f32(s + "subTune", a.subTune, z.subTune);
        o.f32(s + "subLevel", a.subLevel, z.subLevel);
    }
    o.f32("p.noise.level", p.noise.level, d.noise.level);
    o.f32("p.noise.color", p.noise.color, d.noise.color);
    o.i32("p.noise.route", p.noise.route, d.noise.route);
    for (int i = 0; i < 2; i++) {
        const std::string s = "p.flt[" + std::to_string(i) + "].";
        const pf::FilterPatch &a = p.flt[i], &z = d.flt[i];
        o.i32(s + "type", a.type, z.type);
        o.f32(s + "cutoffHz", a.cutoffHz, z.cutoffHz);
        o.f32(s + "res", a.res, z.res);
        o.f32(s + "env", a.env, z.env);
        o.f32(s + "key", a.key, z.key);
        o.f32(s + "drive", a.drive, z.drive);
    }
    for (int i = 0; i < 2; i++) {
        const std::string s = "p.env[" + std::to_string(i) + "].";
        const pf::EnvPatch &a = p.env[i], &z = d.env[i];
        o.f32(s + "a", a.a, z.a);
        o.f32(s + "d", a.d, z.d);
        o.f32(s + "s", a.s, z.s);
        o.f32(s + "r", a.r, z.r);
        o.f32(s + "vel", a.vel, z.vel);
        o.b(s + "loop", a.loop, z.loop);
    }
    o.f32("p.velSens", p.velSens, d.velSens);
    o.f32("p.env2Pos", p.env2Pos, d.env2Pos);
    for (int i = 0; i < 2; i++) {
        const std::string s = "p.lfo[" + std::to_string(i) + "].";
        const pf::LfoPatch &a = p.lfo[i], &z = d.lfo[i];
        o.i32(s + "wave", a.wave, z.wave);
        o.b(s + "sync", a.sync, z.sync);
        o.f32(s + "rateHz", a.rateHz, z.rateHz);
        o.i32(s + "div", a.div, z.div);
        o.f32(s + "phase", a.phase, z.phase);
        o.f32(s + "delay", a.delay, z.delay);
        o.f32(s + "fade", a.fade, z.fade);
        o.i32(s + "trig", a.trig, z.trig);
        o.b(s + "unipolar", a.unipolar, z.unipolar);
        o.f32(s + "depth", a.depth, z.depth);
    }
    for (int i = 0; i < pf::kModSlots; i++) {
        const std::string s = "p.mod[" + std::to_string(i) + "].";
        const pf::ModSlot &a = p.mod[i], &z = d.mod[i];
        o.i32(s + "src", a.src, z.src);
        o.i32(s + "via", a.via, z.via);
        o.i32(s + "mod", a.mod, z.mod);
        o.f32(s + "modAmt", a.modAmt, z.modAmt);
        for (int t = 0; t < 2; t++) {
            o.i32(s + "tgt[" + std::to_string(t) + "]", a.tgt[t], z.tgt[t]);
            o.f32(s + "amt[" + std::to_string(t) + "]", a.amt[t], z.amt[t]);
        }
    }
    for (int i = 0; i < pf::kXyAxes; i++) o.f32("p.xy[" + std::to_string(i) + "]", p.xy[i], d.xy[i]);
}

std::string upper(const char* s) {
    std::string u;
    for (; *s; s++) u += char(std::toupper(static_cast<unsigned char>(*s)));
    return u;
}

// A preset's text as PolyWerk's loadState reads it (plugin/state.cpp, asPreset): every synth
// parameter from its default, then the lines; the tables by built-in name.
bool load(const char* text, float* norm, int table[2]) {
    for (int i = 0; i < pf::P_COUNT; i++) norm[i] = pf::PARAM_INFO[i].def;
    table[0] = table[1] = 0;   // Classic
    if (std::strncmp(text, "polywerk 4\n", 11) != 0) return false;
    const char* at = text + 11;
    while (*at) {
        const char* end = std::strchr(at, '\n');
        const std::string line(at, end ? size_t(end - at) : std::strlen(at));
        at = end ? end + 1 : at + line.size();
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq), val = line.substr(eq + 1);
        if (key == "o1_table" || key == "o2_table") {
            if (val.rfind("builtin:", 0) != 0) return false;
            const int idx = pf::builtinIndex(val.substr(8));
            if (idx < 0) return false;
            table[key[1] - '1'] = idx;
            continue;
        }
        if (key == "tuning" || key == "preset") return false;   // none in the factory set
        bool found = false;
        for (int i = 0; i < pf::P_COUNT; i++)
            if (pf::PARAM_INFO[i].kind == pf::Kind::Synth && key == pf::PARAM_INFO[i].key) {
                norm[i] = pf::paramNorm(i, std::strtof(val.c_str(), nullptr));
                found = true;
                break;
            }
        if (!found) std::fprintf(stderr, "note: key %s not a synth parameter (ignored)\n", key.c_str());
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: polywerk_presets machines.inc core.inc\n");
        return 2;
    }
    const int count = int(sizeof pf::kFactoryPresets / sizeof pf::kFactoryPresets[0]);
    std::string cases, names, cats;
    static float norm[pf::P_COUNT];
    for (int i = 0; i < count; i++) {
        const pf::FactoryPreset& fp = pf::kFactoryPresets[i];
        int table[2];
        if (!load(fp.text, norm, table)) {
            std::fprintf(stderr, "preset %s / %s: not readable\n", fp.category, fp.name);
            return 1;
        }
        const pf::Patch p = pf::patchFromParams(norm);
        Out o{nullptr, {}};
        emit(o, p);
        char head[256];
        std::snprintf(head, sizeof head, "    case %d: {   // %s / %s\n", i, fp.category, fp.name);
        cases += head;
        cases += o.body;
        cases += "        table[0] = " + std::to_string(table[0]) + ";\n";
        cases += "        table[1] = " + std::to_string(table[1]) + ";\n";
        cases += "        return;\n    }\n";
        names += "    \"" + upper(fp.name) + "\",\n";
        cats += "    \"" + upper(fp.category) + "\",\n";
    }
    std::FILE* m = std::fopen(argv[1], "w");
    std::FILE* c = std::fopen(argv[2], "w");
    if (!m || !c) return 1;
    std::fprintf(m,
                 "// Generated by kern/tools/polywerk_presets.cpp from PolyWerk's factory presets (0.0.7, "
                 "17acd01): do not edit.\n"
                 "// Each case: the preset's pf::Patch as the fields that differ from pf::Patch{}, and its "
                 "oscillators'\n// built-in tables (pf::builtinName order).\n"
                 "#define KERN_POLYWERK_PRESETS %d\n"
                 "void polywerk_factory_patch(int index, pf::Patch& p, int table[2]) {\n"
                 "    switch (index) {\n%s    default: table[0] = table[1] = 0; return;\n    }\n}\n",
                 count, cases.c_str());
    std::fprintf(c,
                 "// Generated by kern/tools/polywerk_presets.cpp from PolyWerk's factory presets (0.0.7, "
                 "17acd01): do not edit.\n"
                 "// Name and category of each, upper case, in the order of machines/werk/polywerk_presets.inc.\n"
                 "#define KERN_POLYWERK_PRESETS %d\n"
                 "const char* const kPolyWerkPresetNames[KERN_POLYWERK_PRESETS] = {\n%s};\n"
                 "const char* const kPolyWerkPresetCategories[KERN_POLYWERK_PRESETS] = {\n%s};\n",
                 count, names.c_str(), cats.c_str());
    std::fclose(m);
    std::fclose(c);
    std::printf("%d presets\n", count);
    return 0;
}
