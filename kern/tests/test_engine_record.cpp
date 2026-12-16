// Live recording (engine/record.cpp): placement of recorded notes against the frame they were
// played at (quantize off, 1/16, 1/32, swing), no double hits in the pass, velocity and gate,
// REC's one replaced cycle, motion recording and its erase, DELETE + key erase, the ARP's notes,
// one undo step per pass, and no allocation on the audio path while all of it runs.
#include <cmath>
#include <cstdlib>
#include <new>
#include <vector>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "engine_check.hpp"
#include "personalities/step/step_map.hpp"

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

constexpr double kTf = 44100.0 * 60.0 / (120.0 * 96.0);   // frames per tick at 120 BPM: 229.6875
constexpr double kStep = 24.0 * kTf;                        // 5512.5

struct Rig {
    Engine* e = nullptr;
    EngineView* v = nullptr;
    uint64_t f0 = 0;                       // frame of step 0 of the first cycle
    float buf[2 * Engine::kBlock] = {};
    std::vector<uint64_t> trigs[kMaxTracks];   // engine frames of each track's trigs
    uint32_t last[kMaxTracks] = {};

    explicit Rig(bool factory = false) {
        e = make_engine(factory);
        v = new EngineView;
        e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 120.0f));
        run_blocks(*e, 1);
        e->build_view(*v);
        for (int t = 0; t < kMaxTracks; t++) last[t] = v->tracks[t].last_trig_frame;
    }
    ~Rig() {
        delete v;
        delete e;
    }
    void send(const Command& c) { e->command(c); }
    void view() { e->build_view(*v); }
    // Renders up to engine frame `to` in blocks that end on it, watching trigs block by block.
    void to(uint64_t frame) {
        while (e->frame() < frame) {
            const uint64_t left = frame - e->frame();
            e->render(buf, int(left < uint64_t(Engine::kBlock) ? left : uint64_t(Engine::kBlock)));
            e->build_view(*v);
            for (int t = 0; t < kMaxTracks; t++)
                if (v->tracks[t].last_trig_frame != last[t]) {
                    last[t] = v->tracks[t].last_trig_frame;
                    trigs[t].push_back(last[t]);
                }
        }
    }
    void at_tick(double tick) { to(f0 + uint64_t(std::llround(tick * kTf))); }
    void play() {
        send(cmd(Cmd::PlayFromTop));
        f0 = e->frame();
    }
    const Step& step(int t, int s) const { return step_at(e->project(), e->project().pattern, t, s); }
    int count_trigs(int t, uint64_t from, uint64_t to_) const {
        int n = 0;
        for (uint64_t f : trigs[t]) n += f >= from && f < to_;
        return n;
    }
    bool has_trig(int t, double frame, double tol) const {
        for (uint64_t f : trigs[t])
            if (std::fabs(double(f) - frame) <= tol) return true;
        return false;
    }
};

