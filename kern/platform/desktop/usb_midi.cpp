// KERN platform, desktop: USB MIDI out (MidiOutPort, platform.hpp), the Force's code
// (posix/rawmidi_out.hpp): on a Linux desktop, a USB MIDI device plugged in gets what a MIDI
// track sends to USB, as on the Force. The panel here is the virtual surface (shared memory), so
// no card is the panel's; a real Force's card ("Force") is still skipped. Elsewhere: no port.
//
// Owner: surface agent.
#include "../platform.hpp"
#if defined(__linux__)
#include "../posix/rawmidi_out.hpp"
#endif

namespace kern {

MidiOutPort* make_usb_midi_out() {
#if defined(__linux__)
    return new plat::RawmidiOut("Force");
#else
    return nullptr;
#endif
}

}  // namespace kern
