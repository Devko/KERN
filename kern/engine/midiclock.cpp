// MIDI clock on the rear MIDI port (the STRATA port, ST7, 2026-12-12). STRATA left the clock to
// its host; KERN has none, so this is new.
//
// The mode (SHIFT + TAP TEMPO, Q6 MIDI CLOCK; kept in session.cfg, the rig's setting):
//   INT          KERN's own tempo; nothing sent.
//   SEND         KERN sends 24 clocks a quarter note on the rear MIDI Out, all the time (a slave
//                shows the tempo while stopped), START on PLAY from the top (also SHIFT + PLAY and
//                a count-in's end), SONG POSITION + CONTINUE on PLAY where it stopped, STOP on STOP.
//   FOLLOW       the tempo and the transport are the other device's: its clock sets the tempo (a
//                beat's average), START plays from the top on its next clock, CONTINUE plays on
//                where KERN stopped, STOP stops. A small tempo trim keeps the phase on the
//                incoming clocks. While a clock arrives, the panel's PLAY, STOP and tempo are
//                refused with a toast; when it stops arriving they work again.
//   FOLLOW+SEND  both: KERN passes its followed clock on.
//
// The audio thread puts the messages in Engine::midi_out at the block they fall in; the surface
// thread writes them within a millisecond. So a clock leaves up to a block and a poll (~2.5 ms)
// off its exact place, and ahead of the audio by the output buffer [A74]. Incoming realtime bytes
// are stamped by the surface thread as they are read (surface/midi_clock_in.hpp) and arrive here
// as Cmd::MidiClockIn. SONG POSITION in (SM5): while stopped, the last one received is where the next
// CONTINUE starts, inside the pattern that plays (position mod its length; the chain's slots are not
// walked); START clears it. Without one, CONTINUE plays on from where KERN stopped.
//
// MIDI DELAY and CLOCK OFFSET (midi_delay.cpp) hold the messages sent here back so they land with
// the audio; the clock in is not shifted.
#include <cmath>

#include "engine.hpp"
#include "track_rt.hpp"

