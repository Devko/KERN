#include <algorithm>

#include "xy_layout.hpp"

namespace kern {

bool xy_target_address(int track, int param, int track_count) {
    if (track == kMacroMaster) return param >= 0 && param < kMasterParams && param != kMSwing;
    if (track == kMacroMaster2) return param >= 0 && param < kMaster2Params;
    return track >= 0 && track < track_count && (param == kXySendD || param_sceneable(param));
}

bool xy_target_valid(const XyTarget& target, int track_count) {
    const float minimum = target.mode == kXyAdd ? -1.0f : 0.0f;
    const MacroTarget& address = target.address;
    return address.on == 1 && target.mode <= kXyAdd && target.curve <= kXyExp &&
           address.high >= minimum && address.high <= 1.0f &&
           xy_target_address(address.track, address.param, track_count);
}

const char* xy_layout_name(int slot, const XyLayout& layout) {
    static constexpr const char* names[kXyLayouts] = {"FILTER + DELAY", "CUSTOM 1", "CUSTOM 2", "CUSTOM 3"};
    if (slot <= 0 || slot >= kXyLayouts) return names[0];
    return layout.name[0] ? layout.name : names[slot];
}

namespace {
float sweep(float value, const XyTarget& target, float position) {
    const float amount = target.curve == kXyExp ? position * position : position;
    const float endpoint = target.address.high;
    const float range = target.mode == kXyAdd ? endpoint : endpoint - value;
    return std::clamp(value + range * amount, 0.0f, 1.0f);
}
} // namespace

void xy_apply_track(const XyLayout& layout, const float positions[kXyAxes], int track,
                    float values[kAddrs], uint64_t locked, float& send_d) {
    for (int axis = 0; axis < kXyAxes; ++axis) {
        const float position = positions[axis];
        if (!(position > 0.0f)) continue;
        for (const XyTarget& target : layout.axes[axis]) {
            if (target.address.track != track || !xy_target_valid(target, kMaxTracks)) continue;
            const int param = target.address.param;
            if (param == kXySendD) send_d = sweep(send_d, target, position);
            else if (((locked >> param) & 1u) == 0) {
                float& value = values[param];
                value = sweep(value, target, position);
            }
        }
    }
}

void xy_apply_master(const XyLayout& layout, const float positions[kXyAxes],
                     float master[kMasterParams], float master2[kMaster2Params]) {
    for (int axis = 0; axis < kXyAxes; ++axis) {
        const float position = positions[axis];
        if (!(position > 0.0f)) continue;
        for (const XyTarget& target : layout.axes[axis]) {
            if (!xy_target_valid(target, kMaxTracks)) continue;
            const int param = target.address.param;
            if (target.address.track == kMacroMaster) master[param] = sweep(master[param], target, position);
            if (target.address.track == kMacroMaster2) master2[param] = sweep(master2[param], target, position);
        }
    }
}

} // namespace kern
