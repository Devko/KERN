#include "ui/app/shift_map.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include "personalities/step/bindings.hpp"

namespace kern::ui {

namespace {

const char* button_name(Control c) {
    switch (c) {
    case Control::Navigate: return "NAVIGATE";
    case Control::Knobs: return "KNOBS";
    case Control::Menu: return "MENU";
    case Control::Matrix: return "MATRIX";
    case Control::Note: return "NOTE";
    case Control::Master: return "MASTER";
    case Control::Clip: return "CLIP";
    case Control::Mixer: return "MIXER";
    case Control::StepSeq: return "STEP SEQ";
    case Control::Arp: return "ARP";
    case Control::XyFx: return "XYFX";
    case Control::Undo: return "UNDO";
    case Control::Delete: return "DELETE";
    case Control::Copy: return "COPY";
    case Control::Select: return "SELECT";
    case Control::Edit: return "EDIT";
    case Control::Shift: return "SHIFT";
    case Control::TapTempo: return "TAP TEMPO";
    case Control::Metronome: return "METRONOME";
    case Control::Play: return "PLAY";
    case Control::Stop: return "STOP";
    case Control::Rec: return "REC";
    case Control::Overdub: return "OVERDUB";
    case Control::StopAll: return "STOP ALL";
    case Control::Mute: return "MUTE";
    case Control::Solo: return "SOLO";
    case Control::RecArm: return "REC ARM";
    case Control::ClipStop: return "CLIP STOP";
    case Control::Jog: return "JOG";
    case Control::JogPush: return "JOG PUSH";
    case Control::Up: return "UP";
    case Control::Down: return "DOWN";
    case Control::Left: return "LEFT";
    case Control::Right: return "RIGHT";
    case Control::Crossfader: return "CROSSFADER";
    case Control::Load: return "LOAD";
    case Control::Save: return "SAVE";
    case Control::ScreenStep: return "SCREEN STEP";
    case Control::LaunchMode: return "LAUNCH";
    case Control::AssignA: return "ASSIGN A";
    case Control::AssignB: return "ASSIGN B";
    case Control::Minus: return "-";
    case Control::Plus: return "+";
    default: return "";
    }
}

void capitalised(const char* in, char* out, int cap) {
    std::snprintf(out, size_t(cap), "%s", in);
    if (out[0]) out[0] = char(std::toupper(static_cast<unsigned char>(out[0])));
}

step::Mod layer_mod(Modifier l) {
    switch (l) {
    case Modifier::Shift: return step::Mod::Shift;
    case Modifier::Delete: return step::Mod::Delete;
    case Modifier::Copy: return step::Mod::Copy;
    case Modifier::Select: return step::Mod::Select;
    case Modifier::Edit: return step::Mod::Edit;
    case Modifier::Knobs: return step::Mod::HoldKnobs;
    default: return step::Mod::kCount;   // matches no binding
    }
}

Control layer_control(Modifier l) {
    switch (l) {
    case Modifier::Shift: return Control::Shift;
    case Modifier::Delete: return Control::Delete;
    case Modifier::Copy: return Control::Copy;
    case Modifier::Select: return Control::Select;
    case Modifier::Edit: return Control::Edit;
    case Modifier::Knobs: return Control::Knobs;
    default: return Control::kControlCount;
    }
}

bool in_range(uint16_t c, uint16_t first, uint16_t last) { return c >= first && c <= last; }

constexpr Control P(int n) { return Control(uint16_t(Control::Pad0) + n); }

const step::Binding* table_row(Control c, step::Trig t, step::Mod mod, Mode m) { return step::lookup(c, t, m, &mod, 1); }

}  // namespace

uint8_t pad_act(Mode m, int pad) {
    if (pad < 0 || pad > 63) return 0;
    const step::Binding* b = table_row(P(pad), step::Trig::Press, step::Mod::None, m);
    return b ? uint8_t(b->act) : 0;
}

uint64_t binding_pads(uint16_t first, uint16_t last, uint8_t cols) {
    if (cols == 0xFF || first > uint16_t(Control::PadLast)) return 0;
    uint64_t m = 0;
    for (int p = int(first) - int(Control::Pad0); p <= int(last) - int(Control::Pad0) && p < 64; ++p)
        if (cols >> (p % 8) & 1u) m |= uint64_t(1) << p;
    return m;
}

bool clip_live_layout() {
    int count = 0;
    const step::Binding* t = step::bindings(count);
    for (int i = 0; i < count; ++i)
        if (t[i].act == step::Act::PatternQueue && (t[i].modes & step::mode_bit(Mode::Clip)) && t[i].cols != 0xFF) {
            for (int p = 0; p < 64; ++p) {
                const step::Act a = step::Act(pad_act(Mode::Clip, p));
                if (a == step::Act::KillPad || a == step::Act::LoopPad || a == step::Act::PerfPad) return true;
            }
        }
    return false;
}

void control_label(uint16_t first, uint16_t last, uint8_t trig, char* out, int cap, uint8_t cols) {
    const auto in = [&](Control a, int n) {
        return first >= uint16_t(a) && last < uint16_t(a) + n;
    };
    const int i0 = first, i1 = last;
    if (const uint64_t pads = binding_pads(first, last, cols)) {
        // Some columns of the matrix (CLIP's live layout, LV28): the columns, and the rows when
        // they are not all eight.
        int c0 = 8, c1 = -1, r0 = 8, r1 = -1;
        for (int p = 0; p < 64; ++p)
            if (pads >> p & 1u) {
                c0 = std::min(c0, p % 8); c1 = std::max(c1, p % 8);
                r0 = std::min(r0, p / 8); r1 = std::max(r1, p / 8);
            }
        char cs[32], rs[32];
        if (c0 == c1) std::snprintf(cs, sizeof cs, "%d", c0 + 1);
        else std::snprintf(cs, sizeof cs, "%d-%d", c0 + 1, c1 + 1);
        if (r0 == r1) std::snprintf(rs, sizeof rs, "%d", r0 + 1);
        else std::snprintf(rs, sizeof rs, "%d-%d", r0 + 1, r1 + 1);
        if (r0 == 0 && r1 == 7) std::snprintf(out, size_t(cap), "%s %s", c0 == c1 ? "COLUMN" : "COLUMNS", cs);
        else std::snprintf(out, size_t(cap), "COL %s ROW %s", cs, rs);
    } else if (in(Control::Pad0, 64)) {
        if (i0 == 0 && i1 == 63) std::snprintf(out, size_t(cap), "PADS");
        else if (i0 == 0 && i1 == 31) std::snprintf(out, size_t(cap), "STEP PADS");
        else if (i0 == 32 && i1 == 63) std::snprintf(out, size_t(cap), "KEY PADS");
        else if (i0 == i1) std::snprintf(out, size_t(cap), "PAD %d", i0 + 1);   // one pad (20: MUTATE, GEN)
        else std::snprintf(out, size_t(cap), "PADS %d-%d", i0 + 1, i1 + 1);
    } else if (in(Control::Launch1, 8)) {
        const int a = i0 - int(Control::Launch1) + 1, b = i1 - int(Control::Launch1) + 1;
        if (a == b) std::snprintf(out, size_t(cap), "LAUNCH %d", a);
        else std::snprintf(out, size_t(cap), "LAUNCH %d-%d", a, b);
    } else if (in(Control::TrackSel1, 8)) {
        std::snprintf(out, size_t(cap), "TRACK SELECT");
    } else if (in(Control::TrackAssign1, 8)) {
        std::snprintf(out, size_t(cap), "TRACK ROW");
    } else if (in(Control::Qlink1, 8)) {
        std::snprintf(out, size_t(cap), "%s", trig == uint8_t(step::Trig::Touch) ? "Q-LINK TOUCH" : "Q-LINK TURN");
    } else if (first == uint16_t(Control::Up) && last == uint16_t(Control::Right)) {
        std::snprintf(out, size_t(cap), "ARROWS");
    } else if (first == uint16_t(Control::Mute) && last == uint16_t(Control::ClipStop)) {
        std::snprintf(out, size_t(cap), "MUTE / SOLO ...");
    } else if (first == uint16_t(Control::AssignA) && last == uint16_t(Control::AssignB)) {
        std::snprintf(out, size_t(cap), "ASSIGN A / B");
    } else if (first == last) {
        std::snprintf(out, size_t(cap), "%s", button_name(Control(first)));
    } else {
        std::snprintf(out, size_t(cap), "%s-%s", button_name(Control(first)), button_name(Control(last)));
    }
}

int layer_lines(Modifier layer, Mode m, ShiftLine* out, int cap) {
    int count = 0;
    const step::Binding* t = step::bindings(count);
    const step::Mod mod = layer_mod(layer);
    // "<LAYER> = ...": a plain binding naming its own variant under this modifier (SHIFT = fine).
    char note[24];
    std::snprintf(note, sizeof note, "%s = ", layer_name(layer));
    const size_t note_len = std::strlen(note);
    int n = 0;
    // Pass 0: bindings that only exist in some modes (what is special about this page); pass 1:
    // the personality's own (launch column, Q-Links); pass 2: the global assignments of 08 §4.
    for (int pass = 0; pass < 3; ++pass) {
        for (int i = 0; i < count && n < cap; ++i) {
            const step::Binding& b = t[i];
            if (!(b.modes & step::mode_bit(m))) continue;
            const int group = b.modes != step::kAllModes ? 0 : b.global ? 2 : 1;
            if (group != pass) continue;
            const char* text = nullptr;
            bool fine = false;
            if (b.mod == mod) {
                text = b.label;
            } else if (b.mod == step::Mod::None && layer != Modifier::None) {
                const char* s = std::strstr(b.label, note);
                if (!s) continue;
                text = s + note_len;
                fine = true;
            } else {
                continue;
            }
            ShiftLine& l = out[n++];
            l = ShiftLine{};
            control_label(uint16_t(b.first), uint16_t(b.last), uint8_t(b.trig), l.control, sizeof l.control, b.cols);
            capitalised(text, l.function, sizeof l.function);
            l.group = uint8_t(group);
            l.fine = fine;
            l.area = area_of(uint16_t(b.first));
            l.trig = uint8_t(b.trig);
            l.first = uint16_t(b.first);
            l.last = uint16_t(b.last);
            l.binding = int16_t(i);
            l.pads = binding_pads(uint16_t(b.first), uint16_t(b.last), b.cols);
        }
    }
    return n;
}

Modifier held_layer(const SurfaceView& sv) {
    if (sv.modifier & 1) return Modifier::Delete;
    if (sv.modifier & 2) return Modifier::Copy;
    if (sv.modifier & 4) return Modifier::Select;
    if (sv.edit_held) return Modifier::Edit;
    if (sv.knobs_held) return Modifier::Knobs;
    if (sv.shift) return Modifier::Shift;
    return Modifier::None;
}

const char* layer_name(Modifier l) {
    const Control c = layer_control(l);
    return c == Control::kControlCount ? "" : button_name(c);
}

void layer_note(Modifier l, char* out, int cap) {
    if (cap > 0) out[0] = 0;
    if (l == Modifier::Shift) return;
    int count = 0;
    const step::Binding* t = step::bindings(count);
    const uint16_t c = uint16_t(layer_control(l));
    for (int i = 0; i < count; ++i)
        if (t[i].mod == step::Mod::None && t[i].trig == step::Trig::Press && uint16_t(t[i].first) == c &&
            uint16_t(t[i].last) == c) {
            capitalised(t[i].label, out, cap);
            return;
        }
}

Area area_of(uint16_t c) {
    const auto between = [&](Control a, Control b) { return in_range(c, uint16_t(a), uint16_t(b)); };
    if (c <= uint16_t(Control::PadLast)) return Area::Pads;
    if (c < uint16_t(Control::TrackSel1)) return Area::Launch;
    if (c < uint16_t(Control::Qlink1)) return Area::TrackRows;
    if (c < uint16_t(Control::Navigate)) return Area::Qlinks;
    if (between(Control::Navigate, Control::XyFx) || c == uint16_t(Control::LaunchMode)) return Area::Modes;
    if (between(Control::Undo, Control::Shift)) return Area::EditButtons;
    if (between(Control::TapTempo, Control::Metronome)) return Area::Tempo;
    if (between(Control::Play, Control::StopAll)) return Area::Transport;
    if (between(Control::Mute, Control::ClipStop)) return Area::TrackRows;   // the row's function buttons
    if (between(Control::Jog, Control::Right)) return Area::Navigation;
    if (c == uint16_t(Control::Crossfader)) return Area::Crossfader;
    return Area::Other;   // LOAD, SAVE, ASSIGN A / B, - / +, the screen's step
}

const char* area_name(Area a) {
    switch (a) {
    case Area::Pads: return "PAD MATRIX";
    case Area::Launch: return "LAUNCH COLUMN";
    case Area::TrackRows: return "TRACK ROWS";
    case Area::Qlinks: return "Q-LINKS";
    case Area::Modes: return "MODE BUTTONS";
    case Area::EditButtons: return "EDIT BUTTONS";
    case Area::Tempo: return "TEMPO";
    case Area::Transport: return "TRANSPORT";
    case Area::Navigation: return "NAVIGATION";
    case Area::Crossfader: return "CROSSFADER";
    case Area::Other: return "OTHER BUTTONS";
    default: return "";
    }
}

bool line_in_hand(const ShiftLine& l, const SurfaceView& sv) {
    const uint16_t a = l.first, b = l.last;
    const auto held = [&](Control c) { return in_range(uint16_t(c), a, b); };
    // Q-Links: touched (G9), or turned within the last 0.15 s.
    for (int k = 0; k < 8; ++k) {
        if (!held(qlink(k))) continue;
        if (l.trig == uint8_t(step::Trig::Touch) && (sv.qlink_touched >> k & 1u)) return true;
        if (l.trig == uint8_t(step::Trig::Turn) && sv.qlink_last_turn_s[k] < 0.15f) return true;
    }
    if (sv.held_track != 255) {
        const int i = int(sv.held_track) - int(sv.track_bank) * 8;
        if (i >= 0 && i < 8 && held(track_sel(i))) return true;
    }
    for (int k = 0; k < 8; ++k)
        if ((sv.held_launch >> k & 1u) && held(launch(k))) return true;
    // Steps on the pads (STEP SEQ: pads 1-32 are steps 1-32 of the step page), patterns on CLIP /
    // NAVIGATE pads.
    if (a <= uint16_t(Control::PadLast)) {
        const auto covers = [&](int pad) { return l.pads ? (l.pads >> pad & 1u) != 0 : in_range(uint16_t(pad), a, b); };
        if (sv.held_pattern != 255 && sv.held_pattern <= 63 && covers(sv.held_pattern)) return true;
        if (sv.mode == Mode::StepSeq || sv.peek == Mode::StepSeq) {
            // The pads show the 32 steps of the page LAUNCH 1 / 2 picks (SQ3): pad n = step page * 32 + n.
            const uint64_t steps = sv.held_steps64 ? sv.held_steps64 : sv.held_step < kTrackSteps ? 1ull << sv.held_step : 0ull;
            const int first = (sv.step_page & 1) * 32;
            for (int s = 0; s < 32; ++s)
                if ((steps >> (first + s) & 1u) && covers(s)) return true;
        }
    }
    if (sv.arp_held && held(Control::Arp)) return true;
    if (sv.peek != sv.mode) {
        static constexpr Control kModeButton[] = {Control::StepSeq, Control::Matrix, Control::Note, Control::Clip,
                                                  Control::XyFx, Control::Mixer, Control::Master, Control::Menu,
                                                  Control::Navigate};
        const unsigned p = unsigned(sv.peek);
        if (p < sizeof kModeButton / sizeof kModeButton[0] && held(kModeButton[p])) return true;
    }
    if (sv.shift && held(Control::Shift)) return true;
    if ((sv.modifier & 1) && held(Control::Delete)) return true;
    if ((sv.modifier & 2) && held(Control::Copy)) return true;
    if ((sv.modifier & 4) && held(Control::Select)) return true;
    if (sv.edit_held && held(Control::Edit)) return true;
    if (sv.knobs_held && held(Control::Knobs)) return true;
    return false;
}

}  // namespace kern::ui
