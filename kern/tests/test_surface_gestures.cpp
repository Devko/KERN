// Scripted gesture scenarios for the STEP control map, end to end on the desktop path: the virtual
// surface's encoder turns each gesture into Force MIDI bytes, SurfaceCore decodes them and runs the
// map, commands go to a SimEngine whose view is fed back, and the panel output is checked.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "core/params.hpp"
#include "surface/core.hpp"
#include "surface/force_map.hpp"
#include "surface/sim_engine.hpp"
#include "personalities/step/layouts.hpp"
#include "personalities/step/open_map.hpp"

static int g_fail = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using namespace kern;
constexpr uint64_t kMs = 1000000ull;

struct Rig {
    SimEngine eng;
    SurfaceCore core;
    std::vector<Command> cmds;
    uint64_t t = 1000 * kMs;
    uint8_t buf[16384];

    Rig() {
        core.set_sink({this, &Rig::push});
        sync();
    }
    static bool push(void* u, const Command& c) {
        auto* r = static_cast<Rig*>(u);
        r->cmds.push_back(c);
        r->eng.apply(c);
        return true;
    }
    void sync() { core.view(eng.view(), t); }
    void send(Control c, EventKind k, int v, uint64_t dt = 30) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(v);
        uint8_t b[32];
        const int n = encode_input(e, b, sizeof b);
        if (n) core.input_bytes(fmap::kInputPort, b, n, t);
        else core.control(e, t);                       // no Force message (XYFX): on-screen path
        sync();
        t += dt * kMs;
    }
    void press(Control c, int vel = 100) { send(c, EventKind::Press, vel); }
    void release(Control c) { send(c, EventKind::Release, 0); }
    void tap(Control c, int vel = 100) { press(c, vel); release(c); }
    void turn(Control c, int d, uint64_t dt = 200) { send(c, EventKind::Turn, d, dt); }
    void wait(uint64_t ms) { t += ms * kMs; }
    void clear() { cmds.clear(); }
    int count(Cmd type) const {
        int n = 0;
        for (const auto& c : cmds) n += c.type == type;
        return n;
    }
    const Command* last(Cmd type) const {
        for (auto it = cmds.rbegin(); it != cmds.rend(); ++it)
            if (it->type == type) return &*it;
        return nullptr;
    }
    const SurfaceOut& frame() {
        encode_input_panel_output(buf, core.frame(t, buf, sizeof buf));   // the panel takes Q-Link sets
        return core.panel();
    }
    Mode mode() { return core.map().mode(); }
    const SurfaceView& sv() { frame(); return core.surface_view(); }   // as of the last frame
};

static Control step_pad(int s) { return pad(s / 8, s % 8); }

static void test_step_toggle() {
    Rig r;
    r.tap(step_pad(4));                                        // empty step: on at press
    const Command* c = r.last(Cmd::SetStep);
    CHECK(c && c->track == 0 && c->step == 4 && c->a == 1);
    CHECK(r.eng.view().tracks[0].trig_mask & (1u << 4));
    r.clear();
    r.tap(step_pad(4));                                        // on step, short tap: off at release
    c = r.last(Cmd::SetStep);
    CHECK(c && c->step == 4 && c->a == 0);
    CHECK(!(r.eng.view().tracks[0].trig_mask & (1u << 4)));
}

static void test_hold_step_turn_lock() {
    Rig r;
    r.press(step_pad(4));                                      // hold step 5
    r.turn(qlink(2), 3);                                       // turn Q-Link 3
    const Command* c = r.last(Cmd::NudgeLock);
    CHECK(c && c->track == 0 && c->step == 4 && c->param == 2 && c->f > 0.f);
    CHECK(r.count(Cmd::NudgeParam) == 0);
    // OLED header inverted while held (08 §5)
    const SurfaceOut& o = r.frame();
    CHECK(o.oled[2][0][0] & 0x80);
    r.clear();
    r.wait(800);
    r.release(step_pad(4));                                    // used: the trig stays
    CHECK(r.count(Cmd::SetStep) == 0);
    CHECK(r.eng.view().tracks[0].trig_mask & (1u << 4));
    CHECK(!(r.frame().oled[2][0][0] & 0x80));                  // header back to normal
    // Two steps held: the lock goes to both (G1 on several targets).
    r.clear();
    r.press(step_pad(1));
    r.press(step_pad(9));
    r.turn(qlink(0), -1);
    CHECK(r.count(Cmd::NudgeLock) == 2);
    r.release(step_pad(1));
    r.release(step_pad(9));
    // Turn with nothing held: the track parameter.
    r.clear();
    r.turn(qlink(0), 1);
    CHECK(r.count(Cmd::NudgeParam) == 1 && r.last(Cmd::NudgeParam)->param == 0);
}

static void test_clip() {
    Rig r;
    r.eng.view_mut().playing = 1;
    r.sync();
    r.tap(Control::Clip);
    CHECK(r.mode() == Mode::Clip);
    r.tap(pad(2, 1));                                          // column 1 = bank B, row 2 = pattern B3
    const Command* c = r.last(Cmd::QueuePattern);
    CHECK(c && c->a == 10);
    r.press(Control::Shift);
    r.tap(pad(0, 0));
    r.release(Control::Shift);
    CHECK(r.last(Cmd::SwitchPattern) && r.last(Cmd::SwitchPattern)->a == 0);
    // DELETE + pattern pad asks twice (D2): the first press arms (the pad flashes red fast, the
    // screen hears of it), the second within 3 s clears; releasing DELETE drops the arm.
    r.press(Control::Delete);
    r.tap(pad(3, 0));
    CHECK(r.count(Cmd::ClearPattern) == 0);
    CHECK(r.sv().del_armed == 1 && r.sv().del_armed_index == 3);
    {
        const SurfaceOut& o1 = r.frame();
        const Rgb a = o1.pads[3 * 8];
        r.wait(62);
        const SurfaceOut& o2 = r.frame();
        CHECK(!(a.r == o2.pads[3 * 8].r && a.g == o2.pads[3 * 8].g && a.b == o2.pads[3 * 8].b));
    }
    r.tap(pad(3, 0));
    CHECK(r.last(Cmd::ClearPattern) && r.last(Cmd::ClearPattern)->a == 3);
    CHECK(r.sv().del_armed == 0);
    r.tap(pad(4, 0));                                          // arm pattern A5, let DELETE go
    r.release(Control::Delete);
    CHECK(r.sv().del_armed == 0);
    r.press(Control::Delete);
    r.tap(pad(4, 0));                                          // armed again, not cleared
    r.wait(3100);
    r.tap(pad(4, 0));                                          // too late: armed again
    CHECK(r.count(Cmd::ClearPattern) == 1);
    r.tap(pad(4, 0));
    r.release(Control::Delete);
    CHECK(r.count(Cmd::ClearPattern) == 2 && r.last(Cmd::ClearPattern)->a == 4);
    // queued pattern pulses: its brightness changes over a beat
    r.clear();
    r.tap(pad(5, 0));
    const int p5 = 5 * 8;
    CHECK(r.eng.view().queued_pattern == 5);
    const Rgb a = r.frame().pads[p5];
    r.eng.advance(0.25);                                       // two sixteenths at 120 BPM
    r.sync();
    const Rgb b = r.frame().pads[p5];
    CHECK(a.b != b.b || a.r != b.r || a.g != b.g);
}

static void test_modes_latch_and_peek() {
    Rig r;
    r.tap(Control::Mixer);
    CHECK(r.mode() == Mode::Mixer && r.core.map().latched_mode() == Mode::Mixer);
    r.tap(Control::StepSeq);
    CHECK(r.mode() == Mode::StepSeq);
    r.press(Control::Mixer);                                   // hold = peek
    CHECK(r.mode() == Mode::Mixer);
    r.tap(pad(0, 2));                                          // a level pad while peeking
    CHECK(r.last(Cmd::SetLevel) && r.last(Cmd::SetLevel)->track == 2 && r.last(Cmd::SetLevel)->f > 0.99f);
    r.release(Control::Mixer);
    CHECK(r.mode() == Mode::StepSeq);
    // Long hold without using anything is a peek too.
    r.press(Control::Matrix);
    r.wait(700);
    r.release(Control::Matrix);
    CHECK(r.mode() == Mode::StepSeq);
    // LEDs: exactly one mode button full, and it is the mode's (orientation test, 08 §10).
    const Control mb[] = {Control::StepSeq, Control::Matrix, Control::Note, Control::Clip, Control::Mixer, Control::Master};
    const Mode mm[] = {Mode::StepSeq, Mode::Matrix, Mode::Note, Mode::Clip, Mode::Mixer, Mode::Master};
    for (int i = 0; i < 6; ++i) {
        r.tap(mb[i]);
        CHECK(r.mode() == mm[i]);
        const SurfaceOut& o = r.frame();
        int full = 0;
        for (Control c : mb) full += o.leds[uint16_t(c)] == Led::On;
        CHECK(full == 1 && o.leds[uint16_t(mb[i])] == Led::On);
    }
    // XYFX has no button [V:S18]: SHIFT + NAVIGATE reaches it [A61]; NAVIGATE blinks fast meanwhile.
    // SHIFT + MASTER does nothing (08 §4 removed it).
    r.press(Control::Shift);
    r.tap(Control::Master);
    r.release(Control::Shift);
    CHECK(r.mode() == Mode::Mixer || r.mode() == Mode::Master);   // unchanged
    r.press(Control::Shift);
    r.tap(Control::Navigate);
    r.release(Control::Shift);
    CHECK(r.mode() == Mode::XyFx);
    {
        int changes = 0;
        Led last = r.frame().leds[uint16_t(Control::Navigate)];
        for (int i = 0; i < 20; ++i) {
            r.wait(50);
            const Led l = r.frame().leds[uint16_t(Control::Navigate)];
            changes += l != last;
            last = l;
        }
        CHECK(changes >= 4);
    }
    r.tap(Control::StepSeq);
}

static void test_pads_keep_meaning_while_held() {
    Rig r;
    r.press(pad(7, 0), 90);                                    // a key in STEP SEQ (bottom row)
    CHECK(r.last(Cmd::NoteOn) && r.last(Cmd::NoteOn)->b == 90);
    const int note = r.last(Cmd::NoteOn)->a;
    r.tap(Control::Clip);                                      // mode change while the pad is held
    CHECK(r.mode() == Mode::StepSeq);
    r.release(pad(7, 0));
    CHECK(r.last(Cmd::NoteOff) && r.last(Cmd::NoteOff)->a == note);
    CHECK(r.count(Cmd::QueuePattern) == 0);
    CHECK(r.mode() == Mode::Clip);                             // applied after release
}

static void test_launch_column() {
    Rig r;
    r.press(launch(0));                                        // hold LAUNCH 1 + step 12 = length 12
    r.tap(step_pad(11));
    r.release(launch(0));
    CHECK(r.last(Cmd::SetTrackLength) && r.last(Cmd::SetTrackLength)->a == 12);
    CHECK(r.eng.view().tracks[0].length == 12);
    CHECK(r.count(Cmd::SetStep) == 0);
    r.press(launch(2));
    CHECK(r.last(Cmd::Fill) && r.last(Cmd::Fill)->a == 1);
    r.release(launch(2));
    CHECK(r.last(Cmd::Fill)->a == 0);
    r.press(launch(5));
    r.press(launch(6));
    CHECK(r.last(Cmd::BeatRepeat)->a == 16);
    r.release(launch(6));
    CHECK(r.last(Cmd::BeatRepeat)->a == 8);                    // back to the one still held
    r.release(launch(5));
    CHECK(r.last(Cmd::BeatRepeat)->a == 0);
    r.press(launch(3));                                        // hold scene A + Q-Link = scene edit
    r.turn(qlink(1), 2);
    r.release(launch(3));
    const Command* c = r.last(Cmd::SceneEditParam);
    CHECK(c && c->a == 0 && c->param == 1);
    CHECK(r.count(Cmd::Crossfader) == 0 && r.count(Cmd::SceneRecall) == 0);   // used: no snap
    r.tap(launch(4));                                          // tap scene B = recall B (stopped: at once)
    CHECK(r.last(Cmd::SceneRecall) && r.last(Cmd::SceneRecall)->a == 1 && r.last(Cmd::SceneRecall)->b == -1);
    CHECK(r.eng.view().crossfader == 1.f);
}

// PERF: a scene tap while playing waits for the launch-quantize line (08 §4); SHIFT + tap is now;
// SHIFT + ASSIGN A / B is the same (the owner, 2026-12-13: not the Force's "clear the side" [A62]);
// DELETE + ASSIGN clears.
static void test_scene_recall_quantized() {
    Rig r;
    r.tap(Control::Play);
    r.tap(launch(4));
    CHECK(r.last(Cmd::SceneRecall) && r.last(Cmd::SceneRecall)->a == 1 && r.last(Cmd::SceneRecall)->b == -1);
    CHECK(r.eng.view().scene_pending == 1 && r.eng.view().crossfader == 0.f);
    r.press(Control::Shift);
    r.tap(launch(3));
    r.release(Control::Shift);
    CHECK(r.last(Cmd::SceneRecall) && r.last(Cmd::SceneRecall)->a == 0 && r.last(Cmd::SceneRecall)->b == 0);
    CHECK(r.eng.view().scene_pending == 255);
    r.clear();
    r.press(Control::Shift);
    r.tap(Control::AssignB);
    r.release(Control::Shift);
    CHECK(r.last(Cmd::SceneRecall) && r.last(Cmd::SceneRecall)->a == 1 && r.last(Cmd::SceneRecall)->b == 0);
    CHECK(r.count(Cmd::SceneClear) == 0);
    r.press(Control::Delete);
    r.tap(Control::AssignB);
    r.release(Control::Delete);
    CHECK(r.last(Cmd::SceneClear) && r.last(Cmd::SceneClear)->a == 1);
}

