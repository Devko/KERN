// The master's gain reduction as a meter and a warning (workflow review WM15). The mixer reports,
// once a block, what CLP and the soft limiter took off the block's peak in dB
// (mach::Mixer::gain_reduction_db); this turns it into what the panel and the screen show:
//
//   meter   instant up, kFallDbPerS down, never under 0; `view` is its highest since the last view.
//   warn    raised once the meter is above kWarnDb through kWarnBars bars of play (a bar under the
//           line starts the count again); cleared after two bars under kClearDb.
//
// Plain arithmetic, a few operations a block, on the audio thread.
#pragma once

namespace kern {

struct GrMeter {
    static constexpr float kFallDbPerS = 12.0f, kWarnDb = 6.0f, kClearDb = 3.0f;
    static constexpr double kWarnBars = 8.0;

    float meter = 0.0f, view = 0.0f;   // dB
    double over = 0.0, under = 0.0;    // frames above / under the warning line
    bool warn = false;

    void update(float gr_db, int frames, float rate, double bar_frames, bool playing) {
        const float fall = kFallDbPerS * float(frames) / rate;
        meter = gr_db > meter - fall ? gr_db : meter - fall;
        if (meter < 0.0f) meter = 0.0f;
        if (meter > view) view = meter;
        if (playing && meter > kWarnDb) {
            over += double(frames);
            under = 0.0;
            if (over >= kWarnBars * bar_frames) warn = true;
        } else {
            under += double(frames);
            if (under >= bar_frames) over = 0.0;
            if (meter < kClearDb && under >= 2.0 * bar_frames) warn = false;
        }
    }
    // The view takes the highest since the last one; the next starts from the meter as it is.
    float take_view() {
        const float v = view;
        view = meter;
        return v;
    }
};

}  // namespace kern
