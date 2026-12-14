// KERN STEP: MIDI learn on the panel (BACKLOG SM20; core/midi_learn.hpp, docs/concept/36-midi-learn.md).
//
// While MIDI LEARN is on (SETTINGS, MIDI; EngineView.learn_state), touching a Q-Link does not do
// what a touch does: it names the knob. The target is what the knob turns on the page it is on:
//   TRACK page   param bank * 8 + knob (SOUND, FILTER, FX) of the selected track; with a track
//                select button held, of that track
//   MIXER page   the page's level, pan or send of the track under the knob (or the held one)
//   MASTER page  the MASTER or kill-EQ parameter of the knob (ENERGY, TRANSPOSE, the looper have none)
//   PERFORM      the macro
// and the engine binds the next control change to it. DELETE + touch takes the knob's controller away.
// Any other page, and a knob with no controller, answers with a toast (the engine's). The turn
// itself is untouched: a knob can be turned and learnt at once. Surface thread; no I/O.
#include "../../core/midi_learn.hpp"
#include "../../core/params.hpp"
#include "step_map.hpp"

namespace kern::step {

bool StepMap::learn_touch(int idx, bool unbind) {
    if (view_.learn_state == midi_learn::kStateOff || idx < 0 || idx >= 8) return false;
    const KnobPage pg = knob_page();
    if (pg == KnobPage::Settings) return false;   // its Q-Links are the rows, MIDI LEARN's own among them
    midi_learn::Target t{};
    const int tracks = view_.track_count ? view_.track_count : kBankTracks;
    switch (pg) {
    case KnobPage::Track: {
        const int param = qlink_bank_ * 8 + idx;
        if (param >= midi_learn::kParams) break;   // the TRIG bank is a step's fields
        t.id = uint8_t(param);
        if (held_track_ >= 0) {
            t.kind = midi_learn::kTrackParam;
            t.track = uint8_t(held_track_);
        } else {
            t.kind = midi_learn::kSelParam;
        }
        break;
    }
    case KnobPage::Mixer: {
        const int tr = held_track_ >= 0 ? held_track_ : track_bank_ * 8 + idx;
        if (tr >= tracks) break;
        t.track = uint8_t(tr);
        switch (mix_page()) {
        case MixPage::Level: t.kind = midi_learn::kLevel; break;
        case MixPage::Pan: t.kind = midi_learn::kPan; break;
        case MixPage::SendA: t.kind = midi_learn::kSend; t.id = 0; break;
        case MixPage::SendB: t.kind = midi_learn::kSend; t.id = 1; break;
        case MixPage::SendC: t.kind = midi_learn::kSend; t.id = 2; break;
        case MixPage::SendD: case MixPage::Group: case MixPage::Choke: break;   // a slot byte (FX4), routing choices (FX11, SN11): no controller
        }
        break;
    }
    case KnobPage::Master: {
        const MasterSlot ms = master_knob(master_bank_, idx);
        if (ms.kind == MasterKnob::Master) { t.kind = midi_learn::kMaster; t.id = ms.id; }
        else if (ms.kind == MasterKnob::Master2) { t.kind = midi_learn::kMaster2; t.id = ms.id; }
        break;
    }
    case KnobPage::Perform:
        t.kind = midi_learn::kMacro;
        t.id = uint8_t(idx);
        break;
    default: break;
    }
    send(Cmd::MidiLearn, t.track, t.id, t.kind, unbind ? midi_learn::kOpUnbind : midi_learn::kOpPick);
    return true;
}

}  // namespace kern::step
