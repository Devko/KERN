// A 64-bar live set played from the panel alone (ADR-0010): the STEP control map (SurfaceCore, fed
// Force MIDI bytes as the panel sends them) drives the real engine on the factory project. The
// script queues patterns, mutes and solos on the bar, plays a fill and a beat repeat, captures and
// morphs scenes, locks parameters while playing, mixes pan and sends, taps the tempo, sets a
// step's condition, retrig and micro-timing, plays the ARP, builds and plays a chain, and records
// with a count-in. The engine state is checked at every bar, and nothing on the audio path or the
// surface path may allocate.
#include <cmath>
#include <cstdlib>
#include <new>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "engine_check.hpp"
#include "surface/core.hpp"
#include "surface/force_map.hpp"

namespace {
bool g_forbid = false;
int g_allocs = 0;
}  // namespace

void* operator new(std::size_t n) {
    if (g_forbid) g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    if (g_forbid) g_allocs++;
    return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

namespace {

constexpr double kRate = 44100.0;

struct Set {
    Engine* e = nullptr;
    SurfaceCore* core = nullptr;
    EngineView* v = nullptr;
    uint32_t dropped = 0;
    float peak = 0.f;
    bool finite = true;
    uint8_t bytes[16384];
    float buf[2 * Engine::kBlock];

    static bool push(void* u, const Command& c) {
        static_cast<Set*>(u)->e->command(c);   // the audio thread drains its ring at block start
        return true;
    }
    uint64_t now() const { return uint64_t(double(e->frame()) / kRate * 1e9) + 1000000000ull; }
    void block() {
        e->render(buf, Engine::kBlock);
        for (int i = 0; i < 2 * Engine::kBlock; i++) {
            if (!std::isfinite(buf[i])) finite = false;
            const float a = std::fabs(buf[i]);
            peak = a > peak ? a : peak;
        }
        if (e->publish_due()) {
            e->build_view(*v);
            core->view(*v, now());
            core->frame(now(), bytes, sizeof bytes);   // the panel refresh (encodes LEDs, pads, OLEDs)
        }
    }
    void view_now() {
        e->build_view(*v);
        core->view(*v, now());
    }
    // A control event as the panel sends it: Force MIDI bytes through the decoder.
    void ev(Control c, EventKind k, int value = 100) {
        ControlEvent x{};
        x.control = c;
        x.kind = k;
        x.value = int16_t(value);
        uint8_t b[32];
        const int n = encode_input(x, b, sizeof b);
        if (n > 0) core->input_bytes(fmap::kInputPort, b, n, now());
        else core->control(x, now());
        block();          // the command reaches the engine at the next block
        view_now();
    }
    void press(Control c) { ev(c, EventKind::Press); }
    void release(Control c) { ev(c, EventKind::Release, 0); }
    void tap(Control c) { press(c); release(c); }
    void turn(Control c, int d) { ev(c, EventKind::Turn, d); }
    void wait_frames(double frames) {
        const uint64_t until = e->frame() + uint64_t(frames);
        while (e->frame() < until) block();
    }
    void wait_ms(double ms) { wait_frames(ms * kRate / 1000.0); }
    // Plays until the transport reaches (bar, sixteenth-in-bar).
    void until(uint32_t bar, uint32_t six = 0) {
        for (int guard = 0; guard < 2000000; guard++) {
            view_now();
            if (v->bar > bar || (v->bar == bar && v->beat * 4 + v->sixteenth >= six)) return;
            block();
        }
    }
    const TrackView& tr(int t) const { return v->tracks[t]; }
    bool muted(int t) const { return tr(t).mute != 0; }
};

}  // namespace

int main() {
    Set s;
    s.e = make_engine(true);
    s.core = new SurfaceCore;
    s.v = new EngineView;
    s.core->set_sink({&s, &Set::push});
    s.view_now();

    g_forbid = true;
    const float bpm0 = s.e->project().bpm;

    // Bar 0: PLAY from the panel.
    s.tap(Control::Play);
    CHECK(s.v->playing);

    // SHIFT + track select: the printed launch-quantize values (08 §4, [A63]). 1/4, then 1 bar
    // (button 5); the view keeps the derived mute quantize for older readers.
    s.until(1);
    s.press(Control::Shift);
    s.tap(track_sel(5));
    CHECK(s.v->launch_quantize == 5 && s.v->mute_quantize == 1);
    s.tap(track_sel(4));
    s.release(Control::Shift);
    CHECK(s.v->launch_quantize == 4 && s.v->mute_quantize == 2);
    CHECK(s.v->selected_track == 0);   // SHIFT + track select does not select

    // Bar 2, second beat: mute the hats from the assign row; it waits for bar 3.
    s.until(2, 4);
    s.tap(track_assign(kFHat));
    CHECK(!s.muted(kFHat) && (s.v->pending_mute >> kFHat & 1u));
    CHECK(s.core->map().mute_target(kFHat));
    s.until(2, 15);
    CHECK(!s.muted(kFHat));
    s.until(3);
    CHECK(s.muted(kFHat) && !(s.v->pending_mute >> kFHat & 1u));
    // Two presses before the line cancel: nothing changes at bar 4.
    s.tap(track_assign(kFClap));
    s.tap(track_assign(kFClap));
    CHECK(s.v->pending_mute == 0);
    s.until(4);
    CHECK(!s.muted(kFClap));
    // Launch quantize "none" (SHIFT + track select 1): instant.
    s.press(Control::Shift);
    s.tap(track_sel(0));
    s.release(Control::Shift);
    s.tap(track_assign(kFHat));
    CHECK(!s.muted(kFHat) && s.v->pending_mute == 0);
    s.press(Control::Shift);
    s.tap(track_sel(4));   // back to 1 bar
    s.release(Control::Shift);

    // Bar 5: CLIP, queue pattern A2 (column 0, row 1); it plays from the next launch line (1 bar).
    s.until(5);
    s.tap(Control::Clip);
    CHECK(s.core->map().mode() == Mode::Clip);
    s.tap(pad(1, 0));
    CHECK(s.v->queued_pattern == 1 && s.v->pattern == 0);
    s.until(6);
    CHECK(s.v->pattern == 1 && s.v->queued_pattern == 255);
    s.until(8);

    // Bar 8: FILL held for a bar (LAUNCH 3).
    s.press(launch(2));
    CHECK(s.v->fill);
    s.until(9);
    CHECK(s.v->fill);
    s.release(launch(2));
    CHECK(!s.v->fill);

    // Bar 10: beat repeat 1/16 for two beats, then 1/32 on top, released in reverse.
    s.until(10);
    s.press(launch(6));
    CHECK(s.v->repeat == 16);
    s.until(10, 8);
    s.press(launch(7));
    CHECK(s.v->repeat == 32);
    s.release(launch(7));
    CHECK(s.v->repeat == 16);
    s.release(launch(6));
    CHECK(s.v->repeat == 0);

    // Bar 12: scenes. The factory scene B is the wash; A is empty. EDIT + LAUNCH 4 captures the
    // sound heard now into A (the Force captures with EDIT); the crossfader then morphs A -> B.
    s.until(12);
    CHECK(s.v->scene_used == 2);
    s.press(Control::Edit);
    s.tap(launch(3));
    s.release(Control::Edit);
    CHECK(!s.core->map().editor_open());   // EDIT used as a modifier: the editor stays shut
    CHECK(s.v->scene_used == 3);
    const float kick_a = s.e->effective(kFKick, 4);
    const float kick_b = s.e->project().scenes[1].value[kFKick][4];
    for (int i = 0; i <= 32; i++) {
        s.ev(Control::Crossfader, EventKind::Position, i * 127 / 32);
        s.wait_ms(100);
    }
    CHECK(s.v->crossfader > 0.99f);
    CHECK(std::fabs(s.e->effective(kFKick, 4) - kick_b) < 0.01f && std::fabs(kick_a - kick_b) > 0.05f);
    // A discrete parameter switches at the centre: the clap's filter mode differs in A and B.
    s.e->command(cmd(Cmd::SceneEditParam, kFClap, 0, 11, 1, 0, 0.5f));   // scene B: F.MODE up by half the range
    s.ev(Control::Crossfader, EventKind::Position, 60);                  // 0.47: still A
    const float fm_a = s.e->effective(kFClap, 11);
    s.ev(Control::Crossfader, EventKind::Position, 68);                  // 0.54: B
    const float fm_b = s.e->effective(kFClap, 11);
    CHECK(fm_a != fm_b);
    s.ev(Control::Crossfader, EventKind::Position, 64);
    CHECK(s.e->effective(kFClap, 11) == fm_a || s.e->effective(kFClap, 11) == fm_b);   // never between
    s.ev(Control::Crossfader, EventKind::Position, 0);
    CHECK(s.v->crossfader == 0.f);
    // At A, a knob turn edits A (what is heard), not the track's hidden base value.
    const float base_before = s.e->project().tracks[kFKick].params[4];
    s.tap(Control::StepSeq);
    s.turn(qlink(4), 6);
    CHECK(s.e->project().tracks[kFKick].params[4] == base_before);
    CHECK(s.e->project().scenes[0].value[kFKick][4] > kick_a);

    // Bar 18: a parameter lock while playing: hold step 5 of the kick, turn Q-Link 1 (TUNE).
    s.until(18);
    s.tap(track_sel(kFKick));
    s.press(pad(0, 4));
    s.turn(qlink(0), 5);
    s.release(pad(0, 4));
    CHECK(s.tr(kFKick).lock_mask & (1u << 4));
    CHECK(s.tr(kFKick).trig_mask & (1u << 4));   // a lock on an empty step makes a trig

    // Bar 20: MIXER. Page 1 levels, KNOBS -> pan, -> send A, -> send B.
    s.until(20);
    s.tap(Control::Mixer);
    const float lvl = s.tr(kFBass).level;
    s.turn(qlink(kFBass), -4);
    CHECK(s.tr(kFBass).level < lvl);
    s.tap(Control::Knobs);
    CHECK(s.core->map().mix_page() == step::MixPage::Pan);
    const float pan0 = s.v->pan[kFLead];
    s.turn(qlink(kFLead), 8);
    CHECK(s.v->pan[kFLead] > 0.55f);
    s.press(Control::Shift);
    s.ev(qlink(kFLead), EventKind::Touch);   // SHIFT + touch: back to the pan as saved (D4)
    s.ev(qlink(kFLead), EventKind::Untouch, 0);
    s.release(Control::Shift);
    CHECK(std::fabs(s.v->pan[kFLead] - pan0) < 1e-6f);
    s.tap(Control::Knobs);
    const float sa = s.v->send[0][kFPerc];
    s.turn(qlink(kFPerc), 10);
    CHECK(s.v->send[0][kFPerc] > sa);
    s.tap(Control::Knobs);
    s.tap(pad(0, kFClap));                   // the pads are faders of the page: top = full
    CHECK(s.v->send[1][kFClap] > 0.99f);
    s.tap(Control::Knobs);                   // SEND C, SEND D (FX4), GROUP (FX11), CHOKE (SN11), then round to LEVEL
    s.tap(Control::Knobs);
    s.tap(Control::Knobs);
    s.tap(Control::Knobs);
    s.tap(Control::Knobs);
    CHECK(s.core->map().mix_page() == step::MixPage::Level);

    // Bar 24: tap tempo, four taps 500 ms apart = 120 BPM (the engine times them).
    s.until(24);
    for (int i = 0; i < 4; i++) {
        s.tap(Control::TapTempo);
        s.wait_ms(500.0 - 2.0 * 1000.0 * Engine::kBlock / kRate);   // tap() itself renders two blocks
    }
    CHECK(std::fabs(s.v->bpm - 120.f) < 0.3f);
    CHECK(s.v->tap_count == 4);
    s.wait_ms(2100);
    s.view_now();
    CHECK(s.v->tap_count == 0);              // a pause over 2 s starts a new series
    // Hold TAP + jog: +-1 BPM per detent, SHIFT +-0.1.
    const float b1 = s.v->bpm;
    s.press(Control::TapTempo);
    s.turn(Control::Jog, 2);
    s.press(Control::Shift);
    s.turn(Control::Jog, -1);
    s.release(Control::Shift);
    s.release(Control::TapTempo);
    CHECK(std::fabs(s.v->bpm - (b1 + 1.9f)) < 0.2f);
    CHECK(std::fabs(s.v->bpm - 121.9f) < 0.35f);
    // Another hold TAP + jog within 2 s of the first: that press is no second tap (it timed against
    // the first press and jumped to about 60 BPM before the fix).
    s.wait_ms(1000);
    s.press(Control::TapTempo);
    s.view_now();
    CHECK(std::fabs(s.v->bpm - (b1 + 1.9f)) < 0.2f);
    s.turn(Control::Jog, 1);
    s.release(Control::TapTempo);
    s.view_now();
    CHECK(std::fabs(s.v->bpm - (b1 + 2.9f)) < 0.2f);
    CHECK(s.v->tap_count == 0);

    // Bar 30: SOLO quantized to the bar, back to A1 on the next pattern start.
    s.until(30);
    s.tap(Control::Solo);
    s.tap(track_assign(kFBass));
    CHECK(s.v->pending_solo == (1ull << kFBass) && !s.tr(kFBass).solo);
    s.until(31);
    CHECK(s.tr(kFBass).solo && !s.tr(kFKick).audible);
    s.tap(track_assign(kFBass));
    s.until(32);
    CHECK(!s.tr(kFBass).solo && s.tr(kFKick).audible);
    s.tap(Control::Mute);
    s.tap(Control::Clip);
    s.tap(pad(0, 0));
    s.until(36);
    CHECK(s.v->pattern == 0);

    // Bar 40: capture B, clear it with LAUNCH 5 + DELETE, UNDO brings it back.
    s.until(40);
    s.press(Control::Edit);
    s.tap(Control::AssignB);   // ASSIGN B = scene B [A62]
    s.release(Control::Edit);
    CHECK(s.v->scene_used == 3);
    s.press(launch(4));
    s.tap(Control::Delete);
    s.release(launch(4));
    CHECK(s.v->scene_used == 1);
    CHECK(s.v->crossfader == 0.f);           // the clear did not snap the crossfader to B
    s.tap(Control::Undo);
    CHECK(s.v->scene_used == 3);
    // Clear A the other way round: DELETE held, then LAUNCH 4.
    s.press(Control::Delete);
    s.tap(launch(3));
    s.release(Control::Delete);
    CHECK(s.v->scene_used == 2);

    // Bar 41: performance depth (03 §3). Hold a hat step on bank TRIG: condition 1:2, four
    // retrig hits at 1/32, and the jog pulls it 5/24 early.
    s.until(41);
    s.tap(Control::StepSeq);
    s.tap(track_sel(kFHat));
    for (int i = 0; i < 3; i++) s.tap(Control::Knobs);
    CHECK(s.core->map().qlink_bank() == 3);
    s.press(pad(0, 6));
    CHECK(s.core->map().knob_page() == step::KnobPage::Trig);
    s.turn(qlink(4), 14);    // COND: two detents a choice -> 1:2
    s.turn(qlink(7), 4);     // RETRIG: 4 hits
    s.turn(qlink(6), 4);     // RATE: 1/32
    s.turn(Control::Jog, -5);
    s.release(pad(0, 6));
    {
        const Step& st = step_at(s.e->project(), s.v->pattern, kFHat, 6);
        CHECK(st.trig() && st.cond == 7 && st.retrig == 4 && step_retrig_rate(st) == 2 && st.micro == -5);
        CHECK(s.v->retrig_mask[kFHat] & (1u << 6));
    }
    s.tap(Control::Knobs);   // INSERT 1, INSERT 2 (FX4), back to SOUND
    s.tap(Control::Knobs);
    s.tap(Control::Knobs);
    CHECK(s.core->map().qlink_bank() == 0);

    // Bar 42: ARP on the lead from its button; hold ARP + Q-Link 1: mode DOWN; two keys play it.
    s.until(42);
    s.tap(track_sel(kFLead));
    s.tap(Control::Arp);
    CHECK(s.v->arp_on && s.v->selected_track == kFLead);
    s.press(Control::Arp);
    CHECK(s.core->map().knob_page() == step::KnobPage::Arp);
    s.turn(qlink(0), 2);
    s.release(Control::Arp);
    CHECK(s.v->arp_on && s.v->arp_mode == 1);
    const uint32_t lead0 = s.tr(kFLead).last_trig_frame;
    s.press(pad(6, 0));
    s.press(pad(6, 2));
    CHECK(s.v->arp_held_count == 2);
    s.wait_ms(60000.0 / s.v->bpm);   // a beat: four sixteenths
    s.view_now();
    CHECK(s.tr(kFLead).last_trig_frame != lead0 && s.v->arp_last_note != 255);
    s.release(pad(6, 0));
    s.release(pad(6, 2));
    s.press(Control::Shift);
    s.tap(Control::Arp);     // SHIFT + ARP: the arp page latched; Q5 = latch
    s.release(Control::Shift);
    CHECK(s.core->map().knob_page() == step::KnobPage::Arp);
    s.turn(qlink(4), 2);
    CHECK(s.v->arp_latch);
    s.turn(qlink(4), -2);
    s.press(Control::Shift);
    s.tap(Control::Arp);     // closes it
    s.release(Control::Shift);
    CHECK(s.core->map().knob_page() == step::KnobPage::Track);
    s.tap(Control::Arp);     // off
    CHECK(!s.v->arp_on && !s.v->arp_latch);

    // Bar 42 on: NAVIGATE. Hold it and tap A1, A2: the chain; the chain pad turns playback on.
    s.tap(Control::Navigate);
    CHECK(s.core->map().mode() == Mode::Navigate);
    s.press(Control::Navigate);
    s.tap(pad(4, 0));
    s.tap(pad(4, 1));
    s.release(Control::Navigate);
    CHECK(s.core->map().latched_mode() == Mode::Navigate);
    CHECK(s.v->chain_len == 2 && s.v->chain[0] == 0 && s.v->chain[1] == 1);
    s.tap(pad(7, 0));
    CHECK(s.v->chain_on);
    CHECK(s.v->pattern == 0 && s.v->chain_pos == 0 && s.v->chain_next == 1);
    s.until(43);             // A1 ends: the chain's next slot
    CHECK(s.v->pattern == 1 && s.v->chain_pos == 1);
    s.until(44, 15);         // A2 is two bars
    CHECK(s.v->pattern == 1);
    s.until(45);
    CHECK(s.v->pattern == 0 && s.v->chain_pos == 0);
    s.until(46);
    CHECK(s.v->pattern == 1);
    s.tap(pad(7, 0));        // chain off: A2 loops
    CHECK(!s.v->chain_on);

    // CLIP: SELECT + a pattern pad holds it without queueing; the jog turns its colour.
    s.tap(Control::Clip);
    const uint8_t col0 = s.v->pattern_colour[2];
    s.press(Control::Select);
    s.press(pad(2, 0));
    s.turn(Control::Jog, 3);
    s.release(pad(2, 0));
    s.release(Control::Select);
    CHECK(s.v->pattern_colour[2] == uint8_t((col0 + 3) % 16) && s.v->queued_pattern == 255);

    // Every bar from here: the set plays on, nothing muted by accident, the bar counter advances.
    for (uint32_t bar = 47; bar < 64; bar++) {
        s.until(bar);
        CHECK(s.v->playing && s.v->bar == bar);
        for (int t = 0; t < kBankTracks; t++) CHECK(!s.tr(t).mute && s.tr(t).audible);
        if (bar == 48) s.tap(pad(1, 0));     // CLIP: queue A2 again
        if (bar == 52) CHECK(s.v->pattern == 1);
    }

    // Bar 64: STOP. Count-in one bar (SHIFT + REC opens the record settings, Q2 = count-in), then
    // REC: four clicks, then play and record.
    s.until(64);
    s.tap(Control::Stop);
    CHECK(!s.v->playing);
    s.press(Control::Shift);
    s.tap(Control::Rec);
    s.release(Control::Shift);
    s.turn(qlink(1), 2);
    s.press(Control::Shift);
    s.tap(Control::Rec);
    s.release(Control::Shift);
    s.view_now();
    CHECK(s.v->count_in == 1);
    s.tap(Control::Rec);
    CHECK(!s.v->playing && s.v->count_in_left > 0 && s.v->recording);
    s.wait_ms(60000.0 / s.v->bpm * 3.5);
    s.view_now();
    CHECK(!s.v->playing && s.v->count_in_left >= 1);
    s.wait_ms(60000.0 / s.v->bpm * 1.0);
    s.view_now();
    CHECK(s.v->playing && s.v->recording && s.v->count_in_left == 0 && s.v->bar == 0);
    s.tap(Control::Stop);

    g_forbid = false;
    std::printf("  set: %.1f s of audio, peak %.2f, bpm %.1f -> %.1f, allocations %d\n",
                double(s.e->frame()) / kRate, double(s.peak), double(bpm0), double(s.v->bpm), g_allocs);
    CHECK(s.finite && s.peak <= 1.0f);
    CHECK(g_allocs == 0);
    CHECK(s.core->map().dropped_commands() == 0);
    delete s.v;
    delete s.core;
    delete s.e;
    return finish("test_engine_perform");
}