// PERF: WARMTH on the master page's second bank (KNOBS), the eight master knobs untouched.
// WM7 (workflow review 2026-12-13): MASTER's bank 1 holds what is played (VOLUME, FILTER, ENERGY,
// TRANSPOSE, SWING, LOW, MID, HIGH), KNOBS flips to bank 2, the set-up (COMP, WARMTH, DLY TIME, DLY
// FDBK, REV SIZE, REV TONE, LOOP MIX, FX GLIDE); core/params.hpp kMasterKnobs.
static void test_master_bank_warmth() {
    Rig r;
    r.tap(Control::Master);
    r.turn(qlink(0), 1);                                       // Q1 VOLUME
    CHECK(r.last(Cmd::MasterNudge) && r.last(Cmd::MasterNudge)->param == kMVolume);
    r.turn(qlink(1), 1);                                       // Q2 FILTER
    CHECK(r.last(Cmd::MasterNudge)->param == kMFilter);
    r.turn(qlink(2), -3);                                      // Q3: ENERGY, clicks as turned
    CHECK(r.last(Cmd::Energy) && r.last(Cmd::Energy)->a == 1 && r.last(Cmd::Energy)->b == -3);
    r.turn(qlink(3), 4);                                       // Q4: TRANSPOSE, a semitone per two detents
    CHECK(r.last(Cmd::Transpose) && r.last(Cmd::Transpose)->a == 1 && r.last(Cmd::Transpose)->b == 2);
    r.press(Control::Shift);                                   // SHIFT + touch, let go: back to rest
    r.send(qlink(2), EventKind::Touch, 0);
    r.send(qlink(3), EventKind::Touch, 0);
    r.release(Control::Shift);
    r.send(qlink(2), EventKind::Untouch, 0);
    r.send(qlink(3), EventKind::Untouch, 0);
    CHECK(r.last(Cmd::Energy)->a == 2 && r.last(Cmd::Transpose)->a == 2);
    r.turn(qlink(4), 1);                                       // Q5 SWING
    CHECK(r.last(Cmd::MasterNudge)->param == kMSwing);
    r.clear();
    r.turn(qlink(5), 2);                                       // Q6: the kill EQ's LOW
    CHECK(r.last(Cmd::Master2Nudge) && r.last(Cmd::Master2Nudge)->param == kM2Low && r.count(Cmd::MasterNudge) == 0);
    r.turn(qlink(7), 2);                                       // Q8: HIGH
    CHECK(r.last(Cmd::Master2Nudge)->param == kM2High);
    r.tap(Control::Knobs);
    {
        const SurfaceOut& o = r.frame();
        CHECK(o.leds[int(Control::Knobs)] == Led::On);         // KNOBS LED: bank 2 (08 §5)
        for (int k = 0; k < 8; ++k) {                          // COMP WARMTH DLY TIME DLY FDBK REV SIZE REV TONE
            int px = 0;                                        // LOOP MIX FX GLIDE: every OLED named
            for (int y = 0; y < kOledH; ++y)
                for (int x = 0; x < kOledW / 8; ++x) px += __builtin_popcount(o.oled[k][y][x]);
            CHECK(px > 8);
        }
    }
    r.clear();
    r.turn(qlink(0), 1);                                       // Q1 COMP
    CHECK(r.last(Cmd::MasterNudge) && r.last(Cmd::MasterNudge)->param == kMComp);
    r.turn(qlink(1), 2);                                       // Q2 WARMTH
    CHECK(r.last(Cmd::Master2Nudge) && r.last(Cmd::Master2Nudge)->param == kM2Warmth && r.last(Cmd::Master2Nudge)->f > 0);
    CHECK(r.eng.view().master2[0].value > 0.3f);
    r.turn(qlink(5), 1);                                       // Q6 REV TONE
    CHECK(r.last(Cmd::MasterNudge)->param == kMReverbTone);
    r.turn(qlink(6), 1);                                       // Q7: the looper's mix
    CHECK(r.last(Cmd::PerfLooper) && r.last(Cmd::PerfLooper)->a == 3 && r.last(Cmd::PerfLooper)->f > 0);
    r.turn(qlink(7), 2);                                       // Q8: FX GLIDE, a value per two detents
    CHECK(r.last(Cmd::PerfGlide) && r.last(Cmd::PerfGlide)->a == 1);   // from the sim's 0 (OFF)
    r.frame();
    CHECK(r.core.surface_view().master_bank == 1);
    r.press(Control::Shift);                                   // SHIFT + touch: WARMTH back to the saved value (D4)
    r.send(qlink(1), EventKind::Touch, 0);
    r.release(Control::Shift);
    r.send(qlink(1), EventKind::Untouch, 0);
    CHECK(r.last(Cmd::RestoreMaster) && r.last(Cmd::RestoreMaster)->param == kM2Warmth && r.last(Cmd::RestoreMaster)->a == 1);
    for (int i = 0; i < 12; ++i) r.tap(Control::Knobs);       // RETURN A-D, MASTER FX 1-2 (FX4), GROUPS, GROUP INS 1-2 (FX11), MASTERING, SIDECHAIN (SN10), bank 1
    r.turn(qlink(6), -1);                                      // Q7: MID
    CHECK(r.last(Cmd::Master2Nudge) && r.last(Cmd::Master2Nudge)->param == kM2Mid);
    r.frame();
    CHECK(r.core.surface_view().master_bank == 0);
}

static void test_tracks_and_banks() {
    Rig r;
    r.tap(track_sel(2));
    CHECK(r.last(Cmd::SelectTrack) && r.last(Cmd::SelectTrack)->track == 2);
    CHECK(r.core.map().selected_track() == 2);
    r.tap(track_assign(4));                                    // assign row: MUTE by default
    CHECK(r.last(Cmd::SetMute) && r.last(Cmd::SetMute)->track == 4 && r.last(Cmd::SetMute)->a == 1);
    r.tap(track_assign(4));
    CHECK(r.last(Cmd::SetMute)->a == 0);
    r.tap(Control::Solo);
    r.tap(track_assign(1));
    CHECK(r.last(Cmd::SetSolo) && r.last(Cmd::SetSolo)->track == 1);
    r.press(Control::Mute);                                    // peek MUTE while SOLO is latched
    r.tap(track_assign(0));
    r.release(Control::Mute);
    CHECK(r.last(Cmd::SetMute)->track == 0);
    CHECK(r.core.map().assign() == Assign::Solo);
    r.tap(Control::Mute);
    // SHIFT + RIGHT at the last bank adds a bank and moves there once the engine has it.
    r.press(Control::Shift);
    r.tap(Control::Right);
    r.release(Control::Shift);
    CHECK(r.count(Cmd::AddBank) == 1);
    CHECK(r.eng.view().track_count == 16);
    CHECK(r.core.map().track_bank() == 1);
    r.tap(Control::Left);
    CHECK(r.core.map().track_bank() == 0);
    // DELETE + track select = clear track, on the second press (D2); its LED flashes while armed
    r.press(Control::Delete);
    r.tap(track_sel(0));
    CHECK(r.count(Cmd::ClearTrack) == 0 && r.sv().del_armed == 2);
    {
        const Led a = r.frame().leds[uint16_t(track_sel(0))];
        r.wait(62);
        CHECK(r.frame().leds[uint16_t(track_sel(0))] != a);
    }
    r.tap(track_sel(1));                                       // another target re-arms
    r.tap(track_sel(0));
    CHECK(r.count(Cmd::ClearTrack) == 0);
    r.tap(track_sel(0));
    r.release(Control::Delete);
    CHECK(r.last(Cmd::ClearTrack) && r.last(Cmd::ClearTrack)->track == 0 && r.count(Cmd::ClearTrack) == 1);
}

static void test_qlinks() {
    Rig r;
    // Acceleration (PL23): a slow count is 1/256, a fast burst moves up to 8/128, SHIFT is a tenth.
    r.turn(qlink(0), 1, 500);
    r.turn(qlink(0), 1, 500);
    const float slow = r.last(Cmd::NudgeParam)->f;
    CHECK(slow >= 0.5f / 128.f && slow < 0.52f / 128.f);
    // A steady turn at 50 counts/s (an ordinary hand turn on the Force) stays near 1/128.
    for (int i = 0; i < 12; ++i) r.turn(qlink(0), 1, 20);
    CHECK(r.last(Cmd::NudgeParam)->f < 1.2f / 128.f);
    r.wait(1200);
    // A steady turn at 300 counts/s builds up to the full 8x within a few ticks, never all at once.
    float prev = 0.f, fast = 0.f;
    bool rising = true;
    for (int i = 0; i < 40; ++i) {
        r.turn(qlink(0), 1, 3);
        fast = r.last(Cmd::NudgeParam)->f;
        rising = rising && fast >= prev;
        if (i == 1) CHECK(fast < 4.f / 128.f);
        prev = fast;
    }
    CHECK(rising && fast >= 7.9f / 128.f);
    // The other way: from rest, so a correction after a sweep is fine again.
    r.turn(qlink(0), -1, 10);
    CHECK(std::fabs(r.last(Cmd::NudgeParam)->f + 0.5f / 128.f) < 1e-6f);
    // Ticks of a slow turn that arrive in one USB read share a time stamp: no jump in the gain.
    r.wait(1200);
    for (int i = 0; i < 6; ++i) {
        r.turn(qlink(0), 1, 0);                                // same time as the next
        CHECK(r.last(Cmd::NudgeParam)->f < 1.f / 128.f);
        r.turn(qlink(0), 1, 200);
        CHECK(r.last(Cmd::NudgeParam)->f < 1.f / 128.f);
    }
    r.press(Control::Shift);
    r.wait(600);
    r.turn(qlink(0), 1, 500);
    CHECK(std::fabs(r.last(Cmd::NudgeParam)->f - 0.05f / 128.f) < 1e-6f);
    // SHIFT + touch, let go without a turn = back to the saved value (D4); with a step held =
    // clear that step's lock. It acts on the lift: every turn starts with a touch.
    r.send(qlink(3), EventKind::Touch, 0);
    CHECK(r.count(Cmd::RestoreParam) == 0);
    r.send(qlink(3), EventKind::Untouch, 0);
    CHECK(r.last(Cmd::RestoreParam) && r.last(Cmd::RestoreParam)->param == 3 && r.count(Cmd::ResetParam) == 0);
    // SHIFT held, then the knob grabbed and turned: a fine turn (G10), and no reset on the lift.
    const int restores = r.count(Cmd::RestoreParam);
    r.send(qlink(4), EventKind::Touch, 0);
    r.wait(600);
    r.turn(qlink(4), 1, 500);
    CHECK(r.last(Cmd::NudgeParam)->param == 4 && std::fabs(r.last(Cmd::NudgeParam)->f - 0.05f / 128.f) < 1e-6f);
    r.send(qlink(4), EventKind::Untouch, 0);
    CHECK(r.count(Cmd::RestoreParam) == restores);
    r.release(Control::Shift);
    r.press(step_pad(6));
    r.press(Control::Shift);
    r.send(qlink(5), EventKind::Touch, 0);
    r.release(Control::Shift);
    r.send(qlink(5), EventKind::Untouch, 0);
    r.release(step_pad(6));
    CHECK(r.last(Cmd::ClearLock) && r.last(Cmd::ClearLock)->step == 6 && r.last(Cmd::ClearLock)->param == 5);
    // The step let go before the knob: nothing (not the track's value instead of the lock).
    const int locks = r.count(Cmd::ClearLock), restores2 = r.count(Cmd::RestoreParam);
    r.press(step_pad(7));
    r.press(Control::Shift);
    r.send(qlink(5), EventKind::Touch, 0);
    r.release(Control::Shift);
    r.release(step_pad(7));
    r.send(qlink(5), EventKind::Untouch, 0);
    CHECK(r.count(Cmd::ClearLock) == locks && r.count(Cmd::RestoreParam) == restores2);
    // KNOBS cycles the bank; params follow.
    r.tap(Control::Knobs);
    r.turn(qlink(1), 1);
    CHECK(r.core.map().qlink_bank() == 1 && r.last(Cmd::NudgeParam)->param == 9);
    // Touch shows (G9): no command, OLED framed
    r.clear();
    r.send(qlink(2), EventKind::Touch, 0);
    CHECK(r.cmds.empty());
    const SurfaceOut& o = r.frame();
    CHECK(o.oled[2][12][0] & 0x80);                            // left edge of the frame
    // MIXER page: levels; MASTER page: master params
    r.tap(Control::Mixer);
    r.turn(qlink(3), 1);
    CHECK(r.last(Cmd::NudgeLevel) && r.last(Cmd::NudgeLevel)->track == 3);
    r.tap(Control::Master);
    r.turn(qlink(1), -1);                                      // WM7: Q2 FILTER
    CHECK(r.last(Cmd::MasterNudge) && r.last(Cmd::MasterNudge)->param == kMFilter && r.last(Cmd::MasterNudge)->f < 0);
}

static void test_transport_and_tempo() {
    Rig r;
    r.tap(Control::Play);
    CHECK(r.count(Cmd::Play) == 1 && r.eng.view().playing);
    r.tap(Control::Play);                                      // already playing: nothing
    CHECK(r.count(Cmd::Play) == 1);
    r.tap(Control::Stop);
    CHECK(r.last(Cmd::Stop)->a == 0);
    r.tap(Control::Stop);                                      // stop when stopped = to the top
    CHECK(r.last(Cmd::Stop)->a == 1);
    r.press(Control::Shift);
    r.tap(Control::Play);
    r.tap(Control::Undo);
    r.release(Control::Shift);
    CHECK(r.count(Cmd::PlayFromTop) == 1 && r.count(Cmd::Redo) == 1);
    r.tap(Control::Undo);
    CHECK(r.count(Cmd::Undo) == 1);
    // Tap tempo: every tap goes to the engine, which times them (test_engine_perform checks the BPM).
    r.wait(3000);
    for (int i = 0; i < 4; ++i) { r.send(Control::TapTempo, EventKind::Press, 127, 0); r.send(Control::TapTempo, EventKind::Release, 0, 500); }
    CHECK(r.count(Cmd::Tap) == 4 && r.count(Cmd::SetTempo) == 0);
    // Hold TAP + jog = tempo +-1 per detent; with SHIFT +-0.1
    r.press(Control::TapTempo);
    r.clear();
    r.turn(Control::Jog, 2);                 // the panel sends one CC per click [V:S18]: two nudges of 1
    float nudge = 0;
    for (const auto& c : r.cmds) if (c.type == Cmd::NudgeTempo) nudge += c.f;
    CHECK(r.count(Cmd::NudgeTempo) == 2 && nudge == 2.f);
    r.press(Control::Shift);
    r.turn(Control::Jog, -1);
    r.send(qlink(0), EventKind::Touch, 0);   // SHIFT + touch the tempo knob: the saved tempo (D4)
    r.send(qlink(0), EventKind::Untouch, 0);
    r.release(Control::Shift);
    r.release(Control::TapTempo);
    CHECK(r.last(Cmd::NudgeTempo) && std::fabs(r.last(Cmd::NudgeTempo)->f + 0.1f) < 1e-6f);
    CHECK(r.count(Cmd::RestoreTempo) == 1 && r.count(Cmd::RestoreParam) == 0);
    r.tap(Control::Rec);
    CHECK(r.last(Cmd::RecordArm)->a == 1);
    // STOP ALL: every track at the launch line, the transport keeps running; not a panic.
    r.clear();
    r.tap(Control::StopAll);
    CHECK(r.last(Cmd::StopAll) && r.last(Cmd::StopAll)->a == 1 && r.count(Cmd::Stop) == 0);
    // SHIFT + STOP ALL: the panic that keeps playing (LV33); no STOP ALL, no STOP.
    r.clear();
    r.press(Control::Shift);
    r.tap(Control::StopAll);
    r.release(Control::Shift);
    CHECK(r.count(Cmd::Panic) == 1 && r.count(Cmd::StopAll) == 0 && r.count(Cmd::Stop) == 0);
}

