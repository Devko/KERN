// KERN: MIDI learn on the audio thread (BACKLOG SM20; core/midi_learn.hpp, docs/concept/36-midi-learn.md).
//
// MIDI LEARN in SETTINGS (Cmd::MidiLearn kOpOn) turns learning on. The control map then reports
// each knob the hand touches (kOpPick: what that knob does on the page it is on), and the next
// control change from the rear MIDI In or a USB port is bound to it, whatever its channel or
// number (but 120-127: channel mode messages). Learning stays on for the next knob until it is
// turned off. DELETE + touch (kOpUnbind) takes a knob's controller away; CLEAR MAP (kOpClear) all.
//
// A bound controller turns its knob through the commands the panel sends, so recording (locks,
// lanes), undo, scenes and the macros treat it as a hand on the knob: an absolute value, 0-127 as
// 0..1. The map is published to the storage thread, which keeps it in KERN-DATA/MidiMap.txt.
// Nothing here allocates or blocks.
#include "../core/midi_in.hpp"
#include "../core/midi_learn.hpp"
#include "engine.hpp"

namespace kern {

using namespace midi_learn;

void Engine::set_midi_map(const Map& m) {
    map_ = m;
    midi_map.write(map_);
}

void Engine::midi_learn_publish() { midi_map.write(map_); }

// A name for toasts: "CUTOFF", "T3 CUTOFF", "MASTER FILTER", "MACRO 2", "T5 LEVEL".
void Engine::midi_learn_name(const Target& t, char* out, size_t n) const {
    const Project& p = *live_;
    switch (t.kind) {
    case kSelParam: {
        const int sel = p.selected < p.track_count ? int(p.selected) : 0;
        std::snprintf(out, n, "%s", param_def(track_machine(p, sel), t.id).name);
        break;
    }
    case kTrackParam:
        std::snprintf(out, n, "T%d %s", t.track + 1, param_def(track_machine(p, t.track), t.id).name);
        break;
    case kMaster: std::snprintf(out, n, "MASTER %s", master_def(t.id).name); break;
    case kMaster2: std::snprintf(out, n, "MASTER %s", master2_def(t.id).name); break;
    case kMacro: std::snprintf(out, n, "MACRO %d", t.id + 1); break;
    case kLevel: std::snprintf(out, n, "T%d LEVEL", t.track + 1); break;
    case kPan: std::snprintf(out, n, "T%d PAN", t.track + 1); break;
    case kSend: std::snprintf(out, n, "T%d SEND %c", t.track + 1, 'A' + t.id); break;
    default: std::snprintf(out, n, "-"); break;
    }
}

void Engine::midi_learn_command(const Command& c) {
    char name[40];
    switch (c.a) {
    case kOpOff:
        if (learn_state_ != kStateOff) toast("MIDI learn: off");
        learn_state_ = kStateOff;
        learn_hint_cc_ = -1;
        return;
    case kOpOn:
        if (learn_state_ == kStateOff) {
            learn_state_ = kStateWaitKnob;
            learn_hint_cc_ = -1;
            toast("Learn: touch a knob, then move a controller");
        }
        return;
    case kOpClear: {
        const int n = map_.n;
        map_ = Map{};
        midi_learn_publish();
        if (learn_state_ == kStateWaitCc) learn_state_ = kStateWaitKnob;
        toast(n ? "MIDI map: %d controllers forgotten" : "MIDI map: nothing to forget", n);
        return;
    }
    case kOpPick:
    case kOpUnbind: {
        if (learn_state_ == kStateOff) return;   // a stale touch after learning ended
        Target t;
        t.kind = uint8_t(c.param);
        t.id = c.step;
        t.track = c.track;
        if (!valid(t, live_->track_count)) {
            learn_state_ = kStateWaitKnob;
            toast("Learn: that knob has no controller");
            return;
        }
        midi_learn_name(t, name, sizeof name);
        if (c.a == kOpUnbind) {
            const int i = find_target(map_, t);
            if (i >= 0) {
                toast("%s: CC %d forgotten", name, map_.e[i].cc);
                unbind(map_, t);
                midi_learn_publish();
            } else {
                toast("%s: no controller", name);
            }
            return;
        }
        learn_tgt_ = t;
        learn_state_ = kStateWaitCc;
        toast("%s: move a controller", name);
        return;
    }
    default: return;
    }
}

// The control change (ch 0-15, cc, mode = MIDI IN's) while a knob waits for its controller: it is
// bound. True: it was taken, nothing else happens with it.
bool Engine::midi_learn_cc(int ch, int cc, int mode) {
    if (learn_state_ != kStateWaitCc || !bindable(cc)) return false;
    char name[40];
    midi_learn_name(learn_tgt_, name, sizeof name);
    if (bind(map_, ch, cc, learn_tgt_)) {
        midi_learn_publish();
        toast(mode == midi_in::kOff ? "CC %d ch %d: %s (MIDI IN is OFF)" : "CC %d ch %d: %s", cc, ch + 1, name);
    } else {
        toast("MIDI map is full (%d controllers)", kMapMax);
    }
    learn_state_ = kStateWaitKnob;   // learning goes on: the next knob
    learn_hint_cc_ = -1;
    return true;
}

// A bound controller moved to v (0-127). turn: the track a SELPARAM knob turns (the selected one,
// in MULTI the channel's).
void Engine::midi_learn_apply(const Target& t, int v, int turn) {
    const Project& p = *live_;
    const float f = float(v) / 127.0f;
    Command c{};
    switch (t.kind) {
    case kSelParam:
    case kTrackParam: {
        const int track = t.kind == kSelParam ? turn : int(t.track);
        if (track < 0 || track >= p.track_count || t.id >= kParams) return;
        c.type = Cmd::SetParam;
        c.track = uint8_t(track);
        c.param = int16_t(t.id);
        c.f = f;
        set_merges_ = true;   // a sweep is one UNDO step, as a Q-Link turn is (undo.cpp merges by time)
        command(c);
        set_merges_ = false;
        return;
    }
    case kMaster:
        c.type = Cmd::MasterNudge;
        c.param = int16_t(t.id);
        c.b = 1;   // f is the value
        break;
    case kMaster2:
        c.type = Cmd::Master2Set;
        c.param = int16_t(t.id);
        break;
    case kMacro:
        c.type = Cmd::MacroSet;
        c.a = int16_t(t.id);
        c.b = 0;
        break;
    case kLevel: case kPan: case kSend:
        if (t.track >= p.track_count) return;
        c.type = t.kind == kLevel ? Cmd::SetLevel : t.kind == kPan ? Cmd::SetPan : Cmd::SetSend;
        c.track = t.track;
        c.a = int16_t(t.id);
        break;
    default: return;
    }
    c.f = f;
    command(c);
}

}  // namespace kern
