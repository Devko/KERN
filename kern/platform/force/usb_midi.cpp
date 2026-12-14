// KERN platform, Force: USB MIDI out (MidiOutPort, platform.hpp) on the class-compliant USB MIDI
// devices plugged into the Force's USB host ports, through their ALSA rawmidi nodes
// (posix/rawmidi_out.hpp). The panel's card is skipped by the same id surface_rawmidi.cpp finds it
// by ("Force", KERN_SURFACE_CARD overrides). Untested on the Force: that such a device shows up as
// a USB card of its own with a midiC<n>D<d> node while MPC is stopped is the first thing to check.
//
// Owner: surface agent.
#include <cstdlib>
#include "../posix/rawmidi_out.hpp"

namespace kern {

MidiOutPort* make_usb_midi_out() {
    const char* id = std::getenv("KERN_SURFACE_CARD");
    return new plat::RawmidiOut(id && *id ? id : "Force");
}

}  // namespace kern
