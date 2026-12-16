#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "core/xy_layout.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

bool near(float actual, float expected) { return std::abs(actual - expected) < 1e-6f; }

XyTarget target(int track, int param, float end, XyMode mode = kXySet, XyCurve curve = kXyLinear) {
    return XyTarget{{1, uint8_t(track), uint8_t(param), 0, end}, mode, curve, {}};
}

void apply_axes() {
    XyLayout layout{};
    for (int i = 0; i < kXyTargets; ++i) {
        layout.axes[0][i] = target(i, kPVolume, .8f);
        layout.axes[1][i] = target(i, kPPan, -.4f, kXyAdd, kXyExp);
    }
    const float off[2] = {0.f, 0.f};
    const float moved[2] = {.5f, .5f};
    for (int track = 0; track < kXyTargets; ++track) {
        float values[kAddrs]{};
        values[kPVolume] = .2f;
        values[kPPan] = .7f;
        float send_d = .2f;
        xy_apply_track(layout, off, track, values, 0, send_d);
        CHECK(values[kPVolume] == .2f && values[kPPan] == .7f && send_d == .2f);
        xy_apply_track(layout, moved, track, values, uint64_t(1) << kPVolume, send_d);
        CHECK(values[kPVolume] == .2f && near(values[kPPan], .6f));
        values[kPPan] = .7f;
        xy_apply_track(layout, moved, track, values, 0, send_d);
        CHECK(near(values[kPVolume], .5f) && near(values[kPPan], .6f));
    }

    layout = XyLayout{};
    layout.axes[0][0] = target(kMacroMaster, kMFilter, 0.f);
    layout.axes[0][1] = target(0, kXySendD, .5f, kXyAdd);
    layout.axes[1][0] = target(kMacroMaster, kMFilter, .2f, kXyAdd);
    layout.axes[1][1] = target(kMacroMaster2, kM2Warmth, .75f);
    float master[kMasterParams]{}, master2[kMaster2Params]{}, track[kAddrs]{};
    master[kMFilter] = .4f;
    master2[kM2Warmth] = .25f;
    float send_d = .9f;
    xy_apply_track(layout, moved, 0, track, 0, send_d);
    xy_apply_master(layout, moved, master, master2);
    CHECK(send_d == 1.f);
    CHECK(near(master[kMFilter], .3f));  // SET on X, then ADD on Y
    CHECK(near(master2[kM2Warmth], .5f));
    CHECK(!xy_target_valid(target(kMacroMaster, kMSwing, 0.f), kMaxTracks));
    CHECK(!xy_target_valid(target(0, kPSteps, 0.f), kMaxTracks));
    CHECK(!xy_target_valid(target(0, kPVolume, std::numeric_limits<float>::quiet_NaN()), kMaxTracks));
}

void file_round_trip() {
    Project* project = new Project;
    Project* read = new Project;
    project_init(*project);
    std::vector<uint8_t> bytes(kProjectFileMax), roundtrip(kProjectFileMax);
    const char tag[4] = {'X', 'Y', 'L', 'Y'};
    size_t size = project_bytes(*project, bytes.data());
    CHECK(size >= 12);
    CHECK(std::search(bytes.begin(), bytes.begin() + size, tag, tag + 4) == bytes.begin() + size);
    bytes[8] = 15;  // project without a custom XY chunk, as written by the previous version
    CHECK(project_read(*read, bytes.data(), size));
    CHECK(xy_custom_layout(*read) == nullptr);
    CHECK(std::strcmp(xy_layout_name(0, read->xy_layouts[0]), "FILTER + DELAY") == 0);
    CHECK(std::strcmp(xy_layout_name(1, read->xy_layouts[0]), "CUSTOM 1") == 0);

    project->xy_layout_slot = 3;
    XyLayout& layout = project->xy_layouts[2];
    std::snprintf(layout.name, sizeof layout.name, "Stutter slide");
    layout.release = kXyStay;
    for (int i = 0; i < kXyTargets; ++i) {
        layout.axes[0][i] = target(i, kPDelay, float(i) / float(kXyTargets));
        layout.axes[1][i] = target(i, kXySendD, -.25f, kXyAdd, kXyExp);
    }
    size = project_bytes(*project, bytes.data());
    CHECK(std::search(bytes.begin(), bytes.begin() + size, tag, tag + 4) != bytes.begin() + size);
    CHECK(project_read(*read, bytes.data(), size));
    const XyLayout* saved = xy_custom_layout(*read);
    CHECK(saved != nullptr && read->xy_layout_slot == 3);
    if (saved) {
        CHECK(std::strcmp(saved->name, "Stutter slide") == 0 && saved->release == kXyStay);
        CHECK(std::strcmp(xy_layout_name(3, *saved), "Stutter slide") == 0);
        CHECK(saved->axes[0][7].address.param == kPDelay && saved->axes[0][7].address.high == .875f);
        CHECK(saved->axes[1][7].address.param == kXySendD && saved->axes[1][7].address.high == -.25f);
        CHECK(saved->axes[1][7].mode == kXyAdd && saved->axes[1][7].curve == kXyExp);
    }
    const size_t second = project_bytes(*read, roundtrip.data());
    CHECK(second == size && std::memcmp(bytes.data(), roundtrip.data(), size) == 0);
    delete project;
    delete read;
}

} // namespace

int main() {
    apply_axes();
    file_round_trip();
    return finish("test_xy_layout");
}
