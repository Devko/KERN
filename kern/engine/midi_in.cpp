// KERN: MIDI in on the audio thread (BACKLOG SM4, SM14, SM22; core/midi_in.hpp,
// docs/concept/16-midi-machine.md §8). A keyboard or controller on the rear MIDI In or a USB MIDI
// port arrives as whole channel messages (Cmd::MidiIn, surface/midi_in_parser.hpp).
//
// THRU copies each message to the other port first, whatever MIDI IN says. MIDI IN then plays it
// through the same commands a pad or Q-Link sends, so the arp, a recording pass, CAPTURE, the live
// TRANSPOSE, the track's own sound and the undo ring treat it as a hand on the panel:
//   note on / off   Cmd::NoteOn / NoteOff on the track (SELECTED: the Record To track, which is the
//                   selected one unless set otherwise; MULTI: track n for channel n); SELECTED
//                   plays one channel only when MIDI CH says so (MI8);
//   controller      a learned one (engine/midi_learn.cpp) turns the knob it was mapped to. With
//                   none: 1 (mod wheel) and channel pressure are the track's pad pressure
//                   (Cmd::PadPressure a = 2: the PRESSURE AMOUNT destination), 64 the sustain pedal (the
//                   notes let go while it is down end when it comes up), 120 and 123 end the
//                   notes the channel holds (MI9); 71-94 are the SOUND, FILTER and FX Q-Links of
//                   the track (the fallback map). A learned controller beats the built-in
//                   meaning of its number, and ignores MIDI CH: it names its channel itself.
// A note off finds the track its note on went to, and ends the note when no other channel still holds it, so changing the selected track (or the mode)
// while a key is down does not leave a note hanging. Nothing here allocates or blocks.
#include "../core/midi_in.hpp"
#include "engine.hpp"
#include "pressure.hpp"