// The printed launch-quantize values on the track select row (SHIFT) [A63]; hold EDIT + track select
// = that track's settings, a tap of EDIT still opens the editor (G8); hold KNOBS + touch = bank n.
static void test_printed_labels() {
    Rig r;
    r.press(Control::Shift);
    r.clear();
    r.tap(track_sel(6));
    CHECK(r.last(Cmd::SetLaunchQuantize) && r.last(Cmd::SetLaunchQuantize)->a == 6);   // 1/8
    CHECK(r.count(Cmd::SelectTrack) == 0);
    {
        const SurfaceOut& o = r.frame();   // SHIFT held: the value in force is lit, the rest dim
        CHECK(o.leds[uint16_t(track_sel(6))] == Led::On && o.leds[uint16_t(track_sel(4))] == Led::Dim);
    }
    r.tap(track_sel(4));
    r.release(Control::Shift);
    CHECK(r.eng.view().launch_quantize == 4);
    // Mutes queue on that grid (b = -1).
    r.tap(Control::Play);
    r.clear();
    r.tap(track_assign(3));
    CHECK(r.last(Cmd::QueueMute) && r.last(Cmd::QueueMute)->b == -1);
    // EDIT: hold + track select 3 = track 3's settings; the release does not toggle the editor.
    r.press(Control::Edit);
    r.tap(track_sel(2));
    r.release(Control::Edit);
    CHECK(r.core.map().editor_open() && r.core.map().selected_track() == 2);
    r.tap(Control::Edit);   // a tap closes it
    CHECK(!r.core.map().editor_open());
    r.tap(Control::Edit);
    CHECK(r.core.map().editor_open());
    r.tap(Control::Edit);
    // SHIFT + CLIP: the selected track's settings.
    r.press(Control::Shift);
    r.tap(Control::Clip);
    r.release(Control::Shift);
    CHECK(r.core.map().editor_open() && r.mode() == Mode::StepSeq);
    r.tap(Control::Edit);
    // KNOBS: tap = next bank; hold + touch Q-Link 3 = bank 3.
    r.tap(Control::Knobs);
    CHECK(r.core.map().qlink_bank() == 1);
    r.press(Control::Knobs);
    r.send(qlink(3), EventKind::Touch, 0);
    r.send(qlink(3), EventKind::Untouch, 0);
    r.release(Control::Knobs);
    CHECK(r.core.map().qlink_bank() == 3);
    // SHIFT + NOTE: the note settings latched; turning Q-Link 3 moves the octave.
    r.press(Control::Shift);
    r.tap(Control::Note);
    r.release(Control::Shift);
    CHECK(r.core.map().knob_page() == step::KnobPage::NoteSettings && r.mode() == Mode::StepSeq);
    r.clear();
    r.turn(qlink(2), 2);
    CHECK(r.count(Cmd::NudgeParam) == 0);
    r.tap(Control::Matrix);   // a mode button closes it
    CHECK(r.core.map().knob_page() == step::KnobPage::Track);
    // LAUNCH (the pad-mode button) = the pattern grid [A62]; ASSIGN A = scene A [A62].
    r.tap(Control::LaunchMode);
    CHECK(r.mode() == Mode::Clip);
    r.clear();
    r.tap(Control::AssignA);
    CHECK(r.last(Cmd::SceneRecall) && r.last(Cmd::SceneRecall)->a == 0);
    r.tap(Control::StepSeq);
}

static void test_xy() {
    Rig r;
    r.press(Control::Shift);
    r.tap(Control::Navigate);
    r.release(Control::Shift);
    CHECK(r.mode() == Mode::XyFx);
    r.press(pad(0, 7));                                        // top right: x 1, y 1
    const Command* c = r.last(Cmd::XyFx);
    CHECK(c && c->a == 1 && c->f == 1.f && c->b == 1000);
    r.release(pad(0, 7));                                      // quick: latched
    CHECK(r.last(Cmd::XyFx)->a == 1 && r.eng.view().xy_on);
    r.tap(pad(0, 7));                                          // tap the latched point: off
    CHECK(r.last(Cmd::XyFx)->a == 0);
    r.press(pad(7, 0));
    r.wait(600);
    r.release(pad(7, 0));                                      // held: momentary
    CHECK(r.last(Cmd::XyFx)->a == 0);
}

static void test_note_mode_and_settings() {
    Rig r;
    r.tap(Control::Note);
    r.tap(pad(7, 0));                                          // bottom left = root, C3 = 48
    CHECK(r.last(Cmd::NoteOn) && r.last(Cmd::NoteOn)->a == 48);
    r.tap(pad(6, 0));                                          // one row up = a fourth in C major: F3
    CHECK(r.last(Cmd::NoteOn)->a == 53);
    r.press(Control::Note);                                    // hold NOTE + Q-Link 1 = scale
    r.turn(qlink(0), 2);
    r.release(Control::Note);
    CHECK(r.mode() == Mode::Note);
    r.tap(pad(7, 2));                                          // minor: third degree = Eb3
    CHECK(r.last(Cmd::NoteOn)->a == 51);
    CHECK(r.last(Cmd::KeySet) && r.last(Cmd::KeySet)->param == 0 && r.last(Cmd::KeySet)->b == 1);   // WM1: the project's key
    r.tap(Control::Up);
    r.tap(pad(7, 0));
    CHECK(r.last(Cmd::NoteOn)->a == 60);
    // WM1: a project opened in F minor: the pads play F minor (the view's key, not the last turn).
    r.eng.view_mut().key_root = 5;
    r.eng.view_mut().key_scale = 1;
    r.sync();
    r.tap(pad(7, 0));
    CHECK(r.last(Cmd::NoteOn)->a == 65);                       // octave 4 + F
    r.tap(pad(7, 2));
    CHECK(r.last(Cmd::NoteOn)->a == 68);                       // Ab
    // WM2: LAYOUT CHORDS: a row an octave of the key's degrees.
    r.press(Control::Note);
    r.turn(qlink(7), 4);                                       // KEYS -> DRUMS -> CHORDS
    r.release(Control::Note);
    r.tap(pad(7, 1));
    CHECK(r.last(Cmd::NoteOn)->a == 67);                       // the second degree: G
    r.tap(pad(6, 0));
    CHECK(r.last(Cmd::NoteOn)->a == 77);                       // a row up: F an octave up
    r.tap(pad(7, 7));
    CHECK(r.last(Cmd::NoteOn)->a == 77);                       // column 8: the root an octave up
    // SHIFT + TRANSPOSE (MASTER Q4): the harmony, FREE (the sim's view) -> IN KEY -> CLOSE, and back.
    r.tap(Control::Master);
    r.press(Control::Shift);
    r.turn(qlink(3), -1);                                      // already FREE: nothing
    CHECK(!r.last(Cmd::KeySet) || r.last(Cmd::KeySet)->param == 0);
    r.turn(qlink(3), 1);
    CHECK(r.last(Cmd::KeySet) && r.last(Cmd::KeySet)->param == 1 && r.last(Cmd::KeySet)->a == 1);
    r.turn(qlink(3), 1);
    CHECK(r.last(Cmd::KeySet)->a == 2);
    r.turn(qlink(3), 1);                                       // CLOSE is the end
    r.turn(qlink(3), -1);
    CHECK(r.last(Cmd::KeySet)->a == 1);
    r.release(Control::Shift);
    CHECK(r.count(Cmd::Transpose) == 0);
}

// WM6: MENU row 8 = FIND's categories; a function's pad points, again goes there.
static void test_find() {
    Rig r;
    r.tap(Control::Menu);
    r.tap(pad(7, 4));                                          // MASTER
    CHECK(r.mode() == Mode::Menu && r.sv().menu_page == 5 && r.sv().find_cat == 4);
    r.tap(pad(1, 2));                                          // its third function: ENERGY (MASTER, Q3)
    CHECK(r.sv().find_cursor == 2 && r.mode() == Mode::Menu);
    r.tap(pad(1, 2));                                          // again: go there
    CHECK(r.mode() == Mode::Master && r.sv().master_bank == 0);
    r.tap(Control::Menu);
    r.tap(pad(7, 4));
    r.turn(Control::Jog, 15);                                  // the jog: the last one, FX GLIDE (KNOBS, Q8)
    r.tap(Control::JogPush);
    CHECK(r.mode() == Mode::Master && r.sv().master_bank == 1);
    r.tap(Control::Menu);
    r.tap(pad(7, 0));                                          // TRACK: SELECT has no place to go
    r.tap(pad(1, 0));
    r.tap(pad(1, 0));
    CHECK(r.mode() == Mode::Menu);
    r.tap(pad(0, 4));                                          // SET LIST: row 8 is still FIND
    CHECK(r.sv().menu_page == 4);
    r.tap(pad(7, 1));
    CHECK(r.sv().menu_page == 5 && r.sv().find_cat == 1);
}

static void test_feedback_colours() {
    Rig r;
    r.eng.load_demo();
    r.sync();
    for (int i = 0; i < 10; ++i) { r.eng.advance(0.05); r.sync(); r.wait(50); }
    auto reddish = [](Rgb p) { return p.r > 40 && p.r > 4 * p.g && p.r > 4 * p.b; };
    const SurfaceOut& o = r.frame();
    int lit = 0, red = 0;
    for (const Rgb& p : o.pads) { lit += (p.r | p.g | p.b) != 0; red += reddish(p); }
    CHECK(lit > 20);
    CHECK(red == 0);                                           // red only for record and delete
    r.press(Control::Delete);
    red = 0;
    for (const Rgb& p : r.frame().pads) red += reddish(p);
    CHECK(red > 0);
    r.release(Control::Delete);
    // Every mode renders without leaving the panel dark.
    const Control modes[] = {Control::Matrix, Control::Note, Control::Clip, Control::Mixer, Control::Master, Control::Menu};
    for (Control m : modes) {
        r.tap(m);
        lit = 0;
        for (const Rgb& p : r.frame().pads) lit += (p.r | p.g | p.b) != 0;
        CHECK(lit >= 8);
    }
}

// Live pass 2: a step held on the screen where no pad shows it (NOTE mode) is a G1 target.
static void test_screen_step() {
    Rig r;
    r.tap(Control::Note);
    CHECK(r.mode() == Mode::Note);
    r.clear();
    r.send(Control::ScreenStep, EventKind::Press, 6);            // empty step: on at press
    CHECK(r.last(Cmd::SetStep) && r.last(Cmd::SetStep)->step == 6 && r.last(Cmd::SetStep)->a == 1);
    CHECK(r.core.map().held_steps() == (1u << 6));
    r.turn(qlink(1), 3);                                       // Q2 locks the held step
    const Command* c = r.last(Cmd::NudgeLock);
    CHECK(c && c->step == 6 && c->param == 1);
    r.clear();
    r.tap(pad(7, 0));                                          // a key sets the held step's note
    CHECK(r.last(Cmd::SetStepNote) && r.last(Cmd::SetStepNote)->step == 6);
    r.wait(600);
    r.send(Control::ScreenStep, EventKind::Release, 6);
    CHECK(r.core.map().held_steps() == 0);
    CHECK(r.count(Cmd::SetStep) == 0);                         // a hold never toggles off
    r.clear();
    r.send(Control::ScreenStep, EventKind::Press, 6);          // a short tap on a lit step: off
    r.send(Control::ScreenStep, EventKind::Release, 6);
    CHECK(r.last(Cmd::SetStep) && r.last(Cmd::SetStep)->a == 0);
}

// SHIFT + TAP TEMPO: the tempo page with the click (no METRONOME button [V:S18]) until SHIFT + TAP
// TEMPO again (or a mode) closes it.
static void test_click_settings() {
    Rig r;
    r.press(Control::Shift);
    r.tap(Control::TapTempo);
    r.release(Control::Shift);
    CHECK(r.core.map().knob_page() == step::KnobPage::Click);
    CHECK(r.count(Cmd::Metronome) == 0);
    r.clear();
    r.turn(qlink(0), -2);
    CHECK(r.last(Cmd::NudgeClickLevel) && r.last(Cmd::NudgeClickLevel)->f < 0.f);
    r.turn(qlink(1), -2);
    CHECK(r.last(Cmd::SetClickSound) && r.last(Cmd::SetClickSound)->a == 1);
    r.turn(qlink(2), 2);
    CHECK(r.last(Cmd::SetCountIn) && r.last(Cmd::SetCountIn)->a == 1);
    r.turn(qlink(3), 2);
    CHECK(r.last(Cmd::Metronome) && r.last(Cmd::Metronome)->a == 1);
    r.turn(qlink(4), 1);
    CHECK(r.last(Cmd::NudgeTempo) && r.last(Cmd::NudgeTempo)->f > 0.f);   // Q5 = tempo
    r.turn(qlink(6), 2);                                       // Q7 = CLICK OUT (LV26)
    CHECK(r.last(Cmd::ClickOut) && r.last(Cmd::ClickOut)->a == kClickOut34);
    r.clear();
    r.turn(qlink(6), -2);                                      // the view says MAIN: the left end
    CHECK(r.count(Cmd::ClickOut) == 0);
    r.turn(qlink(7), 2);                                       // Q8 = TEMPO GLIDE (LV29): OFF to 1 BAR
    CHECK(r.last(Cmd::TempoGlide) && r.last(Cmd::TempoGlide)->a == 1);
    r.clear();
    r.turn(qlink(7), -4);                                      // the view says OFF: the left end
    CHECK(r.count(Cmd::TempoGlide) == 0);
    CHECK(r.count(Cmd::NudgeParam) == 0 && r.count(Cmd::Tap) == 0);
    r.clear();
    r.press(Control::Shift);
    r.tap(Control::TapTempo);                                  // closes, does not toggle
    r.release(Control::Shift);
    CHECK(r.core.map().knob_page() == step::KnobPage::Track);
    CHECK(r.count(Cmd::Metronome) == 0);
    r.press(Control::Shift);
    r.tap(Control::TapTempo);
    r.release(Control::Shift);
    r.tap(Control::Mixer);                                     // a mode closes it too
    CHECK(r.core.map().knob_page() == step::KnobPage::Mixer);
}

// CLIP pads take the pattern's own colour.
static void test_clip_pattern_colour() {
    Rig r;
    r.tap(Control::Clip);
    r.eng.apply(Command{Cmd::SetPatternColour, 0, 0, 0, 2, 12, 0});
    r.eng.apply(Command{Cmd::SetStep, 0, 0, 0, 1, 0, 0});     // pattern 0 has content
    r.sync();
    const SurfaceOut& o = r.frame();
    const Rgb a3 = o.pads[2 * 8 + 0];                          // A3: column 0, row 2, empty: neutral
    CHECK(a3.r == a3.g && a3.g == a3.b);
    r.eng.apply(Command{Cmd::SwitchPattern, 0, 0, 0, 2, 0, 0});
    r.sync();
    const SurfaceOut& o2 = r.frame();
    const Rgb c = o2.pads[2 * 8 + 0];                          // A3 now playing: magenta-ish
    CHECK(c.r > c.g && c.b > c.g);
}