namespace kern {

namespace {
constexpr uint8_t kF8 = 0xF8, kFA = 0xFA, kFB = 0xFB, kFC = 0xFC, kF2 = 0xF2;
constexpr uint32_t kGapUs = 200000;   // a clock this late (12.5 BPM) starts the average again
}  // namespace

void Engine::set_clock_mode(int mode) {
    clk_mode_ = uint8_t(mode >= 0 && mode < kClockModes ? mode : kClockInternal);
    clk_mode_pub_.store(clk_mode_, std::memory_order_relaxed);
}

// CLICK OUT lives beside the clock mode: both are the rig's, kept in session.cfg by Storage.
void Engine::set_click_out(int mode) {
    click_out_ = uint8_t(mode >= 0 && mode < kClickOuts ? mode : kClickOutMain);
    click_out_pub_.store(click_out_, std::memory_order_relaxed);
}

// TEMPO GLIDE likewise (LV29).
void Engine::set_tempo_glide(int mode) {
    glide_ = uint8_t(mode >= 0 && mode < kTempoGlides ? mode : kTempoGlideOff);
    glide_pub_.store(glide_, std::memory_order_relaxed);
}

void Engine::clock_send(uint8_t a, int n, uint8_t b, uint8_t c) {
    MidiMsg m{{a, b, c}, uint8_t(n)};
    midi_emit(m, kMidiStreamClock);   // waits MIDI DELAY + CLOCK OFFSET; a full ring: nothing to do here
}

bool Engine::clock_arriving() const {
    return clk_last_in_ != 0 && (frame_ + 1) - clk_last_in_ < uint64_t(rate_ * 0.5f);
}

bool Engine::clock_refuses(const Command& c) {
    if ((clk_mode_ & kClockFollow) == 0 || !clock_arriving()) return false;
    switch (c.type) {
        case Cmd::Tap:
            if (c.a == 1) return false;   // forgetting a tap series changes nothing
            [[fallthrough]];
        case Cmd::Play: case Cmd::PlayFromTop: case Cmd::Stop: case Cmd::SetTempo: case Cmd::NudgeTempo:
        case Cmd::RestoreTempo:
            toast("Following MIDI clock: tempo and transport come from MIDI IN");
            return true;
        default: return false;
    }
}

void Engine::clock_command(const Command& c) {
    if (c.type == Cmd::MidiClockMode) {
        set_clock_mode(c.a);
        if ((clk_mode_ & kClockFollow) == 0) {
            clk_trim_ = 1.0f;
            clk_pending_ = 0;
        }
        toast("MIDI clock: %s", clock_mode_name(clk_mode_));
        return;
    }
    // Cmd::MidiClockIn
    const uint8_t s = uint8_t(c.a);
    const uint32_t us = uint32_t(c.b);
    if (s == kF8) {
        // The tempo: a beat's average (24 clocks), so the surface thread's 1 ms stamps move it
        // by about 0.2 %, not 5 %.
        if (clk_nstamp_ > 0 && us - clk_stamp_[(clk_at_ + 24) % 25] > kGapUs) clk_nstamp_ = 0;
        clk_stamp_[clk_at_] = us;
        const uint32_t oldest = clk_stamp_[(clk_at_ + 25 - (clk_nstamp_ < 25 ? clk_nstamp_ : 24)) % 25];
        clk_at_ = uint8_t((clk_at_ + 1) % 25);
        if (clk_nstamp_ < 25) clk_nstamp_++;
        clk_last_in_ = frame_ + 1;
        if ((clk_mode_ & kClockFollow) == 0) return;
        const int intervals = clk_nstamp_ - 1;
        if (intervals >= 2) {
            const uint32_t span = us - oldest;
            if (span > 0) {
                float bpm = float(60.0e6 * double(intervals) / (24.0 * double(span)));
                bpm = bpm < 30.0f ? 30.0f : (bpm > 300.0f ? 300.0f : bpm);
                live_->bpm = std::round(bpm * 100.0f) / 100.0f;   // the followed tempo, not an edit
            }
        }
        if (clk_pending_ == kFA) {   // START: the top, on this clock
            clk_pending_ = 0;
            Command t{};
            t.type = Cmd::PlayFromTop;
            handle(t);
            clk_ext_ = 0.0;
            clk_trim_ = 1.0f;
            return;
        }
        if (clk_pending_ == kFB) {   // CONTINUE: on from here, or from the SONG POSITION before it
            clk_pending_ = 0;
            Command t{};
            t.type = Cmd::Play;
            handle(t);
            if (clk_spp_ >= 0) clock_seek(clk_spp_);
            clk_spp_ = -1;
            clk_ext_ = song_ticks_;
            clk_trim_ = 1.0f;
            return;
        }
        if (!playing_) return;
        clk_ext_ += 4.0;
        const double err = clk_ext_ - song_ticks_;   // ticks KERN is behind the other device
        if (err > 48.0 || err < -48.0) {             // lost (a dropout): take its place as it is
            clk_ext_ = song_ticks_;
            clk_trim_ = 1.0f;
            return;
        }
        const double t = err * 0.01;
        clk_trim_ = 1.0f + float(t > 0.04 ? 0.04 : (t < -0.04 ? -0.04 : t));
        return;
    }
    if ((clk_mode_ & kClockFollow) == 0) return;
    if (s == kF2) {
        if (!playing_) clk_spp_ = int32_t(c.param) & 0x3FFF;   // a relocation while it runs is not followed
    } else if (s == kFA) {
        clk_pending_ = kFA;
        clk_spp_ = -1;
    } else if (s == kFB) {
        if (!playing_) clk_pending_ = kFB;
    } else if (s == kFC) {
        clk_pending_ = 0;
        clk_trim_ = 1.0f;
        if (playing_) {
            Command t{};
            t.type = Cmd::Stop;
            handle(t);
        }
    }
}

// SONG POSITION followed: the song's tick (continuous: what SONG POSITION out sends from), and the
// pattern's step to play next. Like PlayFromTop's reset, but at a step.
void Engine::clock_seek(int32_t sixteenths) {
    const int L = master_length();
    const int step = L > 0 ? int(sixteenths % L) : 0;
    clear_pending();
    for (int i = 0; i < kMaxTracks; i++) tr_[i].skip_step = -1;
    tick_ = double(step) * 24.0;
    next_step_ = step;
    cycle_step_ = step;
    song_step_ = step;
    cycle_start_ = 0;
    song_ticks_ = double(sixteenths) * 24.0;
    arp_resync(song_ticks_);
}

void Engine::clock_block(double st0, int frames) {
    const bool send = (clk_mode_ & kClockSend) != 0;
    if (send) {
        if (playing_ && clk_top_) {
            clock_send(kFA);
        } else if (playing_ && !clk_was_playing_) {
            const double at = st0 > 0.0 ? st0 : 0.0;
            const uint32_t spp = uint32_t(at / 24.0) & 0x3FFFu;   // in sixteenths
            clock_send(kF2, 3, uint8_t(spp & 0x7Fu), uint8_t(spp >> 7));
            clock_send(kFB);
        } else if (!playing_ && clk_was_playing_) {
            clock_send(kFC);
        }
    }
    if (!playing_ && clk_was_playing_) clk_free_ = song_ticks_;   // the clock runs on from there
    double a0, a1;
    if (playing_) {
        a0 = st0;
        a1 = song_ticks_;
    } else {
        a0 = clk_free_;
        a1 = clk_free_ + double(frames) / double(tick_frames());
        clk_free_ = a1;
    }
    if (send)
        for (double k = std::ceil(a0 * 0.25) * 4.0; k < a1; k += 4.0)
            if (!playing_ || k >= 0.0) clock_send(kF8);   // a count-in's tail: from the downbeat
    clk_was_playing_ = playing_;
    clk_top_ = false;
    if (clk_trim_ != 1.0f && !clock_arriving()) clk_trim_ = 1.0f;   // the clock went: KERN's tempo
}

}  // namespace kern
