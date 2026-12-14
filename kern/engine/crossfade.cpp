// KERN: the crossfader between tracks (LV38) and the cue mix (AU9, LV22) on the engine's side.
// docs/concept/37-crossfader-cue.md.
//
// The fader is the one the scene morph already has (xfade_: the panel's fader with its pickup, a
// scene snap at the launch line, a section's MORPH): a track on side A plays at the curve's gain of
// 1 - x, a track on side B at the gain of x, a THRU track always. Nothing here moves a scene's
// knobs; with no scene stored the fader moves the tracks alone.
//
// The cue: a track on the cue is also summed (after its chain) into the cue bus, which the audio
// callback writes to the cue pair (outputs 3/4, or 1/2 with CUE OUT 1/2) in place of the main mix
// while any track is cued. A muted track stays audible there: the mixer takes its gain at the main
// mix to 0 instead of silencing its chain.
//
// Audio thread. No allocation.
#include <cstring>

#include "engine.hpp"
#include "../machines/buses.hpp"

namespace kern {

float Engine::xf_gain(int t) const {
    return xf_side_gain(rig_[kRigXfCurve], live_->xf_side[t], xfade_);
}

// Once a block, after any_solo_ and before the tracks resolve: whether the fader acts, each track's
// gain at the main mix, the cue's tracks.
void Engine::xf_block_prepare() {
    const Project& p = *live_;
    xf_on_ = xf_any(p);
    const int tc = p.track_count < kMaxTracks ? p.track_count : kMaxTracks;
    uint64_t mask = out_channels_ >= 4 ? cue_mask_ : 0;   // no cue pair on this device: no cue
    if (tc < kMaxTracks) mask &= (1ull << tc) - 1;
    for (int t = 0; t < tc; t++) {
        float g = xf_on_ ? xf_gain(t) : 1.0f;
        const bool audible = any_solo_ ? p.tracks[t].solo != 0 : p.tracks[t].mute == 0;
        if (!audible && ((mask >> t) & 1u)) g = 0.0f;   // cued while muted: the cue pair alone hears it
        mixer_->set_track_gain(t, g);
    }
    mixer_->set_cue_tracks(mask);
}

// After the click's block: the cue bus into click_buf_, interleaved. `keep_click`: the click that is
// in click_buf_ goes to the cue pair too (CLICK OUT BOTH).
void Engine::xf_cue_mix(int frames, bool keep_click) {
    if (!mixer_->cue_active()) return;
    if (!cue_live_ && !keep_click) std::memset(click_buf_, 0, sizeof(float) * size_t(2 * frames));
    const float* l = mixer_->cue_left();
    const float* r = mixer_->cue_right();
    for (int i = 0; i < frames; i++) {
        click_buf_[2 * i] += l[i];
        click_buf_[2 * i + 1] += r[i];
    }
    cue_live_ = true;
    cue_solo_ = true;
}

// XfSide, Cue, SoloCue (commands.hpp). The cue and SOLO CUE are live state; a side is an edit.
void Engine::xf_cue_command(const Command& c) {
    Project& p = *live_;
    switch (c.type) {
    case Cmd::XfSide: {
        if (c.track >= p.track_count) return;
        const uint8_t a = c.a < 0 ? 0 : c.a >= kXfSides ? 0 : uint8_t(c.a);
        const uint8_t cur = p.xf_side[c.track];
        const uint8_t want = c.b == 1 && cur == a ? kXfThru : a;
        if (want == cur) return;
        const bool before = xf_any(p);
        p.xf_side[c.track] = want;
        edited_ = true;
        ++edit_seq_;
        const bool after = xf_any(p);
        const ShownName n = track_shown(p, c.track);
        if (want == kXfThru) toast("%s: off the crossfader", n.s);
        else toast("%s: crossfader side %s", n.s, xf_side_name(want));
        if (after && !before) toast("Crossfader: moves tracks on A / B (and scenes)");
        if (before && !after) toast("Crossfader: moves scenes only");
        return;
    }
    case Cmd::Cue: {
        if (c.track >= p.track_count) return;
        if (out_channels_ < 4) {
            toast("Cue: needs outputs 3/4 (none here)");
            return;
        }
        const uint64_t bit = 1ull << c.track;
        const bool was = (cue_mask_ & bit) != 0;
        const bool on = c.a == 2 ? !was : c.a != 0;
        if (on) cue_mask_ |= bit;
        else cue_mask_ &= ~bit;
        if (on != was) {
            const ShownName n = track_shown(p, c.track);
            toast(on ? "%s: cue on outputs %s" : "%s: off the cue", n.s, cue_pair() ? "3/4" : "1/2");
        }
        return;
    }
    case Cmd::SoloCue:
        if (c.param == 1) {   // every cue off
            cue_mask_ = 0;
            toast("Cue: cleared");
            return;
        }
        solo_cue_ = c.a == 2 ? !solo_cue_ : c.a != 0;
        toast(solo_cue_ ? "SOLO sets the cue (outputs %s)" : "SOLO is solo", cue_pair() ? "3/4" : "1/2");
        return;
    default: return;
    }
}

}  // namespace kern
