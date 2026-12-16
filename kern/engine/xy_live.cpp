// XY gestures are live overlays. Learning never writes preview values to the project.
#include "engine.hpp"
#include "../core/xy_layout.hpp"
#include "../core/fx_addr.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace kern {
void Engine::xy_reset() {
    xy_on_ = false;
    xy_learning_ = 0;
    xy_pos_[0] = xy_pos_[1] = 0;
    resolve_dirty();
}

void Engine::xy_edit(const Command& c) {
    auto& p = *live_;
    if (c.param == 0) {
        if (c.a < 0 || c.a >= kXyLayouts || p.xy_layout_slot == c.a) return;
        xy_reset();
        p.xy_layout_slot = uint8_t(c.a);
        toast("%s", xy_layout_name(c.a, p.xy_layouts[c.a ? c.a - 1 : 0]));
    } else {
        if (!xy_custom_layout(p)) return;
        XyLayout& layout = p.xy_layouts[p.xy_layout_slot - 1];
        if (c.param == 1) {
            if (c.a < 0 || c.a > 3) return;
            if (xy_learning_ && c.a != 3 && xy_preview_.axes[0][0].address.on) {
                std::memcpy(layout.axes[xy_learning_ - 1], xy_preview_.axes[0], sizeof layout.axes[0]);
                edited_ = true;
                ++edit_seq_;
            }
            xy_reset();
            xy_preview_ = {};
            if (c.a == 1 || c.a == 2) {
                learn_end(true);
                xy_learning_ = uint8_t(c.a);
                toast("Learn %c: turn up to 8 controls", 'X' + c.a - 1);
            } else toast(c.a == 3 ? "XY learn cancelled" : "XY learn done");
            return;
        }
        if (xy_learning_) return;
        if (c.param == 2) layout.release = c.a ? kXyStay : kXyBack;
        else {
            if (c.b != p.xy_layout_slot || c.track >= kXyAxes || c.step >= kXyTargets) return;
            XyTarget& t = layout.axes[c.track][c.step];
            if (!t.address.on) return;
            switch (c.param) {
            case 3: t.curve ^= 1; break;
            case 4:
                t.mode ^= 1;
                if (t.mode == kXySet) t.address.high = std::max(0.f, t.address.high);
                break;
            case 5:
                if (!std::isfinite(c.f)) return;
                t.address.high = std::clamp(c.f, t.mode == kXyAdd ? -1.f : 0.f, 1.f);
                break;
            case 6: t = {}; break;
            default: return;
            }
        }
    }
    edited_ = true;
    ++edit_seq_;
}

bool Engine::xy_learn_turn(const Command& c) {
    Project& p = *live_;
    int tr = c.track, param = c.param;
    float base = 0.f, change = c.f;
    bool absolute = true;
    switch (c.type) {
    case Cmd::NudgeLevel: case Cmd::SetLevel:
    case Cmd::NudgePan: case Cmd::SetPan:
    case Cmd::NudgeSend: case Cmd::SetSend:
        if (tr >= p.track_count) return true;
        if (c.type == Cmd::NudgeLevel || c.type == Cmd::SetLevel) param = kPVolume;
        else if (c.type == Cmd::NudgePan || c.type == Cmd::SetPan) param = kPPan;
        else {
            if (c.a < 0 || c.a > 2) return true;
            param = c.a == 0 ? kPDelay : c.a == 1 ? kPReverb : kPChorus;
        }
        base = *edit_slot(tr, param);
        absolute = c.type == Cmd::SetLevel || c.type == Cmd::SetPan || c.type == Cmd::SetSend;
        break;
    case Cmd::NudgeParam: case Cmd::SetParam:
        if (tr >= p.track_count || param < 0 || param >= kTrackParams || !param_sceneable(param)) return true;
        base = *edit_slot(tr, param);
        absolute = c.type == Cmd::SetParam;
        break;
    case Cmd::MasterNudge:
        tr = kMacroMaster;
        if (!xy_target_address(tr, param, p.track_count)) return true;
        base = p.master[param];
        absolute = c.b == 1;
        break;
    case Cmd::Master2Nudge: case Cmd::Master2Set:
        tr = kMacroMaster2;
        if (!xy_target_address(tr, param, p.track_count)) return true;
        base = p.master2[param];
        absolute = c.type == Cmd::Master2Set;
        break;
    case Cmd::FxSet:
        if (tr >= p.track_count) return true;
        if (param == kFxTgtSendD) {
            param = kXySendD;
            base = float(p.tracks[tr].send_d) / 127.f;
        } else if (param == kFxTgtInsert1 || param == kFxTgtInsert2) {
            const int field = fx_field_of_cmd(c.step);
            auto& slot = p.tracks[tr].fx[param];
            if (field < 0 || !fx_field_live(slot, field)) return true;
            base = fx_byte_value(fx_field_byte(slot, field));
            param = fx_addr(param, field);
        } else return true;
        absolute = c.b == 0;
        change = c.b == 2 ? std::copysign(std::max(std::fabs(c.f), 1.f / 127.f), float(c.a)) : float(c.a) / 127.f;
        break;
    default: return false;
    }
    if (!std::isfinite(change)) return true;
    for (auto& target : xy_preview_.axes[0]) {
        auto& a = target.address;
        if (a.on && (a.track != tr || a.param != param)) continue;
        const float value = absolute ? change : (a.on ? a.high : base) + change;
        a = {1, uint8_t(tr), uint8_t(param), 0, std::clamp(value, 0.f, 1.f)};
        resolve_dirty();
        return true;
    }
    toast("XY axis full (8 targets)");
    return true;
}