// Quantize off: each note lands on its nearest step with the rest as micro-timing, plays back
// within half a tick of where it was played, and is never heard twice in the pass.
void test_placement_off() {
    Rig r;
    r.send(cmd(Cmd::SetRecQuantize, 0, 0, 0, 0));
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.play();
    struct In { double tick; int k; int micro; };
    const In ins[] = {
        {3 * 24 + 7.3, 3, 7},  {6 * 24 - 5.2, 6, -5}, {9 * 24 + 11.4, 9, 11},
        {13 * 24 - 11.6, 13, -12}, {15 * 24 + 10.0, 15, 10}, {15 * 24 + 13.0, 0, -11},   // next cycle's first
    };
    std::vector<uint64_t> played;
    for (const In& in : ins) {
        r.at_tick(in.tick);
        played.push_back(r.e->frame());
        r.send(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
        r.send(cmd(Cmd::NoteOff, 0, 0, 0, 60));
    }
    r.to(r.f0 + uint64_t(16 * kStep) - 23 * uint64_t(kTf));
    for (int i = 0; i < 6; i++) {
        const Step& s = r.step(0, ins[i].k);
        CHECK(s.trig());
        CHECK(s.micro == ins[i].micro);
        CHECK(s.note == 60 && s.velocity == 100);
        // Placement against the input: half a tick (the Step's resolution) plus a frame.
        const double kk = i == 5 ? 16.0 : double(ins[i].k);
        const double placed = (kk * 24.0 + ins[i].micro) * kTf;
        CHECK(std::fabs(placed - double(played[size_t(i)] - r.f0)) <= kTf * 0.5 + 1.0);
    }
    // Cycle 1: exactly the six live hits, each at the frame it was played.
    r.to(r.f0 + uint64_t(16 * kStep));
    CHECK(r.count_trigs(0, r.f0, r.f0 + uint64_t(16 * kStep)) == 6);
    for (uint64_t f : played) CHECK(r.has_trig(0, double(f), 0.0));
    // Cycle 2: the recorded steps at their places (the last note's step 0 was heard live at the
    // start of cycle 2's window already, so cycle 2 skips it once; cycle 3 has it, early).
    r.to(r.f0 + uint64_t(32 * kStep) + 64);
    const uint64_t c2 = r.f0 + uint64_t(16 * kStep), c3 = r.f0 + uint64_t(32 * kStep);
    CHECK(r.count_trigs(0, c2, c3) == 6);
    for (int i = 0; i < 5; i++)
        CHECK(r.has_trig(0, double(r.f0) + 16 * kStep + (ins[i].k * 24.0 + ins[i].micro) * kTf, 1.5));
    CHECK(r.has_trig(0, double(r.f0) + 32 * kStep - 11 * kTf, 1.5));
}

// 1/16 and 1/32: the nearest step, micro 0 or a half step; swing moves the grid lines.
void test_quantize_and_swing() {
    for (int q = 1; q <= 2; q++) {
        Rig r;
        r.send(cmd(Cmd::SetRecQuantize, 0, 0, 0, q));
        r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
        r.play();
        r.at_tick(3 * 24 + 7.3);
        r.send(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
        r.at_tick(6 * 24 - 5.2);
        r.send(cmd(Cmd::NoteOn, 0, 0, 0, 62, 100));
        r.at_tick(9 * 24 + 11.4);
        r.send(cmd(Cmd::NoteOn, 0, 0, 0, 64, 100));
        r.at_tick(10 * 24);
        CHECK(r.step(0, 3).trig() && r.step(0, 6).trig() && r.step(0, 9).trig());
        CHECK(r.step(0, 3).micro == (q == 1 ? 0 : 12));
        CHECK(r.step(0, 6).micro == 0);
        CHECK(r.step(0, 9).micro == (q == 1 ? 0 : 12));
        CHECK(r.count_trigs(0, r.f0, r.e->frame()) == 3);   // nothing doubled
    }
    Rig r;
    r.send(cmd(Cmd::SetRecQuantize, 0, 0, 0, 0));
    r.send(cmd(Cmd::MasterNudge, 0, 0, kMSwing, 0, 0, 1.0f));   // 75 %: odd steps 12 ticks late
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.play();
    r.at_tick(24 + 12 + 3);
    r.send(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
    r.at_tick(2 * 24 - 4);
    r.send(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
    r.at_tick(3 * 24);
    CHECK(r.step(0, 1).trig() && r.step(0, 1).micro == 3);
    CHECK(r.step(0, 2).trig() && r.step(0, 2).micro == -4);
}

// Velocity, gate from the key's release, transpose: the step plays back what was played.
void test_velocity_gate() {
    Rig r;
    const int t = 4;   // VA: the gate matters
    r.send(cmd(Cmd::SelectTrack, t));
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.play();
    r.at_tick(2 * 24 + 1);
    r.send(cmd(Cmd::NoteOn, t, 0, 0, 67, 77));
    r.at_tick(4 * 24 + 1);
    r.send(cmd(Cmd::NoteOff, t, 0, 0, 67));
    r.at_tick(5 * 24);
    const Step& s = r.step(t, 2);
    CHECK(s.trig() && s.velocity == 77 && s.note == 67);
    CHECK(length_steps(s.length) == 2.0f);
    // Short tap: the shortest lengths.
    r.at_tick(8 * 24);
    r.send(cmd(Cmd::NoteOn, t, 0, 0, 60, 30));
    r.at_tick(8 * 24 + 3);
    r.send(cmd(Cmd::NoteOff, t, 0, 0, 60));
    r.at_tick(9 * 24);
    CHECK(r.step(t, 8).velocity == 30 && length_steps(r.step(t, 8).length) == 0.125f);
}

// REC replaces the armed track for one cycle of it (what was there is not heard), keeps what
// it wrote, then overdubs. STOP ends the pass; one undo brings the old steps back.
void test_replace() {
    Rig r;
    for (int s = 0; s < 16; s++) r.send(cmd(Cmd::SetStep, 0, s, 0, 1));
    r.view();
    const int depth0 = r.v->undo_depth;
    r.play();
    r.at_tick(2.5 * 24);
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 1));
    r.view();
    CHECK(r.v->rec_mode == 1 && r.v->rec_replace_left == 16);
    r.at_tick(5 * 24 + 2);
    r.send(cmd(Cmd::NoteOn, 0, 0, 0, 50, 90));
    const uint64_t from = r.f0 + uint64_t(2.5 * kStep);
    r.at_tick(18.5 * 24);
    r.view();
    CHECK(r.v->tracks[0].trig_mask == (1u << 5));
    CHECK(r.v->rec_mode == 2 && r.v->rec_replace_left == 0);
    CHECK(r.count_trigs(0, from, r.e->frame()) == 1);   // the live note; nothing old was heard
    CHECK(r.v->rec_written & (1u << 5));
    r.at_tick(25 * 24 + 1);
    r.send(cmd(Cmd::NoteOn, 0, 0, 0, 52, 90));
    r.at_tick(26 * 24);
    r.view();
    CHECK(r.v->tracks[0].trig_mask == ((1u << 5) | (1u << 9)));
    CHECK(r.v->rec_pass_notes == 2);
    r.send(cmd(Cmd::Stop));
    r.to(r.e->frame() + 64);
    r.view();
    CHECK(!r.v->recording && r.v->rec_mode == 0);
    CHECK(r.v->undo_depth == depth0 + 1);   // the whole pass: one undo step
    r.send(cmd(Cmd::Undo));
    r.to(r.e->frame() + 64);
    r.view();
    CHECK(r.v->tracks[0].trig_mask == 0xFFFFu);
    r.send(cmd(Cmd::Redo));
    r.to(r.e->frame() + 64);
    r.view();
    CHECK(r.v->tracks[0].trig_mask == ((1u << 5) | (1u << 9)));
}

// Following a new destination ends the destructive part of the pass immediately.
void test_replace_follow() {
    Rig r;
    for (int t = 0; t < 2; ++t)
        for (int s = 0; s < 16; ++s) r.send(cmd(Cmd::SetStep, t, s, 0, 1));
    r.play();
    r.at_tick(2.5 * 24);
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 1));
    r.at_tick(4.5 * 24);
    r.view();
    CHECK(r.v->rec_mode == 1 && r.v->rec_replace_left == 14);
    const uint64_t old_track = r.v->tracks[0].trig_mask;
    r.send(cmd(Cmd::SelectTrack, 1));
    r.view();
    CHECK(r.v->recording && r.v->rec_track == 1 && r.v->rec_mode == 2);
    r.at_tick(21.5 * 24);
    r.view();
    CHECK(r.v->tracks[0].trig_mask == old_track);
    CHECK(r.v->tracks[1].trig_mask == 0xFFFFu);
}

