// Session-only performance snapshots. The prep controls write a private copy.
// A launch uses the existing pattern queue, so the two cannot drift apart.
#include <algorithm>
#include <cmath>
#include "core/params.hpp"
#include "core/song.hpp"
#include "engine.hpp"
#include "perfmix.hpp"

namespace kern {
namespace {
constexpr int fields[] = {kPVolume, kPDelay, kPReverb, kPPan, kPChorus};
}

void Engine::stage_clear() {
    stage_ = StageState{};
}

void Engine::stage_capture(StageSnapshot& dst) {
    const Project& p = *live_;
    section_capture(dst.section);
    dst.count = p.track_count;
    dst.kit = p.kit_live;
    dst.solos = 0;
    for (int t = 0; t < dst.count; ++t) {
        const auto& tr = p.tracks[t];
        for (int j = 0; j < 5; ++j) dst.strip[t][j] = tr.params[fields[j]];
        dst.strip[t][5] = float(tr.send_d) / 127.f;
        if (tr.solo) dst.solos |= 1ull << t;
    }
    std::copy_n(p.master, kMasterParams, dst.master);
    std::copy_n(p.master2, kMaster2Params, dst.second);
    std::copy_n(p.macro_pos, kMacros, dst.macro);
    dst.xy_layout = p.xy_layout_slot;
    dst.xy = xy_on_;
    dst.x = xy_x_;
    dst.y = xy_y_;
    dst.fx = int16_t(perf_->target_fx());
    dst.amount = perf_->asked_amount();
    dst.kills = perf_->kills();
}

void Engine::stage_command(const Command& c) {
    auto& s = stage_;
    if (c.param == kStageTouchFill) {
        s.touch_fill = c.a != 0;
        return;
    }
    if (c.param == kStageVariation) {
        s.variation = !s.variation;
        toast(s.variation ? "LAUNCH 3 adds variation" : "LAUNCH 3 normal fill");
        return;
    }
    if (c.param == kStageGestures) {
        if (arr_state_ || nauto_rec_) { toast("Finish recording first"); return; }
        s.gestures = !s.gestures;
        toast(s.gestures ? "ARR REC includes macro and master moves" : "ARR REC sections only");
        return;
    }
    if (c.param == kStageCancel) {
        if (s.pending >= 0 && s.pattern >= 0 && queued_ == s.pattern && chain_jump_ < 0) queued_ = 255;
        s.pending = -1;
        s.left = 0;
        toast("Stage transition cancelled");
        return;
    }
    if (c.a < 0 || c.a >= 4) return;
    auto& slot = s.slot[c.a];
    if (s.pending >= 0) { toast("Cancel the stage launch first"); return; }
    if (xy_learning_ && (c.param == kStageStore || c.param == kStageRecall || c.param == kStageLaunch)) {
        toast("Finish XY learn first"); return;
    }
    if (c.param == kStageStore) {
        stage_capture(slot);
        toast("Stage %d captured for this session", c.a + 1);
        return;
    }
    Project& p = *live_;
    if (!slot.count || slot.count != p.track_count || slot.kit != p.kit_live) {
        toast("Capture this kit first"); return;
    }
    if (c.param == kStageEnergy) {
        slot.section.energy = int8_t(std::clamp(int(slot.section.energy) + std::clamp(int(c.b), -64, 64), -64, 64));
    } else if (c.param >= kStageLevel && c.param <= kStageReverb && c.track < slot.count) {
        float& v = slot.strip[c.track][c.param - kStageLevel];
        v = std::clamp(v + float(c.b) * .01f, 0.f, 1.f);
    } else if (c.param == kStageRecall || c.param == kStageLaunch) {
        if (c.param == kStageLaunch &&
            (c.b < 0 || c.b >= kPatternSlots || pattern_kit(p, c.b) != slot.kit)) {
            toast("Choose a pattern in this kit"); return;
        }
        if (queued_ != 255 || chain_jump_ >= 0) { toast("A launch is already waiting"); return; }
        s.pattern = c.param == kStageLaunch ? c.b : -1;
        s.pending = c.a;
        if (s.pattern >= 0 && p.pattern != s.pattern) {
            if (playing_) queued_ = s.pattern;
            else switch_pattern(s.pattern);
        }
        if (!playing_) stage_land();
        else toast("Stage %d at the launch line", c.a + 1);
    }
}

void Engine::stage_land() {
    auto& s = stage_;
    if (s.pending < 0) return;
    Project& p = *live_;
    const auto& target = s.slot[s.pending];
    s.pending = -1;
    if (xy_learning_) { toast("XY learn active, stage recall cancelled"); return; }
    if ((s.pattern >= 0 && p.pattern != s.pattern) || target.kit != p.kit_live || target.count != p.track_count) {
        toast("Launch changed, stage recall cancelled"); return;
    }
    stage_capture(s.from);
    s.to = target;
    mix_ref_ramping_ = 0;
    hand_clear();
    Section section = target.section;
    // Keep the transport tempo under its current owner. Interpolate energy and morph below.
    section.set = kSecMutes | kSecTranspose | kSecSceneA | kSecSceneB;
    section_apply(section, 0);
    hand_take(kSecMorph | kSecEnergy | section.set);
    pend_solo_ = 0;
    for (int t = 0; t < target.count; ++t) {
        hand_mute(t);
        p.tracks[t].solo = uint8_t((target.solos >> t) & 1);
    }
    xy_reset();
    p.xy_layout_slot = target.xy_layout;
    xy_on_ = target.xy;
    xy_x_ = target.x;
    xy_y_ = target.y;
    xy_tick(0);
    const float bar = float(bar_ticks()) * tick_frames();
    perf_->command(Command{Cmd::PerfFx, 0, 0, 1, target.fx, target.amount, 0}, tempo(), bar);
    perf_->command(Command{Cmd::KillEq, 0, 0, 0, 7, 0, 0}, tempo(), bar);
    perf_->command(Command{Cmd::KillEq, 0, 0, 0, target.kills, 1, 0}, tempo(), bar);
    s.left = s.span = std::max(1, int(playing_ ? bar : rate_ * .05f));
    edited_ = true;
    ++edit_seq_;
}

void Engine::stage_tick(int frames) {
    auto& s = stage_;
    if (!s.left) return;
    Project& p = *live_;
    auto& a = s.from;
    auto& b = s.to;
    if (p.kit_live != b.kit || p.track_count != b.count) { s.left = 0; return; }
    const float previous = 1.f - float(s.left) / float(s.span);
    s.left = std::max(0, s.left - frames);
    const float u = 1.f - float(s.left) / float(s.span);
    auto glide = [u](float x, float y) { return x + (y - x) * u; };
    // A changed baseline is a hand move (or a new section). Retire that field
    // alone. Pin both endpoints so subsequent blocks never pull the value back.
    auto ride = [&](float& field, float& start, float& end) {
        if (std::fabs(field - (start + (end - start) * previous)) > .000001f) start = end = field;
        else field = glide(start, end);
    };
    for (int t = 0; t < b.count; ++t) {
        for (int j = 0; j < 5; ++j) ride(p.tracks[t].params[fields[j]], a.strip[t][j], b.strip[t][j]);
        const float expect = a.strip[t][5] + (b.strip[t][5] - a.strip[t][5]) * previous;
        if (p.tracks[t].send_d != uint8_t(expect * 127 + .5f))
            a.strip[t][5] = b.strip[t][5] = float(p.tracks[t].send_d) / 127.f;
        else p.tracks[t].send_d = uint8_t(glide(a.strip[t][5], b.strip[t][5]) * 127 + .5f);
    }
    for (int j = 0; j < kMasterParams; ++j)
        if (j != kMSwing) ride(p.master[j], a.master[j], b.master[j]);
    for (int j = 0; j < kMaster2Params; ++j) ride(p.master2[j], a.second[j], b.second[j]);
    for (int j = 0; j < kMacros; ++j) ride(p.macro_pos[j], a.macro[j], b.macro[j]);
    if (energy_ != int8_t(std::round(a.section.energy + (b.section.energy - a.section.energy) * previous)))
        a.section.energy = b.section.energy = energy_;
    energy_ = int8_t(std::round(glide(a.section.energy, b.section.energy)));
    const float expected = (a.section.morph + (b.section.morph - a.section.morph) * previous) * .01f;
    if (a.section.morph <= 100 && std::fabs(xfade_ - expected) <= .0051f)
        snap_xfade(glide(a.section.morph, b.section.morph) * .01f);
    else a.section.morph = 255;   // subsequent fader motion belongs to the player
    edited_ = true;
    ++edit_seq_;
    resolve_dirty();
}

void Engine::stage_view(EngineView& v) {
    const auto& s = stage_;
    v.stage_mask = 0;
    v.stage_pending = uint8_t(s.pending + 1);
    v.stage_gestures = s.gestures;
    v.stage_variation = s.variation;
    v.stage_fill = stage_fill();
    v.stage_ramping = s.left > 0;
    for (int i = 0; i < 4; ++i) {
        if (s.slot[i].count) v.stage_mask |= uint8_t(1u << i);
        v.stage_energy[i] = s.slot[i].section.energy;
        for (int j = 0; j < 3; ++j)
            v.stage_mix[i][j] = uint8_t(s.slot[i].strip[live_->selected][j] * 100.f + .5f);
    }
}
} // namespace kern
