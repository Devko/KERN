// KERN platform: what kind of ALSA card a rawmidi node belongs to (BACKLOG SM17, docs/concept/38 §4).
//  Usb       a USB device on a host port (snd-usb-audio: the card has cardN/usbid): a keyboard, a synth.
//  Computer  the Force acting as a USB device towards a computer (the rear USB-B port): the kernel's USB
//            gadget MIDI function (f_midi) makes an ALSA card whose parent device is the gadget, so no
//            usbid, and the sysfs path of /sys/class/sound/cardN/device runs through ".../gadget...".
//            What the Force's own USB setup offers in KERN mode is unchecked (A117); KERN creates no
//            gadget and changes none. KERN_MIDI_COMPUTER_CARD=<part of a card id> forces the choice.
//  Other     built-in or virtual cards: never opened.
#pragma once
#include <cstring>

namespace kern::plat {

enum class MidiCardKind { Other, Usb, Computer };

// device_path: the realpath of /sys/class/sound/cardN/device ("" when unreadable). id: the card id.
// force: KERN_MIDI_COMPUTER_CARD or null.
inline MidiCardKind midi_card_kind(bool has_usbid, const char* device_path, const char* id, const char* force) {
    if (force && *force && id && std::strstr(id, force)) return MidiCardKind::Computer;
    if (has_usbid) return MidiCardKind::Usb;
    if (device_path && std::strstr(device_path, "/gadget")) return MidiCardKind::Computer;
    return MidiCardKind::Other;
}

}  // namespace kern::plat
