#pragma once
#include "project.hpp"

namespace kern {

constexpr uint8_t kXySendD = kAddrs;

bool xy_target_address(int track, int param, int track_count);
bool xy_target_valid(const XyTarget& target, int track_count);
const char* xy_layout_name(int slot, const XyLayout& layout);

inline const XyLayout* xy_custom_layout(const Project& p) {
    return p.xy_layout_slot > 0 && p.xy_layout_slot < kXyLayouts ? &p.xy_layouts[p.xy_layout_slot - 1] : nullptr;
}

// Positions are runtime-only. A zero position leaves the underlying values untouched.
void xy_apply_track(const XyLayout& layout, const float positions[kXyAxes], int track,
                    float values[kAddrs], uint64_t locked, float& send_d);
void xy_apply_master(const XyLayout& layout, const float positions[kXyAxes],
                     float master[kMasterParams], float master2[kMaster2Params]);

} // namespace kern
