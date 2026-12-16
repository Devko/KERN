#include "ui/data/script.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace kern::ui {
namespace {

// Panel buttons from Control::Navigate on, in controls.hpp order.
constexpr const char* kButtons[] = {
    "navigate", "knobs", "menu", "matrix", "note", "master", "clip", "mixer", "stepseq", "arp", "xyfx",
    "undo", "delete", "copy", "select", "edit", "shift",
    "tap", "metronome", "play", "stop", "rec", "overdub", "stopall",
    "mute", "solo", "recarm", "clipstop",
    "jog", "jogpush", "up", "down", "left", "right",
    "crossfader", "load", "save",
    "screenstep",   // press screenstep N: N is the step (0..63), not a velocity
    "launch", "assigna", "assignb", "minus", "plus",   // kViewVersion 9 (CONTROL-MAP)
    "screentouch",   // kViewVersion 59 (UI35): the screen was touched; wakes the idle saver, never acts
    "screenhistory",
};
static_assert(sizeof kButtons / sizeof kButtons[0] ==
              uint16_t(Control::kControlCount) - uint16_t(Control::Navigate));

struct CmdName { const char* name; Cmd cmd; };
constexpr CmdName kCmds[] = {
    {"play", Cmd::Play}, {"playtop", Cmd::PlayFromTop}, {"stop", Cmd::Stop}, {"tempo", Cmd::SetTempo},
    {"nudgetempo", Cmd::NudgeTempo}, {"addbank", Cmd::AddBank}, {"select", Cmd::SelectTrack},
    {"mute", Cmd::SetMute}, {"solo", Cmd::SetSolo}, {"toggle", Cmd::ToggleStep}, {"setstep", Cmd::SetStep},
    {"param", Cmd::SetParam}, {"nudge", Cmd::NudgeParam}, {"queue", Cmd::QueuePattern},
    {"switch", Cmd::SwitchPattern}, {"record", Cmd::RecordArm}, {"fill", Cmd::Fill},
    {"repeat", Cmd::BeatRepeat}, {"crossfader", Cmd::Crossfader}, {"xy", Cmd::XyFx}, {"level", Cmd::SetLevel},
    {"undo", Cmd::Undo}, {"save", Cmd::Save}, {"lock", Cmd::NudgeLock}, {"scenecapture", Cmd::SceneCapture},
    {"sceneedit", Cmd::SceneEditParam}, {"clicklevel", Cmd::SetClickLevel}, {"clicksound", Cmd::SetClickSound},
    {"patcolour", Cmd::SetPatternColour}, {"stepfield", Cmd::SetStepField}, {"arp", Cmd::ArpToggle},
    {"arpfield", Cmd::SetArpField}, {"chainappend", Cmd::ChainAppend}, {"chainjump", Cmd::ChainJump},
    {"chainon", Cmd::ChainEnable}, {"chainclear", Cmd::ChainClear}, {"noteon", Cmd::NoteOn}, {"noteoff", Cmd::NoteOff},
    {"metronome", Cmd::Metronome}, {"length", Cmd::SetTrackLength}, {"machine", Cmd::SetMachine},
};

bool numbered(const char* s, const char* prefix, int lo, int hi, int& n) {
    const size_t k = std::strlen(prefix);
    if (std::strncmp(s, prefix, k) != 0 || !s[k]) return false;
    char* end = nullptr;
    const long v = std::strtol(s + k, &end, 10);
    if (*end || v < lo || v > hi) return false;
    n = int(v);
    return true;
}

}  // namespace

bool control_by_name(const char* s, Control& out) {
    int n = 0;
    if (numbered(s, "pad", 0, 63, n)) { out = Control(uint16_t(Control::Pad0) + n); return true; }
    if (numbered(s, "launch", 1, 8, n)) { out = launch(n - 1); return true; }
    if (numbered(s, "tracksel", 1, 8, n)) { out = track_sel(n - 1); return true; }
    if (numbered(s, "assign", 1, 8, n)) { out = track_assign(n - 1); return true; }
    if (numbered(s, "q", 1, 8, n)) { out = qlink(n - 1); return true; }
    for (size_t i = 0; i < sizeof kButtons / sizeof kButtons[0]; ++i)
        if (!std::strcmp(s, kButtons[i])) { out = Control(uint16_t(Control::Navigate) + i); return true; }
    return false;
}

