// kern-vsurface: panel layout (see panel.hpp).
#include "panel.hpp"

namespace kern::vs {

std::vector<Element> build_layout() {
    std::vector<Element> e;
    auto btn = [&](Control c, float x, float y, float w, float h, const char* label, const char* key,
                   Accent a = Accent::White, const char* shift = "") {
        e.push_back({c, Shape::Button, x, y, w, h, label, key, a, shift});
    };

    // Q-Links under their OLEDs.
    static const char* const qkeys[8] = {"", "", "", "", "", "", "", ""};
    for (int k = 0; k < 8; ++k)
        e.push_back({qlink(k), Shape::Knob, oled_x(k) + 86.f - 27.f, 114.f, 54.f, 54.f, "", qkeys[k], Accent::White});

    // Pads 8 x 8.
    for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 8; ++c)
            e.push_back({pad(r, c), Shape::Pad, 270.f + float(c) * 70.f, 226.f + float(r) * 70.f, 62.f, 62.f, "", "", Accent::White});

    // Launch column.
    static const char* const ll[8] = {"PAGE", "PAGE 2", "FILL", "SCN A", "SCN B", "1/8", "1/16", "1/32"};
    static const char* const lk[8] = {"[", "]", "F", "A", "B", "G", "H", "J"};
    for (int i = 0; i < 8; ++i) btn(launch(i), 838.f, 226.f + float(i) * 70.f, 54.f, 62.f, ll[i], lk[i]);

    // Track rows under the pads. M1: the row directly below the pads sends 0x60-0x67 (track select,
    // force_map), the next 0x29-0x30 (assign row) [V:S18]; drawn in that order. Track select carries
    // the printed launch-quantize values for SHIFT [A63] (personalities/step/open_map.hpp).
    static const char* const tk[8] = {"1", "2", "3", "4", "5", "6", "7", "8"};
    static const char* const lq[8] = {"NONE", "8 BAR", "4 BAR", "2 BAR", "1 BAR", "1/4", "1/8", "1/16"};
    for (int i = 0; i < 8; ++i) {
        btn(track_sel(i), 270.f + float(i) * 70.f, 790.f, 62.f, 30.f, tk[i], "", Accent::White, lq[i]);
        btn(track_assign(i), 270.f + float(i) * 70.f, 842.f, 62.f, 30.f, "", "", Accent::Green);
    }

    // Left block: edit, tempo, transport, assign functions.
    const float L0 = 24.f, L1 = 134.f, bw = 100.f, bh = 34.f;
    float y = 226.f;
    auto row = [&](Control a, const char* la, const char* ka, Control b, const char* lb, const char* kb,
                   Accent aa = Accent::White, Accent ab = Accent::White) {
        btn(a, L0, y, bw, bh, la, ka, aa);
        if (b != Control::kControlCount) btn(b, L1, y, bw, bh, lb, kb, ab);
        y += 52.f;   // room for the printed SHIFT label under each button
    };
    auto shift_of = [&](const char* s) { e.back().shift = s; };
    row(Control::Navigate, "NAVIGATE", "F8", Control::Knobs, "KNOBS", "K");
    e[e.size() - 2].shift = "XYFX";   // [A61]
    row(Control::Menu, "MENU", "Tab", Control::Edit, "EDIT", "E");
    row(Control::Load, "LOAD", "L", Control::Save, "SAVE", "S");
    shift_of("SAVE AS");
    row(Control::Undo, "UNDO", "Z", Control::Delete, "DELETE", "D", Accent::White, Accent::Red);
    e[e.size() - 2].shift = "REDO";
    row(Control::Copy, "COPY", "C", Control::Select, "SELECT", "V");
    row(Control::Shift, "SHIFT", "Shift", Control::TapTempo, "TAP TEMPO", "T", Accent::Amber);
    shift_of("TEMPO");
    row(Control::Arp, "ARP", "P", Control::kControlCount, "", "");
    shift_of("ARP SET");
    y += 22.f;
    row(Control::Rec, "REC", "R", Control::StopAll, "STOP ALL", "O", Accent::Red);
    e[e.size() - 2].shift = "REC SET";
    shift_of("PANIC PLAY");
    row(Control::Stop, "STOP", "Bksp", Control::Play, "PLAY", "Space", Accent::White, Accent::Green);
    e[e.size() - 2].shift = "PANIC";
    shift_of("FROM TOP");
    btn(Control::Mute, L0, 790.f, bw, 30.f, "MUTE", "M", Accent::Amber);
    btn(Control::Solo, L1, 790.f, bw, 30.f, "SOLO", "N", Accent::Amber);
    btn(Control::RecArm, L0, 842.f, bw, 30.f, "REC ARM", "W", Accent::Red);
    btn(Control::ClipStop, L1, 842.f, bw, 30.f, "CLIP STOP", "X", Accent::Amber);

