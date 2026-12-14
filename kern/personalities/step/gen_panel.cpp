// KERN STEP: the GEN SONG panel (BACKLOG PS3, docs/concept/50-gen-song.md). MASTER pad 58 opens it, a mode
// button leaves it. While it is up the 8 x 8 pads are SPINE's matrix, the eight Q-Links its dials, the
// launch column the sections, and the jog push and UNDO end a candidate as MUTATE and GEN do. The engine
// does the work (engine/spine.cpp, core/spine.hpp); this turns presses and knobs into its commands.
//
//   pads, columns 1-6  the parts KICK, BASS, HAT, CHORD, ARP, LEAD; rows 1-7 the sections
//     rows 1-7           a tap puts the part in or out of that section; lit = it plays there
//     row 8              a tap draws the part again; SHIFT + tap locks it (a new generation keeps it);
//                        SELECT + tap: the selected track plays it; DELETE + tap: the automatic track
//   pads, columns 7-8  rows 1-7: 7 queues the section's pattern at the launch line, 8 switches now;
//                      row 8: 7 PREVIOUS generation, 8 GENERATE (a new master seed, locked parts kept)
//   LAUNCH 1-7         queue the section; LAUNCH 8 generate (SHIFT: previous)
//   Q-Links            bank 1 SHAPE: DENSITY VARIATION BRIGHTNESS TENSION MUTATION SWING HUMANIZE SPACE
//                      bank 2 HARMONY (KNOBS): KEY SCALE (the project's) VIBE PROGRESSION BARS SECTIONS TARGET TO
//   jog push / UNDO    KEEP / REVERT the candidate (the control grammar's confirm and cancel)
#include <algorithm>
#include <cmath>

#include "../../core/scales.hpp"
#include "../../core/spine.hpp"
#include "step_map.hpp"

