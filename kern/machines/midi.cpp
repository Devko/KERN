// KERN: MIDI, the machine that plays external gear (machines/midi.hpp).
#include "midi.hpp"

namespace kern::mach {

namespace {

constexpr uint8_t kNoteOff = 0x80, kNoteOn = 0x90, kControl = 0xB0, kProgram = 0xC0, kBend = 0xE0;
constexpr uint8_t kOffVelocity = 64;   // the Note Off velocity a keyboard without release sensing sends
constexpr uint32_t kForever = 0xFFFFFFFFu;

uint8_t clamp127(uint8_t v) { return v > 127 ? 127 : v; }

// Pitch Bend's 14 bits from the BEND byte: 64 is the centre exactly (8192), 0 the bottom (0) and
// 127 the top (16383), linear on each side.
uint16_t bend14(uint8_t b) {
    if (b <= 64) return uint16_t(b * 128);
    return uint16_t(8192 + (int(b) - 64) * 8191 / 63);
}

}  // namespace

void MidiOut::init(float sample_rate) {
    const float rate = sample_rate > 1.0f ? sample_rate : 44100.0f;
    cc_frames_ = int32_t(rate * kCcSeconds + 0.5f);
    prepared_ = false;
    audible_ = true;
    level_ = kVolumeRest;
    ch_ = 0;
    dest_ = kMidiOutDin;
    prg_on_ = false;
    nheld_ = 0;
    age_ = 0;
    early_[0] = early_[1] = 0;
    for (Ctl& c : ctl_) c = Ctl{};
    reset_memory();
}

void MidiOut::send(uint8_t dest, uint8_t b0, uint8_t b1, uint8_t b2, uint8_t n) {
    if (sink_ != nullptr) sink_->send(dest, b0, b1, b2, n);
}

void MidiOut::note_off(const Note& n) { send(n.dest, uint8_t(kNoteOff | n.ch), n.note, kOffVelocity, 3); }

void MidiOut::remove(int i) {
    notes_[i] = notes_[nheld_ - 1];
    nheld_--;
}

void MidiOut::all_off() {
    for (int i = 0; i < nheld_; i++) note_off(notes_[i]);
    nheld_ = 0;
}

// Nothing known about the other instrument: the program and the lanes count as never sent. Bend
// counts as centred, where an instrument rests, so a fresh track with BEND at the centre sends
// nothing at all.
void MidiOut::reset_memory() {
    for (Ctl& c : ctl_) {
        c.sent = -1;
        c.pending = false;
    }
    ctl_[kCtlBend].sent = kBendCentre;
    ctl_[kCtlVolume].sent = kVolumeRest;   // the fader at rest is what the gear has: nothing to send
    ctl_[kCtlVolume].sent_num = kVolumeCc;
}

void MidiOut::forget() { reset_memory(); }

void MidiOut::emit(int c) {
    Ctl& k = ctl_[c];
    const uint8_t v = k.want;
    if (c == kCtlProgram) {
        send(dest_, uint8_t(kProgram | ch_), v, 0, 2);
    } else if (c == kCtlBend) {
        const uint16_t b = bend14(v);
        send(dest_, uint8_t(kBend | ch_), uint8_t(b & 0x7F), uint8_t(b >> 7), 3);
    } else {
        send(dest_, uint8_t(kControl | ch_), k.want_num, v, 3);
    }
    k.sent = int16_t(v);
    k.sent_num = k.want_num;
    k.pending = false;
    k.wait = cc_frames_;
}

void MidiOut::want(int c, uint8_t value, uint8_t num) {
    Ctl& k = ctl_[c];
    k.want = value;
    k.want_num = num;
    if (k.sent == int16_t(value) && k.sent_num == num) {
        k.pending = false;   // back where it was before the window ended: nothing to send
        return;
    }
    if (k.wait > 0) k.pending = true;
    else emit(c);
}

void MidiOut::prepare(const TrackParams& p) {
    uint8_t ch = p.v[0];
    ch = ch > 15 ? 15 : ch;
    const uint8_t dest = p.v[28] >= kMidiOutDin && p.v[28] <= kMidiOutBoth ? p.v[28] : kMidiOutDin;
    if (!prepared_ || ch != ch_ || dest != dest_) {
        if (prepared_) {
            // The notes end where they were played, and a bend left off centre there goes back,
            // before anything is sent on the new channel or port.
            all_off();
            if (ctl_[kCtlBend].sent >= 0 && ctl_[kCtlBend].sent != kBendCentre)
                send(dest_, uint8_t(kBend | ch_), 0, 64, 3);
        }
        ch_ = ch;
        dest_ = dest;
        prepared_ = true;
        reset_memory();
        for (Ctl& k : ctl_) k.wait = 0;   // the new channel's first values go out now
    }
    // PRG SEND off forgets the program, so turning it on sends the program whatever it is.
    prg_on_ = p.v[2] != 0;
    if (prg_on_) want(kCtlProgram, clamp127(p.v[1]), 0);
    else {
        ctl_[kCtlProgram].sent = -1;
        ctl_[kCtlProgram].pending = false;
    }
    want(kCtlBend, clamp127(p.v[3]), 0);
    for (int l = 0; l < kLanes; l++) {
        const uint8_t num = p.v[24 + l];
        Ctl& k = ctl_[kCtlLane + l];
        if (num == kCcOff || num > 120) {   // off (120-127 would be channel mode messages)
            k.sent = -1;                    // assigned again later: sent again
            k.pending = false;
            continue;
        }
        want(kCtlLane + l, clamp127(p.v[8 + l]), uint8_t(num - 1));
    }
    want(kCtlVolume, level_, kVolumeCc);
}

void MidiOut::set_level(uint8_t cc) {
    level_ = clamp127(cc);
    if (prepared_) want(kCtlVolume, level_, kVolumeCc);
}

void MidiOut::trigger(const Trig& t) {
    if (!audible_) return;
    const uint8_t note = clamp127(t.note);
    const uint8_t vel = t.accent ? 127 : (t.velocity < 1 ? 1 : clamp127(t.velocity));
    const uint32_t at = t.frame;

    Note n{note, ch_, dest_, Hold::gate, kForever, age_++};
    if (t.held) {
        const uint64_t bit = 1ull << (note & 63);
        if ((early_[note >> 6] & bit) != 0) {
            // Its key came up before the trig arrived (same block): a tap, ended in this block.
            early_[note >> 6] &= ~bit;
            n.frames_left = at + 1;
        } else {
            n.hold = Hold::key;
        }
    } else if (t.gate_frames > 0) {
        n.frames_left = at + t.gate_frames;
    } else {
        n.hold = Hold::tie;
    }

    if (t.slide && !t.held) {
        // Legato: a slide onto the note already sounding just carries it on; onto another note,
        // the new Note On goes out before the Note Offs of the notes it replaces, so a mono synth
        // glides. It replaces every sequencer note still held; keys stay.
        bool carried = false;
        for (int i = 0; i < nheld_; i++) {
            const Note& h = notes_[i];
            if (h.note == note && h.ch == ch_ && h.dest == dest_ && h.hold != Hold::key) {
                n.age = h.age;   // the same note, sounding since then
                remove(i);
                carried = true;
                break;
            }
        }
        if (!carried) {
            make_room();
            send(dest_, uint8_t(kNoteOn | ch_), note, vel, 3);
        }
        for (int i = nheld_ - 1; i >= 0; i--)
            if (notes_[i].hold != Hold::key) {
                note_off(notes_[i]);
                remove(i);
            }
    } else {
        // Notes whose length ends at or before this trig, the ties it ends, and the same note on
        // the same channel (Note Off first, so the instrument sees a new note) all go first.
        for (int i = nheld_ - 1; i >= 0; i--) {
            const Note& h = notes_[i];
            const bool due = h.hold == Hold::gate && h.frames_left <= at;
            const bool tie = h.hold == Hold::tie;
            const bool same = h.note == note && h.ch == ch_ && h.dest == dest_;
            if (due || tie || same) {
                note_off(h);
                remove(i);
            }
        }
        make_room();
        send(dest_, uint8_t(kNoteOn | ch_), note, vel, 3);
    }
    if (nheld_ < kHeld) notes_[nheld_++] = n;
}

// Full: the oldest note ends and gives its place.
void MidiOut::make_room() {
    if (nheld_ < kHeld) return;
    int oldest = 0;
    for (int i = 1; i < nheld_; i++)
        if (notes_[i].age - age_ < notes_[oldest].age - age_) oldest = i;   // ages wrap: relative to now
    note_off(notes_[oldest]);
    remove(oldest);
}

// A key let go ends the keys of that note only: a sequencer note of the same pitch keeps its
// own gate or tie (review 2 SF-7). Nothing held: a key let go before its trig in the block.
void MidiOut::release(uint8_t note) {
    bool found = false;
    for (int i = nheld_ - 1; i >= 0; i--) {
        if (notes_[i].note != note || notes_[i].hold != Hold::key) continue;
        note_off(notes_[i]);
        remove(i);
        found = true;
    }
    if (!found && note < 128) early_[note >> 6] |= 1ull << (note & 63);
}

void MidiOut::release_all() { all_off(); }

void MidiOut::kill_all() {
    all_off();
    for (Ctl& k : ctl_) k.pending = false;
    early_[0] = early_[1] = 0;
}

void MidiOut::set_audible(bool audible) {
    if (!audible && nheld_ > 0) all_off();
    audible_ = audible;
}

void MidiOut::render_add(float* out, int frames) {
    (void)out;
    const uint32_t n = frames > 0 ? uint32_t(frames) : 0u;
    for (int i = nheld_ - 1; i >= 0; i--) {
        Note& h = notes_[i];
        if (h.hold != Hold::gate) continue;
        if (h.frames_left <= n) {
            note_off(h);
            remove(i);
        } else {
            h.frames_left -= n;
        }
    }
    for (int c = 0; c < kCtls; c++) {
        Ctl& k = ctl_[c];
        if (k.wait <= 0) continue;
        k.wait -= int32_t(n);
        if (k.wait <= 0) {
            k.wait = 0;
            if (k.pending) emit(c);
        }
    }
    early_[0] = early_[1] = 0;
}

bool MidiOut::active() const {
    if (nheld_ > 0 || (early_[0] | early_[1]) != 0) return true;
    for (const Ctl& k : ctl_)
        if (k.wait > 0) return true;
    return false;
}

const char* MidiOut::param_name(int index) const {
    static const char* const kNames[kParams] = {"CHN", "PRG", "PGS", "BND", "CCA", "CCB", "CCC", "CCD",
                                                "NMA", "NMB", "NMC", "NMD", "PRT", "---", "---", "---"};
    return index >= 0 && index < kParams ? kNames[index] : "---";
}

}  // namespace kern::mach
