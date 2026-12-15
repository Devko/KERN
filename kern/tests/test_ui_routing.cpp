// Screen follows hardware: page per surface state, what the Q-Links address, the screen-local pin.
#include <initializer_list>
#include "tests/ui_check.hpp"
#include "ui/app/routing.hpp"

using namespace kern;
using namespace kern::ui;

int main() {
    SurfaceView sv{};
    sv.held_step = sv.held_track = sv.held_scene = 255;
    sv.mode = sv.peek = Mode::StepSeq;
    UCHECK(page_for(sv) == Page::Perform);
    sv.mode = sv.peek = Mode::Note;
    UCHECK(page_for(sv) == Page::Step);
    sv.mode = sv.peek = Mode::Mixer;
    UCHECK(page_for(sv) == Page::Mixer);
    sv.peek = Mode::Master;
    UCHECK(page_for(sv) == Page::Mixer);
    // Peek (G3): the held mode decides while held.
    sv.mode = Mode::StepSeq;
    sv.peek = Mode::Mixer;
    UCHECK(page_for(sv) == Page::Mixer);
    sv.peek = Mode::StepSeq;
    // EDIT (G8) opens SOUND over any mode.
    sv.edit = 1;
    UCHECK(page_for(sv) == Page::Sound);
    sv.edit = 0;
    for (Mode m : {Mode::Matrix, Mode::Clip, Mode::XyFx}) {
        sv.peek = m;
        UCHECK(page_for(sv) == Page::Perform);
    }
    sv.peek = Mode::Menu;   // MENU / LOAD: the project list (projects agent)
    UCHECK(page_for(sv) == Page::Projects);
    sv.menu_page = 4;       // LV23: MENU's SET LIST page (pad 5)
    UCHECK(page_for(sv) == Page::SetList);
    sv.menu_page = 3;       // AKAI MPC (and the greyed pages) stay on PROJECTS
    UCHECK(page_for(sv) == Page::Projects);
    sv.menu_page = 0;

    // Knob targets: mixer/master by mode; on the track page a held scene beats held steps (the
    // control map's modifier order).
    sv.peek = Mode::StepSeq;
    sv.held_step = sv.held_scene = 255;
    UCHECK(knob_target(sv) == KnobTarget::TrackParams);
    sv.held_step = 4;
    UCHECK(knob_target(sv) == KnobTarget::StepLocks);
    sv.held_scene = 1;
    UCHECK(knob_target(sv) == KnobTarget::SceneEdit);
    // A held scene button edits that scene's track parameters in every mode, MIXER and MASTER included (the audit,
    // 2026-12-15: the screen showed the mixer while the Q-Links moved the scene).
    sv.peek = Mode::Mixer;
    UCHECK(knob_target(sv) == KnobTarget::SceneEdit);
    sv.peek = Mode::Master;
    UCHECK(knob_target(sv) == KnobTarget::SceneEdit);
    sv.held_step = sv.held_scene = 255;
    sv.peek = Mode::Mixer;
    UCHECK(knob_target(sv) == KnobTarget::Mixer);
    sv.peek = Mode::Master;
    UCHECK(knob_target(sv) == KnobTarget::Master);
    // The control map's knob page wins when published (XYFX puts the master on the knobs; TAP and
    // NOTE held take them over).
    sv.peek = Mode::XyFx;
    sv.knob_page = 2;
    UCHECK(knob_target(sv) == KnobTarget::Master);
    sv.knob_page = 4;
    UCHECK(knob_target(sv) == KnobTarget::Tempo);
    sv.knob_page = 3;
    UCHECK(knob_target(sv) == KnobTarget::NoteSettings);
    sv.knob_page = 1;
    UCHECK(knob_target(sv) == KnobTarget::Mixer);
    sv.knob_page = 8;   // SHIFT + REC: the record settings (v8)
    UCHECK(knob_target(sv) == KnobTarget::Record);
    UCHECK(!on_sound_bank(knob_target(sv)));
    sv.knob_page = 0;
    sv.peek = Mode::StepSeq;
    UCHECK(on_sound_bank(knob_target(sv)));

    // A step touched on the screen goes through the pad that shows it.
    sv.peek = Mode::StepSeq;
    UCHECK(step_pad(sv, 3, 3, 0) == 0);
    UCHECK(step_pad(sv, 3, 3, 31) == 31);
    UCHECK(step_pad(sv, 3, 4, 5) == -1);       // not the selected track: no pad shows it
    // SQ3: steps 33-64 are on the screen while LAUNCH 1 shows the first page, on the pads with
    // LAUNCH 2 (step_page 1); past 64 nothing.
    UCHECK(step_pad(sv, 3, 3, 32) == kScreenStepPad + 32 && is_screen_step(kScreenStepPad + 32));
    UCHECK(step_pad(sv, 3, 3, 64) == -1 && !is_screen_step(kScreenStepPad + 64));
    sv.step_page = 1;
    UCHECK(step_pad(sv, 3, 3, 32) == 0 && step_pad(sv, 3, 3, 63) == 31);
    UCHECK(step_pad(sv, 3, 3, 5) == kScreenStepPad + 5);
    sv.step_page = 0;
    sv.peek = Mode::Matrix;
    sv.track_bank = 1;
    sv.step_window = 2;
    UCHECK(step_pad(sv, 0, 10, 17) == 2 * 8 + 1);   // row 2 of bank 2, column 1 of steps 17-24
    UCHECK(step_pad(sv, 0, 10, 8) == -1);           // outside the window
    UCHECK(step_pad(sv, 0, 3, 17) == -1);           // another bank
    sv.peek = Mode::Note;
    UCHECK(step_pad(sv, 3, 3, 0) == kScreenStepPad + 0);   // pads are keys: the screen's own step
    UCHECK(step_pad(sv, 3, 4, 0) == -1);                   // another track: select it first
    sv.peek = Mode::StepSeq;
    sv.track_bank = 0;
    sv.step_window = 0;

    // Pin: a tab tap shows another page until the hardware asks for a different one.
    PagePin pin;
    SurfaceView pv{};
    pv.mode = pv.peek = Mode::StepSeq;
    pv.last_control = uint16_t(Control::kControlCount);
    UCHECK(pin.resolve(Page::Perform, pv) == Page::Perform);
    pin.pin(Page::Sound, Page::Perform, pv);
    UCHECK(pin.resolve(Page::Perform, pv) == Page::Sound);
    UCHECK(pin.resolve(Page::Perform, pv) == Page::Sound);
    UCHECK(pin.resolve(Page::Mixer, pv) == Page::Mixer);    // hardware moved: pin released
    UCHECK(pin.resolve(Page::Perform, pv) == Page::Perform);
    pin.pin(Page::Perform, Page::Perform, pv);               // pinning the hardware page = no pin
    UCHECK(!pin.active);

    // A pad or Q-Link press keeps the pin.
    pin.pin(Page::Mixer, Page::Perform, pv);
    pv.last_control = uint16_t(Control::Pad0) + 5;
    ++pv.press_seq;
    UCHECK(pin.resolve(Page::Perform, pv) == Page::Mixer);
    // CLIP from STEP SEQ: same page (PERFORM), new mode: the screen follows the pads again.
    pv.mode = pv.peek = Mode::Clip;
    pv.last_control = uint16_t(Control::Clip);
    ++pv.press_seq;
    UCHECK(pin.resolve(Page::Perform, pv) == Page::Perform);
    // MIXER again while in MIXER, after a tab tap to PERFORM: no mode or page change, still releases.
    pv.mode = pv.peek = Mode::Mixer;
    UCHECK(pin.resolve(Page::Mixer, pv) == Page::Mixer);
    pin.pin(Page::Perform, Page::Mixer, pv);
    UCHECK(pin.resolve(Page::Mixer, pv) == Page::Perform);
    pv.last_control = uint16_t(Control::Mixer);
    ++pv.press_seq;
    UCHECK(pin.resolve(Page::Mixer, pv) == Page::Mixer);
    // KNOBS and ARP do not pick a page: they keep the pin.
    pin.pin(Page::Chain, Page::Mixer, pv);
    pv.last_control = uint16_t(Control::Knobs);
    ++pv.press_seq;
    UCHECK(pin.resolve(Page::Mixer, pv) == Page::Chain);
    UCHECK(is_page_button(uint16_t(Control::Load)) && !is_page_button(uint16_t(Control::Arp)));
    return uitest_result("test_ui_routing");
}