namespace kern::step {

namespace {

using palette::Rgb8;

// Low to high, magenta to mint, as the visualizer's columns: KICK .. LEAD.
constexpr int kPartHue[kSpineParts] = {12, 11, 6, 9, 8, 5};
constexpr int kColSection = 6;   // rows 1-7: columns 7 (queue) and 8 (now)

}  // namespace

void StepMap::gen_pad(int pad) {
    if (pad < 0 || pad > 63) return;
    const int row = pad / 8, col = pad % 8;
    const EngineView& v = view_;
    const int sections = v.gen_have ? v.gen_sections : v.gen_dial[kSpineDialSections];
    if (row < 7) {
        if (!v.gen_have) { send(Cmd::Spine, 0, 0, kSpineOpGenerate); return; }   // nothing yet: the matrix generates
        if (row >= sections) return;
        if (col < kSpineParts) {
            send(Cmd::Spine, 0, col, kSpineOpPresent, row);
        } else {   // the section's pattern: 7 at the launch line, 8 now
            send(col == kColSection ? Cmd::QueuePattern : Cmd::SwitchPattern, 0, 0, 0, v.gen_block + row);
        }
        return;
    }
    if (col < kSpineParts) {
        if (select_) send(Cmd::Spine, selected_, col, kSpineOpAssign, 0);
        else if (del_) send(Cmd::Spine, 0, col, kSpineOpAssign, 1);
        else if (shift_) send(Cmd::Spine, 0, col, kSpineOpLock);
        else send(Cmd::Spine, 0, col, kSpineOpReroll);
    } else if (col == kColSection) {
        send(Cmd::Spine, 0, 0, kSpineOpPrev);
    } else {
        send(Cmd::Spine, 0, 0, kSpineOpGenerate);
    }
}

void StepMap::gen_launch(int i) {
    if (i == 7) {
        send(Cmd::Spine, 0, 0, shift_ ? kSpineOpPrev : kSpineOpGenerate);
        return;
    }
    const EngineView& v = view_;
    if (!v.gen_have || i >= v.gen_sections) return;
    send(shift_ ? Cmd::SwitchPattern : Cmd::QueuePattern, 0, 0, 0, v.gen_block + i);
}

void StepMap::gen_turn(int k, int detents, float d) {
    if (k < 0 || k > 7 || detents == 0) return;
    const EngineView& v = view_;
    if (gen_bank_ == 0) {   // SHAPE: a point a detent, faster with the turn's speed
        int pct = int(d * 100.f + (d < 0.f ? -0.5f : 0.5f));
        if (pct == 0) pct = detents > 0 ? 1 : -1;
        send(Cmd::Spine, 0, k, kSpineOpDial, pct, 1);
        return;
    }
    if (k < 2) {   // KEY and SCALE are the project's (WM1)
        int root = v.key_root % 12, scale = v.key_scale;
        if (k == 0) root = ((root + (detents > 0 ? 1 : -1)) % 12 + 12) % 12;
        else scale = std::clamp(scale + (detents > 0 ? 1 : -1), 0, kScaleCount - 2);   // the chromatic scale has no chords
        send(Cmd::KeySet, 0, 0, 0, root, scale);
        return;
    }
    const int dial = k + 6;   // VIBE, PROGRESSION, BARS, SECTIONS, TARGET, TO
    if (dial == kSpineDialTarget) {   // 129 values: one a detent
        send(Cmd::Spine, 0, dial, kSpineOpDial, detents > 0 ? 1 : -1, 1);
        return;
    }
    gen_acc_[k] += float(detents) * 0.5f;   // two detents a value
    const int steps = int(gen_acc_[k]);
    if (!steps) return;
    gen_acc_[k] -= float(steps);
    send(Cmd::Spine, 0, dial, kSpineOpDial, steps, 1);
}

void StepMap::render_gen(SurfaceOut& out, uint64_t now) {
    if (!gen_on()) return;
    const EngineView& v = view_;
    const float phase = beat_phase(now);
    const float pulse = 0.5f + 0.5f * std::cos(6.2831853f * phase);   // 1 on the beat
    const bool have = v.gen_have != 0;
    const int sections = have ? v.gen_sections : v.gen_dial[kSpineDialSections];
    for (int row = 0; row < 8; ++row)
        for (int col = 0; col < 8; ++col) {
            Rgb& px = out.pads[row * 8 + col];
            px = Rgb{0, 0, 0};
            if (row < 7) {
                if (row >= sections) continue;
                const bool playing = have && v.playing && v.pattern == v.gen_block + row;
                const bool queued = have && v.queued_pattern == v.gen_block + row;
                if (col < kSpineParts) {
                    const Rgb8 hue = palette::kTrack[kPartHue[col]];
                    if (!have) { px = pad_light(hue, 0.08f); continue; }
                    const bool placed = (v.gen_placed >> col) & 1u;
                    const bool present = (v.gen_present[row] >> col) & 1u;
                    if (!placed) px = pad_light(palette::kKeyWhite, present ? 0.1f : 0.03f);
                    else if (present) px = pad_light(hue, playing ? 1.f : 0.7f);
                    else px = pad_light(hue, 0.1f);
                } else {
                    const Rgb8 hue = palette::kTrack[4];
                    if (!have) continue;
                    px = pad_light(hue, playing ? 1.f : queued ? 0.4f + 0.6f * pulse : (col == kColSection ? 0.35f : 0.18f));
                }
                continue;
            }
            if (col < kSpineParts) {   // part status: its colour = free, white = locked, dark = no track
                const Rgb8 hue = palette::kTrack[kPartHue[col]];
                if (!((v.gen_placed >> col) & 1u)) px = pad_light(palette::kKeyWhite, 0.05f);
                else if ((v.gen_locked >> col) & 1u) px = pad_light(Rgb8{255, 255, 255}, 0.8f);
                else px = pad_light(hue, 0.55f);
            } else if (col == kColSection) {   // PREVIOUS
                px = pad_light(palette::kTrack[4], v.gen_hist ? 0.5f : 0.06f);
            } else {   // GENERATE: pulses while there is nothing to keep
                px = pad_light(palette::kTrack[10], v.gen_cand ? 0.55f : 0.4f + 0.6f * pulse);
            }
        }
}

}  // namespace kern::step
