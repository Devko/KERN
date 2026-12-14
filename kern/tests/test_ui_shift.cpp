// The held-modifier overlays (SHIFT, DELETE, COPY, SELECT, EDIT, KNOBS) are the control map's table:
// every line names the table row it was made from, and that row says exactly what the line shows;
// every row of the layer's modifier in the mode is on screen once; nothing else is. Also: which
// layer the overlay shows for what is held (the control map's lookup order), the panel areas, and
// which keys the hand is on.
#include <cctype>
#include <cstdio>
#include <cstring>
#include "personalities/step/bindings.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/shift_map.hpp"

using namespace kern;
using namespace kern::ui;

namespace {

constexpr Modifier kLayers[] = {Modifier::Shift, Modifier::Delete, Modifier::Copy, Modifier::Select, Modifier::Edit, Modifier::Knobs};
constexpr step::Mod kMods[] = {step::Mod::Shift, step::Mod::Delete, step::Mod::Copy,
                               step::Mod::Select, step::Mod::Edit, step::Mod::HoldKnobs};
constexpr Mode kModes[] = {Mode::StepSeq, Mode::Matrix, Mode::Note, Mode::Clip, Mode::XyFx,
                           Mode::Mixer, Mode::Master, Mode::Menu, Mode::Navigate};

const ShiftLine* find(const ShiftLine* l, int n, const char* control, const char* function) {
    for (int i = 0; i < n; ++i)
        if (!std::strcmp(l[i].control, control) && !std::strncmp(l[i].function, function, std::strlen(function)))
            return &l[i];
    return nullptr;
}

}  // namespace