// Record To: another track than the selected one is recorded into (REC's replace cycle, notes,
// the view's rec_track); Q-Link moves on the selected track stay plain edits; -1 follows again.
void test_record_to() {
    Rig r;
    int param = 0;
    while (param == kPSteps || step_field_param(param)) param++;
    for (int s = 0; s < 16; s++) r.send(cmd(Cmd::SetStep, 0, s, 0, 1));
    r.send(cmd(Cmd::SetTrackLength, 1, 0, 0, 8));
    for (int s = 0; s < 8; s++) r.send(cmd(Cmd::SetStep, 1, s, 0, 1));
    r.send(cmd(Cmd::SelectTrack, 0));
    r.view();
    CHECK(r.v->version == kViewVersion && r.v->rec_to == 0 && r.v->rec_track == 0);
    r.send(cmd(Cmd::SetRecordTo, 0, 0, 0, 1));
    r.send(cmd(Cmd::SetRecordTo, 0, 0, 0, 99));   // no such track: follow
    r.view();
    CHECK(r.v->rec_to == 0 && r.v->rec_track == 0);
    r.send(cmd(Cmd::SetRecordTo, 0, 0, 0, 1));
    r.view();
    CHECK(r.v->rec_to == 2 && r.v->rec_track == 1 && r.v->selected_track == 0);
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 1));   // REC: replace one cycle of the target (8 steps)
    r.view();
    CHECK(r.v->rec_mode == 1 && r.v->rec_replace_left == 8);
    r.play();
    r.at_tick(3 * 24 + 2);
    r.send(cmd(Cmd::NoteOn, 1, 0, 0, 55, 100));
    const float base = r.e->project().tracks[0].params[param];
    r.send(cmd(Cmd::MotionTouch, 0, 0, param, 1));   // the selected track is not the target
    r.send(cmd(Cmd::NudgeParam, 0, 0, param, 0, 0, 0.1f));
    r.at_tick(9.5 * 24);
    r.view();
    CHECK(r.v->tracks[1].trig_mask == (1u << 3));
    CHECK(r.v->tracks[0].trig_mask == 0xFFFFu);
    CHECK(r.v->rec_written == 0xFFu && r.v->rec_last_step == 7);   // track 1: the note and the cleared steps
    CHECK(r.v->rec_motion == 0);
    CHECK(r.e->project().tracks[0].params[param] != base);   // a plain edit
    for (int s = 0; s < 16; s++) CHECK(r.step(0, s).nlocks == 0);
    r.send(cmd(Cmd::SetRecordTo, 0, 0, 0, -1));
    r.view();
    CHECK(r.v->rec_to == 0 && r.v->rec_track == 0 && r.v->recording);
    r.send(cmd(Cmd::Stop));
}