void Engine::xy_tick(int frames) {
    if (!xy_custom_layout(*live_) || xy_learning_) return;
    if (xy_on_) {
        if (xy_pos_[0] == xy_x_ && xy_pos_[1] == xy_y_) return;
        xy_pos_[0] = xy_x_;
        xy_pos_[1] = xy_y_;
    } else {
        if (!xy_pos_[0] && !xy_pos_[1]) return;
        const float delta = float(frames) / (.03f * rate_);
        for (auto& pos : xy_pos_) pos = std::max(0.f, pos - delta);
    }
    resolve_dirty();
}

void Engine::xy_view(EngineView& v) const {
    const Project& p = *live_;
    const auto* layout = xy_custom_layout(p);
    v.xy_slot = layout ? p.xy_layout_slot : 0;
    v.xy_release = layout ? layout->release : 0;
    v.xy_learning = xy_learning_;
    std::snprintf(v.xy_name, sizeof v.xy_name, "%s", xy_layout_name(v.xy_slot, layout ? *layout : p.xy_layouts[0]));
    std::memset(v.xy_target, 0, sizeof v.xy_target);
    std::memset(v.xy_replaced, 0, sizeof v.xy_replaced);
    if (!layout) return;
    auto describe = [&](const XyTarget& t, XyTargetView& row) {
        if (!xy_target_valid(t, p.track_count)) return;
        const auto& a = t.address;
        row = {1, a.track, a.param, t.mode, t.curve, a.high, {}};
        if (a.track >= kMacroMaster2)
            std::snprintf(row.label, sizeof row.label, "MAIN %.16s",
                          a.track == kMacroMaster ? master_def(a.param).name : master2_def(a.param).name);
        else if (a.param == kXySendD) std::snprintf(row.label, sizeof row.label, "T%d SEND D", a.track + 1);
        else if (addr_is_fx(a.param)) {
            const int slot = fx_addr_slot(a.param), field = fx_addr_field(a.param);
            const auto& d = mach::fx_desc(p.tracks[a.track].fx[slot].type);
            const char* name = field == kFxMixField ? "MIX" : d.param[field];
            std::snprintf(row.label, sizeof row.label, "T%d FX%d %.10s", a.track + 1, slot + 1, name ? name : "-");
        } else std::snprintf(row.label, sizeof row.label, "T%d %.16s", a.track + 1,
                             param_def(track_machine(p, a.track), a.param).name);
    };
    for (int axis = 0; axis < 2; ++axis) for (int i = 0; i < kXyTargets; ++i) {
        const auto& stored = layout->axes[axis][i];
        if (xy_learning_ == axis + 1) {
            XyTargetView prior{};
            describe(stored, prior);
            std::memcpy(v.xy_replaced[i], prior.label, sizeof prior.label);
            describe(xy_preview_.axes[0][i], v.xy_target[axis][i]);
        } else describe(stored, v.xy_target[axis][i]);
    }
}
} // namespace kern