// Performance depth: the TRIG page on a held step, the jog's micro-timing, ARP tap / hold / latch,
// NAVIGATE's chain (hold + pattern = append, slot = jump, DELETE + slot = remove, chain pad).
static void test_performance_depth() {
    Rig r;
    for (int i = 0; i < 3; ++i) r.tap(Control::Knobs);        // bank TRIG
    r.press(step_pad(2));
    CHECK(r.core.map().knob_page() == step::KnobPage::Trig);
    r.clear();
    r.turn(qlink(3), 5);                                       // MICRO: one tick a detent
    const Command* c = r.last(Cmd::NudgeStepField);
    CHECK(c && c->step == 2 && c->param == int(StepField::Micro) && c->a == 5);
    r.turn(qlink(4), 4);                                       // COND: two detents a choice
    c = r.last(Cmd::NudgeStepField);
    CHECK(c && c->param == int(StepField::Cond) && c->a == 2);
    r.clear();
    r.turn(Control::Jog, -3);                                  // hold + jog = micro-timing, one per click
    c = r.last(Cmd::NudgeStepField);
    int micro = 0;
    for (const auto& x : r.cmds) if (x.type == Cmd::NudgeStepField && x.param == int(StepField::Micro)) micro += x.a;
    CHECK(c && c->param == int(StepField::Micro) && micro == -3);
    CHECK(r.eng.view().step_micro[2] == 2 && r.eng.view().step_cond[2] == 2);
    r.tap(Control::Knobs);                                     // second TRIG page: SLIDE ACCENT RAMP
    CHECK(r.core.map().trig_page() == 1 && r.core.map().qlink_bank() == 3);
    r.turn(qlink(2), 2);
    CHECK(r.last(Cmd::NudgeStepField)->param == int(StepField::RetrigRamp));
    r.press(Control::Shift);                                   // SHIFT + touch: the field back to plain
    r.send(qlink(2), EventKind::Touch, 0);
    r.release(Control::Shift);
    r.send(qlink(2), EventKind::Untouch, 0);
    CHECK(r.last(Cmd::SetStepField) && r.last(Cmd::SetStepField)->a == 0);
    r.wait(600);
    r.release(step_pad(2));
    CHECK(r.eng.view().tracks[0].trig_mask & (1u << 2));       // used: the trig stays
    r.tap(Control::Knobs);                                     // INSERT 1, INSERT 2 (FX4), then SOUND
    r.tap(Control::Knobs);
    r.tap(Control::Knobs);
    CHECK(r.core.map().qlink_bank() == 0 && r.core.map().trig_page() == 0);

    // ARP: tap toggles, hold opens the page (no toggle on release), SHIFT + ARP latches the page.
    r.clear();
    r.tap(Control::Arp);
    CHECK(r.last(Cmd::ArpToggle) && r.last(Cmd::ArpToggle)->a == 2 && r.eng.view().arp_on);
    r.press(Control::Arp);
    CHECK(r.core.map().knob_page() == step::KnobPage::Arp);
    r.turn(qlink(1), 4);                                       // RATE +2
    CHECK(r.last(Cmd::NudgeArpField) && r.last(Cmd::NudgeArpField)->param == int(ArpField::Rate) &&
          r.last(Cmd::NudgeArpField)->a == 2);
    r.wait(600);
    r.release(Control::Arp);
    CHECK(r.count(Cmd::ArpToggle) == 1 && r.eng.view().arp_on);
    CHECK(r.frame().leds[uint16_t(Control::Arp)] == Led::On);
    r.press(Control::Shift);
    r.tap(Control::Arp);
    r.release(Control::Shift);
    CHECK(r.core.map().knob_page() == step::KnobPage::Arp);   // latched: Q5 = latch
    r.turn(qlink(4), 2);
    CHECK(r.last(Cmd::SetArpField) && r.last(Cmd::SetArpField)->param == int(ArpField::Latch) &&
          r.last(Cmd::SetArpField)->a == 1);
    CHECK(r.count(Cmd::ArpToggle) == 1);
    r.press(Control::Shift);
    r.tap(Control::Arp);
    r.release(Control::Shift);
    CHECK(r.core.map().knob_page() == step::KnobPage::Track);

    // NAVIGATE: hold + pattern pads append; the chain pad turns playback on; slots jump.
    r.clear();
    r.tap(Control::Navigate);
    CHECK(r.mode() == Mode::Navigate);
    r.press(Control::Navigate);
    r.tap(pad(4, 0));
    r.tap(pad(4, 3));
    r.tap(pad(5, 1));                                          // B2 = pattern 9
    r.release(Control::Navigate);
    CHECK(r.mode() == Mode::Navigate && r.count(Cmd::ChainAppend) == 3);
    CHECK(r.eng.view().chain_len == 3 && r.eng.view().chain[1] == 3 && r.eng.view().chain[2] == 9);
    r.tap(pad(4, 2));                                          // NAVIGATE not held: queue A3, no append
    CHECK(r.count(Cmd::ChainAppend) == 3 && r.last(Cmd::QueuePattern) && r.last(Cmd::QueuePattern)->a == 2);
    r.tap(pad(7, 0));
    CHECK(r.eng.view().chain_on);
    r.tap(pad(0, 1));                                          // slot 2: jump at the end
    CHECK(r.last(Cmd::ChainJump) && r.last(Cmd::ChainJump)->a == 1 && r.last(Cmd::ChainJump)->b == 0);
    r.press(Control::Shift);
    r.tap(pad(0, 2));
    r.release(Control::Shift);
    CHECK(r.last(Cmd::ChainJump)->a == 2 && r.last(Cmd::ChainJump)->b == 1);
    r.press(Control::Delete);
    r.tap(pad(0, 0));
    r.release(Control::Delete);
    CHECK(r.last(Cmd::ChainDelete) && r.eng.view().chain_len == 2);
    // The pads: slots in their pattern's colour, empty slots near dark, the chain pad lit.
    const SurfaceOut& o = r.frame();
    const Rgb a = o.pads[0], e = o.pads[20], on = o.pads[56];
    CHECK(int(a.r) + a.g + a.b > 3 * (int(e.r) + e.g + e.b));
    CHECK(int(on.r) + on.g + on.b > 60);
    CHECK(r.frame().leds[uint16_t(Control::Navigate)] == Led::On);
    // LAUNCH 1 in NAVIGATE: chain playback on / off (SHIFT + NAVIGATE is XYFX now).
    CHECK(r.frame().leds[uint16_t(launch(0))] == Led::On);
    r.tap(launch(0));
    CHECK(!r.eng.view().chain_on && r.mode() == Mode::Navigate);
    CHECK(r.frame().leds[uint16_t(launch(0))] == Led::Dim);
    // DELETE + the chain pad clears the whole chain on the second press (D2); a slot stays one press.
    r.press(Control::Delete);
    r.tap(pad(7, 0));
    CHECK(r.count(Cmd::ChainClear) == 0 && r.sv().del_armed == 3);
    r.tap(pad(7, 0));
    r.release(Control::Delete);
    CHECK(r.count(Cmd::ChainClear) == 1 && r.eng.view().chain_len == 0);
}

// The song chain edited on the pads: hold a slot (empty or filled) and tap a pattern. A filled slot
// takes the pattern (COPY: it goes in before the slot instead); an empty slot puts the patterns
// tapped onto the chain's end, one after the other; none of it jumps when the slot is let go.
static void test_chain_slot_edit() {
    Rig r;
    r.tap(Control::Navigate);
    r.press(Control::Navigate);
    r.tap(pad(4, 0));
    r.tap(pad(4, 1));
    r.tap(pad(4, 2));                                          // A1 A2 A3
    r.release(Control::Navigate);
    CHECK(r.eng.view().chain_len == 3);
    r.clear();
    // Slot 2 held + A8 (pad row 5 column 8 = pattern 15): replaced, no jump on release.
    r.press(pad(0, 1));
    CHECK(r.sv().held_slot == 1);
    r.tap(pad(5, 7));
    CHECK(r.count(Cmd::ChainSet) == 1 && r.last(Cmd::ChainSet)->a == 1 && r.last(Cmd::ChainSet)->b == 15 &&
          r.last(Cmd::ChainSet)->param == 0);
    r.tap(pad(5, 6));                                          // the slot is still held: replaced again
    CHECK(r.count(Cmd::ChainSet) == 2 && r.eng.view().chain[1] == 14);
    r.release(pad(0, 1));
    CHECK(r.count(Cmd::ChainJump) == 0 && r.count(Cmd::QueuePattern) == 0 && r.count(Cmd::ChainAppend) == 0);
    CHECK(r.eng.view().chain_len == 3 && r.eng.view().chain[0] == 0 && r.eng.view().chain[2] == 2);
    CHECK(r.sv().held_slot == 255);
    // COPY with slot 1 held: the pattern goes in before it; the next goes in before the same slot.
    r.clear();
    r.press(pad(0, 0));
    r.press(Control::Copy);
    r.tap(pad(4, 4));                                          // A5 before A1
    r.tap(pad(4, 5));                                          // A6 after A5, still before A1
    r.release(Control::Copy);
    r.release(pad(0, 0));
    CHECK(r.count(Cmd::ChainSet) == 2 && r.last(Cmd::ChainSet)->param == 1 && r.last(Cmd::ChainSet)->a == 1);
    CHECK(r.eng.view().chain_len == 5 && r.eng.view().chain[0] == 4 && r.eng.view().chain[1] == 5 &&
          r.eng.view().chain[2] == 0 && r.eng.view().chain[3] == 14);
    CHECK(r.count(Cmd::ChainJump) == 0);
    // An empty slot held (slot 8, past the end): the lights say where a pattern lands; the patterns go
    // onto the end, one after the other, whichever empty slot was held.
    r.clear();
    const int before_lit = [&] { const Rgb x = r.frame().pads[5]; return int(x.r) + x.g + x.b; }();
    r.press(pad(0, 7));
    CHECK(r.sv().held_slot == 7);
    const Rgb x = r.frame().pads[5];
    CHECK(int(x.r) + x.g + x.b > 2 * before_lit);
    r.tap(pad(5, 0));
    r.tap(pad(5, 1));
    r.release(pad(0, 7));
    CHECK(r.count(Cmd::ChainSet) == 2 && r.count(Cmd::ChainAppend) == 0);
    CHECK(r.eng.view().chain_len == 7 && r.eng.view().chain[5] == 8 && r.eng.view().chain[6] == 9);
    CHECK(r.count(Cmd::ChainJump) == 0 && r.sv().held_slot == 255);
    // Past slot 32 the pads turn to the second page, so the slot just filled is on them.
    r.press(Control::Navigate);
    for (int i = r.eng.view().chain_len; i < 33; ++i) r.tap(pad(4, 0));
    r.release(Control::Navigate);
    CHECK(r.eng.view().chain_len == 33 && r.sv().chain_scroll == 32);
}

// Pad dynamics (surface-map): velocity source, pressure routes (keys -> track, repeat -> level,
// step pads ignored), commands only on change.
static void test_pad_dynamics() {
    Rig r;
    auto pressure = [&](Control c, int v) { r.send(c, EventKind::Pressure, v, 10); };
    auto count_route = [&](int route) {
        int n = 0;
        for (const auto& c : r.cmds) n += c.type == Cmd::PadPressure && c.a == route;
        return n;
    };
    // STEP SEQ: a step pad's pressure is ignored.
    r.press(step_pad(3));
    pressure(step_pad(3), 90);
    CHECK(r.count(Cmd::PadPressure) == 0);
    r.release(step_pad(3));
    // NOTE: the pad's own velocity by default (127 on the Force's firm press, 20 for a glancing one).
    r.tap(Control::Note);
    r.clear();
    r.press(pad(7, 0), 20);
    CHECK(r.last(Cmd::NoteOn) && r.last(Cmd::NoteOn)->b == 20);
    // Pressure follows the finger, on the selected track, route 0; equal values send nothing.
    pressure(pad(7, 0), 127);
    const Command* c = r.last(Cmd::PadPressure);
    CHECK(c && c->a == 0 && c->track == 0 && c->b == 0 && std::fabs(c->f - 1.f) < 1e-6f);
    pressure(pad(7, 0), 127);
    CHECK(r.count(Cmd::PadPressure) == 1);
    pressure(pad(7, 0), 64);
    CHECK(r.last(Cmd::PadPressure)->f < 0.51f && r.last(Cmd::PadPressure)->f > 0.50f);
    // A chord: the hardest finger wins; lifting it hands over to the next.
    r.press(pad(7, 1), 127);
    pressure(pad(7, 1), 100);
    CHECK(std::fabs(r.last(Cmd::PadPressure)->f - 100.f / 127.f) < 1e-6f);
    r.release(pad(7, 1));
    CHECK(std::fabs(r.last(Cmd::PadPressure)->f - 64.f / 127.f) < 1e-6f);
    r.release(pad(7, 0));
    c = r.last(Cmd::PadPressure);
    CHECK(c && c->a == 0 && c->b == 1);                        // at rest
    CHECK(count_route(1) == 0);                                // no repeat held: no level
    // Beat repeat held: a key's pressure also sets the repeat level; the last repeat up frees it.
    r.press(launch(6));
    r.press(pad(7, 2), 127);
    pressure(pad(7, 2), 30);
    c = r.last(Cmd::PadPressure);
    CHECK(c && c->a == 1 && std::fabs(c->f - 30.f / 127.f) < 1e-6f);
    r.release(launch(6));
    c = r.last(Cmd::PadPressure);
    CHECK(c && c->a == 1 && c->b == 1);
    r.release(pad(7, 2));
    // NOTE held + Q-Link 4: fixed velocity; Q-Link 5: pressure amount of the selected track.
    CHECK(r.core.map().fixed_velocity() == 0);
    r.press(Control::Note);
    r.turn(qlink(3), 2);
    CHECK(r.core.map().fixed_velocity() == 127);
    r.turn(qlink(4), -40);
    c = r.last(Cmd::SetPressureAmount);
    CHECK(c && c->track == 0 && c->f < 0.4f && std::fabs(c->f - r.core.map().pressure_amount(0)) < 1e-6f);
    const SurfaceOut& o = r.frame();
    bool lit = false;
    for (int y = 0; y < 32 && !lit; ++y)
        for (int x = 0; x < 16; ++x) lit = lit || o.oled[4][y][x];
    CHECK(lit);                                                 // the PRESSURE knob is drawn
    r.release(Control::Note);
    r.press(pad(7, 0), 20);
    CHECK(r.last(Cmd::NoteOn)->b == 127);
    r.release(pad(7, 0));
}

