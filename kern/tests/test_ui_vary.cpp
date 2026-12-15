// MUTATE and GEN on the screen (docs/concept/20-mutate-gen.md, EngineView / SurfaceView v32;
// ui/app/vary_logic.hpp): the candidate's words, EVOLVE's next bar line, the key GEN sends from the
// screen, the Q-Link strip while a pad is held (knob_page 10), the band's prompts (held, and the
// candidate playing: amber, JOG PUSH keeps, UNDO reverts, before UNDO's way back), the drags, and
// the receipts of a draw, a REVERT and a KEEP.
#include <cstring>
#include "core/vary.hpp"
#include "personalities/step/scales.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/feedback_fx.hpp"
#include "ui/app/hints.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/touch.hpp"
#include "ui/app/vary_logic.hpp"

using namespace kern;
using namespace kern::ui;

namespace {

struct Views {
    EngineView ev{};
    SurfaceView sv{};
    double t = 0;
    Views() {
        ev.version = kViewVersion;
        ev.track_count = 16;
        ev.selected_track = 6;
        ev.queued_pattern = 255;
        ev.playing = 1;
        ev.mutate_amount = 30;
        ev.gen_density = 50;
        for (int i = 0; i < 16; ++i) {
            ev.tracks[i].length = 16;
            std::snprintf(ev.tracks[i].name, kNameLen, "T%d", i + 1);
            for (int s = 0; s < kTrackSteps; ++s) ev.velocity64[i][s] = 100;
        }
        std::snprintf(ev.tracks[6].name, kNameLen, "BASS");
        ev.trig_mask64[0] = 0x1111;
        ev.trig_mask64[6] = 0x0909;
        ev.undo_depth = 4;
        sv.mode = sv.peek = Mode::Master;
        sv.copy_source = 255;
        sv.held_step = sv.held_scene = sv.held_track = sv.held_pattern = sv.held_slot = 255;
        sv.del_armed_index = 255;
        sv.menu_armed = 255;
    }
    int step(ReceiptDetector& d, Receipt* out, int n = 8) {
        ++ev.seq_publish;
        t += 1.0 / 60;
        return d.observe(ev, sv, t, out, n);
    }
    // A candidate on `tracks`, one more draw.
    void draw(int kind, uint64_t tracks) {
        ev.vary_kind = uint8_t(kind);
        ev.vary_tracks = tracks;
        ev.vary_pattern = ev.pattern;
        ++ev.vary_seq;
    }
};

int find(const Receipt* r, int n, Rx k, int track) {
    for (int i = 0; i < n; ++i)
        if (r[i].kind == k && r[i].track == track) return i;
    return -1;
}

}  // namespace