// Record length: the pass records N bars from its first grid line, then ends by itself (one undo
// step); the transport keeps playing. Snapping, and the setting in the project file.
void test_rec_length() {
    {
        Rig triplet;
        triplet.send(cmd(Cmd::SetMeter, 0, 0, 0, 3, 0));
        triplet.play();
        triplet.at_tick(1);
        triplet.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
        triplet.send(cmd(Cmd::SetRecLength, 0, 0, 0, 1));
        triplet.view();
        CHECK(triplet.v->rec_length_left == 12);
        triplet.at_tick(12.5 * 24);
        triplet.view();
        CHECK(triplet.v->recording && !triplet.v->rec_length_left);
        triplet.at_tick(13.5 * 24);
        triplet.view();
        CHECK(!triplet.v->recording && triplet.v->playing);
    }
    Rig r;
    r.send(cmd(Cmd::SetRecLength, 0, 0, 0, 3));
    r.view();
    CHECK(r.v->rec_length == 2);
    r.send(cmd(Cmd::SetRecLength, 0, 0, 0, 1));
    r.view();
    CHECK(r.v->rec_length == 1 && r.v->rec_length_left == 0);
    const int depth0 = r.v->undo_depth;
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.view();
    CHECK(r.v->recording && r.v->rec_length_left == 16);
    r.play();
    r.at_tick(3 * 24 + 2);
    r.send(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
    r.at_tick(10.5 * 24);
    r.view();
    CHECK(r.v->recording && r.v->rec_length_left == 5);   // steps 11 .. 15 still to come
    r.at_tick(15.5 * 24);
    r.view();
    CHECK(r.v->recording && r.v->rec_length_left == 0);
    r.at_tick(16.5 * 24);
    r.view();
    CHECK(!r.v->recording && r.v->rec_mode == 0 && r.v->playing);
    CHECK(r.v->undo_depth == depth0 + 1);
    r.send(cmd(Cmd::NoteOn, 0, 0, 0, 62, 100));   // after the punch-out: heard, not written
    r.at_tick(20.5 * 24);
    r.view();
    CHECK(r.v->tracks[0].trig_mask == (1u << 3));
    // A longer length set while recording counts from there.
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.at_tick(22.5 * 24);
    r.send(cmd(Cmd::SetRecLength, 0, 0, 0, 2));
    r.at_tick(53.5 * 24);
    r.view();
    CHECK(r.v->recording && r.v->rec_length_left == 1);
    r.at_tick(55.5 * 24);
    r.view();
    CHECK(!r.v->recording && r.v->playing);
    // Saved with the project; a file without it opens with the length off.
    std::vector<uint8_t> buf(kProjectFileMax);
    const size_t n = project_bytes(r.e->project(), buf.data());
    CHECK(n > 0);
    Project* q = new Project;
    CHECK(project_read(*q, buf.data(), n) && q->rec_length == 2);
    project_init(*q);
    CHECK(q->rec_length == 0);
    delete q;
}

// Motion: a touched Q-Link's moves become locks on the steps passed (each the value at that
// step), heard at once; the track's own value stays. SHIFT + touch erases them as it passes.
void test_motion() {
    Rig r;
    const int t = 4;
    int param = 0;
    while (param == kPSteps || step_field_param(param)) param++;
    for (int s = 0; s < 16; s++) r.send(cmd(Cmd::SetStep, t, s, 0, 1));
    r.send(cmd(Cmd::SelectTrack, t));
    const float base = r.e->project().tracks[t].params[param];
    r.view();
    const int depth0 = r.v->undo_depth;
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.play();
    r.at_tick(0.25 * 24);
    r.send(cmd(Cmd::MotionTouch, t, 0, param, 1));
    for (int k = 0; k < 16; k++) {
        r.at_tick((k + 0.5) * 24);
        const float val = 0.1f + 0.05f * float(k);
        r.send(cmd(Cmd::SetParam, t, 0, param, 0, 0, val));
        r.to(r.e->frame() + 64);
        CHECK(std::fabs(r.e->effective(t, param) - param_quantize(param_def(MachineId(r.e->project().tracks[t].machine), param), val)) < 0.01f);
        r.view();
        CHECK(r.v->rec_motion == (1u << param));
    }
    r.at_tick(16.5 * 24);
    r.send(cmd(Cmd::MotionTouch, t, 0, param, 0));
    r.at_tick(20 * 24);
    r.view();
    CHECK(r.v->rec_motion == 0);
    CHECK(r.e->project().tracks[t].params[param] == base);   // the track's own value untouched
    for (int s = 0; s < 16; s++) {
        const Step& st = r.step(t, s);
        const int i = st.find_lock(param);
        CHECK(i >= 0);
        const float want = 0.1f + 0.05f * float(s == 0 ? 15 : s - 1);   // step 0 passed last, at 16
        if (i >= 0) CHECK(st.locks[i].value == lock_byte(want));
    }
    // SHIFT + touch: one cycle removes them.
    r.send(cmd(Cmd::MotionTouch, t, 0, param, 2));
    r.view();
    CHECK(r.v->rec_motion_erase == (1u << param));
    r.at_tick(36.5 * 24);
    r.send(cmd(Cmd::MotionTouch, t, 0, param, 0));
    for (int s = 0; s < 16; s++) CHECK(r.step(t, s).find_lock(param) < 0 && r.step(t, s).trig());
    // A source without touch (kern-ui) records until it rests for a quarter second.
    r.at_tick(40.5 * 24);
    r.send(cmd(Cmd::NudgeParam, t, 0, param, 0, 0, 0.2f));
    r.at_tick(52.5 * 24);
    int locked = 0;
    for (int s = 0; s < 16; s++) locked += r.step(t, s).find_lock(param) >= 0;
    CHECK(locked >= 1 && locked <= 3);
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 0));
    r.view();
    CHECK(r.v->undo_depth == depth0 + 1);
    r.send(cmd(Cmd::Undo));
    for (int s = 0; s < 16; s++) CHECK(r.step(t, s).nlocks == 0 && r.step(t, s).trig());
}

