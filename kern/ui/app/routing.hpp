// KERN UI: "screen follows hardware" (08 §7). Which page the surface state asks for, what the
// Q-Links address right now (so the strip mirrors the knobs truthfully), and the screen-local pin
// a tap on a header tab sets. Header-only: host-tested without GL.
#pragma once
#include <cstdint>
#include "ipc/controls.hpp"
#include "ipc/views.hpp"

namespace kern::ui {

enum class Page : uint8_t { Perform = 0, Step, Sound, Mixer, Chain, Projects, SetList, Settings, Find, kCount };

// Pages with a header tab. PROJECTS has none: MENU / LOAD on the panel, or the KERN mark in the
// header, open it. SET LIST (LV23) has none either: MENU pad 5 on the panel, or its cell on PROJECTS.
// SETTINGS (docs/concept/23) neither: MENU pad 3 on the panel.
constexpr int kTabPages = int(Page::Projects);

inline const char* page_name(Page p) {
    switch (p) {
    case Page::Perform: return "PERFORM";
    case Page::Step: return "STEP";
    case Page::Sound: return "SOUND";
    case Page::Mixer: return "MIXER";
    case Page::Chain: return "CHAIN";
    case Page::Projects: return "PROJECTS";
    case Page::SetList: return "SET LIST";
    case Page::Settings: return "SETTINGS";
    case Page::Find: return "FIND";
    default: return "";
    }
}

inline const char* mode_name(Mode m) {
    switch (m) {
    case Mode::StepSeq: return "STEP SEQ";
    case Mode::Matrix: return "MATRIX";
    case Mode::Note: return "NOTE";
    case Mode::Clip: return "CLIP";
    case Mode::XyFx: return "XYFX";
    case Mode::Mixer: return "MIXER";
    case Mode::Master: return "MASTER";
    case Mode::Menu: return "MENU";
    case Mode::Navigate: return "NAVIGATE";
    }
    return "";
}

// The page the hardware state asks for. The peeked mode (G3) counts, so holding MIXER shows the
// mixer for as long as it is held. EDIT (G8) opens SOUND over any mode.
inline Page page_for(const SurfaceView& sv) {
    if (sv.edit) return Page::Sound;
    switch (sv.peek) {
    case Mode::Note: return Page::Step;
    case Mode::Mixer:
    case Mode::Master: return Page::Mixer;
    case Mode::Navigate: return Page::Chain;   // latched or held (G3): the song
    case Mode::Menu:                           // MENU / LOAD: the project list (projects.cpp); MENU's
        return sv.menu_page == 4 ? Page::SetList   // SET LIST page (pad 5, SurfaceView v26): the set
               : sv.menu_page == 2 ? Page::Settings   // (setlist.cpp); SETTINGS (pad 3, v36: settings.cpp)
               : sv.menu_page == 5 ? Page::Find       // FIND (row 8, v40: find.cpp, WM6)
                                   : Page::Projects;
    default: return Page::Perform;   // STEP SEQ (home), MATRIX, CLIP, XYFX
    }
}

// What the eight Q-Links edit at this moment, as the control map assigns them: its knob page
// (SurfaceView.knob_page: TAP held = tempo, NOTE held = note settings, MIXER, MASTER and XYFX =
// master), then on the track page a held scene (scene edit) or held steps (locks). KS3: a chain slot
// held in NAVIGATE (SurfaceView v34 held_slot): its song section (SQ7, REPEAT .. MUTES).
enum class KnobTarget : uint8_t { TrackParams, StepLocks, SceneEdit, Mixer, Master, NoteSettings, Tempo, Click, Trig, Arp, Record,
                                  Perform, Section,
                                  Vary,       // a MUTATE / GEN pad held (v32, 20): AMOUNT / DENSITY, EVOLVE
                                  Settings,   // MENU's SETTINGS page (v36, 23 §4)
                                  FxSlot,     // a slot bank (v45, 25 §5): EngineView.fx_knob[sv.fx_bank]
                                  // The pages the UI coverage audit found without a strip (every KnobPage has one now):
                                  Resample,   // SHIFT + MASTER (page 11, latched): SOURCE, LENGTH, START, INPUT, the input looper's settings
                                  PerfFx,     // an effect pad held (page 13): Q1 DEPTH, Q2 TIME of that effect
                                  SampleEdit, // SHIFT + EDIT (page 15, latched): EDIT, AMOUNT, CHOP BY
                                  Mod,        // SHIFT + MIXER (page 16, latched): the track's two MOD slots
                                  Seq,      // EUCLID / LIVE RND held, a COPY RANGE made (page 17)
                                  Gen };      // the GEN SONG panel (v65, 50): SHAPE dials or HARMONY, sv.gen_bank

inline KnobTarget knob_target(const SurfaceView& sv) {
    switch (sv.knob_page) {
    case 1: return KnobTarget::Mixer;
    case 2: return KnobTarget::Master;
    case 3: return KnobTarget::NoteSettings;
    case 4: return KnobTarget::Tempo;
    case 5: return KnobTarget::Click;   // SHIFT + METRONOME (v5)
    case 6: return KnobTarget::Trig;    // a step held on the TRIG bank: kTrigPage[trig_page] (v6)
    case 7: return KnobTarget::Arp;     // ARP held: kArpPage (v6)
    case 8: return KnobTarget::Record;  // SHIFT + REC: Q1 quantize, Q2 count-in, Q3 overdub (v8),
                                        // Q4 record to, Q5 length (v10)
    case 9: return KnobTarget::Perform; // the PERFORM bank: the 8 macros (v16; KNOBS past a page's
                                        // last bank, or hold KNOBS + touch Q-Link 8)
    case 10: return KnobTarget::Vary;   // a MUTATE / GEN pad held (v32): Q1 AMOUNT / DENSITY, Q2
                                        // EVOLVE (MUTATE), Q3 the track's role, Q8 what ends it
    case 11: return KnobTarget::Resample;
    case 12: return KnobTarget::Settings;   // MENU's SETTINGS page: row n of the section (v36, 23 §4)
    case 13: return KnobTarget::PerfFx;
    case 15: return KnobTarget::SampleEdit;
    case 16: return KnobTarget::Mod;
    case 17: return KnobTarget::Seq;
    case 18: return KnobTarget::Gen;    // the GEN SONG panel (v61, 46): bank 0 SHAPE, bank 1 HARMONY
    case 14: return sv.fx_bank <= kFxPanelSidechainBank ? KnobTarget::FxSlot : KnobTarget::TrackParams;   // FX4 (v45); FX11: groups
    default: break;
    }
    // SQ7: NAVIGATE, a chain slot pad held (255 none; the control map sets it from v34 on).
    if (sv.knob_page == 0 && sv.peek == Mode::Navigate && sv.held_slot < kChainLen) return KnobTarget::Section;
    // A surface view without knob_page (older publisher): derive it from the mode.
    // (Not with the sound editor up: EDIT shows SOUND over MIXER / MASTER and the Q-Links follow the
    // track, knob_page 0 on purpose. The owner, 2026-12-15: the hardware knobs worked, the screen's did not.)
    // A held scene button also gives the track's page (knob_page 0): SceneTurn edits the scene's bank in every mode.
    if (!sv.edit && sv.held_scene == 255 && sv.peek == Mode::Mixer) return KnobTarget::Mixer;
    if (!sv.edit && sv.held_scene == 255 && sv.peek == Mode::Master) return KnobTarget::Master;
    if (sv.held_scene != 255) return KnobTarget::SceneEdit;
    if (sv.held_step != 255) return KnobTarget::StepLocks;
    return KnobTarget::TrackParams;
}
// The Q-Links address a sound bank of the selected track (the SOUND page can focus them).
inline bool on_sound_bank(KnobTarget t) {
    return t == KnobTarget::TrackParams || t == KnobTarget::StepLocks || t == KnobTarget::SceneEdit;
}

// MIXER pages (SurfaceView.mixer_page, KNOBS cycles them in MIXER mode).
inline const char* mixer_page_name(int p) {
    static const char* n[8] = {"LEVEL", "PAN", "SEND A", "SEND B", "SEND C", "SEND D", "GROUP", "CHOKE"};   // C, D: v45; GROUP: v47; CHOKE: v52
    return n[p >= 0 && p < 8 ? p : 0];
}

// The pad that holds step `step` of `track` in the hardware's current mode, or -1 when no pad shows
// that step. A step touched on the screen goes through this pad (ui_controls Press / Release), so
// the control map sees the same gesture as from the panel: tap = toggle, hold = G1 target, the
// Q-Links then lock it. STEP SEQ: pads 0-31 are the selected track's steps on the step page; MATRIX:
// row = track of the bank, column = step in the 8-step window.
//
// Where no pad shows a step of the SELECTED track (NOTE, CLIP, XYFX, MIXER ...), the screen sends
// Control::ScreenStep (value = step) instead: the control map treats it as that step's pad, so the
// hold is a G1 target there too. step_pad returns kScreenStepPad + step for it.
constexpr int kScreenStepPad = 64;
// SQ3: steps 1-64. STEP SEQ's pads show the page LAUNCH 1 / 2 picks (SurfaceView.step_page: 0 steps
// 1-32, 1 steps 33-64); MATRIX's window is 8 steps of 64 (step_window 0..7).
inline bool is_screen_step(int pad) { return pad >= kScreenStepPad && pad < kScreenStepPad + kTrackSteps; }
inline int step_pad(const SurfaceView& sv, int selected, int track, int step) {
    if (step < 0 || step >= kTrackSteps || track < 0) return -1;
    switch (sv.peek) {
    case Mode::StepSeq:
        if (track != selected) return -1;
        return step / 32 == (sv.step_page & 1) ? step % 32 : kScreenStepPad + step;
    case Mode::Matrix: {
        const int row = track - int(sv.track_bank) * 8, col = step - int(sv.step_window) * 8;
        if (row >= 0 && row < 8 && col >= 0 && col < 8) return row * 8 + col;
        return track == selected ? kScreenStepPad + step : -1;
    }
    default: return track == selected ? kScreenStepPad + step : -1;
    }
}

inline const char* bank_name(int bank) {
    static const char* n[4] = {"SOUND", "FILTER / AMP", "FX / SENDS", "TRIG"};
    return n[bank & 3];
}

// The buttons that pick what the screen shows: the mode buttons and MENU / LOAD. KNOBS and ARP
// change the Q-Links or the arpeggiator, not the page, and keep a pin.
inline bool is_page_button(uint16_t c) {
    switch (Control(c)) {
    case Control::Navigate:
    case Control::Menu:
    case Control::Matrix:
    case Control::Note:
    case Control::Master:
    case Control::Clip:
    case Control::Mixer:
    case Control::StepSeq:
    case Control::XyFx:
    case Control::Load: return true;
    default: return false;
    }
}

// A tap on a header tab pins a page on the screen only (it never changes what the pads do).
// The pin holds until the hardware asks for a different page, the mode changes, or a page button
// is pressed at all: pressing MIXER while already in MIXER, or CLIP from STEP SEQ (both PERFORM),
// brings the screen back to what the pads do (Roland, Force run 2026-12-13).
struct PagePin {
    bool active = false;
    Page page = Page::Perform;
    Page hw_at_pin = Page::Perform;
    Mode mode_at_pin = Mode::StepSeq;
    uint32_t seq_at_pin = 0;