    // Right block: modes, arrows, jog, crossfader.
    const float R0 = 930.f, mw = 128.f, mh = 40.f, mg = 12.f;
    btn(Control::LaunchMode, R0, 226.f, mw, mh, "LAUNCH", "F5");   // [A62, A11]
    btn(Control::Matrix, R0 + mw + mg, 226.f, mw, mh, "MATRIX", "F2");
    btn(Control::Clip, R0 + 2 * (mw + mg), 226.f, mw, mh, "CLIP", "F4", Accent::White, "TRACK SET");
    btn(Control::Note, R0, 286.f, mw, mh, "NOTE", "F3", Accent::White, "NOTE SET");
    btn(Control::StepSeq, R0 + mw + mg, 286.f, mw, mh, "STEP SEQ", "F1", Accent::White, "STEP SET");
    btn(Control::Mixer, R0 + 2 * (mw + mg), 286.f, mw, mh, "MIXER", "F6");
    btn(Control::Master, R0, 346.f, mw, mh, "MASTER", "F7");
    // ASSIGN A / B (crossfader sides on the Force; scenes A / B in STEP) and - / + [A62, A11]
    btn(Control::AssignA, R0 + mw + mg, 346.f, 60.f, mh, "ASSIGN A", "9", Accent::Amber);
    btn(Control::AssignB, R0 + mw + mg + 68.f, 346.f, 60.f, mh, "ASSIGN B", "0", Accent::Amber);
    btn(Control::Minus, R0 + 2 * (mw + mg), 346.f, 60.f, mh, "-", "-");
    btn(Control::Plus, R0 + 2 * (mw + mg) + 68.f, 346.f, 60.f, mh, "+", "=");

    btn(Control::Up, 1005.f, 420.f, 54.f, 42.f, "UP", "");
    btn(Control::Left, 945.f, 468.f, 54.f, 42.f, "LEFT", "");
    btn(Control::Right, 1065.f, 468.f, 54.f, 42.f, "RIGHT", "");
    btn(Control::Down, 1005.f, 516.f, 54.f, 42.f, "DOWN", "");

    e.push_back({Control::Jog, Shape::Jog, 1240.f, 410.f, 170.f, 170.f, "JOG", "", Accent::White});
    e.push_back({Control::JogPush, Shape::JogPush, 1295.f, 465.f, 60.f, 60.f, "PUSH", "", Accent::White});
    e.push_back({Control::Crossfader, Shape::Fader, 950.f, 620.f, 500.f, 56.f, "CROSSFADER", "", Accent::White});
    return e;
}

const std::vector<Shortcut>& shortcuts(bool pad_keys) {
    // Panel keys that stay the same with pad keys on or off.
#define KERN_COMMON                                                                                    \
    {"Shift", "SHIFT"}, {"Space", "PLAY"}, {"Bksp", "STOP"}, {"Tab", "MENU"},                         \
    {"F1-F4", "STEP MATRIX NOTE CLIP"}, {"F5-F8", "LAUNCH MIX MASTER NAV"}, {"1-8", "track select"},       \
    {"Shift+1-8", "launch quantize"}, {"Ctrl+1-8", "assign row (mute...)"}, {"9 / 0", "ASSIGN A / B"}, \
    {"- / =", "- / +"}, {"Arrows", "arrows"}, {"Enter", "JOG PUSH"}, {". ,", "jog turn"},           \
    {"[ ]", "LAUNCH PAGE 1 / 2"}, {"wheel/drag", "Q-Link, jog; hover = touch"},                       \
    {"; ' /", "REC / UNDO / DELETE (hold)"},                                                          \
    {"right-click", "latch a pad / button"}, {"pad click", "higher = louder"},                         \
    {"Shift+O", "PANIC (keeps playing)"}, {"Shift+Tab", "set list NEXT"},                              \
    {"F11", "full screen"}, {"F12", "screenshot (PNG)"}, {"Ctrl+Esc", "quit"}
    static const std::vector<Shortcut> off = {
        KERN_COMMON,
        {"R / O", "REC / STOP ALL"}, {"Z", "UNDO"}, {"D", "DELETE (hold)"}, {"C", "COPY (hold)"},
        {"V", "SELECT (hold)"}, {"E", "EDIT (hold)"}, {"T", "TAP TEMPO"}, {"K", "KNOBS"},
        {"L / S", "LOAD / SAVE"}, {"M / N", "MUTE / SOLO"}, {"W / X", "REC ARM / CLIP STOP"}, {"P", "ARP"},
        {"F", "FILL"}, {"A / B", "scene A / B"}, {"G H J", "repeat 1/8 1/16 1/32"},
    };
    static const std::vector<Shortcut> on = {
        KERN_COMMON,
        {"Q ... I", "pad row 6"}, {"A ... K", "pad row 7"}, {"Z ... ,", "pad row 8 (bottom)"},
        {"`", "pad keys off"},
    };
#undef KERN_COMMON
    return pad_keys ? on : off;
}

}  // namespace kern::vs