// STEP depth: steps copy across tracks. MATRIX: COPY + source pad, then destination pads on any
// track (G6). STEP SEQ: COPY + step, jog to another track, step: the source keeps its track.
static void test_copy_steps_across_tracks() {
    Rig r;
    r.tap(step_pad(2));                                        // track 1, step 3 on
    r.tap(Control::Matrix);
    CHECK(r.mode() == Mode::Matrix);
    r.clear();
    r.press(Control::Copy);
    r.tap(pad(0, 2));                                          // source: track 1, step 3
    CHECK(r.count(Cmd::CopyStepTo) == 0 && r.count(Cmd::SetStep) == 0);
    r.tap(pad(3, 5));                                          // track 4, step 6
    r.tap(pad(5, 7));                                          // track 6, step 8
    r.release(Control::Copy);
    CHECK(r.count(Cmd::CopyStepTo) == 2);
    const Command* c = r.last(Cmd::CopyStepTo);
    CHECK(c && c->track == 0 && c->step == 2 && c->a == 5 && c->b == 7);
    CHECK(r.eng.view().tracks[3].trig_mask & (1u << 5));
    CHECK(r.eng.view().tracks[5].trig_mask & (1u << 7));
    CHECK(r.count(Cmd::SetStep) == 0 && r.count(Cmd::ToggleStep) == 0);   // COPY never toggles
    // G7: SELECT + a MATRIX pad holds the step without toggling it; a Q-Link then locks it (G1).
    r.clear();
    r.press(Control::Select);
    r.press(pad(2, 4));                                        // track 3, step 5: empty
    CHECK(r.core.map().held_steps() == (1ull << 4));
    r.turn(qlink(0), 2);
    r.release(pad(2, 4));
    r.release(Control::Select);
    CHECK(r.count(Cmd::SetStep) == 0 && r.count(Cmd::ToggleStep) == 0 && r.count(Cmd::ClearStep) == 0);
    CHECK(r.count(Cmd::NudgeLock) >= 1);
    // STEP SEQ: same-track copy stays CopyStep; another track selected while COPY is held pastes there.
    r.tap(Control::StepSeq);
    r.clear();
    r.press(Control::Copy);
    r.tap(step_pad(2));
    r.tap(step_pad(4));
    CHECK(r.count(Cmd::CopyStep) == 1 && r.count(Cmd::CopyStepTo) == 0);
    r.turn(Control::Jog, 1);                                   // select track 2
    r.tap(step_pad(9));
    r.release(Control::Copy);
    c = r.last(Cmd::CopyStepTo);
    CHECK(c && c->track == 0 && c->step == 2 && c->a == 1 && c->b == 9);
    CHECK(r.eng.view().tracks[1].trig_mask & (1u << 9));
}

// 11 §4 item 6 (D6): STOP ALL pressed again while it waits for the line cancels it; once landed a
// press arms it again.
static void test_stop_all_cancel() {
    Rig r;
    r.tap(Control::Play);
    r.clear();
    r.tap(Control::StopAll);
    CHECK(r.last(Cmd::StopAll) && r.last(Cmd::StopAll)->a == 1 && r.eng.view().stop_all_pending);
    r.tap(Control::StopAll);
    CHECK(r.count(Cmd::StopAll) == 2 && r.last(Cmd::StopAll)->a == 0 && !r.eng.view().stop_all_pending);
    r.tap(Control::StopAll);
    CHECK(r.count(Cmd::StopAll) == 3 && r.last(Cmd::StopAll)->a == 1 && r.eng.view().stop_all_pending);
}

// 11 §4 item 11: DELETE + MUTE unmutes every track at the launch line, DELETE + SOLO clears every
// solo; the assign row keeps its function; stopped, it lands at once.
// The two track rows are RGB (check 12, UI14): the selected track bright on the select row, the
// others low in their colour; on the assign row muted orange, soloed blue, the current function's
// state full, the other's low.
static void test_track_rows_colour() {
    Rig r;
    r.tap(track_sel(2));
    r.tap(track_assign(1));                        // stopped: mute 2 at once
    r.tap(Control::Solo);
    r.tap(track_assign(4));                        // solo 5
    auto sum = [](Rgb c) { return int(c.r) + c.g + c.b; };
    {
        const SurfaceOut& o = r.frame();
        CHECK(sum(o.rows[2]) > 2 * sum(o.rows[0]) && sum(o.rows[0]) > 0);        // selected: bright
        CHECK(o.rows[8 + 4].b > o.rows[8 + 4].r && o.rows[8 + 4].b > o.rows[8 + 4].g);   // soloed: blue
        CHECK(o.rows[8 + 1].r > o.rows[8 + 1].g && o.rows[8 + 1].r > o.rows[8 + 1].b);   // muted: orange
        CHECK(o.rows[8 + 0].g > o.rows[8 + 0].r);                                       // audible: green
        CHECK(sum(o.rows[8 + 4]) > sum(o.rows[8 + 1]));   // SOLO shown: solos full, mutes low
    }
    r.tap(Control::Mute);
    {
        const SurfaceOut& o = r.frame();
        CHECK(sum(o.rows[8 + 1]) > sum(o.rows[8 + 4]));   // MUTE shown: mutes full, solos low
    }
    r.tap(track_sel(5));
    {
        const SurfaceOut& o = r.frame();
        CHECK(sum(o.rows[5]) > 2 * sum(o.rows[2]));      // the highlight follows the selection
    }
}

static void test_clear_mutes_and_solos() {
    Rig r;
    r.tap(track_assign(1));
    r.tap(track_assign(4));
    r.tap(Control::Solo);
    r.tap(track_assign(2));
    r.tap(Control::Mute);
    CHECK(r.eng.view().tracks[1].mute && r.eng.view().tracks[4].mute && r.eng.view().tracks[2].solo);
    r.tap(Control::Play);
    r.tap(track_assign(6));                       // playing: track 7's mute waits for the line
    CHECK(r.eng.view().pending_mute == (1ull << 6));
    r.clear();
    r.press(Control::Delete);
    r.tap(Control::Mute);
    r.release(Control::Delete);
    // One command (one toast): 2 and 5 flip off at the line; 7's pending mute is cancelled
    CHECK(r.count(Cmd::ClearMutes) == 1 && r.count(Cmd::QueueMute) == 0 && r.count(Cmd::SetMute) == 0);
    CHECK(r.last(Cmd::ClearMutes)->a == 0 && r.last(Cmd::ClearMutes)->b == -1);
    CHECK(r.eng.view().pending_mute == ((1ull << 1) | (1ull << 4)));
    CHECK(r.core.map().pending_mutes() == ((1ull << 1) | (1ull << 4)));
    CHECK(r.core.map().assign() == Assign::Mute);
    r.tap(Control::Stop);                         // stopped: at once
    r.clear();
    r.press(Control::Delete);
    r.tap(Control::Solo);
    r.release(Control::Delete);
    CHECK(r.count(Cmd::ClearMutes) == 1 && r.last(Cmd::ClearMutes)->a == 1 && r.last(Cmd::ClearMutes)->b == 0);
    CHECK(!r.eng.view().tracks[2].solo && !r.core.map().solo_target(2) && r.core.map().assign() == Assign::Mute);
}

// Any press is published for the overlays: SurfaceView.last_control and press_seq.
static void test_last_press() {
    Rig r;
    const uint32_t s0 = r.sv().press_seq;
    r.tap(Control::Undo);
    CHECK(r.sv().last_control == uint16_t(Control::Undo) && r.sv().press_seq == s0 + 1);
    r.tap(pad(2, 3));
    CHECK(r.sv().last_control == uint16_t(pad(2, 3)) && r.sv().press_seq == s0 + 2);
    r.turn(qlink(1), 2);                          // a turn is not a press
    r.tap(Control::Undo);                         // the same key again: a new press
    CHECK(r.sv().last_control == uint16_t(Control::Undo) && r.sv().press_seq == s0 + 3);
}

// MASTER pads (the STRATA port): row 1 kills (hold, SHIFT latch) and loops, rows 2-3 the effects
// (hold, SHIFT latch, a second pad takes over), rows 4-8 the XY field.
// The PERFORM bank and 8 scenes (the STRATA port): hold KNOBS + touch Q-Link 8 opens it, its
// knobs turn macros, SHIFT + touch rests one, DELETE + touch clears one, SHIFT + KNOBS learns
// (and again ends); a held scene + pads 1-8 picks the stored scene at that side.
static void test_perform_bank() {
    Rig r;
    r.press(Control::Knobs);
    r.send(qlink(7), EventKind::Touch, 0);
    r.release(Control::Knobs);
    CHECK(r.core.map().knob_page() == step::KnobPage::Perform);
    r.clear();
    r.turn(qlink(2), 3);
    const Command* c = r.last(Cmd::MacroSet);
    CHECK(c && c->a == 2 && c->b == 1 && c->f > 0.f);
    CHECK(r.count(Cmd::NudgeParam) == 0);
    CHECK(r.eng.view().macro_pos[2] > 0.f);
    r.press(Control::Shift);                                   // SHIFT + touch: rest
    r.send(qlink(2), EventKind::Touch, 0);
    r.release(Control::Shift);
    r.send(qlink(2), EventKind::Untouch, 0);
    c = r.last(Cmd::MacroSet);
    CHECK(c && c->a == 2 && c->b == 0 && c->f == 0.f);
    r.press(Control::Delete);                                  // DELETE + touch: clear macro 6
    r.send(qlink(5), EventKind::Touch, 0);
    r.release(Control::Delete);
    CHECK(r.last(Cmd::MacroClear) && r.last(Cmd::MacroClear)->a == 5);
    // Learn: SHIFT + KNOBS learns the macro last touched (6); the Q-Links address the page again.
    r.press(Control::Shift);
    r.tap(Control::Knobs);
    r.release(Control::Shift);
    c = r.last(Cmd::MacroLearn);
    CHECK(c && c->a == 1 && c->b == 5);
    CHECK(r.core.map().knob_page() == step::KnobPage::Track);
    r.turn(qlink(0), 2);
    CHECK(r.last(Cmd::NudgeParam) != nullptr);
    r.press(Control::Shift);                                   // again: done
    r.tap(Control::Knobs);
    r.release(Control::Shift);
    CHECK(r.last(Cmd::MacroLearn)->a == 0 && r.eng.view().macro_learn == -1);
    // KNOBS on PERFORM goes back to the bank it left.
    r.press(Control::Knobs);
    r.send(qlink(7), EventKind::Touch, 0);
    r.release(Control::Knobs);
    CHECK(r.core.map().knob_page() == step::KnobPage::Perform);
    r.tap(Control::Knobs);
    CHECK(r.core.map().knob_page() == step::KnobPage::Track && r.core.map().qlink_bank() == 0);

    // Scenes: hold B, tap pad 6 = stored scene 6 at B; the release does not recall B.
    r.clear();
    r.press(launch(4));
    r.tap(pad(0, 5));
    r.release(launch(4));
    c = r.last(Cmd::ScenePick);
    CHECK(c && c->a == 1 && c->b == 5 && c->param == 0);
    CHECK(r.count(Cmd::SceneRecall) == 0 && r.eng.view().scene_ab[1] == 5);
    r.press(launch(3));                                        // SHIFT: now
    r.press(Control::Shift);
    r.tap(pad(0, 2));
    r.release(Control::Shift);
    r.release(launch(3));
    c = r.last(Cmd::ScenePick);
    CHECK(c && c->a == 0 && c->b == 2 && c->param == 1);
    r.clear();
    r.tap(pad(0, 2));                                          // no scene held: the page's pad
    CHECK(r.count(Cmd::ScenePick) == 0);
}

// Note repeat and the fuller beat repeat (the STRATA port): NOTE's LAUNCH 1 latches note repeat
// (hold = while held), keys then roll and let go with NoteRepeat; LAUNCH 2 steps the rate; SHIFT +
// a repeat button pitches it down; a held repeat + LEFT / RIGHT walks its rate through the triplets.
static void test_note_and_beat_repeat() {
    Rig r;
    r.tap(Control::Note);
    CHECK(r.mode() == Mode::Note);
    r.tap(launch(0));                                          // tap: latched
    r.clear();
    r.press(pad(7, 0));
    const Command* c = r.last(Cmd::NoteRepeat);
    CHECK(c && c->param == 1 && r.count(Cmd::NoteOn) == 0);
    r.release(pad(7, 0));
    CHECK(r.last(Cmd::NoteRepeat)->param == 0 && r.count(Cmd::NoteOff) == 0);
    r.tap(launch(0));                                          // tap again: off
    r.clear();
    r.tap(pad(7, 0));
    CHECK(r.count(Cmd::NoteOn) == 1 && r.count(Cmd::NoteRepeat) == 0);
    r.press(launch(0));                                        // hold: rolls while held, no latch
    r.tap(pad(7, 1));
    r.wait(600);
    r.release(launch(0));
    CHECK(r.count(Cmd::NoteRepeat) == 2);
    r.clear();
    r.tap(pad(7, 1));
    CHECK(r.count(Cmd::NoteRepeat) == 0);
    r.tap(launch(1));                                          // rate faster; SHIFT: slower
    CHECK(r.last(Cmd::RepeatRate) && r.last(Cmd::RepeatRate)->param == 1 && r.last(Cmd::RepeatRate)->a == 1);
    r.press(Control::Shift);
    r.tap(launch(1));
    r.release(Control::Shift);
    CHECK(r.last(Cmd::RepeatRate)->a == -1);

    // Beat repeat: SHIFT = pitched down; held + RIGHT = faster (1/16 -> 1/16T), LEFT back.
    r.clear();
    r.press(Control::Shift);
    r.press(launch(6));
    r.release(Control::Shift);
    c = r.last(Cmd::BeatRepeat);
    CHECK(c && c->a == 16 && c->b == 1);
    r.tap(Control::Right);
    c = r.last(Cmd::BeatRepeat);
    CHECK(c && c->a == 24 && c->b == 1);
    r.tap(Control::Left);
    r.tap(Control::Left);
    CHECK(r.last(Cmd::BeatRepeat)->a == 12);
    r.release(launch(6));
    CHECK(r.last(Cmd::BeatRepeat)->a == 0);
    r.clear();
    r.tap(Control::Right);                                     // no repeat held: the arrows' own job
    CHECK(r.count(Cmd::BeatRepeat) == 0);
}