int parse_script_line(const char* line, ScriptEvent out[2]) {
    char buf[256];
    std::snprintf(buf, sizeof buf, "%s", line);
    if (char* h = std::strchr(buf, '#')) {
        // '#' followed by a digit right after "cmd " is a numeric command, not a comment.
        if (!(h > buf && h[-1] == ' ' && h[1] >= '0' && h[1] <= '9')) *h = 0;
    }
    char* save = nullptr;
    char* tok = strtok_r(buf, " \t\r\n", &save);
    if (!tok) return 0;
    char* end = nullptr;
    const double t = std::strtod(tok, &end);
    if (*end || t < 0) return -1;
    const char* verb = strtok_r(nullptr, " \t\r\n", &save);
    const char* arg = strtok_r(nullptr, " \t\r\n", &save);
    if (!verb || !arg) return -1;
    ScriptEvent& e = out[0];
    e = ScriptEvent{};
    e.t = t;
    if (!std::strcmp(verb, "shot")) {
        e.kind = ScriptEvent::Shot;
        std::snprintf(e.path, sizeof e.path, "%s", arg);
        return 1;
    }
    if (!std::strcmp(verb, "cmd")) {
        e.kind = ScriptEvent::Command;
        bool found = false;
        if (arg[0] == '#') { e.cmd.type = Cmd(std::atoi(arg + 1)); found = true; }
        for (const CmdName& c : kCmds)
            if (!found && !std::strcmp(arg, c.name)) { e.cmd.type = c.cmd; found = true; }
        if (!found) return -1;
        while (const char* kv = strtok_r(nullptr, " \t\r\n", &save)) {
            const char* eq = std::strchr(kv, '=');
            if (!eq) return -1;
            const std::string_view key(kv, size_t(eq - kv));
            const char* v = eq + 1;
            if (key == "track") e.cmd.track = uint8_t(std::atoi(v));
            else if (key == "step") e.cmd.step = uint8_t(std::atoi(v));
            else if (key == "param") e.cmd.param = int16_t(std::atoi(v));
            else if (key == "a") e.cmd.a = int16_t(std::atoi(v));
            else if (key == "b") e.cmd.b = std::atoi(v);
            else if (key == "f") e.cmd.f = float(std::atof(v));
            else return -1;
        }
        return 1;
    }
    Control c{};
    if (!control_by_name(arg, c)) return -1;
    const char* v = strtok_r(nullptr, " \t\r\n", &save);
    e.ce.control = c;
    if (!std::strcmp(verb, "press")) { e.ce.kind = EventKind::Press; e.ce.value = int16_t(v ? std::atoi(v) : 100); return 1; }
    if (!std::strcmp(verb, "release")) { e.ce.kind = EventKind::Release; e.ce.value = int16_t(v ? std::atoi(v) : 0); return 1; }
    if (!std::strcmp(verb, "pressure")) {   // pressure padN V: poly aftertouch (PAD TEST, WM9)
        if (!v) return -1;
        e.ce.kind = EventKind::Pressure;
        e.ce.value = int16_t(std::atoi(v));
        return 1;
    }
    if (!std::strcmp(verb, "touch")) { e.ce.kind = EventKind::Touch; return 1; }
    if (!std::strcmp(verb, "untouch")) { e.ce.kind = EventKind::Untouch; return 1; }
    if (!std::strcmp(verb, "turn")) {
        if (!v) return -1;
        e.ce.kind = EventKind::Turn;
        e.ce.value = int16_t(std::atoi(v));
        return 1;
    }
    if (!std::strcmp(verb, "position")) {
        if (!v) return -1;
        e.ce.kind = EventKind::Position;
        e.ce.value = int16_t(std::atoi(v));
        return 1;
    }
    if (!std::strcmp(verb, "tap")) {
        e.ce.kind = EventKind::Press;
        e.ce.value = 127;
        out[1] = e;
        out[1].t = t + 0.05;
        out[1].ce.kind = EventKind::Release;
        out[1].ce.value = 0;
        return 2;
    }
    return -1;
}

}  // namespace kern::ui
