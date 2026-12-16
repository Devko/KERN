// INPUT 1/2 is a live mixer channel. Its controls are session state and start with monitoring off.
#include <algorithm>
#include <cmath>

#include "engine.hpp"
#include "input_looper.hpp"
#include "../machines/buses.hpp"

namespace kern {

void Engine::input_monitor_command(const Command& c) {
    if (!std::isfinite(c.f)) return;
    const float value = std::clamp(c.f, 0.0f, 1.0f);
    switch (c.param) {
    case kInputMonitorEnabled:
        if (value >= 0.5f && !input_present_) {
            toast("Input is unavailable");
            return;
        }
        input_monitor_enabled_ = value >= 0.5f;
        break;
    case kInputMonitorLevel: input_monitor_level_ = value; break;
    case kInputMonitorPan: input_monitor_pan_ = value; break;
    case kInputMonitorSendA: case kInputMonitorSendB: case kInputMonitorSendC: case kInputMonitorSendD:
        input_monitor_send_[c.param - kInputMonitorSendA] = value;
        break;
    default: return;
    }
    input_monitor_dirty_ = true;
}

void Engine::input_monitor_block(int frames) {
    auto& chain = mixer_->input_chain();
    if (input_monitor_dirty_) {
        mach::TrackParams params{};
        const auto to_byte = [](float x) { return uint8_t(x * 127.0f + 0.5f); };
        const int fx = mach::page_first(mach::Page::fx);
        params.set(fx + 1, to_byte(input_monitor_pan_));
        params.set(fx + 2, to_byte(input_monitor_send_[0]));
        params.set(fx + 3, to_byte(input_monitor_send_[1]));
        mach::ChainMix mix;
        mix.level = input_monitor_enabled_ ? 2.0f * input_monitor_level_ * input_monitor_level_ : 0.0f;
        mix.chorus = input_monitor_send_[2];
        mix.send_d = input_monitor_send_[3];
        chain.prepare(params, mix);
        input_monitor_dirty_ = false;
    }
    if (chain.silent()) return;
    if (in_) mixer_->add_input(in_, frames);
    else if (!input_monitor_enabled_) chain.idle();
}

void Engine::input_monitor_view(EngineView& v) const {
    v.input_monitor_enabled = input_monitor_enabled_;
    v.input_monitor_status = 0;
    if (il_) {
        if (input_present_ && il_->monitoring()) v.input_monitor_status |= kInputMonitorLooperLive;
        if (il_monitor_ && il_->monitor_paused()) v.input_monitor_status |= kInputMonitorLooperPaused;
    }
    v.input_monitor_level = input_monitor_level_;
    v.input_monitor_pan = input_monitor_pan_;
    std::copy_n(input_monitor_send_, 4, v.input_monitor_send);
}

} // namespace kern
