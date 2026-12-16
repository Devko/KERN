// KERN: the surface thread's entry point, the seam between kern-engine's main and the surface
// agent's code. kern-engine creates one SurfaceRuntime and calls run() on its surface thread
// (FIFO 70, core 0; 02 §3).
//
// Owner: surface agent (implementation); signature fixed by the thread session.
#pragma once
#include <atomic>
#include "../ipc/shm.hpp"
#include "../core/midi_outbox.hpp"

namespace kern {

class SurfacePort;
class MidiOutPort;

struct SurfaceLinks {
    SurfacePort* port;                         // the panel (rawmidi or the virtual surface)
    SpscRing<Command, 1024>* to_audio;         // engine-internal ring, drained by the audio thread
    const Seqlock<EngineView>* engine_view;    // what the audio thread last published
    Seqlock<SurfaceView>* surface_view;        // written here
    Seqlock<SurfaceOut>* surface_out;          // written here (also mirrored for kern-ui)
    SpscRing<ControlEvent, 1024>* ui_controls; // on-screen presses from kern-ui
    // MIDI out (MIDI clock, engine/midiclock.cpp; the MIDI machine): the audio thread's messages,
    // written there; null: none. MidiMsg.dest says where each goes: the rear MIDI port (the panel's
    // DIN port, kMidiDestDin), USB MIDI (usb_midi, kMidiDestUsb) or both. The rear port's incoming
    // clock goes to to_audio.
    MidiOutbox* midi_out = nullptr;
    MidiOutPort* usb_midi = nullptr;   // USB MIDI devices; null: none. Scanned from the surface thread.
};

class SurfaceRuntime {
public:
    virtual ~SurfaceRuntime() = default;
    // Blocks until `quit` is set: reads input, runs the control map, sends commands, refreshes the
    // panel at most 60 times a second. On exit, clears pads and LEDs (02 §6).
    virtual void run(const SurfaceLinks& links, const std::atomic<bool>& quit) = 0;
};
SurfaceRuntime* make_surface_runtime();   // the STEP personality's runtime

}  // namespace kern
