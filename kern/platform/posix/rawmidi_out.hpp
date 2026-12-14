// KERN platform: MidiOutPort (platform.hpp) on ALSA rawmidi device nodes, for USB MIDI out. Shared
// by platform/force/usb_midi.cpp and platform/desktop/usb_midi.cpp (Linux; a header, so the
// Makefile's per-directory globs do not build it into every binary).
//
// A class-compliant USB MIDI device appears as /dev/snd/midiC<card>D<dev> on a card of its own
// (snd-usb-audio, which also gives the card /proc/asound/card<n>/usbid). scan() opens every such
// node on a USB card that is not the panel's, with plain open(O_RDWR | O_NONBLOCK), write() and
// read() (MIDI in, SM14), like platform/force/surface_rawmidi.cpp: no libasound. A device with
// only an output port opens write-only, one with only an input port (a small keyboard) read-only:
// what is sent to it is dropped. Only USB cards, so a built-in card with a
// rawmidi device (or a virtual one) never gets notes; never the panel's card, whose three
// subdevices the surface port needs (opening one here would keep the panel from opening). Also the card of
// the USB gadget MIDI function, the Force's USB device port to a computer, when there is one
// (midi_card_kind.hpp, SM17): the DAW is then another slot. A node
// opens its first free subdevice: an interface with several out ports plays on its first only.
// Untested on the Force.
#pragma once
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <climits>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../platform.hpp"
#include "midi_card_kind.hpp"
#include "plog.hpp"

namespace kern::plat {

class RawmidiOut final : public MidiOutPort {
public:
    // panel_id: the panel's ALSA card id (surface_rawmidi.cpp's "Force" or KERN_SURFACE_CARD); a
    // card whose id contains it is never opened.
    explicit RawmidiOut(const char* panel_id) { std::snprintf(panel_id_, sizeof panel_id_, "%s", panel_id); }
    ~RawmidiOut() override {
        for (int s = 0; s < kSlots; ++s) close(s);
    }

    void scan() override {
        // A device pulled out: its node is gone (or is another device's now). Close it, or the
        // dead card would stay held and the next device plugged in would get a new card number.
        for (int s = 0; s < kSlots; ++s) {
            if (slot_[s].fd < 0) continue;
            struct stat st;
            if (::stat(slot_[s].path, &st) != 0 || st.st_rdev != slot_[s].rdev) {
                plog("usb midi: %s gone", slot_[s].name);
                close(s);
            }
        }
        DIR* d = opendir("/dev/snd");
        if (!d) return;
        while (dirent* e = readdir(d)) {
            unsigned card = 0, dev = 0;
            int end = 0;
            if (std::sscanf(e->d_name, "midiC%uD%u%n", &card, &dev, &end) != 2 || e->d_name[end] != 0) continue;
            if (card > 63 || dev > 63 || is_open(card, dev) || !usable_card(card)) continue;
            int s = 0;
            while (s < kSlots && slot_[s].fd >= 0) ++s;
            if (s == kSlots) {
                warn_once(card, dev, "usb midi: midiC%uD%u: all %d slots in use", card, dev, kSlots);
                continue;
            }
            open_slot(s, card, dev);
        }
        closedir(d);
    }
    uint32_t serial(int s) const override { return s >= 0 && s < kSlots && slot_[s].fd >= 0 ? slot_[s].serial : 0; }
    int read(int s, uint8_t* buf, int max) override {
        if (s < 0 || s >= kSlots || slot_[s].fd < 0) return -1;
        if (!slot_[s].can_read) return 0;
        const ssize_t r = ::read(slot_[s].fd, buf, size_t(max));
        if (r < 0) return errno == EAGAIN || errno == EINTR ? 0 : -1;
        return int(r);
    }
    int write(int s, const uint8_t* buf, int n) override {
        if (s < 0 || s >= kSlots || slot_[s].fd < 0) return -1;
        if (!slot_[s].can_write) return n;   // an input-only device: nothing to send it
        const ssize_t w = ::write(slot_[s].fd, buf, size_t(n));
        if (w < 0) return errno == EAGAIN || errno == EINTR ? 0 : -1;
        return int(w);
    }
    void close(int s) override {
        if (s < 0 || s >= kSlots || slot_[s].fd < 0) return;
        ::close(slot_[s].fd);
        slot_[s].fd = -1;
    }
    const char* name(int s) const override { return s >= 0 && s < kSlots ? slot_[s].name : ""; }

private:
    struct Slot {
        int fd = -1;
        unsigned card = 0, dev = 0;
        dev_t rdev = 0;
        uint32_t serial = 0;
        bool can_read = false, can_write = false;
        char path[32] = {};
        char name[64] = {};
    };

