// KERN: MIDI in (BACKLOG SM4, SM14, SM22; docs/concept/16-midi-machine.md §8): what a keyboard or
// controller on the rear MIDI In or a USB MIDI port does. Pure functions, header-only, shared by
// the engine (engine/midi_in.cpp) and its tests; no allocation.
//
// The surface thread parses the bytes of each input into whole channel messages and sends them as
// Cmd::MidiIn (surface/midi_in_parser.hpp). The audio thread then
//   - copies each message to the other port when MIDI THRU says so (every channel message, as it
//     came, never the clock), and
//   - plays it, by the rig's MIDI IN mode: SELECTED (any channel plays the selected track, or the
//     Record To track), MULTI (channel n plays track n of the 16 around the selected track), OFF.
//     A note is the pad of a key (the arp, the take, CAPTURE and note repeat see it as a pad's);
//     a controller is what MIDI learn mapped it to (core/midi_learn.hpp: a Q-Link, a MASTER knob, a
//     macro, a fader; recorded as locks and lanes while recording), else 71-94 are the Q-Links of
//     the SOUND, FILTER and FX banks (the fallback map), else the mod wheel (1) and the
//     channel pressure are the track's pad pressure and the sustain pedal (64) holds the notes;
//     All Notes Off / All Sound Off end the notes this input holds.
//   SELECTED listens to one channel when MIDI CH says so (a keyboard on a busy cable).
#pragma once
#include <cstdint>
#include "../ipc/commands.hpp"

namespace kern::midi_in {

enum Mode : uint8_t { kOff = 0, kSelected = 1, kMulti = 2, kModes = 3 };
constexpr int kModeDefault = kSelected;

// MIDI THRU: which output a message from each input is copied to. DIN is the rear port, USB the
// devices on the host ports. An input is never copied back to its own kind, so a daisy chain can
// not loop through KERN.
enum Thru : uint8_t { kThruOff = 0, kThruDinUsb = 1, kThruUsbDin = 2, kThruBoth = 3, kThrus = 4 };
constexpr int kThruDefault = kThruOff;

constexpr int kSrcDin = 0, kSrcUsb = 1;   // Cmd::MidiIn: where a message came from

// MIDI CH (SELECTED only): 0 ALL, 1-16 the one channel the keyboard plays on. MULTI plays by
// channel and ignores it. Notes, the mod wheel, sustain and pressure obey it; a controller MIDI
// learn mapped (channel and number) is explicit and does not.
constexpr int kChanAll = 0, kChans = 17;
inline bool chan_ok(int mode, int filter, int ch) { return mode != kSelected || filter == kChanAll || filter == ch + 1; }

// The fallback map for a controller nothing was learnt for: numbers 71-94 turn the 24 Q-Links of
// the SOUND, FILTER and FX banks (param 0-23: 71-78 SOUND, 79-86 FILTER, 87-94 FX) of the track MIDI
// IN plays, on any channel, so a keyboard's knobs work the moment it is plugged in. A learnt
// binding (core/midi_learn.hpp) of the same number and channel wins over it; MIDI CH applies.
constexpr int kCcFirst = 71, kCcParams = 24;
inline int cc_param(int cc) { return cc >= kCcFirst && cc < kCcFirst + kCcParams ? cc - kCcFirst : -1; }

// Controllers that mean something without learning: the mod wheel is the track's pad pressure (the
// destination of PRESSURE AMOUNT: CUTOFF), the sustain pedal holds the notes. MIDI learn can take
// either number for a knob instead.
constexpr int kCcModWheel = 1, kCcSustain = 64;
constexpr int kCcAllSoundOff = 120, kCcAllNotesOff = 123;

// The output a message goes to under THRU; 0: none.
inline uint8_t thru_dest(int thru, int src) {
    if (src == kSrcDin) return (thru == kThruDinUsb || thru == kThruBoth) ? kMidiDestUsb : 0;
    return (thru == kThruUsbDin || thru == kThruBoth) ? kMidiDestDin : 0;
}

// The track channel `ch` (0-15) plays in MULTI: track ch of the group of 16 the selected track is
// in (tracks 1-16 on channels 1-16, 17-32 likewise, and so on); -1 when the project has no such track.
inline int multi_track(int ch, int selected, int track_count) {
    const int t = (selected / 16) * 16 + (ch & 15);
    return t < track_count ? t : -1;
}

// Status bytes: the message's length after the status byte (1 for program change and channel
// pressure, else 2).
inline int data_bytes(uint8_t status) { return (status & 0xE0) == 0xC0 ? 1 : 2; }

}  // namespace kern::midi_in