static void test_master_perf_pads() {
    Rig r;
    r.tap(Control::Master);
    CHECK(r.mode() == Mode::Master);
    r.clear();
    r.press(pad(0, 2));                                        // KILL LOW while held
    CHECK(r.last(Cmd::KillEq) && r.last(Cmd::KillEq)->a == 1 && r.last(Cmd::KillEq)->b == 1);
    r.release(pad(0, 2));
    CHECK(r.last(Cmd::KillEq)->a == 1 && r.last(Cmd::KillEq)->b == 0 && r.count(Cmd::KillEq) == 2);
    r.press(Control::Shift);                                   // SHIFT: latch MID
    r.press(pad(0, 3));
    r.release(pad(0, 3));
    r.release(Control::Shift);
    CHECK(r.count(Cmd::KillEq) == 3 && r.last(Cmd::KillEq)->a == 2 && r.last(Cmd::KillEq)->b == 1);
    r.press(Control::Shift);                                   // SHIFT again: off
    r.tap(pad(0, 3));
    r.release(Control::Shift);
    CHECK(r.count(Cmd::KillEq) == 4 && r.last(Cmd::KillEq)->b == 0);
    r.press(Control::Shift);                                   // latched HIGH, then a plain tap ends it
    r.tap(pad(0, 4));
    r.release(Control::Shift);
    r.tap(pad(0, 4));
    CHECK(r.last(Cmd::KillEq)->a == 4 && r.last(Cmd::KillEq)->b == 0);
    r.clear();
    r.tap(pad(0, 0));                                          // row 1 column 1: JAM REC (WM10)
    CHECK(r.count(Cmd::JamRec) == 1 && r.last(Cmd::JamRec)->a == 1);
    r.press(Control::Shift);                                   // SHIFT + it: stop
    r.tap(pad(0, 0));
    r.release(Control::Shift);
    CHECK(r.count(Cmd::JamRec) == 2 && r.last(Cmd::JamRec)->a == 0);
    // RESAMPLE (SM2): SHIFT + MASTER opens its page; there row 3 column 3 takes into the selected
    // track and column 4 drops the take (WM10: CLIP's shape). Closed, the pads are MUTATE and GEN again (20).
    r.press(Control::Shift);
    r.tap(Control::Master);
    r.release(Control::Shift);
    CHECK(r.core.map().knob_page() == step::KnobPage::Resample);
    r.tap(pad(2, 2));
    CHECK(r.count(Cmd::Resample) == 1 && r.last(Cmd::Resample)->a == 1 && r.last(Cmd::Resample)->track == 0);
    CHECK(r.count(Cmd::Mutate) == 0);
    r.tap(pad(2, 3));
    CHECK(r.count(Cmd::Resample) == 2 && r.last(Cmd::Resample)->a == 2);
    CHECK(r.count(Cmd::Generate) == 0);
    r.turn(qlink(0), 2);                                       // Q1 SOURCE: one along
    const Command* rs = r.last(Cmd::ResampleSet);
    CHECK(rs && rs->param == kResampleSource && rs->a == 1 && rs->b == 1);
    r.turn(qlink(1), -4);                                      // Q2 LENGTH: two back
    rs = r.last(Cmd::ResampleSet);
    CHECK(rs && rs->param == kResampleLength && rs->a == -2 && rs->b == 1);
    r.turn(qlink(2), 1);                                       // Q3 START: half a value, nothing yet
    CHECK(r.last(Cmd::ResampleSet)->param == kResampleLength);
    r.turn(qlink(2), 1);
    CHECK(r.last(Cmd::ResampleSet)->param == kResampleStart && r.last(Cmd::ResampleSet)->a == 1);
    r.press(Control::Shift);
    r.tap(Control::Master);
    r.release(Control::Shift);
    CHECK(r.core.map().knob_page() == step::KnobPage::Master);
    r.tap(pad(2, 2));                                          // page closed: MUTATE
    CHECK(r.count(Cmd::Resample) == 2 && r.count(Cmd::Mutate) == 1);
    // SAMPLE EDIT (SM25, 32 §4): SHIFT + EDIT opens its page; Q1 EDIT, Q2 AMOUNT, Q3 CHOP BY take a
    // value per two detents; the jog push runs the operation on the selected track (zone 1);
    // closed, the push is the plain confirm and the same press closes the page.
    r.clear();
    r.press(Control::Shift);
    r.tap(Control::Edit);
    r.release(Control::Shift);
    CHECK(r.core.map().knob_page() == step::KnobPage::SampleEdit && r.core.map().settings_latched());
    r.turn(qlink(0), 4);
    CHECK(r.last(Cmd::SampleEditSet) && r.last(Cmd::SampleEditSet)->param == kEdOp && r.last(Cmd::SampleEditSet)->a == 2 &&
          r.last(Cmd::SampleEditSet)->b == 1);
    r.turn(qlink(1), -2);
    CHECK(r.last(Cmd::SampleEditSet)->param == kEdAmount && r.last(Cmd::SampleEditSet)->a == -1);
    r.turn(qlink(2), 2);
    CHECK(r.last(Cmd::SampleEditSet)->param == kEdChop && r.last(Cmd::SampleEditSet)->a == 1);
    r.turn(qlink(3), 2);                                       // Q4 only shows the answer
    CHECK(r.count(Cmd::SampleEditSet) == 3);
    CHECK(r.count(Cmd::SampleEdit) == 0);
    r.tap(Control::JogPush);
    CHECK(r.count(Cmd::SampleEdit) == 1 && r.last(Cmd::SampleEdit)->a == -1);
    r.press(Control::Shift);
    r.tap(Control::Edit);
    r.release(Control::Shift);
    CHECK(r.core.map().knob_page() == step::KnobPage::Master || r.core.map().knob_page() == step::KnobPage::Track);
    r.tap(Control::JogPush);
    CHECK(r.count(Cmd::SampleEdit) == 1);                      // page closed: no edit
    r.press(Control::Delete);                                  // and revert it
    r.tap(pad(2, 2));
    r.release(Control::Delete);
    CHECK(r.core.map().knob_page() == step::KnobPage::Master);

    r.tap(pad(1, 3));                                          // LOOP 2 bars
    CHECK(r.last(Cmd::PerfLooper) && r.last(Cmd::PerfLooper)->a == 1 && r.last(Cmd::PerfLooper)->b == 2);

    r.clear();
    r.press(pad(0, 6));                                        // LP SWEEP while held, gliding in
    const Command* c = r.last(Cmd::PerfFx);
    CHECK(c && c->a == 1 && c->b == 127 && c->param == 1);
    r.release(pad(0, 6));
    c = r.last(Cmd::PerfFx);
    CHECK(c && c->a == 1 && c->b == 0 && c->param == 1);
    r.tap(pad(5, 7));                                          // column 8 row 6: slot 14 GATE (MORPH skipped)
    CHECK(r.count(Cmd::PerfFx) == 4 && r.cmds[r.cmds.size() - 2].a == 14);
    r.clear();
    r.press(pad(0, 6));                                        // a second pad takes over; the first's
    r.press(pad(1, 6));                                        // release lets nothing go
    r.release(pad(0, 6));
    CHECK(r.count(Cmd::PerfFx) == 2 && r.last(Cmd::PerfFx)->a == 2 && r.last(Cmd::PerfFx)->b == 127);
    r.release(pad(1, 6));
    CHECK(r.count(Cmd::PerfFx) == 3 && r.last(Cmd::PerfFx)->a == 2 && r.last(Cmd::PerfFx)->b == 0);
    r.press(Control::Shift);                                   // SHIFT: latch HP RISER (slot 3)
    r.tap(pad(2, 6));
    r.release(Control::Shift);
    CHECK(r.count(Cmd::PerfFx) == 4 && r.last(Cmd::PerfFx)->a == 3 && r.last(Cmd::PerfFx)->b == 127);
    r.press(Control::Shift);                                   // again: off
    r.tap(pad(2, 6));
    r.release(Control::Shift);
    CHECK(r.count(Cmd::PerfFx) == 5 && r.last(Cmd::PerfFx)->a == 3 && r.last(Cmd::PerfFx)->b == 0);

    r.clear();                                                 // WM10: no XY on MASTER (XYFX has it)
    r.tap(pad(3, 7));
    r.tap(pad(7, 0));
    CHECK(r.count(Cmd::XyFx) == 0);
    r.frame();                                                 // the pads render
}

// LV28: CLIP's live layout. Columns 1-2 the bank of 16 patterns; columns 3-8 MASTER's kills,
// loops and effects with MASTER's gestures (WM10: MASTER uses the same places); JAM REC only on MASTER. "Start in CLIP" from
// the view opens CLIP once; Q8 of the tempo page (SHIFT + TAP TEMPO) sets it.
static void test_clip_live_layout() {
    using step::clip_master_pad;
    // The map: kills row 1 columns 3-5, loops row 2 columns 3-6, effects columns 7-8 rows 1-7.
    CHECK(clip_master_pad(2) == 0 && clip_master_pad(4) == 2 && clip_master_pad(5) == step::kThrowPad);
    CHECK(clip_master_pad(10) == 4 && clip_master_pad(13) == 7 && clip_master_pad(14) == 9);
    CHECK(clip_master_pad(6) == 8 && clip_master_pad(54) == 14 && clip_master_pad(7) == 15 && clip_master_pad(55) == 21);
    CHECK(clip_master_pad(62) == -1 && clip_master_pad(0) == -1 && clip_master_pad(9) == -1 && clip_master_pad(40) == -1);
    int seen = 0;
    for (int n = 0; n < 64; ++n)
        if (clip_master_pad(n) >= 0) { CHECK(clip_master_pad(n) != 3); ++seen; }   // never JAM REC
    CHECK(seen == 3 + 4 + 14 + 2 + 1 + 3);   // + MUTATE and GEN, row 3 columns 3-4 (docs/concept/20), THROW (WM16), LOCK, LIVE RND, EUCLID (41 §9)
    CHECK(clip_master_pad(18) == 22 && clip_master_pad(19) == 23);

    Rig r;
    r.tap(Control::Clip);
    r.clear();
    r.press(pad(0, 2));                                        // KILL LOW while held
    CHECK(r.last(Cmd::KillEq) && r.last(Cmd::KillEq)->a == 1 && r.last(Cmd::KillEq)->b == 1);
    r.release(pad(0, 2));
    CHECK(r.last(Cmd::KillEq)->b == 0 && r.count(Cmd::KillEq) == 2);
    r.press(Control::Shift);                                   // SHIFT: latch HIGH
    r.tap(pad(0, 4));
    r.release(Control::Shift);
    CHECK(r.count(Cmd::KillEq) == 3 && r.last(Cmd::KillEq)->a == 4 && r.last(Cmd::KillEq)->b == 1);
    r.tap(pad(0, 4));                                          // a plain tap ends the latch
    CHECK(r.last(Cmd::KillEq)->a == 4 && r.last(Cmd::KillEq)->b == 0);
    r.clear();
    r.tap(pad(4, 4));                                          // dark: no XY in CLIP
    CHECK(r.cmds.empty());
    // THROW (WM16), row 1 column 6: the selected track's send A while held, let go on release on
    // the track it was pressed for, whatever is selected meanwhile.
    r.tap(track_sel(1));
    r.clear();
    r.press(pad(0, 5));
    CHECK(r.count(Cmd::SendThrow) == 1 && r.last(Cmd::SendThrow)->track == 1 && r.last(Cmd::SendThrow)->a == 1);
    const Rgb held = r.frame().pads[5];
    r.tap(track_sel(2));
    r.release(pad(0, 5));
    CHECK(r.count(Cmd::SendThrow) == 2 && r.last(Cmd::SendThrow)->track == 1 && r.last(Cmd::SendThrow)->a == 0);
    const Rgb idle = r.frame().pads[5];
    CHECK(held.b > idle.b && idle.b > 0);                      // lit while held, dim otherwise
    r.clear();
    r.tap(pad(1, 5));                                          // LOOP 8 bars
    CHECK(r.last(Cmd::PerfLooper) && r.last(Cmd::PerfLooper)->a == 1 && r.last(Cmd::PerfLooper)->b == 8);
    r.clear();
    r.press(pad(0, 6));                                        // column 7 row 1: LP SWEEP, gliding in
    CHECK(r.last(Cmd::PerfFx) && r.last(Cmd::PerfFx)->a == 1 && r.last(Cmd::PerfFx)->b == 127 &&
          r.last(Cmd::PerfFx)->param == 1);
    r.release(pad(0, 6));
    CHECK(r.last(Cmd::PerfFx)->a == 1 && r.last(Cmd::PerfFx)->b == 0);
    r.press(Control::Shift);                                   // column 8 row 7: MASTER pad 22, slot 15
    r.tap(pad(6, 7));
    r.release(Control::Shift);
    CHECK(r.last(Cmd::PerfFx)->a == 15 && r.last(Cmd::PerfFx)->b == 127);
    r.press(Control::Shift);                                   // again: off
    r.tap(pad(6, 7));
    r.release(Control::Shift);
    CHECK(r.last(Cmd::PerfFx)->a == 15 && r.last(Cmd::PerfFx)->b == 0);
    r.clear();
    r.tap(pad(3, 1));                                          // column 2: still a pattern (B4)
    CHECK(r.last(Cmd::QueuePattern) && r.last(Cmd::QueuePattern)->a == 11);
    r.press(Control::Delete);                                  // DELETE + a kill pad: no pattern clear
    r.tap(pad(0, 3));
    r.release(Control::Delete);
    CHECK(r.count(Cmd::ClearPattern) == 0);
    // Pads: a kill pad red (the sim keeps no kills: its dim red), a pad between the groups dark.
    r.press(pad(0, 2));
    const SurfaceOut& o = r.frame();
    const Rgb k = o.pads[2], dark = o.pads[5 * 8 + 3];
    CHECK(k.r > 0 && k.r > 3 * k.g && dark.r == 0 && dark.g == 0 && dark.b == 0);
    r.release(pad(0, 2));

    // Start in CLIP: the view's setting opens CLIP at start-up, once.
    Rig s;
    s.eng.apply(Command{Cmd::StartInClip, 0, 0, 0, 1, 0, 0});
    s.sync();
    CHECK(s.mode() == Mode::Clip);
    s.tap(Control::StepSeq);
    s.sync();
    CHECK(s.mode() == Mode::StepSeq);                          // the player's choice stands
    // A mode pressed first wins over a setting arriving later.
    Rig m;
    m.tap(Control::Matrix);
    m.eng.apply(Command{Cmd::StartInClip, 0, 0, 0, 1, 0, 0});
    m.sync();
    CHECK(m.mode() == Mode::Matrix);
    // START's knob (tempo page Q8) is TEMPO GLIDE's since LV29 met LV28 (test_click_settings); the
    // setting has no panel control until it gets a new place.
}

// LV30: RESET PERFORM on hold DELETE + MASTER. Playing: it waits for the launch line (MASTER blinks),
// a second press cancels; SHIFT: now. MASTER stays the mode it was. When the engine says it landed
// (perf_reset_seq), the latches here drop: a latched kill or effect, XY, note repeat.
static void test_perform_reset() {
    Rig r;
    r.tap(Control::Master);
    r.press(Control::Shift);                                   // latch a kill and an effect
    r.tap(pad(0, 2));
    r.tap(pad(2, 6));
    r.release(Control::Shift);
    r.press(Control::Shift);                                   // XY latched by a tap, on XYFX (WM10)
    r.tap(Control::Navigate);
    r.release(Control::Shift);
    r.tap(pad(5, 3));
    CHECK(r.sv().xy_latched);
    r.tap(Control::Note);
    r.tap(launch(0));                                          // note repeat latched
    CHECK(r.sv().note_repeat);
    r.tap(Control::Play);
    r.clear();
    r.press(Control::Delete);
    r.tap(Control::Master);
    r.release(Control::Delete);
    CHECK(r.count(Cmd::PerformReset) == 1 && r.last(Cmd::PerformReset)->a == 1 && r.last(Cmd::PerformReset)->param == 0);
    CHECK(r.mode() == Mode::Note && r.eng.view().perf_reset_pending == 1);
    CHECK(r.count(Cmd::KillEq) == 0 && r.count(Cmd::PerfFx) == 0);   // one command: the engine resets
    bool blink_on = false, blink_dim = false;                  // MASTER blinks while it waits
    for (int i = 0; i < 16; ++i) {
        r.eng.advance(0.04);
        r.sync();
        r.wait(40);
        const Led l = r.frame().leds[uint16_t(Control::Master)];
        blink_on = blink_on || l == Led::On;
        blink_dim = blink_dim || l == Led::Dim;
    }
    CHECK(blink_on && blink_dim);
    r.press(Control::Delete);                                  // again: cancel
    r.tap(Control::Master);
    r.release(Control::Delete);
    CHECK(r.count(Cmd::PerformReset) == 2 && r.last(Cmd::PerformReset)->a == 0 && r.eng.view().perf_reset_pending == 0);
    CHECK(r.sv().note_repeat && r.sv().xy_latched);             // nothing landed yet
    r.press(Control::Delete);                                  // DELETE + SHIFT + MASTER: now
    r.press(Control::Shift);
    r.tap(Control::Master);
    r.release(Control::Shift);
    r.release(Control::Delete);
    CHECK(r.count(Cmd::PerformReset) == 3 && r.last(Cmd::PerformReset)->param == 1);
    CHECK(r.eng.view().perf_reset_seq == 1 && r.eng.view().perf_reset_pending == 0);
    CHECK(!r.sv().note_repeat && !r.sv().xy_latched);
    r.tap(Control::Master);
    r.clear();
    r.press(Control::Shift);                                   // the kill latch went: SHIFT latches anew
    r.tap(pad(0, 2));
    r.release(Control::Shift);
    CHECK(r.last(Cmd::KillEq) && r.last(Cmd::KillEq)->b == 1);
    r.clear();
    r.press(Control::Shift);                                   // and the effect's
    r.tap(pad(2, 6));
    r.release(Control::Shift);
    CHECK(r.last(Cmd::PerfFx) && r.last(Cmd::PerfFx)->b == 127);
    CHECK(r.count(Cmd::Stop) == 0 && r.count(Cmd::SetMute) == 0 && r.count(Cmd::QueuePattern) == 0);
}