namespace kern {

// A key up on channel ch: the track's note ends when no other channel holds it (two channels
// of a merged source may play the same note on the same track).
void Engine::midi_in_end(int ch, int note) {
    midi_in_sus_[ch][note >> 6] &= ~(uint64_t(1) << (note & 63));
    const uint8_t h = midi_in_held_[ch][note];
    if (h == 0) return;
    midi_in_held_[ch][note] = 0;
    uint8_t& n = midi_in_count_[h - 1][note];
    if (n > 0 && --n > 0) return;
    Command off{};
    off.type = Cmd::NoteOff;
    off.track = uint8_t(h - 1);
    off.a = int16_t(note);
    command(off);
}

void Engine::midi_in_release(int ch) {
    if (ch < 0) {   // a mode change or RESET: no pedal stays down, no wheel stays up
        midi_in_pedal_ = 0;
        pressure_->clear_ext();
    }
    for (int c = 0; c < 16; ++c) {
        if (ch >= 0 && c != ch) continue;
        for (int n = 0; n < 128; ++n) midi_in_end(c, n);
    }
}

void Engine::midi_in_command(const Command& c) {
    const uint8_t status = uint8_t(c.a);
    if (status < 0x80 || status >= 0xF0) return;
    const int ch = status & 15, type = status & 0xF0;
    const uint8_t d1 = uint8_t(c.param & 0x7F), d2 = uint8_t(c.b & 0x7F);
    const int src = (c.b >> 8) & 1;

    if (const uint8_t dest = midi_in::thru_dest(rig_[kRigMidiThru], src))
        midi_push(MidiMsg{{status, d1, d2}, uint8_t(1 + midi_in::data_bytes(status)), dest});

    const int mode = rig_[kRigMidiIn];
    // MIDI learn: the controller a picked knob was waiting for, even with MIDI IN off (a binding
    // only acts once it is on).
    if (type == 0xB0 && midi_learn_cc(ch, d1, mode)) return;
    if (mode == midi_in::kOff) return;
    const Project& p = *live_;
    const int ntracks = p.track_count;
    if (ntracks <= 0) return;
    // The track this channel plays (-1: none), and the one its controllers turn.
    const int play = mode == midi_in::kMulti ? midi_in::multi_track(ch, p.selected, ntracks) : rec_target();
    const int turn = mode == midi_in::kMulti ? play : int(p.selected);
    const bool listen = midi_in::chan_ok(mode, rig_[kRigMidiChan], ch);   // MIDI CH (SELECTED)

    if (type == 0x80 || (type == 0x90 && d2 == 0)) {   // note off
        if (!listen && !midi_in_held_[ch][d1]) return;
        if ((midi_in_pedal_ >> ch & 1u) && midi_in_held_[ch][d1])   // the pedal holds it
            midi_in_sus_[ch][d1 >> 6] |= uint64_t(1) << (d1 & 63);
        else
            midi_in_end(ch, d1);                       // nothing held: its note on went nowhere
    } else if (type == 0x90) {                         // note on
        if (!listen || play < 0 || play >= ntracks) return;
        midi_in_end(ch, d1);                           // the same key again without its off (a held one, too)
        midi_in_held_[ch][d1] = uint8_t(play + 1);
        ++midi_in_count_[play][d1];
        Command on{};
        on.type = Cmd::NoteOn;
        on.track = uint8_t(play);
        on.a = d1;
        on.b = d2;
        command(on);
    } else if (type == 0xB0) {                         // controller
        const int bi = midi_learn::find(map_, ch, d1);
        if (d1 == midi_in::kCcAllSoundOff || d1 == midi_in::kCcAllNotesOff) {
            midi_in_release(ch);
            return;
        }
        if (bi < 0 && learn_state_ == midi_learn::kStateWaitKnob && d1 != learn_hint_cc_ && midi_learn::bindable(d1)) {
            learn_hint_cc_ = d1;   // one hint for each number, not one for each turn of the knob
            toast("CC %d: touch a knob on the panel first", d1);
        }
        if (bi >= 0) {
            midi_learn_apply(map_.e[bi].t, d2, turn);   // learned: explicit, MIDI CH does not apply
        } else if (d1 == midi_in::kCcSustain && listen) {
            if (d2 >= 64) {
                midi_in_pedal_ = uint16_t(midi_in_pedal_ | (1u << ch));
            } else if (midi_in_pedal_ >> ch & 1u) {    // up: the keys let go meanwhile end now
                midi_in_pedal_ = uint16_t(midi_in_pedal_ & ~(1u << ch));
                for (int n = 0; n < 128; ++n)
                    if (midi_in_sus_[ch][n >> 6] >> (n & 63) & 1u) midi_in_end(ch, n);
            }
        } else if (d1 == midi_in::kCcModWheel && listen && play >= 0 && play < ntracks) {
            midi_in_pressure(play, d2, true);
        } else if (const int fb = midi_in::cc_param(d1); fb >= 0 && listen) {
            // Nothing learnt for this number: the fallback map, SOUND / FILTER / FX Q-Links 71-94.
            midi_learn_apply(midi_learn::Target{midi_learn::kSelParam, uint8_t(fb), 0}, d2, turn);
        }
    } else if (type == 0xD0 && listen && play >= 0 && play < ntracks) {   // channel pressure
        midi_in_pressure(play, d1);
    }
}

// The mod wheel and channel pressure: the track's pressure (engine/pressure.hpp: the PRESSURE
// AMOUNT destination, CUTOFF unless set otherwise), on its own route so a key-up does not drop it.
void Engine::midi_in_pressure(int track, int v, bool wheel) {
    Command c{};
    c.type = Cmd::PadPressure;
    c.track = uint8_t(track);
    c.a = 2;   // a controller's: not let go with the keys
    c.step = wheel ? 1 : 0;
    c.f = float(v) / 127.0f;
    command(c);
}

}  // namespace kern