// DELETE + key: that note's trigs go as the playhead passes; other notes stay.
void test_erase() {
    Rig r;
    const int t = 4;
    for (int s = 0; s < 16; s++) r.send(cmd(Cmd::SetStepNote, t, s, 0, (s & 1) ? 64 : 60));
    r.send(cmd(Cmd::SelectTrack, t));
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.play();
    r.at_tick(0.5 * 24);
    r.send(cmd(Cmd::RecErase, t, 0, 0, 60, 1));
    r.view();
    CHECK(r.v->rec_erase_count == 1 && r.v->rec_erase_notes[0] == 60);
    r.at_tick(16.5 * 24);
    r.send(cmd(Cmd::RecErase, t, 0, 0, 60, 0));
    r.view();
    CHECK(r.v->rec_erase_count == 0);
    for (int s = 0; s < 16; s++) CHECK(r.step(t, s).trig() == ((s & 1) != 0));
    // Not heard once erased: the even steps are silent from step 2 on.
    const uint64_t a = r.f0 + uint64_t(1.5 * kStep), b = r.f0 + uint64_t(16.5 * kStep);
    CHECK(r.count_trigs(t, a, b) == 7);   // steps 3, 5 .. 15
}

// A drum column can erase away from Record To, and overlapping holds have independent releases.
void test_erase_other_track() {
    Rig r;
    r.send(cmd(Cmd::SelectTrack, 4));
    r.send(cmd(Cmd::SetStep, 0, 1, 0, 1));
    r.send(cmd(Cmd::SetStep, 0, 2, 0, 1));
    r.send(cmd(Cmd::SetStep, 4, 1, 0, 1));
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.play();
    r.at_tick(0.5 * 24);
    r.send(cmd(Cmd::RecErase, 0, 0, 0, -1, 1));
    r.send(cmd(Cmd::RecErase, 0, 0, 0, -1, 1));
    r.send(cmd(Cmd::RecErase, 0, 0, 0, -1, 0));
    r.view();
    CHECK(r.v->rec_track == 4 && r.v->rec_erase_count == 1 && r.v->rec_erase_notes[0] == 255);
    r.at_tick(1.5 * 24);
    CHECK(!r.step(0, 1).trig() && r.step(4, 1).trig());
    r.send(cmd(Cmd::RecErase, 0, 0, 0, -1, 0));
    r.at_tick(2.5 * 24);
    r.view();
    CHECK(r.v->rec_erase_count == 0 && r.step(0, 2).trig());
}

// The ARP's notes are what is recorded (the keys only feed it).
void test_arp() {
    Rig r;
    const int t = 4;
    r.send(cmd(Cmd::SelectTrack, t));
    r.send(cmd(Cmd::ArpToggle, t, 0, 0, 1));
    r.send(cmd(Cmd::SetArpField, t, 0, int(ArpField::Rate), 3));   // 1/16
    r.send(cmd(Cmd::SetArpField, t, 0, int(ArpField::Mode), 0));   // UP
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.play();
    r.at_tick(0.9 * 24);
    r.send(cmd(Cmd::NoteOn, t, 0, 0, 60, 100));
    r.send(cmd(Cmd::NoteOn, t, 0, 0, 67, 100));
    r.at_tick(8.9 * 24);
    r.send(cmd(Cmd::NoteOff, t, 0, 0, 60));
    r.send(cmd(Cmd::NoteOff, t, 0, 0, 67));
    r.at_tick(12 * 24);
    int n = 0, sixty = 0;
    for (int s = 1; s <= 8; s++) {
        const Step& st = r.step(t, s);
        if (!st.trig()) continue;
        n++;
        sixty += st.note == 60;
        CHECK(st.note == 60 || st.note == 67);
        CHECK(st.micro == 0);
    }
    CHECK(n == 8);
    CHECK(sixty == 4);   // UP over the chord: alternating
    for (int s = 9; s < 16; s++) CHECK(!r.step(t, s).trig());
}

