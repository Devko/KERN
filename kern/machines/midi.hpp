// KERN: MIDI, the machine that makes no sound (docs/BACKLOG.md, the owner's idea of 2026-12-12). A
// MIDI track's steps, locks, live pads, arp, note repeat and chords play external gear: every trig
// becomes a Note On and, when its length is up, a Note Off; the SOUND and FILTER banks are the
// channel, the program, pitch bend and four CC lanes. Everything else KERN does to a track works
// unchanged, because to the engine this is a machine reading bytes like any other.
//
// TrackParams bytes (core/params.cpp kMidi; every enum has a byte table, so the byte is the value):
//    0 CHANNEL 0-15        1 PROGRAM 0-127       2 PRG SEND 0 off / 1 on    3 BEND 0-127, 64 centre
//    8-11 CC A-D values 0-127                    24-27 CC A-D numbers: 0 off, 1-120 = CC 0-119
//   28 PORT 1 DIN, 2 USB, 3 both (ipc/commands.hpp kMidiDest*)
// VOLUME is the mixer's, not a byte: the engine hands it over as CC 7 (set_level).
// The insert chain never reads 0-3, 8-11 or 24-31, and the engine's prepare memo compares them all,
// so any change here reaches prepare.
//
// Output goes through MidiSink: machines/ does not include engine/, so the engine hands each
// instance a sink that queues the bytes for the surface thread (Engine::midi_out). Every message
// is sent from the audio thread at control rate, within the block it belongs to; nothing here
// allocates, locks or blocks.
//
// The rule the rest of the file serves: every Note On gets its Note Off, whatever order channel
// changes, port changes, machine changes, mutes, STOP and project loads come in. Held notes keep
// the channel and port they went out on, so their Note Off always goes where the Note On went.
#pragma once
#include <cstdint>

#include "track.hpp"

namespace kern::mach {

// Where a message goes; the same numbers as ipc/commands.hpp kMidiDestDin/Usb/Both (the engine
// checks they agree).
constexpr uint8_t kMidiOutDin = 1, kMidiOutUsb = 2, kMidiOutBoth = 3;

// The engine's side of the machine's output: one MIDI message of n (1-3) bytes for `dest`.
struct MidiSink {
    virtual ~MidiSink() = default;
    virtual void send(uint8_t dest, uint8_t b0, uint8_t b1, uint8_t b2, uint8_t n) = 0;
};

// VOLUME (the track's fader, TrackParams' kTgtVolume knob 0-1, 0.7071 the default) as Controller 7:
// the default is 100 (what most gear starts at), 0 is 0 and the top of the fader is 127. A track
// whose VOLUME is untouched sends nothing; the first change sends CC 7.
constexpr uint8_t kVolumeRest = 100;
constexpr uint8_t kVolumeCc = 7;
inline uint8_t volume_cc(float vol) {
    if (!(vol > 0.0f)) return 0;   // also NaN
    const float x = vol * (float(kVolumeRest) / 0.70710678f) + 0.5f;
    return x >= 127.0f ? uint8_t(127) : uint8_t(x);
}

class MidiOut : public Machine {
public:
    static constexpr int kHeld = 16;            // notes held at once; the oldest goes when full
    static constexpr int kLanes = 4;            // CC A-D
    static constexpr uint8_t kCcOff = 0;        // a lane's number byte: off

    void init(float sample_rate) override;
    void set_sink(MidiSink* sink) { sink_ = sink; }

    // Sends what changed: Program Change (PRG SEND on), Pitch Bend, the assigned CC lanes. A new
    // channel or port first ends every held note where it was played.
    void prepare(const TrackParams& params) override;
    void trigger(const Trig& trig) override;
    void release(uint8_t note) override;
    void release_all() override;                // STOP once: every held note off
    void kill_all() override;                   // STOP twice, a machine change, a project load
    // Writes nothing to `out`: advances the notes' lengths and sends the Note Offs due in this
    // block, and the CC values the rate limit held back.
    void render_add(float* out, int frames) override;
    bool active() const override;
    void set_pitch_mod(float semis) override { (void)semis; }   // the notes go to another instrument
    int used_params() const override { return 8; }
    const char* param_name(int index) const override;

    // The engine, every block (resolve_track): mute and solo. Going silent ends the held notes,
    // and while silent a trig plays nothing; program, bend and CCs still go out (they are settings,
    // not sound).
    void set_audible(bool audible);
    // The engine, every block: the VOLUME fader as CC 7 (volume_cc). The first value that differs
    // from the rest level goes out; a fader that was never touched sends nothing.
    void set_level(uint8_t cc);
    // The engine, when a track takes this machine (a pick, a project opened): the other
    // instrument's state is unknown, so the next prepare sends program (PRG SEND on), bend and the
    // assigned lanes again.
    void forget();

    // Tests.
    int held() const { return nheld_; }
    int channel() const { return ch_; }
    uint8_t dest() const { return dest_; }

private:
    // Why a note is held: a sequencer note with a length, a tie (no length: until the track's next
    // trig that is not a slide, or STOP), a key (until its release).
    enum class Hold : uint8_t { gate, tie, key };
    struct Note {
        uint8_t note, ch, dest;
        Hold hold;
        uint32_t frames_left;                   // gate: from the start of this block
        uint32_t age;                           // which is oldest when the table is full
    };
    // Program, bend and the lanes: what was sent last (-1 unknown), what the knobs want, and the
    // rate limit. A control sends at most once per kCcSeconds; a change inside that window waits
    // and the latest value goes out when it ends, so an LFO on a lane cannot flood the 31.25 kbaud
    // DIN port.
    struct Ctl {
        int16_t sent = -1;                      // value last sent, -1 unknown
        uint8_t sent_num = 0;                   // lanes: the CC number it went to
        uint8_t want = 0, want_num = 0;
        bool pending = false;
        int32_t wait = 0;                       // frames until the next send is allowed
    };
    enum : int { kCtlProgram = 0, kCtlBend = 1, kCtlLane = 2, kCtlVolume = kCtlLane + kLanes, kCtls = kCtlVolume + 1 };
    static constexpr float kCcSeconds = 0.005f;
    static constexpr uint8_t kBendCentre = 64;

    void send(uint8_t dest, uint8_t b0, uint8_t b1, uint8_t b2, uint8_t n);
    void note_off(const Note& n);
    void remove(int i);                         // the entry goes, without a message
    void all_off();
    void make_room();
    void want(int c, uint8_t value, uint8_t num);
    void emit(int c);
    void reset_memory();

    MidiSink* sink_ = nullptr;
    int32_t cc_frames_ = 220;                   // kCcSeconds at the rate
    bool prepared_ = false;
    bool audible_ = true;
    uint8_t level_ = kVolumeRest;               // the fader as CC 7 (set_level)
    uint8_t ch_ = 0, dest_ = kMidiOutDin;       // where new messages go (from prepare)
    bool prg_on_ = false;
    Note notes_[kHeld] = {};
    int nheld_ = 0;
    uint32_t age_ = 0;
    Ctl ctl_[kCtls];
    // A key released before its trig reached the machine (both in one block): the trig plays as a
    // tap instead of holding for ever. Cleared at the end of each block.
    uint64_t early_[2] = {0, 0};
};

}  // namespace kern::mach