    bool is_open(unsigned card, unsigned dev) const {
        for (const Slot& s : slot_)
            if (s.fd >= 0 && s.card == card && s.dev == dev) return true;
        return false;
    }
    bool usable_card(unsigned card) const {
        char path[64], id[32] = {};
        std::snprintf(path, sizeof path, "/proc/asound/card%u/usbid", card);
        card_id(card, id, sizeof id);
        if (std::strstr(id, panel_id_) != nullptr) return false;   // the panel's own card, never
        char dev[PATH_MAX] = {};
        std::snprintf(path, sizeof path, "/sys/class/sound/card%u/device", card);
        if (!::realpath(path, dev)) dev[0] = 0;
        std::snprintf(path, sizeof path, "/proc/asound/card%u/usbid", card);
        // A USB card, or the Force's USB device port to a computer (docs/concept/38 §4, SM17).
        return midi_card_kind(::access(path, F_OK) == 0, dev, id, std::getenv("KERN_MIDI_COMPUTER_CARD")) !=
               MidiCardKind::Other;
    }
    static void card_id(unsigned card, char* id, int cap) {
        char path[48];
        std::snprintf(path, sizeof path, "/proc/asound/card%u/id", card);
        id[0] = 0;
        if (FILE* f = std::fopen(path, "r")) {
            if (!std::fgets(id, cap, f)) id[0] = 0;
            std::fclose(f);
        }
        id[std::strcspn(id, "\n")] = 0;
    }
    void open_slot(int s, unsigned card, unsigned dev) {
        Slot& sl = slot_[s];
        std::snprintf(sl.path, sizeof sl.path, "/dev/snd/midiC%uD%u", card, dev);
        // O_NONBLOCK: a node with no free subdevice fails with EBUSY instead of waiting.
        bool rd = true, wr = true;
        int fd = ::open(sl.path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0 && errno != EBUSY && errno != ENOENT) {   // one direction only
            fd = ::open(sl.path, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
            rd = false;
            if (fd < 0) {
                fd = ::open(sl.path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
                rd = true;
                wr = false;
            }
        }
        if (fd < 0) {
            warn_once(card, dev, "usb midi: %s: %s", sl.path, std::strerror(errno));
            return;
        }
        struct stat st;
        if (::fstat(fd, &st) != 0 || !S_ISCHR(st.st_mode)) {
            ::close(fd);
            return;
        }
        char id[32];
        card_id(card, id, sizeof id);
        sl.fd = fd;
        sl.can_read = rd;
        sl.can_write = wr;
        sl.card = card;
        sl.dev = dev;
        sl.rdev = st.st_rdev;
        sl.serial = ++serials_;
        if (sl.serial == 0) sl.serial = ++serials_;   // 0 means an empty slot
        std::snprintf(sl.name, sizeof sl.name, "%s (midiC%uD%u)", id[0] ? id : "?", card, dev);
        plog("usb midi: opened %s (%s)", sl.name, rd && wr ? "in and out" : rd ? "in only" : "out only");
        warned_[card] &= ~(1ull << dev);   // a later failure is news again
    }
    // A node that will not open is tried again every scan; say so once, not every 2 s.
    template <class... A>
    void warn_once(unsigned card, unsigned dev, const char* fmt, A... a) {
        if (warned_[card] & (1ull << dev)) return;
        warned_[card] |= 1ull << dev;
        plog(fmt, a...);
    }

    Slot slot_[kSlots];
    char panel_id_[32];
    uint32_t serials_ = 0;
    uint64_t warned_[64] = {};   // per card, a bit per device
};

}  // namespace kern::plat
