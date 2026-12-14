// BARS (WM14): see bars.hpp.
#include "bars.hpp"

namespace kern {

namespace {

constexpr int kMicroMax = 23;   // Step::micro's reach in ticks (core/project.hpp)

// Fast to slow: the order BARS tries speeds in.
constexpr uint8_t kFastToSlow[kSpeeds] = {kSpeedX2, kSpeedX1, kSpeedHalf, kSpeedQuarter};

// Steps `bars` take at `speed`, or 0 when they are not a whole number or more than a track holds.
int bars_steps(int bars, int speed, int bar16) {
    const int n = bars * bar16 * speed_per16(speed);
    if (n % speed_div(speed) != 0) return 0;
    const int steps = n / speed_div(speed);
    return steps <= kTrackSteps ? steps : 0;
}

}  // namespace

int bars_speed(int bars, int speed, int bar16) {
    if (bars < 1 || bars > kBarsMax) return -1;
    // 2X stays 2X when it fits; anything else starts from 1X (a slowed track speeds up again).
    for (int i = speed == kSpeedX2 ? 0 : 1; i < kSpeeds; i++)
        if (bars_steps(bars, kFastToSlow[i], bar16)) return kFastToSlow[i];
    return -1;
}

BarsResult track_set_bars(const TrackPattern& in, int bars, TrackPattern& out, int bar16) {
    BarsResult r;
    const int old_speed = in.speed < kSpeeds ? in.speed : kSpeedX1;
    const int old_len = in.length < 1 ? 1 : (in.length > kTrackSteps ? kTrackSteps : in.length);
    const int speed = bars_speed(bars, old_speed, bar16);
    out = in;
    if (speed < 0) return r;
    const int len = bars_steps(bars, speed, bar16);
    if (speed == old_speed && len == old_len) return r;
    r.changed = true;
    out.speed = uint8_t(speed);
    out.length = uint8_t(len);

    // The old cycle as (tick, step) pairs: where each step with content sits in 96 PPQN ticks.
    const int old_ticks = speed_ticks(old_speed), new_ticks = speed_ticks(speed);
    const int cycle_ticks = old_len * old_ticks;
    int filled_to = old_len;   // the new steps [0, filled_to) hold the old cycle once
    if (speed != old_speed) {
        for (Step& s : out.steps) s = Step{};
        // How many new steps one old cycle spans (a cycle that does not end on the new grid is
        // copied from the step it ends in). Shorter, what is past the new end is kept hidden up to
        // the 64 steps a track holds, so BARS back up brings it back.
        const int span = (cycle_ticks + new_ticks - 1) / new_ticks;
        filled_to = span < len ? span : len;
        // Two passes: the trigs that land on the new grid exactly first, so a step there keeps
        // its own trig and an off-grid neighbour is the one that merges.
        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < old_len; i++) {
                const Step& s = in.steps[i];
                if (s.empty()) continue;
                const int tick = i * old_ticks + s.micro;
                int j = tick >= 0 ? tick / new_ticks : -((-tick + new_ticks - 1) / new_ticks);
                if (tick - j * new_ticks > kMicroMax) j += 1;   // nearer the next step than MICRO reaches
                j = j < 0 ? 0 : (j >= span ? span - 1 : j);
                const int micro = tick - j * new_ticks;
                if ((micro == 0) != (pass == 0)) continue;
                if (j >= kTrackSteps) continue;   // past what a track holds at the new speed
                if (!out.steps[j].empty()) {
                    if (s.trig()) r.merged++;
                    continue;
                }
                out.steps[j] = s;
                out.steps[j].micro = int8_t(micro < -kMicroMax ? -kMicroMax : (micro > kMicroMax ? kMicroMax : micro));
            }
        }
    } else if (len < old_len) {
        return r;   // shorter at the same speed: the steps past the end stay, hidden
    } else {
        for (int j = old_len; j < len; j++)
            if (!in.steps[j].empty()) return r;   // hidden steps come back as they were
    }

    // Copy the cycle into the new bars, in time: copy k starts k cycles later.
    if (filled_to <= 0) return r;
    for (int k = 1;; k++) {
        const long start_tick = long(k) * cycle_ticks;
        if (start_tick >= long(len) * new_ticks) break;
        if (start_tick % new_ticks != 0) continue;   // an odd cycle: only the copies on this grid
        const long d0 = start_tick / new_ticks;
        for (long j = 0; j < filled_to && d0 + j < len; j++) {
            const Step& s = out.steps[j];
            if (!s.empty() && out.steps[d0 + j].empty()) out.steps[d0 + j] = s;
        }
        r.copied++;
    }
    return r;
}

}  // namespace kern