// LV33: the panic (here SHIFT + STOP ALL, which keeps playing) ends the XY throw and the note
// repeats in the engine, so their latches here go at once; a latched effect that feeds the sends
// stops in the engine, and its latch goes when the view shows it dry: the next SHIFT + pad latches
// anew instead of releasing.
static void test_panic_latches() {
    Rig r;
    r.tap(Control::Master);
    r.press(Control::Shift);                                   // latch an effect
    r.tap(pad(2, 6));
    r.release(Control::Shift);
    r.press(Control::Shift);                                   // XY latched by a tap, on XYFX (WM10)
    r.tap(Control::Navigate);
    r.release(Control::Shift);
    r.tap(pad(5, 3));
    r.tap(Control::Note);
    r.tap(launch(0));                                          // note repeat latched
    CHECK(r.sv().xy_latched && r.sv().note_repeat);
    r.tap(Control::Play);
    r.eng.advance(0.05);
    r.sync();
    const bool fed = r.eng.view().perf_target_fx != 0;
    r.press(Control::Shift);
    r.tap(Control::StopAll);
    r.release(Control::Shift);
    CHECK(r.count(Cmd::Panic) == 1);
    CHECK(!r.sv().xy_latched && !r.sv().note_repeat);
    for (int i = 0; i < 4; ++i) {
        r.eng.advance(0.04);
        r.sync();
        r.wait(40);
    }
    const bool dry = r.eng.view().perf_target_fx == 0;
    r.tap(Control::Master);
    r.clear();
    r.press(Control::Shift);
    r.tap(pad(2, 6));
    r.release(Control::Shift);
    CHECK(fed);
    // dry: the latch went, so this press latches (127); still up: it releases (0)
    CHECK(r.last(Cmd::PerfFx) && r.last(Cmd::PerfFx)->b == (dry ? 127 : 0));
    CHECK(dry);                                                // pad(2, 6) is HP RISER, into the reverb
}

// LV31: NOTE's drum layout. Q-Link 8 LAYOUT of the note settings switches KEYS / DRUMS; a column a
// track of the bank, rows = kDrumVelocity bottom to top, each track's own note (pad_note); note
// repeat rolls it; REC records into the pad's track whatever Record To says; DELETE + pad while
// recording erases that track's hits; LEFT / RIGHT the bank.
static void test_drum_layout() {
    Rig r;
    r.tap(Control::Note);
    r.press(Control::Shift);                                   // note settings, latched
    r.tap(Control::Note);
    r.release(Control::Shift);
    r.turn(qlink(7), 2);                                       // LAYOUT: DRUMS
    CHECK(r.core.map().note_layout() == 1 && r.sv().note_layout == 1);
    r.tap(Control::Note);                                      // the page closes; the layout stays
    CHECK(r.mode() == Mode::Note && r.core.map().note_layout() == 1);
    r.clear();
    r.press(pad(7, 0));                                        // bottom row, column 1: track 1, soft
    const Command* c = r.last(Cmd::NoteOn);
    CHECK(c && c->track == 0 && c->a == 36 && c->b == kDrumVelocity[0] && c->b == 16);
    r.release(pad(7, 0));
    CHECK(r.last(Cmd::NoteOff) && r.last(Cmd::NoteOff)->track == 0 && r.last(Cmd::NoteOff)->a == 36);
    r.tap(pad(0, 5));                                          // top row, column 6: track 6 at 127
    c = r.last(Cmd::NoteOn);
    CHECK(c && c->track == 5 && c->a == 41 && c->b == 127);
    for (int row = 0; row < 8; ++row) {                        // every row's velocity, soft at the bottom
        r.tap(pad(row, 2));
        CHECK(r.last(Cmd::NoteOn)->b == kDrumVelocity[7 - row] && r.last(Cmd::NoteOn)->track == 2);
    }
    for (int i = 1; i < 8; ++i) CHECK(kDrumVelocity[i] > kDrumVelocity[i - 1]);
    CHECK(r.count(Cmd::PadPressure) == 0);
    r.press(pad(3, 3));                                        // pressure: left alone on a drum pad
    r.send(pad(3, 3), EventKind::Pressure, 90);
    CHECK(r.count(Cmd::PadPressure) == 0);
    r.release(pad(3, 3));

    // Note repeat rolls the hit at the row's velocity; the release lets go.
    r.tap(launch(0));
    r.clear();
    r.press(pad(1, 1));
    c = r.last(Cmd::NoteRepeat);
    CHECK(c && c->track == 1 && c->param == 1 && c->a == 37 && c->b == kDrumVelocity[6] && r.count(Cmd::NoteOn) == 0);
    r.release(pad(1, 1));
    CHECK(r.last(Cmd::NoteRepeat)->param == 0 && r.last(Cmd::NoteRepeat)->track == 1);
    r.tap(launch(0));                                          // note repeat off

    // Recording with Record To on track 3: a hit on column 6 goes to track 6, a key would go to 3.
    r.press(Control::Shift);
    r.tap(Control::Rec);
    r.release(Control::Shift);
    r.turn(qlink(3), 6);                                       // RECORD TO: track 3
    r.tap(Control::Note);
    CHECK(r.eng.view().rec_to == 3);
    r.tap(Control::Rec);
    r.tap(Control::Play);
    r.clear();
    r.tap(pad(2, 5));
    CHECK(r.last(Cmd::NoteOn) && r.last(Cmd::NoteOn)->track == 5 && r.last(Cmd::NoteOn)->b == kDrumVelocity[5]);
    r.press(Control::Delete);                                  // DELETE + pad: that track's hits go as they pass
    r.press(pad(4, 6));
    c = r.last(Cmd::RecErase);
    CHECK(c && c->track == 6 && c->a == -1 && c->b == 1);
    r.release(pad(4, 6));
    CHECK(r.last(Cmd::RecErase)->a == -1 && r.last(Cmd::RecErase)->b == 0);
    r.release(Control::Delete);
    r.tap(Control::Rec);
    // Back to KEYS: keys play the Record To / selected track again, at the pad's velocity.
    r.press(Control::Note);
    r.turn(qlink(7), -2);
    r.release(Control::Note);
    CHECK(r.core.map().note_layout() == 0);
    r.clear();
    r.tap(pad(7, 0), 90);
    CHECK(r.last(Cmd::NoteOn) && r.last(Cmd::NoteOn)->b == 90 && r.last(Cmd::NoteOn)->a != 36);

    // The bank: 16 tracks, RIGHT shows tracks 9-16 on the columns.
    Rig b;
    b.eng.apply(Command{Cmd::AddBank, 0, 0, 0, 0, 0, 0});
    b.sync();
    b.tap(Control::Note);
    b.press(Control::Note);
    b.turn(qlink(7), 2);
    b.release(Control::Note);
    b.tap(Control::Right);
    b.clear();
    b.tap(pad(0, 0));
    CHECK(b.last(Cmd::NoteOn) && b.last(Cmd::NoteOn)->track == 8 && b.last(Cmd::NoteOn)->a == 44);
    // The pads: column colour, brighter at the top; the overlay sees the layout.
    const SurfaceOut& o = b.frame();
    const Rgb top = o.pads[0 * 8 + 1], bottom = o.pads[7 * 8 + 1];
    CHECK(int(top.r) + top.g + top.b > int(bottom.r) + bottom.g + bottom.b);
    CHECK(b.sv().note_layout == 1);
}

// LV39 / LV40: NOTE's 16 LEVELS, PROGRESSION and TONNETZ layouts (Q-Link 8 LAYOUT, docs/concept/33).
static void test_pad_play_modes() {
    using namespace kern::step;
    // The pure part: the levels and the chords.
    CHECK(level_velocity(0) == 8 && level_velocity(15) == 127 && level_velocity(8) > level_velocity(7));
    CHECK(level_index(0, 0) == 0 && level_index(3, 3) == 15 && level_index(4, 4) == 0 && level_index(5, 6) == 6);
    CHECK(level_semitones(0) == -8 && level_semitones(8) == 0 && level_semitones(15) == 7);
    CHECK(harmony_scale(0) == 0 && harmony_scale(1) == 1 && harmony_scale(6) == 0 && harmony_scale(7) == 1 && harmony_scale(8) == 0);
    int ch[5];
    CHECK(progression_chord(0, 0, 3, 0, 0, ch) == 3 && ch[0] == 48 && ch[1] == 52 && ch[2] == 55);   // C major: I
    CHECK(progression_chord(0, 0, 3, 0, 4, ch) == 4 && ch[3] == 59);                                  // Imaj7
    CHECK(progression_chord(0, 0, 3, 0, 2, ch) == 3 && ch[0] == 57 && ch[1] == 60 && ch[2] == 64);    // vi: A C E, kept in reach
    CHECK(progression_chord(0, 1, 3, 6, 2, ch) == 3 && ch[0] == 56 && ch[1] == 60 && ch[2] == 63);    // C minor: i VII VI V, VI is Ab C Eb
    CHECK(progression_chord(0, 0, 8, 0, 2, ch) < 4);                                                   // off the top: fewer notes, no wrap
    CHECK(tonnetz_note(0, 3, 0, 1) == 55 && tonnetz_note(0, 3, 1, 0) == 52 && tonnetz_note(0, 3, 0, 0) == 48);
    for (int c = 0; c < 7; ++c)   // the triangle (c, r), (c + 1, r), (c, r + 1): a major triad's pitch classes
        for (int r = 0; r < 7; ++r) {
            const int n = tonnetz_offset(r, c);
            CHECK((tonnetz_offset(r, c + 1) - n + 24) % 12 == 7 && (tonnetz_offset(r + 1, c) - n + 24) % 12 == 4);
        }
    const int kick_cut = level_param(int(MachineId::Kick), kLayFilter), kick_dec = level_param(int(MachineId::Kick), kLayDecay);
    CHECK(kick_cut >= 0 && !std::strcmp(param_def(MachineId::Kick, kick_cut).name, "CUTOFF"));
    CHECK(kick_dec >= 0 && !std::strcmp(param_def(MachineId::Kick, kick_dec).name, "DECAY"));
    CHECK(level_param(int(MachineId::Midi), kLayFilter) == -1 && level_param(int(MachineId::Kick), kLayTune) == -1);

    Rig r;
    auto layout = [&](int to) {   // NOTE held, Q8: one value per two detents; from where it is now
        r.press(Control::Note);
        r.turn(qlink(7), 2 * (to - r.core.map().note_layout()));
        r.release(Control::Note);
        CHECK(r.core.map().note_layout() == to && r.sv().note_layout == to);
        r.clear();
    };
    r.tap(Control::Note);
    const int base = r.eng.view().pad_note[0];
    // 16 LEVELS VELOCITY: the pad is the velocity, the note is the track's own.
    layout(kLayVelocity);
    r.tap(pad(7, 0));
    const Command* c = r.last(Cmd::NoteOn);
    CHECK(c && c->a == base && c->b == level_velocity(0));
    r.tap(pad(4, 3));                                          // row from bottom 3, column 3: level 15
    CHECK(r.last(Cmd::NoteOn)->b == 127 && r.last(Cmd::NoteOn)->a == base);
    r.tap(pad(3, 7));                                          // the block repeats: row 4 -> 0, column 7 -> 3
    CHECK(r.last(Cmd::NoteOn)->b == level_velocity(3));
    // TUNE: the note moves, level 8 is the note itself.
    layout(kLayTune);
    r.tap(pad(7, 0));
    CHECK(r.last(Cmd::NoteOn)->a == base - 8);
    r.tap(pad(5, 0));
    CHECK(r.last(Cmd::NoteOn)->a == base);
    r.tap(pad(4, 3));
    CHECK(r.last(Cmd::NoteOn)->a == base + 7);
    CHECK(r.last(Cmd::NoteOff)->a == base + 7);
    // FILTER: the pad sets the track's CUTOFF, then plays the note.
    layout(kLayFilter);
    r.tap(pad(6, 1));                                          // level 5
    c = r.last(Cmd::SetParam);
    CHECK(c && c->track == 0 && c->param == kick_cut && std::fabs(c->f - level_value(5)) < 1e-6f);
    CHECK(r.last(Cmd::NoteOn) && r.last(Cmd::NoteOn)->a == base);
    layout(kLayDecay);
    r.tap(pad(7, 2));
    CHECK(r.last(Cmd::SetParam) && r.last(Cmd::SetParam)->param == kick_dec && r.last(Cmd::SetParam)->f < level_value(5));
    // A machine with no such knob plays the level's velocity instead.
    r.eng.view_mut().tracks[0].machine = uint8_t(MachineId::Midi);
    r.sync();
    layout(kLayFilter);
    r.tap(pad(4, 3));
    CHECK(r.count(Cmd::SetParam) == 0 && r.last(Cmd::NoteOn)->b == 127);
    r.eng.view_mut().tracks[0].machine = uint8_t(MachineId::Kick);
    r.sync();

    // PROGRESSION: a mono machine plays the chord's root; a poly one the chord, each note let go on release.
    layout(kLayProgression);
    r.tap(pad(7, 1));                                          // row 1, chord 2 of I V vi IV: V on C: G B D
    CHECK(r.count(Cmd::NoteOn) == 1 && r.last(Cmd::NoteOn)->a == 55);
    r.eng.view_mut().tracks[0].machine = uint8_t(MachineId::VaPoly);
    r.sync();
    r.clear();
    r.press(pad(7, 1));
    CHECK(r.count(Cmd::NoteOn) == 3);
    CHECK(r.cmds[0].a == 55 && r.cmds[1].a == 59 && r.cmds[2].a == 62);
    r.release(pad(7, 1));
    CHECK(r.count(Cmd::NoteOff) == 3);
    r.clear();
    r.tap(pad(7, 5));                                          // columns 5-8: sevenths: V7 is G B D F
    CHECK(r.count(Cmd::NoteOn) == 4 && r.last(Cmd::NoteOn)->a == 65);
    r.clear();
    r.tap(Control::Up);                                        // the octave
    r.tap(pad(7, 0));
    CHECK(r.cmds[0].a == 60);
    r.tap(Control::Down);

    // TONNETZ: a fifth to the right, a major third up; the root pad is the bright one.
    layout(kLayTonnetz);
    r.tap(pad(7, 0));
    CHECK(r.last(Cmd::NoteOn)->a == 48);
    r.tap(pad(7, 1));
    CHECK(r.last(Cmd::NoteOn)->a == 55);
    r.tap(pad(6, 0));
    CHECK(r.last(Cmd::NoteOn)->a == 52);
    const SurfaceOut& o = r.frame();
    const Rgb root = o.pads[7 * 8 + 0], other = o.pads[7 * 8 + 2];
    CHECK(int(root.r) + root.g + root.b > int(other.r) + other.g + other.b);

    // Q8 ends at TONNETZ; turning back goes through the lot to KEYS.
    r.press(Control::Note);
    r.turn(qlink(7), 6);
    CHECK(r.core.map().note_layout() == kLayoutCount - 1);
    r.turn(qlink(7), -40);
    r.release(Control::Note);
    CHECK(r.core.map().note_layout() == 0);
}

