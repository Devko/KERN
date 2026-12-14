// Writes SubWerk's factory presets as KERN source (docs/concept/12 section 4, W6):
//
//   kern/machines/werk/subwerk_presets.inc   each preset's sf::Patch, as the fields that differ from
//                                            sf::Patch{} (machines/werk/subwerk.cpp)
//   kern/core/subwerk_presets.inc            their categories and names, for the PRESET knob
//                                            (core/params.cpp; core includes no machine header)
//
// The patches are what SubWerk itself makes of each preset: its own state rules (a preset starts from
// every synth parameter's default, then its lines; plugin/state.cpp, loadState asPreset) and its own
// patchFromParams. So it builds against a SubWerk checkout at the version third_party/subwerk holds
// (0.0.11, f51869f), whose surface.py has written surface/build/{param_ids,factory_presets}.h:
//
//   SW=/path/to/SubWerk; python3 $SW/surface/surface.py
//   g++ -std=c++17 -O1 -I$SW/surface/build -I$SW kern/tools/subwerk_presets.cpp \
//       $SW/plugin/patch_map.cpp $SW/dsp/synth.cpp -o /tmp/subwerk_presets
//   /tmp/subwerk_presets kern/machines/werk/subwerk_presets.inc kern/core/subwerk_presets.inc
//
// Host tool: not part of the KERN build. A preset's `unit` is the instrument, not the sound: KERN
// gives each track its own (SubWerk::set_unit), so it is not written.
#include <cctype>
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
    if (s.find_first_of(".en") == std::string::npos) s += ".0";
    return s + "f";
}