    void pin(Page p, Page hw, const SurfaceView& sv) {
        active = p != hw;
        page = p;
        hw_at_pin = hw;
        mode_at_pin = sv.mode;
        seq_at_pin = sv.press_seq;
    }
    Page resolve(Page hw, const SurfaceView& sv) {
        if (active && (hw != hw_at_pin || sv.mode != mode_at_pin ||
                       (sv.press_seq != seq_at_pin && is_page_button(sv.last_control))))
            active = false;
        if (active) seq_at_pin = sv.press_seq;   // other presses (pads, Q-Links) keep the pin
        return active ? page : hw;
    }
};

// The panel's way in (NG1, the owner 2026-12-14): STEP SEQ pressed again while STEP SEQ is already
// the mode opens the note grid, and once more closes it. Watches the surface view's presses:
// update() answers Toggle on that second press, Leave when any other page button was pressed (the
// grid is for STEP SEQ; the page pin ends with it), None otherwise. A press that means something
// else does not count: SHIFT + STEP SEQ (the step settings page), STEP SEQ while the sound editor
// or the visualizer was up (it leaves them first) or a settings page was latched (it closes it).
struct RollOpenKey {
    enum Act : uint8_t { None, Toggle, Leave };

    Act update(const SurfaceView& sv) {
        Act r = None;
        if (seen_ && sv.press_seq != seq_ && is_page_button(sv.last_control)) {
            const bool plain = prev_mode_ == Mode::StepSeq && sv.mode == Mode::StepSeq && !prev_edit_ && !prev_viz_ &&
                               prev_page_ == 0 && sv.knob_page == 0 && !sv.shift && !sv.edit && !sv.viz;
            r = Control(sv.last_control) == Control::StepSeq && plain ? Toggle : Leave;
        }
        seen_ = true;
        seq_ = sv.press_seq;
        prev_mode_ = sv.mode;
        prev_edit_ = sv.edit;
        prev_viz_ = sv.viz;
        prev_page_ = sv.knob_page;
        return r;
    }

private:
    bool seen_ = false;
    uint32_t seq_ = 0;
    Mode prev_mode_ = Mode::StepSeq;
    uint8_t prev_edit_ = 0, prev_viz_ = 0, prev_page_ = 0;
};

}  // namespace kern::ui