// SQ16: with a step held, the first key sets its note (a chord on it goes), the keys pressed while another is
// still down join the chord, or leave it when they are in it; a PROGRESSION pad sets a whole chord.
static void test_step_chord_keys() {
    Rig r;
    r.tap(Control::Note);
    r.send(Control::ScreenStep, EventKind::Press, 6);          // hold step 7
    r.clear();
    r.press(pad(7, 0));                                        // C
    CHECK(r.count(Cmd::SetStepNote) == 1 && r.count(Cmd::StepChord) == 0);
    const int c0 = r.last(Cmd::SetStepNote)->a;
    r.press(pad(7, 2));                                        // a key while the first is down: joins
    CHECK(r.count(Cmd::SetStepNote) == 1 && r.count(Cmd::StepChord) == 1);
    const Command* c = r.last(Cmd::StepChord);
    CHECK(c && c->step == 6 && c->b == 0 && c->a > c0);
    r.press(pad(7, 4));
    CHECK(r.count(Cmd::StepChord) == 2);
    r.release(pad(7, 0));
    r.release(pad(7, 2));
    r.release(pad(7, 4));
    CHECK(r.count(Cmd::NoteOff) == 3);
    r.clear();
    r.tap(pad(7, 0));                                          // a lone key later: a new note, the chord goes
    CHECK(r.count(Cmd::SetStepNote) == 1 && r.count(Cmd::StepChord) == 0);
    // A progression pad on a poly track: the chord in one press.
    r.send(Control::ScreenStep, EventKind::Release, 6);        // the pads keep their meaning while a step is held
    r.eng.view_mut().tracks[0].machine = uint8_t(MachineId::VaPoly);
    r.sync();
    r.press(Control::Note);
    r.turn(qlink(7), 14);
    r.release(Control::Note);
    CHECK(r.core.map().note_layout() == step::kLayProgression);
    r.send(Control::ScreenStep, EventKind::Press, 6);
    r.clear();
    r.press(pad(7, 0));
    CHECK(r.count(Cmd::SetStepNote) == 1 && r.count(Cmd::StepChord) == 2);
    CHECK(r.last(Cmd::SetStepNote)->a == 48 && r.last(Cmd::StepChord)->a == 55 && r.last(Cmd::StepChord)->b == 1);
    r.release(pad(7, 0));
    r.send(Control::ScreenStep, EventKind::Release, 6);
}

// SQ17: SELECT + REC quantizes the selected track onto its step lines, EDIT + REC humanizes it; the
// plain REC press and COPY + REC keep their meanings.
static void test_quantize_gesture() {
    Rig r;
    r.press(Control::Select);
    r.tap(Control::Rec);
    r.release(Control::Select);
    const Command* c = r.last(Cmd::Quantize);
    CHECK(c && c->track == 0 && c->a == 0 && c->b == 100 && c->step == 0 && c->param == 0);
    CHECK(r.count(Cmd::RecordArm) == 0 && r.count(Cmd::Humanize) == 0);
    r.clear();
    r.press(Control::Edit);
    r.tap(Control::Rec);
    r.release(Control::Edit);
    c = r.last(Cmd::Humanize);
    CHECK(c && c->track == 0 && c->a == 6 && c->b == 10);
    CHECK(r.count(Cmd::Quantize) == 0 && r.count(Cmd::RecordArm) == 0);
    r.clear();
    r.press(Control::Copy);
    r.tap(Control::Rec);
    r.release(Control::Copy);
    CHECK(r.last(Cmd::CapturePlayed) && r.count(Cmd::Quantize) == 0);
}

// SQ3 / SQ4: LAUNCH 1 / 2 page the STEP SEQ pads over 64 steps (hold one + step = length up to 64);
// CLIP's UP / DOWN page 128 patterns, 64 a page; SHIFT + STEP SEQ, Q-Links 6 and 7 turn the
// selected track's SPEED and PLAY mode, two detents a value.
static void test_steps64_and_patterns128() {
    Rig r;
    r.tap(launch(1));                                          // page 2: steps 33-64
    r.tap(step_pad(4));
    CHECK(r.last(Cmd::SetStep) && r.last(Cmd::SetStep)->step == 36 && r.last(Cmd::SetStep)->a == 1);
    r.press(launch(1));                                        // hold LAUNCH 2 + step 12 = length 44
    r.tap(step_pad(11));
    r.release(launch(1));
    CHECK(r.last(Cmd::SetTrackLength) && r.last(Cmd::SetTrackLength)->a == 44);
    r.clear();
    r.tap(launch(0));                                          // back to steps 1-32
    r.tap(step_pad(4));
    CHECK(r.last(Cmd::SetStep) && r.last(Cmd::SetStep)->step == 4);
    CHECK(r.count(Cmd::SetTrackLength) == 0);

    r.tap(Control::Clip);
    r.tap(Control::Down);                                      // the bank of 16 C1-D8 (LV28)
    r.tap(pad(2, 1));
    CHECK(r.last(Cmd::QueuePattern) && r.last(Cmd::QueuePattern)->a == 16 + 8 + 2);
    CHECK(r.core.map().nav_bank() == 1 && r.sv().pattern_bank == 1 && r.sv().pattern_page == 0);
    r.press(Control::Shift);
    r.tap(Control::Down);                                      // SHIFT: the last bank, O1-P8
    r.release(Control::Shift);
    r.tap(pad(7, 1));
    CHECK(r.last(Cmd::QueuePattern)->a == 127);
    CHECK(r.sv().pattern_page == 1);
    r.tap(Control::Down);                                      // no ninth bank
    r.tap(pad(0, 0));
    CHECK(r.last(Cmd::QueuePattern)->a == 112);
    r.tap(Control::Up);
    r.tap(pad(0, 1));
    CHECK(r.last(Cmd::QueuePattern)->a == 104);
    r.clear();
    r.tap(pad(0, 2));                                          // column 3: a kill, not a pattern
    CHECK(r.count(Cmd::QueuePattern) == 0 && r.count(Cmd::KillEq) == 2);
    r.press(Control::Shift);
    r.tap(Control::Up);
    r.release(Control::Shift);

    r.tap(Control::StepSeq);
    r.press(Control::Shift);
    r.tap(Control::StepSeq);                                   // step settings
    r.release(Control::Shift);
    r.clear();
    r.turn(qlink(5), 1);
    CHECK(r.count(Cmd::SetTrackSpeed) == 0);                   // half a value
    r.turn(qlink(5), 1);
    const Command* c = r.last(Cmd::SetTrackSpeed);
    CHECK(c && c->a == 1 && c->b == 1 && c->track == 0);
    r.turn(qlink(6), -2);
    c = r.last(Cmd::SetPlayMode);
    CHECK(c && c->a == -1 && c->b == 1);
    r.clear();
    r.turn(qlink(7), -3);                                      // Q8 is LV31's LAYOUT here, not SWING
    CHECK(r.count(Cmd::SetTrackSwing) == 0);
    r.turn(qlink(4), 1);                                       // WM14: Q5 is BARS here, two detents a choice
    CHECK(r.count(Cmd::SetTrackBars) == 0);
    r.turn(qlink(4), 1);
    c = r.last(Cmd::SetTrackBars);
    CHECK(c && c->a == 1 && c->b == 1 && c->track == 0 && r.count(Cmd::SetPressureAmount) == 0);
    CHECK(r.sv().note_page_bars == 1);
    r.press(Control::Shift);
    r.tap(Control::StepSeq);                                   // closes step settings
    r.tap(Control::Note);                                      // note settings: Q5 is PRESSURE
    r.release(Control::Shift);
    CHECK(r.sv().note_page_bars == 0);
    r.clear();
    r.turn(qlink(4), 2);
    CHECK(r.count(Cmd::SetTrackBars) == 0 && r.count(Cmd::SetPressureAmount) == 1);
    r.press(Control::Copy);                                    // WM13: COPY + KNOBS, AUTO MACROS
    r.tap(Control::Knobs);
    r.release(Control::Copy);
    CHECK(r.count(Cmd::MacroAuto) == 1);
    r.press(Control::Shift);
    r.tap(Control::Note);                                      // closes note settings
    r.tap(Control::Rec);                                       // record settings
    r.release(Control::Shift);
    CHECK(r.core.map().knob_page() == step::KnobPage::Record);
    r.clear();
    r.turn(qlink(6), 2);                                       // SQ11: Q7 SWING GRID (Q6 is LV34's MOTION RES)
    c = r.last(Cmd::SetSwingGrid);
    CHECK(c && c->a == kSwingGrid8);
    r.turn(qlink(7), -3);                                      // SQ11: Q8 the track's SWING share, 5 % a detent
    c = r.last(Cmd::SetTrackSwing);
    CHECK(c && c->a == -15 && c->b == 1 && c->track == 0);
}

// The key binding review (2026-12-13): LAUNCH cancels the preset browser as every mode button does;
// SELECT + a MATRIX pad holds the step without toggling it (G7, as STEP SEQ); UP / DOWN move the
// keys' octave only where keys are on the pads.
static void test_binding_review() {
    Rig r;
    r.press(Control::Shift);
    r.tap(Control::Load);
    r.release(Control::Shift);
    CHECK(r.last(Cmd::PresetBrowse) && r.last(Cmd::PresetBrowse)->a == 1);
    r.tap(Control::LaunchMode);
    if (step::open::kLaunchIsClip) CHECK(r.last(Cmd::PresetBrowse) && r.last(Cmd::PresetBrowse)->a == -1);

    for (int s = 0; s < 2; ++s) {   // an empty step and a set one: SELECT leaves both as they are
        Rig m;
        m.tap(Control::Matrix);
        CHECK(m.mode() == Mode::Matrix);
        if (s == 1) m.tap(pad(0, 2));
        const uint64_t before = m.core.map().trig_mirror(0);
        CHECK(((before >> 2) & 1u) == uint64_t(s));
        m.clear();
        m.press(Control::Select);
        m.tap(pad(0, 2));
        m.release(Control::Select);
        CHECK(m.count(Cmd::SetStep) == 0 && m.count(Cmd::ClearStep) == 0 && m.core.map().trig_mirror(0) == before);
    }

    Rig n;   // a fresh rig: no browser open
    n.tap(Control::Note);
    n.tap(pad(7, 0));
    const Command* k = n.last(Cmd::NoteOn);
    const int note = k ? k->a : -1;
    CHECK(note >= 0);
    for (Control m : {Control::Mixer, Control::Master, Control::Menu}) {
        n.tap(m);
        n.tap(Control::Up);
        n.press(Control::Shift);
        n.tap(Control::Down);
        n.release(Control::Shift);
    }
    n.tap(Control::Note);
    n.tap(pad(7, 0));
    CHECK(n.last(Cmd::NoteOn) && n.last(Cmd::NoteOn)->a == note);
    n.tap(Control::Up);                                        // NOTE: an octave up
    n.tap(pad(7, 0));
    CHECK(n.last(Cmd::NoteOn) && n.last(Cmd::NoteOn)->a == note + 12);

    // R3 (the owner, 2026-12-13): DELETE or COPY + a target with no such binding does nothing.
    Rig d;
    d.clear();
    for (Control held : {Control::Delete, Control::Copy}) {
        d.press(held);
        d.tap(track_assign(1));                                // assign row (MUTE): no mute flip
        d.release(held);
    }
    CHECK(d.count(Cmd::SetMute) == 0 && d.count(Cmd::SetSolo) == 0);
    d.tap(Control::Master);
    d.clear();
    d.press(Control::Delete);
    d.tap(pad(0, 0));                                          // KILL LOW: not fired
    d.tap(pad(5, 3));                                          // XY field: not moved
    d.tap(Control::Plus);                                      // no preset change
    d.release(Control::Delete);
    CHECK(d.count(Cmd::KillEq) == 0 && d.cmds.empty());
    d.tap(track_assign(1));                                    // without DELETE: the mute flips
    CHECK(d.count(Cmd::SetMute) == 1);
    // COPY + a pattern in NAVIGATE still appends it to the chain (its own binding now).
    d.tap(Control::Navigate);
    d.clear();
    d.press(Control::Copy);
    d.tap(pad(4, 1));
    d.release(Control::Copy);
    CHECK(d.count(Cmd::ChainAppend) == 1);
}


// UI21: a mode button closes the sound editor that EDIT left open.
static void test_mode_closes_editor() {
    Rig r;
    r.tap(Control::Edit);
    CHECK(r.core.map().editor_open() && r.sv().edit);
    r.tap(Control::Navigate);
    CHECK(!r.core.map().editor_open() && !r.sv().edit && r.sv().peek == Mode::Navigate);
    r.tap(Control::Edit);
    CHECK(r.core.map().editor_open());
    r.tap(Control::Clip);
    CHECK(!r.core.map().editor_open() && r.sv().peek == Mode::Clip);
    r.tap(Control::Edit);
    r.tap(Control::StepSeq);
    CHECK(!r.core.map().editor_open());
}

int main() {
    test_chain_slot_edit();
    test_step_toggle();
    test_binding_review();
    test_hold_step_turn_lock();
    test_clip();
    test_modes_latch_and_peek();
    test_pads_keep_meaning_while_held();
    test_launch_column();
    test_steps64_and_patterns128();
    test_tracks_and_banks();
    test_qlinks();
    test_transport_and_tempo();
    test_printed_labels();
    test_xy();
    test_note_mode_and_settings();
    test_find();
    test_feedback_colours();
    test_screen_step();
    test_click_settings();
    test_clip_pattern_colour();
    test_performance_depth();
    test_pad_dynamics();
    test_copy_steps_across_tracks();
    test_scene_recall_quantized();
    test_master_bank_warmth();
    test_stop_all_cancel();
    test_clear_mutes_and_solos();
    test_track_rows_colour();
    test_mode_closes_editor();
    test_last_press();
    test_master_perf_pads();
    test_clip_live_layout();
    test_perform_reset();
    test_panic_latches();
    test_drum_layout();
    test_pad_play_modes();
    test_step_chord_keys();
    test_quantize_gesture();
    test_perform_bank();
    test_note_and_beat_repeat();
    if (g_fail) { std::fprintf(stderr, "%d checks failed\n", g_fail); return 1; }
    std::printf("surface gestures: ok\n");
    return 0;
}
