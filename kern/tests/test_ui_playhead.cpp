// The interpolated playhead: publishes at ~60 Hz with jitter, the display samples at 144 Hz; the
// position never goes backwards while playing, stays within a fraction of a sixteenth of the truth,
// and snaps on stop and restart.
#include <cstdint>
#include "tests/ui_check.hpp"
#include "ui/data/model.hpp"

using namespace kern;
using namespace kern::ui;

int main() {
    const float bpm = 124.f;
    const double rate16 = bpm / 15.0;
    Playhead ph;
    double next_pub = 0, prev = -1, worst = 0;
    bool mono = true;
    uint32_t rng = 1;
    for (int i = 0; i < 144 * 20; ++i) {
        const double now = double(i) / 144.0;
        if (now >= next_pub) {
            // Publish what the engine knew at its last block (up to 1.5 ms stale).
            const double eng_t = now - 0.0015;
            const uint64_t pos16 = uint64_t(eng_t * rate16);
            ph.publish(now, uint64_t(eng_t * 44100), pos16, bpm, true);
            rng = rng * 1664525u + 1013904223u;
            next_pub = now + 1.0 / 60 + (double(rng >> 8) / double(1u << 24) - 0.5) * 0.008;
        }
        ph.advance(now);
        const double p = ph.pos();
        if (i > 20) {
            mono &= p >= prev - 1e-9;
            worst = std::max(worst, std::fabs(p - now * rate16));
        }
        prev = p;
    }
    UCHECK(mono);
    UCHECK(worst < 0.6);
    std::printf("playhead worst error %.3f sixteenths\n", worst);

    // A late publish (100 ms gap) holds the position at the sixteenth's edge, never past it.
    Playhead h;
    h.publish(0, 0, 10, bpm, true);
    h.advance(0);
    h.advance(0.3);
    UCHECK(h.pos() < 11.0 && h.pos() >= 10.0);

    // Stop snaps to the published position; a restart from the top snaps back.
    h.publish(0.31, 0, 12, bpm, false);
    UNEAR(h.pos(), 12, 1e-9);
    h.advance(0.5);
    UNEAR(h.pos(), 12, 1e-9);
    h.publish(0.6, 0, 0, bpm, true);
    UNEAR(h.pos(), 0, 1e-9);

    // Interpolated frame counter for flash ages, capped at 100 ms past the publish.
    Playhead f;
    f.publish(1.0, 44100, 0, bpm, true);
    UNEAR(f.frame(1.01), 44100 + 441, 1);
    UNEAR(f.frame(5.0), 44100 + 4410, 1);

    // SQ13: the view's bar.beat.sixteenth is read in its meter. A view without one is 4/4.
    EngineView ev{};
    ev.bar = 2;
    ev.beat = 3;
    ev.sixteenth = 1;
    UCHECK(position16(ev) == 2 * 16 + 3 * 4 + 1);
    ev.meter_num = 7;
    ev.meter_den = 1;   // 7/8: a bar is 14 sixteenths, a beat 2
    UCHECK(position16(ev) == 2 * 14 + 3 * 2 + 1);
    ev.meter_num = 5;
    ev.meter_den = 2;   // 5/16: the sixteenth is always 0
    ev.sixteenth = 0;
    UCHECK(position16(ev) == 2 * 5 + 3);
    const BarBeat bb = bar_beat_at(2 * 14 + 3 * 2 + 1, 14, 2);
    UCHECK(bb.bar == 3 && bb.beat == 4);
    UCHECK(beat_dots(7) == 7 && beat_dots(12) == 8 && beat_dot_lit(12, 12) == 7 && beat_dot_lit(3, 7) == 2);
    UCHECK(bars_left(30.0, 14) == 3 && bars_left(30.0) == 2 && beats_left(5.0, 2) == 3);
    return uitest_result("test_ui_playhead");
}