int main() {
    int count = 0;
    const step::Binding* t = step::bindings(count);
    ShiftLine l[64];

    // 1. Every line comes from the table, and every table row of the layer is a line.
    for (int li = 0; li < 6; ++li) {
        const Modifier layer = kLayers[li];
        const step::Mod mod = kMods[li];
        char note[24];
        std::snprintf(note, sizeof note, "%s = ", layer_name(layer));
        for (Mode m : kModes) {
            const int n = layer_lines(layer, m, l, 64);
            int expect = 0;
            for (int i = 0; i < count; ++i) {
                if (!(t[i].modes & step::mode_bit(m))) continue;
                if (t[i].mod == mod || (t[i].mod == step::Mod::None && std::strstr(t[i].label, note))) ++expect;
            }
            UCHECK(n == expect);
            bool seen[512] = {};
            for (int i = 0; i < n; ++i) {
                const ShiftLine& s = l[i];
                UCHECK(s.binding >= 0 && s.binding < count);
                if (s.binding < 0 || s.binding >= count) continue;
                const step::Binding& b = t[s.binding];
                UCHECK(!seen[s.binding]);   // each row once
                seen[s.binding] = true;
                UCHECK(b.modes & step::mode_bit(m));
                // The row's modifier is the layer's, or a plain row whose label names this layer.
                const char* text = b.label;
                if (s.fine) {
                    UCHECK(b.mod == step::Mod::None);
                    const char* p = std::strstr(b.label, note);
                    UCHECK(p != nullptr);
                    if (p) text = p + std::strlen(note);
                } else {
                    UCHECK(b.mod == mod);
                }
                // The function is the label, first letter capitalised; nothing added.
                UCHECK(s.function[0] == char(std::toupper(static_cast<unsigned char>(text[0]))));
                UCHECK(!std::strcmp(s.function + 1, text + 1));
                // The control and its area are the row's.
                char c[24];
                control_label(uint16_t(b.first), uint16_t(b.last), uint8_t(b.trig), c, sizeof c, b.cols);
                UCHECK(!std::strcmp(s.control, c));
                // Pads limited to some columns (Binding::cols): exactly the pads the table covers.
                if (b.cols != 0xFF && b.first <= Control::PadLast) {
                    uint64_t want = 0;
                    for (int p = 0; p < 64; ++p)
                        if (step::covers(b, Control(uint16_t(Control::Pad0) + p))) want |= uint64_t(1) << p;
                    UCHECK(s.pads == want && want != 0);
                } else {
                    UCHECK(s.pads == 0);
                }
                UCHECK(s.control[0] != 0);
                UCHECK(s.first == uint16_t(b.first) && s.last == uint16_t(b.last) && s.trig == uint8_t(b.trig));
                UCHECK(s.area == area_of(uint16_t(b.first)));
                // Tier: only some modes -> 0, the personality -> 1, global (08 §4) -> 2; grouped.
                const int tier = b.modes != step::kAllModes ? 0 : b.global ? 2 : 1;
                UCHECK(s.group == tier);
                if (i) UCHECK(s.group >= l[i - 1].group);
            }
        }
    }

    // 2. Content the owner sees (spot checks against 08 §3-§4).
    int n = layer_lines(Modifier::Shift, Mode::StepSeq, l, 64);
    UCHECK(find(l, n, "UNDO", "Redo"));
    UCHECK(find(l, n, "PLAY", "Play from top"));
    const ShiftLine* fine = find(l, n, "Q-LINK TURN", "Fine");
    UCHECK(fine && fine->fine && fine->area == Area::Qlinks);
    UCHECK(!find(l, n, "PADS", "Switch pattern now"));
    n = layer_lines(Modifier::Shift, Mode::Clip, l, 64);
    const ShiftLine* now = find(l, n, "COLUMNS 1-2", "Switch pattern now");   // LV28: CLIP's live layout
    UCHECK(now && now->group == 0 && now->area == Area::Pads);
    n = layer_lines(Modifier::Delete, Mode::StepSeq, l, 64);
    UCHECK(find(l, n, "STEP PADS", "Clear step"));
    UCHECK(find(l, n, "TRACK SELECT", "Clear track"));
    UCHECK(find(l, n, "LAUNCH 4-5", "Clear scene"));
    UCHECK(find(l, n, "ASSIGN A / B", "Clear scene"));
    n = layer_lines(Modifier::Copy, Mode::Clip, l, 64);
    UCHECK(find(l, n, "COLUMNS 1-2", "Copy pattern"));
    n = layer_lines(Modifier::Edit, Mode::Mixer, l, 64);
    UCHECK(find(l, n, "TRACK SELECT", "That track's settings"));
    n = layer_lines(Modifier::Knobs, Mode::StepSeq, l, 64);
    UCHECK(n == 1 && find(l, n, "Q-LINK TOUCH", "Q-Link bank n"));
    UCHECK(layer_lines(Modifier::None, Mode::StepSeq, l, 64) == 0);
    UCHECK(layer_lines(Modifier::Shift, Mode::StepSeq, l, 3) == 3);   // capped

    // The modifier's own function, from its plain row.
    char note[64];
    layer_note(Modifier::Delete, note, sizeof note);
    UCHECK(!std::strcmp(note, "Hold + target: clear"));
    layer_note(Modifier::Knobs, note, sizeof note);
    UCHECK(!std::strncmp(note, "Next Q-Link bank", 16));
    layer_note(Modifier::Shift, note, sizeof note);
    UCHECK(note[0] == 0);
    UCHECK(!std::strcmp(layer_name(Modifier::Select), "SELECT"));

    // 3. The layer shown is the one the control map reads first (step_map.cpp: DELETE, COPY, SELECT,
    // EDIT, KNOBS, ..., SHIFT).
    SurfaceView sv{};
    sv.held_step = sv.held_track = sv.held_scene = sv.held_pattern = 255;
    UCHECK(held_layer(sv) == Modifier::None);
    sv.shift = 1;
    UCHECK(held_layer(sv) == Modifier::Shift);
    sv.knobs_held = 1;
    UCHECK(held_layer(sv) == Modifier::Knobs);
    sv.edit_held = 1;
    UCHECK(held_layer(sv) == Modifier::Edit);
    sv.modifier = 4;
    UCHECK(held_layer(sv) == Modifier::Select);
    sv.modifier = 6;
    UCHECK(held_layer(sv) == Modifier::Copy);
    sv.modifier = 7;
    UCHECK(held_layer(sv) == Modifier::Delete);

    // 4. Panel areas (08 §2).
    UCHECK(area_of(uint16_t(Control::Pad0)) == Area::Pads);
    UCHECK(area_of(uint16_t(launch(7))) == Area::Launch);
    UCHECK(area_of(uint16_t(track_assign(2))) == Area::TrackRows);
    UCHECK(area_of(uint16_t(Control::Mute)) == Area::TrackRows);
    UCHECK(area_of(uint16_t(qlink(3))) == Area::Qlinks);
    UCHECK(area_of(uint16_t(Control::Knobs)) == Area::Modes);
    UCHECK(area_of(uint16_t(Control::LaunchMode)) == Area::Modes);
    UCHECK(area_of(uint16_t(Control::Undo)) == Area::EditButtons);
    UCHECK(area_of(uint16_t(Control::TapTempo)) == Area::Tempo);
    UCHECK(area_of(uint16_t(Control::StopAll)) == Area::Transport);
    UCHECK(area_of(uint16_t(Control::Up)) == Area::Navigation);
    UCHECK(area_of(uint16_t(Control::Crossfader)) == Area::Crossfader);
    UCHECK(area_of(uint16_t(Control::Save)) == Area::Other);
    for (int a = 0; a < int(Area::kCount); ++a) UCHECK(area_name(Area(a))[0] != 0);

    // 5. The hand: keys whose control SurfaceView says is held.
    SurfaceView h{};
    h.held_step = h.held_track = h.held_scene = h.held_pattern = 255;
    for (float& s : h.qlink_last_turn_s) s = 10.f;
    h.shift = 1;
    n = layer_lines(Modifier::Shift, Mode::StepSeq, l, 64);
    const ShiftLine* touch = find(l, n, "Q-LINK TOUCH", "Reset");
    const ShiftLine* turn = find(l, n, "Q-LINK TURN", "Fine");
    const ShiftLine* fill = find(l, n, "LAUNCH 3", "Fill");
    const ShiftLine* undo = find(l, n, "UNDO", "Redo");
    const ShiftLine* lq = find(l, n, "TRACK SELECT", "Launch quantize");
    UCHECK(touch && turn && fill && undo && lq);
    if (touch && turn && fill && undo && lq) {
        UCHECK(!line_in_hand(*touch, h) && !line_in_hand(*turn, h) && !line_in_hand(*fill, h));
        h.qlink_touched = 1u << 5;
        UCHECK(line_in_hand(*touch, h) && !line_in_hand(*turn, h));
        h.qlink_last_turn_s[2] = 0.05f;
        UCHECK(line_in_hand(*turn, h));
        h.held_launch = 1u << 2;
        UCHECK(line_in_hand(*fill, h));
        h.held_launch = 1u << 3;
        UCHECK(!line_in_hand(*fill, h));
        h.track_bank = 1;
        h.held_track = 11;   // track 12 = button 4 of bank 2
        UCHECK(line_in_hand(*lq, h));
        UCHECK(!line_in_hand(*undo, h));   // no held state for UNDO in the view
    }
    n = layer_lines(Modifier::Delete, Mode::StepSeq, l, 64);
    const ShiftLine* steps = find(l, n, "STEP PADS", "Clear step");
    const ShiftLine* keys = find(l, n, "KEY PADS", "Recording");
    UCHECK(steps && keys);
    if (steps && keys) {
        SurfaceView p{};
        p.held_step = p.held_track = p.held_scene = p.held_pattern = 255;
        for (float& s : p.qlink_last_turn_s) s = 10.f;
        p.held_steps = 1u << 9;
        p.held_steps64 = 1ull << 9;
        UCHECK(line_in_hand(*steps, p) && !line_in_hand(*keys, p));
        // SQ3: step 42 is under pad 10 on the second page (LAUNCH 2), on no pad on the first.
        p.held_steps = 0;
        p.held_steps64 = 1ull << 41;
        UCHECK(!line_in_hand(*steps, p));
        p.step_page = 1;
        UCHECK(line_in_hand(*steps, p));
    }

    // CLIP's live layout (LV28) from the table's pad columns (Binding::cols): the pattern rows on
    // columns 1-2, MASTER's kills (row 1, columns 3-5), loops (row 2, columns 3-6) and the 14 effects
    // (columns 7-8, rows 1-7), with MASTER's gestures.
    {
        ShiftLine p[64];
        n = layer_lines(Modifier::Shift, Mode::Clip, p, 64);
        const ShiftLine* cols = find(p, n, "COLUMNS 1-2", "Switch pattern now");
        const ShiftLine* kill = find(p, n, "PADS 3-5", "Latch the kill");
        const ShiftLine* fx = find(p, n, "COL 7-8 ROW 1-7", "Latch the effect");
        UCHECK(cols && kill && fx && !find(p, n, "PADS", "Switch pattern now"));
        if (cols && kill && fx) {
            UCHECK(cols->binding >= 0 && kill->binding >= 0 && fx->binding >= 0);
            UCHECK(__builtin_popcountll(cols->pads) == 16 && kill->pads == 0 && kill->first == uint16_t(Control::Pad0) + 2 &&
                   kill->last == uint16_t(Control::Pad0) + 4 && __builtin_popcountll(fx->pads) == 14);
            UCHECK(!(cols->pads & fx->pads) && !(cols->pads & (uint64_t(7) << 2)) && !(fx->pads & (uint64_t(7) << 2)));
            UCHECK(kill->group == 0 && kill->area == Area::Pads);
            SurfaceView h{};
            h.held_step = h.held_track = h.held_scene = 255;
            for (float& s : h.qlink_last_turn_s) s = 10.f;
            h.held_pattern = 8;   // B1: row 2, column 1 (pad 8)
            UCHECK(line_in_hand(*cols, h) && !line_in_hand(*fx, h));
            h.held_pattern = 14;  // row 2, column 7: an effect's pad, not a pattern's
            UCHECK(!line_in_hand(*cols, h));
        }
        // The loops have no SHIFT function; the plain press runs them (pad_act).
        UCHECK(!find(p, n, "PADS 11-14", ""));
        UCHECK(pad_act(Mode::Clip, 0) == uint8_t(step::Act::PatternQueue));
        UCHECK(pad_act(Mode::Clip, 2) == uint8_t(step::Act::KillPad));
        UCHECK(pad_act(Mode::Clip, 10) == uint8_t(step::Act::LoopPad));
        UCHECK(pad_act(Mode::Clip, 6) == uint8_t(step::Act::PerfPad) && pad_act(Mode::Clip, 55) == uint8_t(step::Act::PerfPad));
        UCHECK(pad_act(Mode::Clip, 8) == uint8_t(step::Act::PatternQueue));   // column 1 stays
        UCHECK(pad_act(Mode::StepSeq, 2) == uint8_t(step::Act::StepPad));     // CLIP only
        UCHECK(pad_act(Mode::Clip, -1) == 0 && pad_act(Mode::Clip, 64) == 0);
        UCHECK(clip_live_layout());
        // binding_pads: whole ranges are 0, columns are their pads.
        UCHECK(binding_pads(uint16_t(Control::Pad0), uint16_t(Control::PadLast), 0xFF) == 0);
        UCHECK(binding_pads(uint16_t(Control::Pad0), uint16_t(Control::Pad0) + 15, 0x01) == ((uint64_t(1) << 8) | 1u));
        char c[24];
        control_label(uint16_t(Control::Pad0), uint16_t(Control::PadLast), 0, c, sizeof c, 0x80);
        UCHECK(!std::strcmp(c, "COLUMN 8"));
        control_label(uint16_t(Control::Pad0) + 2, uint16_t(Control::Pad0) + 4, 0, c, sizeof c, 0x04);
        UCHECK(!std::strcmp(c, "COL 3 ROW 1"));
        // CLIP's other layers: the pattern rows say columns 1-2.
        n = layer_lines(Modifier::Delete, Mode::Clip, p, 64);
        UCHECK(find(p, n, "COLUMNS 1-2", "Clear pattern") != nullptr);
        n = layer_lines(Modifier::Shift, Mode::StepSeq, p, 64);
        UCHECK(!find(p, n, "PADS 3-5", "") && !find(p, n, "COLUMNS 1-2", ""));
        // LV30: DELETE + MASTER in every mode, a global line made from the table's row.
        for (Mode m : kModes) {
            n = layer_lines(Modifier::Delete, m, p, 64);
            const ShiftLine* r = find(p, n, "MASTER", "Reset perform at the launch line");
            UCHECK(r && r->binding >= 0 && r->group == 2 && r->first == uint16_t(Control::Master) &&
                   t[r->binding].act == step::Act::PerformReset);
            // LV34: DELETE + REC clears the page's recorded moves, DELETE + touch a Q-Link that knob's.
            const ShiftLine* moves = find(p, n, "REC", "Clear recorded moves");
            const ShiftLine* knob = find(p, n, "Q-LINK TOUCH", "Clear this knob's recorded moves");
            UCHECK(moves && moves->binding >= 0 && t[moves->binding].act == step::Act::ClearMoves);
            UCHECK(knob && knob->binding >= 0 && t[knob->binding].act == step::Act::MacroClear);
        }
        // LV31: SHIFT + NOTE (the note settings, Q8 LAYOUT among them) is one NOTE key.
        n = layer_lines(Modifier::Shift, Mode::Note, p, 64);
        int notes = 0;
        for (int i = 0; i < n; ++i) notes += !std::strcmp(p[i].control, "NOTE");
        UCHECK(notes == 1);
        // The drum layout's pads are a state, not a layer: no overlay line names them.
        for (int li = 0; li < 6; ++li) {
            n = layer_lines(kLayers[li], Mode::Note, p, 64);
            for (int i = 0; i < n; ++i) UCHECK(t[p[i].binding].act != step::Act::DrumPad);
        }
    }

    return uitest_result("test_ui_shift");
}