// Count-in: a key in the last half step before the downbeat lands on step 0, heard once.
void test_countin_tail() {
    Rig r;
    r.send(cmd(Cmd::SetCountIn, 0, 0, 0, 1));
    r.send(cmd(Cmd::SetRecQuantize, 0, 0, 0, 0));
    const uint64_t start = r.e->frame();
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    const uint64_t down = start + uint64_t(4 * 96 * kTf);   // four beats of clicks, then step 0
    r.to(down - uint64_t(5 * kTf));
    r.send(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
    r.to(down + uint64_t(4 * kStep));
    CHECK(r.step(0, 0).trig() && r.step(0, 0).micro == -5);
    CHECK(r.count_trigs(0, start, r.e->frame()) == 1);
}

// Everything above with the allocation guard up.
void test_noalloc() {
    Rig r;
    const int t = 4;
    for (int s = 0; s < 16; s += 2) r.send(cmd(Cmd::SetStep, t, s, 0, 1));
    r.send(cmd(Cmd::SelectTrack, t));
    float buf[2 * Engine::kBlock];
    g_allocs = 0;
    g_forbid = true;
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 1));
    r.send(cmd(Cmd::PlayFromTop));
    for (int b = 0; b < 3000; b++) {
        if (b == 100) r.send(cmd(Cmd::NoteOn, t, 0, 0, 60, 100));
        if (b == 140) r.send(cmd(Cmd::NoteOff, t, 0, 0, 60));
        if (b == 200) r.send(cmd(Cmd::MotionTouch, t, 0, 0, 1));
        if (b > 200 && b < 600 && (b % 20) == 0) r.send(cmd(Cmd::NudgeParam, t, 0, 0, 0, 0, 0.01f));
        if (b == 600) r.send(cmd(Cmd::MotionTouch, t, 0, 0, 0));
        if (b == 700) r.send(cmd(Cmd::RecErase, t, 0, 0, 60, 1));
        if (b == 900) r.send(cmd(Cmd::RecErase, t, 0, 0, 60, 0));
        if (b == 1000) r.send(cmd(Cmd::MotionTouch, t, 0, 0, 2));
        if (b == 1200) r.send(cmd(Cmd::MotionTouch, t, 0, 0, 0));
        if (b == 1300) r.send(cmd(Cmd::ArpToggle, t, 0, 0, 1));
        if (b == 1310) r.send(cmd(Cmd::NoteOn, t, 0, 0, 62, 100));
        if (b == 1800) r.send(cmd(Cmd::NoteOff, t, 0, 0, 62));
        if (b == 2000) r.send(cmd(Cmd::SetRecQuantize, 0, 0, 0, 0));
        if (b == 2500) r.send(cmd(Cmd::Stop));
        if (b == 2600) r.send(cmd(Cmd::Undo));
        r.e->render(buf, (b % 3) == 0 ? 17 : Engine::kBlock);
        if ((b % 12) == 0) r.e->build_view(*r.v);
    }
    g_forbid = false;
    CHECK(g_allocs == 0);
}

// The panel side (STEP control map) against the real engine: REC / OVERDUB / punch out, the
// record settings page, motion touch and SHIFT + touch, DELETE + key.
struct Panel {
    Rig r;
    step::StepMap map;
    std::vector<Command> sent;
    uint64_t now = 1000 * step::kMs;
    Panel() {
        map.set_sink({this, &Panel::push});
        sync();
    }
    static bool push(void* u, const Command& c) {
        auto* p = static_cast<Panel*>(u);
        p->sent.push_back(c);
        p->r.e->command(c);
        return true;
    }
    void sync() {
        r.to(r.e->frame() + 64);
        map.on_view(*r.v, now);
    }
    void ev(Control c, EventKind k, int v = 100) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(v);
        map.on_event(e, now);
        now += 30 * step::kMs;
        sync();
    }
    void tap(Control c) { ev(c, EventKind::Press); ev(c, EventKind::Release, 0); }
    void select_record_mode(bool overdub) {
        ev(Control::Shift, EventKind::Press);
        tap(Control::Rec);
        ev(Control::Shift, EventKind::Release, 0);
        ev(qlink(2), EventKind::Turn, overdub ? 2 : -2);
        ev(Control::Shift, EventKind::Press);
        tap(Control::Rec);
        ev(Control::Shift, EventKind::Release, 0);
    }
    const Command* last(Cmd t) const {
        for (auto it = sent.rbegin(); it != sent.rend(); ++it)
            if (it->type == t) return &*it;
        return nullptr;
    }
};

// Review A3: ordinary selection preserves a pin; the arm row identifies the effective
// destination. Explicit arming retargets a pin, while FOLLOW remains FOLLOW.
void test_panel_record_destination() {
    for (bool pinned : {false, true}) {
        Panel p;
        if (pinned) p.r.send(cmd(Cmd::SetRecordTo, 0, 0, 0, 0));
        p.sync();
        p.tap(track_sel(2));
        CHECK(p.r.v->selected_track == 2);
        CHECK(p.r.v->rec_track == (pinned ? 0 : 2));
        p.tap(Control::RecArm);
        SurfaceOut out{};
        SurfaceView sv{};
        p.map.render(out, sv, p.now);
        CHECK(out.leds[uint16_t(track_assign(pinned ? 0 : 2))] == Led::On);
        CHECK(out.leds[uint16_t(track_assign(pinned ? 2 : 0))] == Led::Dim);
        p.tap(track_assign(1));
        CHECK(p.r.v->selected_track == 1 && p.r.v->rec_track == 1);
        CHECK(p.r.v->rec_to == (pinned ? 2 : 0));
        // A blank REPLACE pass empties only the destination indicated by the arm row.
        p.select_record_mode(false);
        for (int t = 0; t < 3; ++t) p.r.send(cmd(Cmd::ToggleStep, t, 0));
        p.tap(Control::Play);
        p.tap(Control::Rec);
        p.r.to(p.r.e->frame() + uint64_t(17 * kStep));
        p.tap(Control::Rec);
        p.tap(Control::Stop);
        CHECK(p.r.step(0, 0).trig() && !p.r.step(1, 0).trig() && p.r.step(2, 0).trig());
        p.tap(Control::Undo);
        CHECK(p.r.step(0, 0).trig() && p.r.step(1, 0).trig() && p.r.step(2, 0).trig());
    }
}

