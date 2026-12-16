// The INPUT LOOPER in the engine (BACKLOG SM19, docs/concept/31-input-looper.md): its commands, the
// transport context it is given, the loop into the mix, the view. The DSP is input_looper.hpp.
#include <cmath>
#include <cstring>

#include "engine.hpp"
#include "input_looper.hpp"
#include "resample.hpp"

namespace kern {

namespace {

const char* start_when(int start, bool playing) {
    return start == kResampleNow ? "now" : start == kResampleLevelStart ? "at the level" : (playing ? "at the bar" : "with PLAY");
}

}  // namespace

void Engine::il_command(const Command& c) {
    if (c.type == Cmd::InLooperSet) {
        int v = c.b == 1 ? int(c.param == kInLoopLength ? il_len_ : c.param == kInLoopMonitor ? il_monitor_ : il_level_) + c.a
                         : c.a;
        switch (c.param) {
            case kInLoopLength:
                v = v < 0 ? 0 : (v >= kResampleLengths ? kResampleLengths - 1 : v);
                if (v == il_len_) return;
                il_len_ = uint8_t(v);
                toast("Looper length: %s", resample_length_name(v));
                return;
            case kInLoopMonitor:
                v = v < 0 ? 0 : (v >= kInLoopMonitors ? kInLoopMonitors - 1 : v);
                if (v == il_monitor_ && (!il_ || !il_->monitor_paused() || c.b == 1)) return;
                il_monitor_ = uint8_t(v);
                if (il_) il_->set_monitor(InputLooper::Monitor(il_monitor_));
                toast("Looper monitor: %s", inloop_monitor_name(v));
                return;
            case kInLoopLevel:
                v = v < 0 ? 0 : (v > 127 ? 127 : v);
                il_level_ = uint8_t(v);   // the level is on the knob: no toast
                return;
            default: return;
        }
    }
    if (il_ == nullptr) {
        toast("LOOPER: no memory for a loop");
        return;
    }
    InputLooper& L = *il_;
    using S = InputLooper::State;
    switch (c.a) {
        case kInLoopPress: {
            const S before = L.state();
            if (before == S::Idle && !input_present_) {
                toast("LOOPER: no audio input");
                return;
            }
            if (before == S::Idle && rs_phase_ != 0 && rs_src_ == kTakeLooper) {
                toast("LOOPER: an export is still running");
                return;
            }
            const char* why = "";
            if (!L.press(&why)) {
                toast("LOOPER: %s", why);
                return;
            }
            switch (before) {
                case S::Idle: toast("LOOPER: armed %s", start_when(rs_start_, playing_)); break;
                case S::Armed: toast("LOOPER: cancelled"); break;
                case S::Recording: toast(L.ends_at_bar() ? "LOOPER: ends at the bar (again: now)" : "LOOPER: playing"); break;
                case S::Playing: toast("LOOPER: layer %d", L.layers()); break;
                case S::Overdub: toast("LOOPER: layer %d kept", L.layers()); break;
            }
            return;
        }
        case kInLoopUndo:
            if (L.undo()) toast("LOOPER: undo, %d layer%s", L.layers(), L.layers() == 1 ? "" : "s");
            else toast("LOOPER: nothing to undo");
            return;
        case kInLoopRedo:
            if (L.redo()) toast("LOOPER: redo, %d layer%s", L.layers(), L.layers() == 1 ? "" : "s");
            else toast("LOOPER: nothing to redo");
            return;
        case kInLoopClear:
            L.clear();
            toast("LOOPER: cleared");
            return;
        case kInLoopMute:
            L.set_muted(!L.muted());
            toast(L.muted() ? "LOOPER: muted" : "LOOPER: heard");
            return;
        case kInLoopExport: {
            if (rs_phase_ == 1 && rs_src_ == kTakeLooper) {   // armed: any press lets it go
                rs_phase_ = 0;
                toast("LOOPER: export cancelled");
                return;
            }
            if (!L.has_loop()) {
                toast("LOOPER: no loop to export");
                return;
            }
            if (rs_phase_ != 0 || take_->state.load(std::memory_order_acquire) != JamRing::Idle) {
                toast("RESAMPLE is busy");
                return;
            }
            const Project& p = *live_;
            const int t = c.track < p.track_count ? c.track : (p.selected < p.track_count ? p.selected : 0);
            rs_arm_target(t);
            rs_src_ = kTakeLooper;
            rs_take_start_ = kStartLoop;
            rs_take_len_ = 0;
            rs_phase_ = 1;
            if (rs_destination_ == kTakeAssign) toast("LOOPER: one cycle into T%d at the loop's start", t + 1);
            else toast("LOOPER: one cycle to file only");
            return;
        }
        default: return;
    }
}

// After the mixer, before the master's own processing: the loop and the monitor go into the mix. An
// idle looper adds nothing (the golden renders stay bit-exact).
void Engine::il_block(float* out, int frames, double st0) {
    if (il_ == nullptr) return;
    il_->set_start(rs_start_ == kResampleNow ? InputLooper::Start::Now
                   : rs_start_ == kResampleLevelStart ? InputLooper::Start::Level : InputLooper::Start::Bar);
    il_->set_bars(kResampleBars[il_len_ < kResampleLengths ? il_len_ : 0]);
    il_->set_level(float(il_level_) / 127.0f);

    InputLooper::Ctx c;
    c.playing = playing_ && st0 >= 0.0;
    c.bar_frame = rs_bar_line(st0, frames);
    if (c.bar_frame >= 0) c.bar = int32_t(std::ceil(st0 / bar_ticks()));
    c.bar_frames = float(bar_ticks()) * tick_frames();
    c.bpm = tempo();
    const InputLooper::State before = il_->state();
    il_->process(in_, frames, c, il_raw_, il_heard_);
    if (il_->dropped_short()) toast("LOOPER: too short, dropped");
    if (before == InputLooper::State::Recording && il_->state() == InputLooper::State::Playing) {
        if (il_->grid()) toast("LOOPER: playing, %d bar%s", il_->bars(), il_->bars() == 1 ? "" : "s");
        else toast("LOOPER: playing");
    }
    if (before != InputLooper::State::Idle || il_->state() != InputLooper::State::Idle || il_->layers() > 0 ||
        il_monitor_ == 2) {
        for (int i = 0; i < 2 * frames; i++) out[i] += il_heard_[i];
    }
}

void Engine::build_view_il(EngineView& v) {
    v.il_length = il_len_;
    v.il_monitor = il_monitor_;
    v.il_level = il_level_;
    if (il_ == nullptr) {
        v.il_state = 0;
        v.il_layers = v.il_max_layers = v.il_bars = 0;
        v.il_flags = kInLoopFlagNoMem;
        v.il_pos = 0.0f;
        v.il_seconds = 0.0f;
        v.il_frames = 0;
        return;
    }
    const InputLooper& L = *il_;
    v.il_state = uint8_t(L.state());
    v.il_layers = uint8_t(L.layers());
    v.il_max_layers = L.has_loop() ? uint8_t(L.max_layers()) : 0;
    v.il_bars = L.grid() && L.has_loop() ? uint8_t(L.bars()) : 0;
    uint8_t f = 0;
    if (L.grid() && L.has_loop()) f |= kInLoopFlagGrid;
    if (L.muted()) f |= kInLoopFlagMuted;
    if (L.waiting()) f |= kInLoopFlagWaiting;
    if (L.can_redo()) f |= kInLoopFlagRedo;
    if (rs_src_ == kTakeLooper && (rs_phase_ == 1 || rs_phase_ == 2)) f |= kInLoopFlagExport;
    if (!input_present_) f |= kInLoopFlagNoInput;
    v.il_flags = f;
    const uint32_t frames = L.state() == InputLooper::State::Recording ? L.recorded() : (L.has_loop() ? L.length() : 0u);
    v.il_frames = frames;
    v.il_seconds = float(double(frames) / double(rate_ > 0.0f ? rate_ : 44100.0f));
    v.il_pos = L.has_loop() && L.length() > 0 ? float(double(L.position()) / double(L.length())) : 0.0f;
}

}  // namespace kern
