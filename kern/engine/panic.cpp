// The panic: STOP twice (STOP while stopped) and SHIFT + STOP, Cmd::Stop a = 1 (LV33).
//
// The Force's STOP twice stops all sound [V:S14 p.9-10]. Before this, STOP twice in KERN
// stopped the transport, cut every voice over Engine::kCutFrames, stopped the arps, the note repeats and the
// click, and put the playhead at the top (engine.cpp, Cmd::Stop). The panic adds what keeps
// sounding after its input stops, and nothing else: no sound, pattern, mute, solo, tempo, scene,
// kill, ENERGY, TRANSPOSE, macro or saved value moves (LV30's RESET PERFORM is the reset of the
// overlays).
//
//   send returns     classic and LONG delay, the delay freeze, chorus, classic and HALL reverb:
//                    faded out over mach::Mixer::kPanicFadeFrames (256 frames, 5.8 ms) against the
//                    dry mix, then muted while their lines are zeroed, at most kPanicClearFloats
//                    (256 KiB) a block and only the lines that ran since their last clear; then
//                    they open on empty lines. KERN's sends: 1.1 MiB, 5 blocks; all five modes,
//                    5.7 MiB, 23 blocks (buses.hpp, Mixer::panic). A PLAY meanwhile plays dry until
//                    they open: 13 ms after the press for KERN's sends, 39 ms for all five.
//   master, chains   the master's output fades with the returns and back in (a dip of 11.6 ms,
//                    while every voice is cut anyway); at its silence the master's and the drum
//                    bus's filters, the glue compressor's gain and every insert chain's drive and
//                    filter state are reset. Without it a runaway tail's sub left the master's
//                    subsonic high-pass and DC blocker ringing, 180 ms to fall under -90 dBFS. KERN has no
//                    SLAP line and never calls Mixer::add_tail, so a chain holds no echo.
//   perf FX          an effect that feeds or lengthens the sends, adds noise or holds the tape
//                    stop (core/perffx.hpp perf_fx_panic_off) stops at once; the XY pad's throw and
//                    filter let go (as a lift); the beat repeat lets go over its own fade.
//   input looper     STOP twice: a pass armed or recording is dropped, a layer being recorded ends, the loop is
//                    muted (it runs on in time; MUTE or the LEVEL knob brings it back). SHIFT + STOP ALL
//                    leaves it playing, like the master looper (SM19).
//   INPUT 1/2        the stopping panic mutes the live monitor and keeps the strip settings.
//   looper           a take armed and not begun is dropped; a loop is kept, its mix at 0 (live):
//                    the next PLAY plays the patterns, VALUE on slot 16 brings the loop back
//                    (PerfMix::panic). The stopped transport already silences it.
//   MIDI out         Engine::midi_panic (engine.cpp, the MIDI machine, SM8), called in Cmd::Stop
//                    before this: CC 123 (All Notes Off) and CC 120 (All Sound Off) on all 16
//                    channels, DIN and USB, and every MIDI track's notes ended. Not repeated here.
//   toast            "PANIC: notes off, tails cleared".
//
// Not cleared: the beat repeat's and the tape stop's rings and the freeze's are written before
// they are read; the master effects (pump, crush, noise, gate) hold no buffer, and the noise riser
// lets go through the perf FX above (its depth falls by its own ~10 ms smoothing).
#include "../machines/buses.hpp"
#include "../machines/repeat.hpp"
#include "pressure.hpp"
#include "engine.hpp"
#include "input_looper.hpp"
#include "perfmix.hpp"

namespace kern {

// SHIFT + STOP ALL (Cmd::Panic; the owner chose it 2026-12-12): the same panic with the transport
// running. Held and sounding notes are cut as STOP twice cuts them, arps and note repeats stop,
// MIDI out ends its notes, and the tails go as above; the sequencer plays its next steps as if
// nothing happened, so the song goes on from the next trig. The looper is left playing (it is
// part of the music, not a runaway); the master's dip of 11.6 ms is heard as a short gap.
void Engine::panic_play() {
    arp_panic();
    roll_panic();
    midi_panic();
    pressure_->reset();
    all_notes(true);
    panic(true);
}

void Engine::panic(bool playing_on) {
    mixer_->panic();
    perf_->panic(!playing_on);
    if (!playing_on) {
        if (il_ != nullptr) il_->panic();   // the input looper (SM19)
        input_monitor_enabled_ = false;
        input_monitor_dirty_ = true;
    }
    xy_on_ = false;
    repeat_->hold(false);
    repeat_div_ = 0;
    repeat_pending_ = 0;
    repeat_pitch_ = false;
    toast(playing_on ? "PANIC: notes off, tails cleared, playing on" : "PANIC: notes off, tails cleared");
}

bool Engine::panicking() const { return mixer_->panicking(); }
uint32_t Engine::panic_peak_bytes() const { return mixer_->panic_peak_bytes(); }
uint32_t Engine::panic_bytes() const { return mixer_->panic_bytes(); }

}  // namespace kern