void test_panel_arm_across_bank() {
    for (bool overdub : {false, true}) {
        Panel p;
        p.r.send(cmd(Cmd::AddBank));
        p.r.send(cmd(Cmd::SetRecordTo, 0, 0, 0, 0));
        p.sync();
        p.tap(Control::Right);
        p.tap(Control::RecArm);
        p.tap(track_assign(1));
        CHECK(p.r.v->track_count >= 16 && p.r.v->rec_track == 9 && p.r.v->rec_to == 10);
        p.select_record_mode(overdub);
        for (int t : {0, 9, 10}) p.r.send(cmd(Cmd::ToggleStep, t, 0));
        p.tap(Control::Play);
        p.tap(Control::Rec);
        p.r.to(p.r.e->frame() + uint64_t(17 * kStep));
        CHECK(p.r.step(0, 0).trig() && p.r.step(10, 0).trig());
        CHECK(p.r.step(9, 0).trig() == overdub);
        // Mid-take explicit arming moves both the pin and played-note destination.
        p.tap(track_assign(2));
        p.tap(Control::Note);
        p.ev(Control(uint16_t(Control::Pad0) + 56), EventKind::Press);
        CHECK(p.r.v->rec_track == 10 && p.r.v->rec_to == 11);
        CHECK(p.last(Cmd::NoteOn) && p.last(Cmd::NoteOn)->track == 10);
        p.ev(Control(uint16_t(Control::Pad0) + 56), EventKind::Release, 0);
        p.tap(Control::Rec);
        p.tap(Control::Stop);
    }
}

// C: already implemented on this checkout. ASSIGN shows its compatible upper
// Track Select row and the tracks on that side, without repurposing the lower row.
void test_assign_row_feedback() {
    Panel p;
    p.r.send(cmd(Cmd::XfSide, 0, 0, 0, 1));
    p.r.send(cmd(Cmd::XfSide, 1, 0, 0, 2));
    p.sync();
    SurfaceOut a{}, b{};
    SurfaceView sv{};
    p.ev(Control::AssignA, EventKind::Press);
    p.map.render(a, sv, p.now);
    p.ev(Control::AssignA, EventKind::Release, 0);
    p.ev(Control::AssignB, EventKind::Press);
    p.map.render(b, sv, p.now);
    const auto bright = [](const Rgb& c) { return int(c.r) + int(c.g) + int(c.b); };
    CHECK(bright(a.rows[0]) > bright(b.rows[0]));
    CHECK(bright(b.rows[1]) > bright(a.rows[1]));
    CHECK(std::memcmp(&a.rows[8], &b.rows[8], 8 * sizeof(Rgb)) == 0);
}

