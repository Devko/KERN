// The control map as text, checked against docs/cheatsheet/bindings.txt: the file the printable
// cheat sheet (docs/tools/cheatsheet.py) is drawn from. When a binding changes, this test fails until
// the dump is written again and the cheat sheet regenerated:
//
//   build/desktop-gcc/tests/test_surface_binding_dump --write     (writes docs/cheatsheet/bindings.txt)
//   python3 docs/tools/cheatsheet.py                              (fails on a binding it has no text for)
//
// One line per binding: controls | trigger | modifier | modes | action | label. The labels are the
// table's own (the SHIFT overlay shows them too); the cheat sheet keys its short texts on the rest.
#include <cstdio>
#include <cstring>
#include <string>

#include "personalities/step/bindings.hpp"

using namespace kern;
using namespace kern::step;

namespace {

std::string control_name(Control c) {
    const int i = int(c);
    char b[32];
    if (is_pad(c)) { std::snprintf(b, sizeof b, "PAD%d", i + 1); return b; }
    auto group = [&](Control first, const char* name) -> bool {
        const int k = index_in_group(c, first);
        if (k < 0 || k >= 8) return false;
        std::snprintf(b, sizeof b, "%s%d", name, k + 1);
        return true;
    };
    if (group(Control::Launch1, "LAUNCH")) return b;
    if (group(Control::TrackSel1, "TRACK")) return b;
    if (group(Control::TrackAssign1, "ASSIGNROW")) return b;
    if (group(Control::Qlink1, "Q")) return b;
    switch (c) {
    case Control::Navigate: return "NAVIGATE";
    case Control::Knobs: return "KNOBS";
    case Control::Menu: return "MENU";
    case Control::Matrix: return "MATRIX";
    case Control::Note: return "NOTE";
    case Control::Master: return "MASTER";
    case Control::Clip: return "CLIP";
    case Control::Mixer: return "MIXER";
    case Control::StepSeq: return "STEPSEQ";
    case Control::Arp: return "ARP";
    case Control::XyFx: return "XYFX";
    case Control::Undo: return "UNDO";
    case Control::Delete: return "DELETE";
    case Control::Copy: return "COPY";
    case Control::Select: return "SELECT";
    case Control::Edit: return "EDIT";
    case Control::Shift: return "SHIFT";
    case Control::TapTempo: return "TAPTEMPO";
    case Control::Metronome: return "METRONOME";
    case Control::Play: return "PLAY";
    case Control::Stop: return "STOP";
    case Control::Rec: return "REC";
    case Control::Overdub: return "OVERDUB";
    case Control::StopAll: return "STOPALL";
    case Control::Mute: return "MUTE";
    case Control::Solo: return "SOLO";
    case Control::RecArm: return "RECARM";
    case Control::ClipStop: return "CLIPSTOP";
    case Control::Jog: return "JOG";
    case Control::JogPush: return "JOGPUSH";
    case Control::Up: return "UP";
    case Control::Down: return "DOWN";
    case Control::Left: return "LEFT";
    case Control::Right: return "RIGHT";
    case Control::Crossfader: return "CROSSFADER";
    case Control::Load: return "LOAD";
    case Control::Save: return "SAVE";
    case Control::ScreenStep: return "SCREENSTEP";
    case Control::LaunchMode: return "LAUNCHMODE";
    case Control::AssignA: return "ASSIGNA";
    case Control::AssignB: return "ASSIGNB";
    case Control::Minus: return "MINUS";
    case Control::Plus: return "PLUS";
    default: break;
    }
    std::snprintf(b, sizeof b, "CONTROL%d", i);
    return b;
}

const char* trig_name(Trig t) {
    switch (t) {
    case Trig::Press: return "press";
    case Trig::Turn: return "turn";
    case Trig::Touch: return "touch";
    case Trig::Position: return "position";
    }
    return "?";
}

const char* mod_name(Mod m) {
    switch (m) {
    case Mod::None: return "-";
    case Mod::Delete: return "DELETE";
    case Mod::Copy: return "COPY";
    case Mod::Select: return "SELECT";
    case Mod::HoldLength: return "hold LAUNCH 1/2";
    case Mod::HoldScene: return "hold scene";
    case Mod::HoldTap: return "hold TAP";
    case Mod::HoldNote: return "hold NOTE";
    case Mod::HoldStep: return "hold step";
    case Mod::HoldTrack: return "hold track";
    case Mod::Shift: return "SHIFT";
    case Mod::HoldArp: return "hold ARP";
    case Mod::HoldPattern: return "hold pattern";
    case Mod::Edit: return "EDIT";
    case Mod::HoldKnobs: return "hold KNOBS";
    case Mod::HoldRepeat: return "hold repeat";
    case Mod::Browse: return "browser";
    case Mod::DrumLayout: return "drum layout";
    case Mod::HoldVary: return "hold MUTATE / GEN";
    case Mod::HoldSlot: return "hold chain slot";
    case Mod::ResamplePage: return "RESAMPLE page";
    case Mod::HoldPerf: return "hold effect";
    case Mod::FxPick: return "hold Q1 on an FX bank";
    case Mod::Viz: return "visualizer";
    case Mod::SampleEditPage: return "SAMPLE EDIT page";
    case Mod::Gen: return "GEN panel";
    case Mod::kCount: break;
    }
    return "?";
}

std::string modes_name(ModeMask m) {
    if (m == 0) return "off";
    if ((m & kAllModes) == kAllModes) return "all";
    static const char* const names[] = {"STEP", "MATRIX", "NOTE", "CLIP", "XYFX", "MIXER", "MASTER", "MENU", "NAVIGATE"};
    std::string s;
    for (int i = 0; i < 9; ++i)
        if (m & (1u << i)) { if (!s.empty()) s += ","; s += names[i]; }
    return s;
}

std::string dump() {
    int n = 0;
    const Binding* t = bindings(n);
    std::string out =
        "# KERN STEP control map, written by tests/test_surface_binding_dump.cpp --write. Do not edit.\n"
        "# controls | trigger | modifier | modes | action | label\n";
    for (int i = 0; i < n; ++i) {
        const Binding& b = t[i];
        std::string ctl = control_name(b.first);
        if (b.last != b.first) ctl += ".." + control_name(b.last);
        if (b.cols != 0xFF) {
            char c[24];
            std::snprintf(c, sizeof c, " cols%02X", unsigned(b.cols));
            ctl += c;
        }
        out += ctl + " | " + trig_name(b.trig) + " | " + mod_name(b.mod) + " | " + modes_name(b.modes) + " | " +
               action_info(b.act).name + " | " + b.label + "\n";
    }
    return out;
}

std::string repo_file() {
    std::string f = __FILE__;   // <repo>/kern/tests/test_surface_binding_dump.cpp
    for (int up = 0; up < 3; ++up) {
        const size_t s = f.find_last_of('/');
        if (s == std::string::npos) return "docs/cheatsheet/bindings.txt";
        f.erase(s);
    }
    return f + "/docs/cheatsheet/bindings.txt";
}

}  // namespace

int main(int argc, char** argv) {
    const std::string want = dump(), path = repo_file();
    if (argc > 1 && !std::strcmp(argv[1], "--write")) {
        FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) { std::fprintf(stderr, "cannot write %s\n", path.c_str()); return 1; }
        std::fwrite(want.data(), 1, want.size(), f);
        std::fclose(f);
        std::printf("wrote %s\n", path.c_str());
        return 0;
    }
    std::string have;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char buf[4096];
        size_t k;
        while ((k = std::fread(buf, 1, sizeof buf, f)) > 0) have.append(buf, k);
        std::fclose(f);
    } else {
        std::printf("binding dump: %s not found, skipped (not a repository checkout)\n", path.c_str());
        return 0;
    }
    if (have != want) {
        std::printf("binding dump: the control map changed since docs/cheatsheet/bindings.txt was written.\n"
                    "  run: %s --write\n  then: python3 docs/tools/cheatsheet.py (regenerates the cheat sheet)\n",
                    argv[0]);
        return 1;
    }
    std::printf("binding dump: docs/cheatsheet/bindings.txt matches the control map\n");
    return 0;
}
