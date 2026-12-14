// Note repeat and the beat repeat's engage grid (the STRATA port, 2026-12-12; STRATA
// app/engine.cpp roll_fire / roll_tick / roll_free, docs/FEATURES.md "Note repeat on the pads").
//
// A held pad rolls its track's note at the roll rate (1/4 .. 1/16T, machines/repeat.hpp). The
// press sounds at once; the next hits sit on the rate's grid of the arp clock, which follows the
// song's ticks while the transport plays and runs on with the tempo while it is stopped, so a roll
// is in time either way. A grid line less than half a length after the press is skipped (a flam
// otherwise). Each hit is gated at half the period: a VA or a POLY plays a string of notes, not one
// note retriggering. A hit takes the live TRANSPOSE of when it sounds, follows the track's mute
// like an arp note, and is not recorded: the pattern is untouched. CAPTURE (WM11) keeps its hits
// with the other notes played, so COPY + REC can write a roll that was played before REC.
#include <cmath>

#include "../machines/repeat.hpp"
#include "engine.hpp"
#include "track_rt.hpp"

namespace kern {

namespace {
int gcd(int a, int b) { return b == 0 ? a : gcd(b, a % b); }
}  // namespace

// A beat repeat engages on a step whose tick is on the loop's grid and a step's: the lcm of the
// two. 1/8T (32 ticks) waits for the beat, 1/16T (16) for the eighth, 1/4T (64) for half a bar.
int Engine::repeat_grid(int div) const {
    const int len = div > 0 ? 384 / div : 24;
    return len / gcd(len, 24) * 24;
}

void Engine::roll_panic() {
    for (Roll& r : roll_) r.on = false;
}

void Engine::roll_command(const Command& c) {
    if (c.type == Cmd::RepeatRate) {
        const int n = int(mach::RepeatLength::count);
        if (c.param == 1) {
            mach::RepeatLength l = mach::RepeatLength(roll_rate_ < n ? roll_rate_ : 2);
            const int steps = c.a < 0 ? -c.a : c.a;
            for (int i = 0; i < steps; i++) l = mach::repeat_length_step(l, c.a > 0 ? 1 : -1);
            roll_rate_ = uint8_t(l);
        } else if (c.a >= 0 && c.a < n) {
            roll_rate_ = uint8_t(c.a);
        }
        toast("Note repeat %s", mach::repeat_length_name(mach::RepeatLength(roll_rate_)));
        return;
    }
    const Project& p = *live_;
    if (c.track >= p.track_count) return;
    Roll& r = roll_[c.track];
    const uint8_t vel = uint8_t(c.b < 1 ? 1 : (c.b > 127 ? 127 : c.b));
    if (c.param == 0) {   // let go: the last hit keeps its gate and ends by itself
        r.on = false;
        return;
    }
    if (c.param == 2) {   // pressure on a rolling pad: its velocity
        if (r.on) r.velocity = vel;
        return;
    }
    if (c.param != 1) return;
    r.on = true;
    r.note = uint8_t(c.a < 0 ? 0 : (c.a > 127 ? 127 : c.a));
    r.velocity = vel;
    const double len = double(mach::repeat_length_ticks(mach::RepeatLength(roll_rate_)));
    // The first hit now; the next on the grid, skipping a line closer than half a length.
    r.next = std::floor(arp_clock_ / len + 1e-9) * len;
    if (r.next < arp_clock_ - 1e-9) r.next += len;   // the grid line at or after the press
    Pend e{};
    e.at = frame_;
    e.gate = uint32_t(0.5 * len * double(tick_frames()));
    e.track = c.track;
    e.note = uint8_t(moved_note(c.track, r.note));
    e.velocity = r.velocity;
    e.kind = 3;
    push_pend(e);
    if (playing_ && !recording_) retro_note(c.track, r.note, r.velocity, tick_, 0.5 * len / 24.0, false);   // CAPTURE
    if (r.next - arp_clock_ < 0.5 * len) r.next += len;
}

void Engine::roll_run(int frames) {
    const Project& p = *live_;
    const double tf = double(tick_frames());
    const double c0 = arp_clock_, c1 = arp_clock_ + double(frames) / tf;
    const double len = double(mach::repeat_length_ticks(mach::RepeatLength(roll_rate_)));
    const uint32_t gate = uint32_t(0.5 * len * tf);
    for (int t = 0; t < p.track_count; t++) {
        Roll& r = roll_[t];
        if (!r.on) continue;
        if (r.next < c0 - len || r.next > c1 + len) r.next = std::ceil(c0 / len - 1e-9) * len;   // the clock jumped (a restart)
        for (int guard = 0; guard < 16 && r.next < c1; guard++) {
            Pend e{};
            const double at = r.next < c0 ? 0.0 : (r.next - c0) * tf;
            e.at = frame_ + uint64_t(at);
            e.gate = gate > 0 ? gate : 1;
            e.track = uint8_t(t);
            e.note = uint8_t(moved_note(t, r.note));
            e.velocity = r.velocity;
            e.kind = 3;
            push_pend(e);
            // CAPTURE (WM11): sequence() has run, so tick_ is the block's end.
            if (playing_ && !recording_) retro_note(t, r.note, r.velocity, tick_ - (double(frames) - at) / tf, 0.5 * len / 24.0, false);
            r.next += len;
        }
    }
}

}  // namespace kern