void test_panel() {
    Panel p;
    p.r.send(cmd(Cmd::SetStep, 0, 3, 0, 1));
    p.tap(Control::Play);
    p.tap(Control::Rec);
    CHECK(p.last(Cmd::RecordArm) && p.last(Cmd::RecordArm)->a == 1 && p.last(Cmd::RecordArm)->b == 0);
    CHECK(p.map.rec_overdub() && p.r.v->rec_mode == 2);
    p.r.to(p.r.e->frame() + uint64_t(5 * kStep));
    CHECK(p.r.step(0, 3).trig());
    p.tap(Control::Rec);                           // REC while recording: always out
    CHECK(p.last(Cmd::RecordArm)->a == 0 && p.r.v->rec_mode == 0 && !p.r.v->recording);
    p.tap(Control::Stop);
    // REPLACE is an explicit choice on the record settings page (SHIFT + REC, Q3).
    p.select_record_mode(false);
    CHECK(!p.map.rec_overdub());
    p.tap(Control::Rec);
    CHECK(p.last(Cmd::RecordArm)->a == 1 && p.last(Cmd::RecordArm)->b == 1 && p.r.v->rec_mode == 1);
    p.tap(Control::Rec);
    CHECK(p.r.v->rec_mode == 0);

    // SHIFT + REC: Q1 quantize, Q2 count-in; SHIFT + REC again closes.
    p.ev(Control::Shift, EventKind::Press);
    p.tap(Control::Rec);
    p.ev(Control::Shift, EventKind::Release, 0);
    CHECK(p.map.knob_page() == step::KnobPage::Record);
    CHECK(p.r.v->rec_mode == 0);
    p.ev(qlink(2), EventKind::Turn, 2);
    p.ev(qlink(0), EventKind::Turn, -2);
    CHECK(p.r.v->rec_quantize == 0);
    p.ev(qlink(0), EventKind::Turn, 4);
    CHECK(p.r.v->rec_quantize == 2);
    p.ev(qlink(1), EventKind::Turn, 2);
    CHECK(p.r.v->count_in == 1);
    p.ev(qlink(1), EventKind::Turn, -2);
    p.ev(Control::Shift, EventKind::Press);
    p.tap(Control::Rec);
    p.ev(Control::Shift, EventKind::Release, 0);
    CHECK(p.map.knob_page() == step::KnobPage::Track);

    // Recording and playing: touch = motion, SHIFT + touch = erase, let go = end.
    p.tap(Control::Play);
    p.tap(Control::Rec);                           // adds: the overdub setting is on
    CHECK(p.r.v->rec_mode == 2);
    p.ev(qlink(2), EventKind::Touch);
    CHECK(p.last(Cmd::MotionTouch) && p.last(Cmd::MotionTouch)->a == 1 && p.last(Cmd::MotionTouch)->param == 2);
    p.ev(qlink(2), EventKind::Turn, 3);
    CHECK(p.r.v->rec_motion == (1u << 2));
    p.ev(qlink(2), EventKind::Untouch, 0);
    CHECK(p.last(Cmd::MotionTouch)->a == 0 && p.r.v->rec_motion == 0);
    p.ev(Control::Shift, EventKind::Press);
    p.ev(qlink(3), EventKind::Touch);
    p.ev(Control::Shift, EventKind::Release, 0);
    CHECK(p.last(Cmd::MotionTouch)->a == 2 && p.r.v->rec_motion_erase == (1u << 3));
    CHECK(!p.last(Cmd::ResetParam));
    p.ev(qlink(3), EventKind::Untouch, 0);
    CHECK(p.r.v->rec_motion_erase == 0);

    // DELETE + key (NOTE mode): erase while held; not a note.
    p.tap(Control::Note);
    p.sent.clear();
    p.ev(Control::Delete, EventKind::Press);
    const Control pad = Control(uint16_t(Control::Pad0) + 56);
    p.ev(pad, EventKind::Press);
    CHECK(p.last(Cmd::RecErase) && p.last(Cmd::RecErase)->b == 1 && !p.last(Cmd::NoteOn));
    CHECK(p.r.v->rec_erase_count == 1);
    p.ev(pad, EventKind::Release, 0);
    p.ev(Control::Delete, EventKind::Release, 0);
    CHECK(p.last(Cmd::RecErase)->b == 0 && p.r.v->rec_erase_count == 0);
    p.tap(Control::Rec);                           // out; DELETE + key plays again
    p.sent.clear();
    p.ev(Control::Delete, EventKind::Press);
    p.ev(pad, EventKind::Press);
    CHECK(p.last(Cmd::NoteOn) && !p.last(Cmd::RecErase));
    p.ev(pad, EventKind::Release, 0);
    p.ev(Control::Delete, EventKind::Release, 0);

    // SHIFT + REC Q4 RECORD TO, Q5 LENGTH; armed, keys play and record the Record To track, and
    // the selected track's Q-Links are not motion-recorded.
    p.r.send(cmd(Cmd::SelectTrack, 2));
    p.sync();
    p.ev(Control::Shift, EventKind::Press);
    p.tap(Control::Rec);
    p.ev(Control::Shift, EventKind::Release, 0);
    p.ev(qlink(3), EventKind::Turn, 2);
    CHECK(p.last(Cmd::SetRecordTo) && p.last(Cmd::SetRecordTo)->a == 0 && p.r.v->rec_to == 1);
    p.ev(qlink(4), EventKind::Turn, 4);
    CHECK(p.r.v->rec_length == 2);
    p.ev(Control::Shift, EventKind::Press);
    p.tap(Control::Rec);
    p.ev(Control::Shift, EventKind::Release, 0);
    p.tap(Control::Rec);
    CHECK(p.r.v->recording && p.r.v->rec_track == 0 && p.r.v->selected_track == 2);
    p.sent.clear();
    p.ev(pad, EventKind::Press);
    CHECK(p.last(Cmd::NoteOn) && p.last(Cmd::NoteOn)->track == 0);
    p.ev(pad, EventKind::Release, 0);
    CHECK(p.last(Cmd::NoteOff) && p.last(Cmd::NoteOff)->track == 0);
    p.ev(qlink(2), EventKind::Touch);
    CHECK(!p.last(Cmd::MotionTouch));
    p.ev(qlink(2), EventKind::Untouch, 0);
    p.tap(Control::Rec);                           // out: keys play the selected track again
    p.sent.clear();
    p.ev(pad, EventKind::Press);
    CHECK(p.last(Cmd::NoteOn) && p.last(Cmd::NoteOn)->track == 2);
    p.ev(pad, EventKind::Release, 0);
}

}  // namespace

int main() {
    test_placement_off();
    test_quantize_and_swing();
    test_velocity_gate();
    test_replace();
    test_replace_follow();
    test_record_to();
    test_rec_length();
    test_motion();
    test_erase();
    test_erase_other_track();
    test_arp();
    test_countin_tail();
    test_noalloc();
    test_panel();
    test_panel_record_destination();
    test_panel_arm_across_bank();
    test_assign_row_feedback();
    return finish("test_engine_record");
}
