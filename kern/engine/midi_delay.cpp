// KERN: MIDI timing on the engine's side (BACKLOG SM5, SM10, SM12; docs/concept/39-midi-timing.md).
//
// The audio thread makes a block and the DAC plays it about one output buffer later; a MIDI message
// the same block makes leaves within the block. So notes played on gear would sound ahead of KERN's
// own audio, and a drum machine following KERN's clock would too. Every message of the MIDI machines
// and of the clock therefore waits here until it is due: MIDI DELAY for notes, controllers and
// program changes, MIDI DELAY + CLOCK OFFSET for the clock (core/midi_timing.hpp). One line of 256
// messages per kind; within a line the order is the order sent, whatever the delay does meanwhile
// (a delay lowered while messages wait makes them wait for the ones before them).
//
// A message is released at the end of the block in which it falls due, so it leaves up to a block
// (1.5-3 ms) after its exact place, and the surface thread then sends it within a millisecond.
// Not delayed: MIDI THRU (it copies the keyboard at once, engine/midi_in.cpp), the panic's messages
// and the exit's Note Offs (nothing may wait there).
//
// The exit (SM10): main asks for it before it stops the surface thread; the audio thread then ends
// every note a MIDI track holds, at once, and sends no Note On after.
#include <chrono>
#include <thread>

#include "../core/midi_timing.hpp"
#include "../core/settings.hpp"
#include "engine.hpp"

namespace kern {

void Engine::midi_delay_set() {
    const uint32_t buffer = out_buffer_frames_;   // AUTO: what the device gave; none known, no delay
    midi_delay_frames_[kMidiStreamNotes] =
        midi_timing::delay_frames(rig_[kRigMidiDelay], rig_[kRigMidiOffset], buffer, rate_, false);
    midi_delay_frames_[kMidiStreamClock] =
        midi_timing::delay_frames(rig_[kRigMidiDelay], rig_[kRigMidiOffset], buffer, rate_, true);
}

void Engine::midi_emit(const MidiMsg& m, int stream) {
    if (midi_exiting_ && (m.b[0] & 0xF0) == 0x90 && m.b[2] != 0) return;   // no new notes while the exit ends them
    uint32_t& head = midi_hold_head_[stream];
    uint32_t& tail = midi_hold_tail_[stream];
    const uint32_t d = midi_bypass_ ? 0u : midi_delay_frames_[stream];
    if (d == 0 && head == tail) {   // nothing waits and nothing needs to: straight out
        midi_push(m);
        return;
    }
    if (midi_bypass_) {   // after what waits, in order, without waiting itself
        midi_release(~uint64_t(0));
        midi_push(m);
        return;
    }
    if (head - tail >= kMidiHold) {   // full: the oldest goes now
        midi_push(midi_hold_[stream][tail % kMidiHold].m);
        ++tail;
    }
    midi_hold_[stream][head % kMidiHold] = MidiHeld{m, frame_ + d};
    ++head;
}

void Engine::midi_release(uint64_t until) {
    for (int s = 0; s < 2; ++s) {
        uint32_t& head = midi_hold_head_[s];
        uint32_t& tail = midi_hold_tail_[s];
        while (tail != head && midi_hold_[s][tail % kMidiHold].due < until) {
            midi_push(midi_hold_[s][tail % kMidiHold].m);
            ++tail;
        }
    }
}

void Engine::midi_exit_now() {
    midi_bypass_ = true;
    midi_release(~uint64_t(0));
    midi_kill_all();   // a Note Off for each note held
    midi_bypass_ = false;
    midi_exiting_ = true;
    midi_exit_.store(2, std::memory_order_release);
}

bool Engine::midi_exit_request(int ms) {
    midi_exit_.store(1, std::memory_order_release);
    for (int i = 0; i < ms; ++i) {
        if (midi_exit_.load(std::memory_order_acquire) == 2) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return midi_exit_.load(std::memory_order_acquire) == 2;
}

}  // namespace kern