struct Out {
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

void env(Out& o, const std::string& s, const sf::EnvPatch& a, const sf::EnvPatch& z) {
    o.f32(s + "delay", a.delay, z.delay);
    o.f32(s + "attack", a.attack, z.attack);
    o.f32(s + "hold", a.hold, z.hold);
    o.f32(s + "decay", a.decay, z.decay);
    o.f32(s + "sustain", a.sustain, z.sustain);
    o.f32(s + "release", a.release, z.release);
    o.b(s + "loop", a.loop, z.loop);
    o.b(s + "expAttack", a.expAttack, z.expAttack);
    o.f32(s + "vel", a.vel, z.vel);
    o.f32(s + "kb", a.kb, z.kb);
    o.b(s + "reset", a.reset, z.reset);
    o.b(s + "latch", a.latch, z.latch);
    o.i32(s + "sync", a.sync, z.sync);
}

void emit(Out& o, const sf::Patch& p) {
    const sf::Patch d{};
    o.f32("p.volumeDb", p.volumeDb, d.volumeDb);
    for (int i = 0; i < 2; i++) {
        const std::string s = "p.osc[" + std::to_string(i) + "].";
        o.i32(s + "octave", p.osc[i].octave, d.osc[i].octave);
        o.f32(s + "wave", p.osc[i].wave, d.osc[i].wave);
    }
    o.f32("p.osc2Semis", p.osc2Semis, d.osc2Semis);
    o.f32("p.beatHz", p.beatHz, d.beatHz);
    o.i32("p.osc2Keys", p.osc2Keys, d.osc2Keys);
    o.b("p.sync", p.sync, d.sync);
    o.i32("p.subOctave", p.subOctave, d.subOctave);
    o.f32("p.noiseColor", p.noiseColor, d.noiseColor);
    o.b("p.kbReset", p.kbReset, d.kbReset);
    o.f32("p.drift", p.drift, d.drift);
    o.f32("p.mixOsc1", p.mixOsc1, d.mixOsc1);
    o.f32("p.mixSub", p.mixSub, d.mixSub);
    o.f32("p.mixOsc2", p.mixOsc2, d.mixOsc2);
    o.f32("p.mixNoise", p.mixNoise, d.mixNoise);
    o.f32("p.mixFeedback", p.mixFeedback, d.mixFeedback);
    o.f32("p.cutoffHz", p.cutoffHz, d.cutoffHz);
    o.f32("p.res", p.res, d.res);
    o.f32("p.drive", p.drive, d.drive);
    o.i32("p.slope", p.slope, d.slope);
    o.f32("p.keyTrack", p.keyTrack, d.keyTrack);
    o.f32("p.envAmount", p.envAmount, d.envAmount);
    env(o, "p.fenv.", p.fenv, d.fenv);
    env(o, "p.aenv.", p.aenv, d.aenv);
    for (int i = 0; i < 2; i++) {
        const std::string s = "p.mod[" + std::to_string(i) + "].";
        const sf::ModPatch &a = p.mod[i], &z = d.mod[i];
        o.i32(s + "src", a.src, z.src);
        o.b(s + "sync", a.sync, z.sync);
        o.b(s + "hi", a.hi, z.hi);
        o.f32(s + "rateHz", a.rateHz, z.rateHz);
        o.i32(s + "div", a.div, z.div);
        o.f32(s + "pitch", a.pitch, z.pitch);
        o.i32(s + "pitchDest", a.pitchDest, z.pitchDest);
        o.f32(s + "filter", a.filter, z.filter);
        o.i32(s + "dest", a.dest, z.dest);
        o.f32(s + "amount", a.amount, z.amount);
        o.i32(s + "control", a.control, z.control);
        o.f32(s + "wheel", a.wheel, z.wheel);
        o.f32(s + "vel", a.vel, z.vel);
        o.f32(s + "at", a.at, z.at);
        o.b(s + "retrig", a.retrig, z.retrig);
        o.f32(s + "keyTrack", a.keyTrack, z.keyTrack);
    }
    o.i32("p.keyMode", p.keyMode, d.keyMode);
    o.i32("p.priority", p.priority, d.priority);
    o.i32("p.trigger", p.trigger, d.trigger);
    o.i32("p.glideMode", p.glideMode, d.glideMode);
    o.i32("p.glideType", p.glideType, d.glideType);
    o.i32("p.glideDest", p.glideDest, d.glideDest);
    o.b("p.glideGated", p.glideGated, d.glideGated);
    o.f32("p.glideTime", p.glideTime, d.glideTime);
    o.f32("p.bendUp", p.bendUp, d.bendUp);
    o.f32("p.bendDown", p.bendDown, d.bendDown);
    o.i32("p.bendDest", p.bendDest, d.bendDest);
}

std::string upper(const char* s) {
    std::string u;
    for (; *s; s++) u += char(std::toupper(static_cast<unsigned char>(*s)));
    return u;
}

// KERN keeps a preset's name in 17 characters (core/project.hpp kPresetNameLen): the one longer name.
std::string kern_name(const char* s) {
    std::string u = upper(s);
    if (u == "OCTAVE FIFTH DRIVE") u = "OCT FIFTH DRIVE";
    if (u.size() > 17) std::fprintf(stderr, "preset name %s: over 17 characters\n", u.c_str());
    return u;
}

// A preset's text as SubWerk's loadState reads it (plugin/state.cpp, asPreset): every synth
// parameter from its default, then the lines.
bool load(const char* text, float* norm) {
    for (int i = 0; i < sf::P_COUNT; i++) norm[i] = sf::PARAM_INFO[i].def;
    if (std::strncmp(text, "subwerk ", 8) != 0) return false;
    const char* at = std::strchr(text, '\n');
    if (!at) return false;
    at++;
    while (*at) {
        const char* end = std::strchr(at, '\n');
        const std::string line(at, end ? size_t(end - at) : std::strlen(at));
        at = end ? end + 1 : at + line.size();
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq), val = line.substr(eq + 1);
        if (key == "preset" || key == "unit") continue;   // a project's, never a preset's
        bool found = false;
        for (int i = 0; i < sf::P_COUNT; i++)
            if (sf::PARAM_INFO[i].kind == sf::Kind::Synth && key == sf::PARAM_INFO[i].key) {
                norm[i] = sf::paramNorm(i, std::strtof(val.c_str(), nullptr));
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
        std::fprintf(stderr, "usage: subwerk_presets machines.inc core.inc\n");
        return 2;
    }
    const int count = int(sizeof sf::kFactoryPresets / sizeof sf::kFactoryPresets[0]);
    std::string cases, names, cats;
    static float norm[sf::P_COUNT];
    for (int i = 0; i < count; i++) {
        const sf::FactoryPreset& fp = sf::kFactoryPresets[i];
        if (!load(fp.text, norm)) {
            std::fprintf(stderr, "preset %s / %s: not readable\n", fp.category, fp.name);
            return 1;
        }
        const sf::Patch p = sf::patchFromParams(norm);
        Out o;
        emit(o, p);
        char head[256];
        std::snprintf(head, sizeof head, "    case %d: {   // %s / %s\n", i, fp.category, fp.name);
        cases += head;
        cases += o.body;
        cases += "        return;\n    }\n";
        names += "    \"" + kern_name(fp.name) + "\",\n";
        cats += "    \"" + upper(fp.category) + "\",\n";
    }
    std::FILE* m = std::fopen(argv[1], "w");
    std::FILE* c = std::fopen(argv[2], "w");
    if (!m || !c) return 1;
    std::fprintf(m,
                 "// Generated by kern/tools/subwerk_presets.cpp from SubWerk's factory presets (0.0.11, "
                 "f51869f): do not edit.\n"
                 "// Each case: the preset's sf::Patch as the fields that differ from sf::Patch{}.\n"
                 "#define KERN_SUBWERK_PRESETS %d\n"
                 "void subwerk_factory_patch(int index, sf::Patch& p) {\n"
                 "    switch (index) {\n%s    default: return;\n    }\n}\n",
                 count, cases.c_str());
    std::fprintf(c,
                 "// Generated by kern/tools/subwerk_presets.cpp from SubWerk's factory presets (0.0.11, "
                 "f51869f): do not edit.\n"
                 "// Name and category of each, upper case, in the order of machines/werk/subwerk_presets.inc.\n"
                 "#define KERN_SUBWERK_PRESETS %d\n"
                 "const char* const kSubWerkPresetNames[KERN_SUBWERK_PRESETS] = {\n%s};\n"
                 "const char* const kSubWerkPresetCategories[KERN_SUBWERK_PRESETS] = {\n%s};\n",
                 count, names.c_str(), cats.c_str());
    std::fclose(m);
    std::fclose(c);
    std::printf("%d presets\n", count);
    return 0;
}
