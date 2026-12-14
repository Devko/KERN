// KERN STEP: the machine browser on the pads (browse_pads.hpp; docs/concept/14-machines.md §7,
// MR6). Pads light over whatever mode is under the browser; the browser's jog, push, LOAD and the
// mode buttons that cancel are bindings.cpp's rows with Mod::Browse.
#include <cmath>
#include "../../ipc/palette.hpp"
#include "browse_pads.hpp"
#include "step_map.hpp"

namespace kern::step {

namespace {
using palette::Rgb8;

// The pad brightness curve of feedback.cpp (perceived level -> drive), as menu.cpp keeps it.
Rgb light(Rgb8 c, float level) {
    if (level <= 0.f) return Rgb{0, 0, 0};
    if (level > 1.f) level = 1.f;
    const float k = 0.06f + 0.94f * std::pow(level, 2.2f);
    const Rgb8 t = palette::pad_tint(c);
    auto ch = [k](uint8_t v) { const float o = float(v) * k + 0.5f; return uint8_t(o > 255.f ? 255.f : o); };
    return Rgb{ch(t.r), ch(t.g), ch(t.b)};
}

// A colour per category, FAV and RECENT; red stays recording's and DELETE's (palette.hpp), amber
// the screen's "waiting".
Rgb8 tab_hue(int tab) {
    switch (tab) {
    case bpads::kTabFav: return palette::kTrack[2];      // yellow
    case bpads::kTabRecent: return palette::kTrack[15];  // ice
    case 0: return palette::kTrack[0];                   // DRUM orange
    case 1: return palette::kTrack[8];                   // BASS blue
    case 2: return palette::kTrack[4];                   // SYNTH green
    case 3: return palette::kTrack[10];                  // POLY violet
    case 4: return palette::kTrack[5];                   // TEXTURE mint
    case 5: return palette::kTrack[13];                  // SAMPLE pink
    default: return palette::kTrack[15];
    }
}
}  // namespace

int StepMap::browse_tab() const {
    if (browse_tab_ != bpads::kNoTab) return browse_tab_;
    const int sel = selected_ < kMaxTracks ? selected_ : 0;
    return bpads::open_tab(view_.tracks[sel].machine);
}

void StepMap::browse_pad(int pad, uint64_t now) {
    (void)now;
    const bpads::Lists l = bpads::lists_of(view_);
    const bpads::TapResult r = bpads::tap(browse_tab(), l, pad, shift_);
    switch (r.what) {
    case bpads::Tap::Tab: browse_tab_ = r.tab; break;
    case bpads::Tap::Pick: send(Cmd::BrowseMachine, selected_, 0, 0, r.machine); break;
    case bpads::Tap::Star: send(Cmd::FavMachine, 0, 0, 0, r.machine); break;
    default: break;
    }
}

void StepMap::render_browse_pads(Rgb* px, uint64_t now) {
    const EngineView& v = view_;
    const bpads::Lists l = bpads::lists_of(v);
    const int tab = browse_tab();
    const int sel = selected_ < kMaxTracks ? selected_ : 0;
    const int mine = v.tracks[sel].machine;
    const int mine_tab = bpads::open_tab(mine);
    // Row 1: the tabs; the open one full, one with machines in it dim, an empty one a glimmer; the
    // track's machine's category breathes while another is open, so the way back shows.
    const float breath = 0.5f + 0.5f * std::sin(float(now % (1500 * kMs)) / float(1500 * kMs) * 6.2832f);
    for (int p = 0; p < bpads::kRowPads; ++p) {
        const int t = bpads::tab_of_pad(p);
        if (t == bpads::kNoTab) { px[p] = Rgb{0, 0, 0}; continue; }
        const int n = bpads::tab_size(t, l);
        float level = t == tab ? 1.f : n ? 0.3f : 0.05f;
        if (t != tab && t == mine_tab) level = 0.3f + 0.35f * breath;
        px[p] = light(tab_hue(t), level);
    }
    // Rows 2-8: the tab's machines. FAV and RECENT light each machine in its own category's colour.
    uint8_t ms[bpads::kMachinePads];
    const int n = bpads::machines_of(tab, l, ms, bpads::kMachinePads);
    for (int i = 0; i < bpads::kMachinePads; ++i) {
        const int pad = bpads::kRowPads + i;
        if (i >= n) { px[pad] = Rgb{0, 0, 0}; continue; }
        const int m = ms[i];
        const Rgb8 hue = tab_hue(bpads::open_tab(m));
        if (m == mine) { px[pad] = light(Rgb8{255, 255, 255}, 1.f); continue; }
        if (bpads::bit(l.full, m)) { px[pad] = light(hue, 0.04f); continue; }   // a pick would be silent
        px[pad] = light(hue, bpads::bit(l.fav, m) ? 0.7f : 0.35f);
    }
}

}  // namespace kern::step