int main() {
    // Names mirror core/vary.hpp (EVOLVE's names and bars; the roles as the OLED page has them).
    {
        UCHECK(kVaryEvolves == kEvolveChoices);
        for (int i = 0; i < kEvolveChoices; ++i) {
            UCHECK(!std::strcmp(vary_evolve_word(i), evolve_name(i)));
            UCHECK(vary_evolve_bars(i) == kEvolveBars[i]);
        }
        UCHECK(kVaryRoles == int(VaryRole::count));
        UCHECK(!std::strcmp(vary_role_word(int(VaryRole::kick)), "KICK"));
        UCHECK(!std::strcmp(vary_role_word(int(VaryRole::chord)), "CHORDS"));
        UCHECK(!std::strcmp(vary_kind_word(1), "MUTATE") && !std::strcmp(vary_kind_word(2), "GEN"));
    }
    // The candidate: plays, on which tracks of the pattern shown, its title, EVOLVE's next bar line.
    {
        Views v;
        EngineView& ev = v.ev;
        UCHECK(!vary_plays(ev) && !vary_on_track(ev, 6) && vary_track_count(ev) == 0);
        char tl[40];
        vary_title(ev, tl, sizeof tl);
        UCHECK(tl[0] == 0);
        v.draw(1, 1ull << 6);
        UCHECK(vary_plays(ev) && vary_on_track(ev, 6) && !vary_on_track(ev, 0));
        vary_title(ev, tl, sizeof tl);
        UCHECK(!std::strcmp(tl, "MUTATE BASS"));
        v.draw(2, 0xFF);
        vary_title(ev, tl, sizeof tl);
        UCHECK(!std::strcmp(tl, "GEN ALL \xC2\xB7 8"));
        ev.pattern = 3;   // the candidate stays in its pattern: another one is on screen
        UCHECK(vary_plays(ev) && !vary_on_track(ev, 6));
        ev.pattern = 0;
        // EVOLVE every 2 bars, counted from the start of play: bar index 83 (BAR 84) -> 84 (BAR 85).
        ev.evolve = 2;
        ev.bar = 83;
        UCHECK(vary_evolve_bar(ev) == 85);
        ev.bar = 84;   // on a counted line now: the next one
        UCHECK(vary_evolve_bar(ev) == 87);
        ev.evolve = 4;   // 8 bars
        ev.bar = 3;
        UCHECK(vary_evolve_bar(ev) == 9);
        ev.evolve = 0;
        UCHECK(vary_evolve_bar(ev) == 0);
        ev.evolve = 1;
        ev.playing = 0;
        UCHECK(vary_evolve_bar(ev) == 0);
        ev.version = 31;   // an engine before MUTATE and GEN
        UCHECK(!vary_plays(ev) && !vary_known(ev));
    }
    // The key a GEN cell sends: the NOTE pads' scale on their root, as the control map packs it.
    {
        SurfaceView sv{};
        sv.scale = 0;
        sv.root = 0;
        const step::Scale& sc = step::kScales[0];
        int32_t mask = 0;
        for (int i = 0; i < sc.n; ++i) mask |= int32_t(1) << (sc.steps[i] % 12);
        UCHECK(vary_gen_key(sv) == mask);
        sv.root = 14;   // D (an octave up): the root's pitch class
        const GenKey k = gen_key_unpack(vary_gen_key(sv));
        UCHECK(k.root == 2 && (k.mask >> 2 & 1u));
        sv.scale = 250;   // out of range: the first scale
        UCHECK((vary_gen_key(sv) & 0xFFF) != 0);
    }
    // The Q-Link strip while MUTATE / GEN is held (knob_page 10): the OLEDs' cells.
    {
        static Model m;
        m.ev = Views().ev;
        m.sv = Views().sv;
        m.sv.knob_page = 10;
        m.sv.vary_held = 1;
        m.ev.vary_role = 4;
        m.ev.evolve = 2;
        UCHECK(knob_target(m.sv) == KnobTarget::Vary);
        KnobInfo k = knob_info(m, 0, -1);
        UCHECK(!std::strcmp(k.name, "AMOUNT") && !std::strcmp(k.text, "30%") && !k.queued && !k.plain);
        UNEAR(k.value, 0.30, 1e-6);
        k = knob_info(m, 1, -1);
        UCHECK(!std::strcmp(k.name, "EVOLVE") && !std::strcmp(k.text, "ORBIT 2 BARS"));
        k = knob_info(m, 2, -1);   // Q3 KIND (PR 13): the map keeps it, the OLED names it
        UCHECK(!std::strcmp(k.name, "KIND") && k.plain);
        k = knob_info(m, 3, -1);
        UCHECK(!std::strcmp(k.name, "TRACK") && !std::strcmp(k.text, "T7 BASS") && k.plain);
        k = knob_info(m, 7, -1);
        UCHECK(!k.name[0]);   // no candidate: nothing to end
        m.ev.vary_kind = 1;
        m.ev.vary_tracks = 1ull << 6;
        k = knob_info(m, 7, -1);
        UCHECK(!std::strcmp(k.name, "MUTATE") && !std::strcmp(k.text, "PUSH: KEEP") && k.queued && k.plain);
        m.sv.vary_held = 2;   // GEN: DENSITY, no EVOLVE
        k = knob_info(m, 0, -1);
        UCHECK(!std::strcmp(k.name, "DENSITY") && !std::strcmp(k.text, "50%"));
        k = knob_info(m, 1, -1);
        UCHECK(!k.name[0]);
        // Drags: Q1 fine detents, Q2 EVOLVE and Q3 KIND two a value (MUTATE only), the rest nothing.
        DragTarget t = knob_drag(m, 0);
        UCHECK(t.kind == DragKind::Turn && t.qlink == 0 && t.detents == 1);
        UCHECK(knob_drag(m, 1).kind == DragKind::None);
        m.sv.vary_held = 1;
        t = knob_drag(m, 1);
        UCHECK(t.kind == DragKind::Turn && t.qlink == 1 && t.detents == 2);
        t = knob_drag(m, 2);
        UCHECK(t.kind == DragKind::Turn && t.qlink == 2 && t.detents == 2);
        UCHECK(knob_drag(m, 3).kind == DragKind::None && knob_drag(m, 7).kind == DragKind::None);
    }
    // The band: the pad held (its settings), then the candidate playing (amber, checked against the
    // jog push and UNDO), before UNDO's way back to the last project; not in MENU, not while the
    // preset browser has the jog.
    {
        Views v;
        Hint h;
        v.sv.vary_held = 1;
        v.sv.knob_page = 10;
        UCHECK(next_action(v.sv, v.ev, -1, 0, -1, h));
        UCHECK(!std::strcmp(h.control, "MUTATE") && h.tone == HintTone::Hand && std::strstr(h.text, "Q2: evolve"));
        UCHECK(!std::strcmp(h.context, "BASS"));
        v.sv.vary_held = 2;
        v.ev.vary_role = 5;
        UCHECK(next_action(v.sv, v.ev, -1, 0, -1, h));
        UCHECK(!std::strcmp(h.control, "GEN") && std::strstr(h.text, "a LEAD part"));
        v.sv.peek = v.sv.mode = Mode::Clip;   // CLIP has the pads too
        UCHECK(next_action(v.sv, v.ev, -1, 0, -1, h) && !std::strcmp(h.control, "GEN"));
        v.sv.vary_held = 0;
        v.sv.knob_page = 0;
        UCHECK(!next_action(v.sv, v.ev, -1, 0, -1, h));
        // A candidate plays: amber, the two ends; EVOLVE's bar after them.
        v.draw(1, 1ull << 6);
        UCHECK(next_action(v.sv, v.ev, -1, 0, -1, h));
        UCHECK(h.tone == HintTone::Queue && !std::strcmp(h.control, "MUTATE BASS"));
        UCHECK(!std::strcmp(h.text, "JOG PUSH keeps \xC2\xB7 UNDO reverts"));
        v.ev.evolve = 2;
        v.ev.bar = 83;
        UCHECK(next_action(v.sv, v.ev, -1, 0, -1, h) && !std::strcmp(h.text, "JOG PUSH keeps \xC2\xB7 UNDO reverts \xC2\xB7 evolves at bar 85"));
        // In every mode but MENU (STEP SEQ, NOTE ...): the jog push and UNDO are global.
        for (Mode md : {Mode::StepSeq, Mode::Note, Mode::Matrix, Mode::Mixer, Mode::Master, Mode::XyFx, Mode::Navigate}) {
            v.sv.peek = v.sv.mode = md;
            UCHECK(next_action(v.sv, v.ev, -1, 0, -1, h) && h.tone == HintTone::Queue && !std::strcmp(h.control, "MUTATE BASS"));
        }
        v.sv.peek = v.sv.mode = Mode::Menu;
        UCHECK(!next_action(v.sv, v.ev, -1, 0, -1, h) || std::strcmp(h.control, "MUTATE BASS"));
        v.sv.peek = v.sv.mode = Mode::StepSeq;
        // UNDO reverts while a candidate plays: its prompt wins over UNDO's way back.
        v.ev.proj_undo_back = 1;
        std::snprintf(v.ev.proj_back_name, kProjectNameLen, "OLD SET");
        UCHECK(next_action(v.sv, v.ev, -1, 0, -1, h) && !std::strcmp(h.control, "MUTATE BASS"));
        v.ev.preset_browsing = 1;   // the browser's jog push loads
        UCHECK(next_action(v.sv, v.ev, -1, 0, -1, h) && std::strcmp(h.control, "MUTATE BASS"));
        v.ev.preset_browsing = 0;
        v.ev.recording = 1;         // refused while recording
        UCHECK(!next_action(v.sv, v.ev, -1, 0, -1, h) || std::strcmp(h.control, "MUTATE BASS"));
        v.ev.recording = 0;
        // A held step still comes first (the hand before a waiting state).
        UCHECK(next_action(v.sv, v.ev, 3, 1, 6, h) && !std::strcmp(h.control, "STEP 04"));
    }
    // Receipts: a draw on the candidate's tracks (in, out, in place), more draws counted, REVERT
    // (no DELETE reading even with DELETE held), KEEP (the lanes ring, no step receipts).
    {
        Views v;
        ReceiptDetector d;
        Receipt r[16];
        v.step(d, r);
        UCHECK(d.vary_draws(v.ev) == 0);
        // MUTATE on BASS: step 3 out, step 2 in, step 8 louder.
        v.draw(1, 1ull << 6);
        v.ev.trig_mask64[6] = 0x0905;
        v.ev.velocity64[6][8] = 70;
        int n = v.step(d, r, 16);
        UCHECK(d.vary_draws(v.ev) == 1);
        int i = find(r, n, Rx::StepOff, 6);
        UCHECK(i >= 0 && r[i].mask == 0x0008);
        i = find(r, n, Rx::StepOn, 6);
        UCHECK(i >= 0 && r[i].mask == 0x0004);
        i = find(r, n, Rx::VaryChange, 6);
        UCHECK(i >= 0 && r[i].mask == 0x0100);
        UCHECK(find(r, n, Rx::StepClear, 6) < 0 && find(r, n, Rx::TrackClear, 6) < 0);
        // Again: a second draw.
        v.draw(1, 1ull << 6);
        v.ev.trig_mask64[6] = 0x0911;
        n = v.step(d, r, 16);
        UCHECK(d.vary_draws(v.ev) == 2 && find(r, n, Rx::StepOn, 6) >= 0);
        // REVERT with DELETE held (DELETE + the pad): the steps back, no undo step, no clear.
        v.sv.modifier = 1;
        v.step(d, r, 16);
        v.ev.vary_kind = 0;
        v.ev.vary_tracks = 0;
        v.ev.trig_mask64[6] = 0x0909;
        v.ev.velocity64[6][8] = 100;
        n = v.step(d, r, 16);
        UCHECK(find(r, n, Rx::StepClear, 6) < 0 && find(r, n, Rx::VaryKeep, 6) < 0);
        UCHECK(find(r, n, Rx::StepOff, 6) >= 0 && find(r, n, Rx::StepOn, 6) >= 0);
        UCHECK(d.vary_draws(v.ev) == 0);
        v.sv.modifier = 0;
        // GEN ALL on two tracks, then KEEP: an undo step, the steps as heard: VaryKeep on each.
        v.draw(2, (1ull << 0) | (1ull << 6));
        v.ev.trig_mask64[0] = 0x1515;
        n = v.step(d, r, 16);
        UCHECK(d.vary_draws(v.ev) == 1 && find(r, n, Rx::StepOn, 0) >= 0);
        v.ev.vary_kind = 0;
        v.ev.vary_tracks = 0;
        ++v.ev.undo_depth;
        n = v.step(d, r, 16);
        UCHECK(find(r, n, Rx::VaryKeep, 0) >= 0 && find(r, n, Rx::VaryKeep, 6) >= 0 && r[find(r, n, Rx::VaryKeep, 0)].a == 2);
        UCHECK(find(r, n, Rx::StepOn, 0) < 0 && find(r, n, Rx::StepOff, 0) < 0);
        // The receipts of a draw never toast (the engine's toast says it): no words.
        Model m;
        m.ev = v.ev;
        Receipt k;
        k.kind = Rx::VaryKeep;
        k.track = 0;
        char buf[64];
        UCHECK(!receipt_text(k, m, buf, sizeof buf));
        k.kind = Rx::VaryChange;
        UCHECK(!receipt_text(k, m, buf, sizeof buf));
        // An edit by hand on a candidate's track after a KEEP is read as before (DELETE + step).
        v.sv.modifier = 1;
        v.ev.trig_mask64[6] = 0x0901;
        n = v.step(d, r, 16);
        UCHECK(find(r, n, Rx::StepClear, 6) >= 0);
    }
    return uitest_result("test_ui_vary");
}
