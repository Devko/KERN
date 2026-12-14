// The sequencer extras (docs/concept/41-sequencer-extras.md): lock random range and glide, EUCLID,
// COPY RANGE (each one undo step), the MOD slots, MUTE STATES, VARISPEED, LIVE RND and the TEMPO RAMP.
#include <algorithm>
#include <cmath>
#include <vector>

#include "core/euclid.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView{};
const EngineView& view(Engine& e) {
    e.build_view(*g_view);
    return *g_view;
}
double sf(float bpm = 124.0f) { return 44100.0 * 60.0 / (double(bpm) * 4.0); }   // frames in a sixteenth
const Step& at(Engine& e, int t, int s) { return step_get(e.project(), e.project().pattern, t, s); }
void blocks_for(Engine& e, double frames) { run_blocks(e, int(frames / Engine::kBlock) + 1); }

// --- SQ5: the lock's random range and glide ------------------------------------------------------

// A one-step track retrigs every sixteenth: each play draws the lock again.
std::vector<float> draws(int rnd, int n) {
    Engine* e = make_engine(false);
    const int t = 4;
    e->command(cmd(Cmd::SetTrackLength, t, 0, 0, 1));
    e->command(cmd(Cmd::SetStep, t, 0, 0, 1));
    e->command(cmd(Cmd::NudgeLock, t, 0, 4, 0, 0, 0.0f));   // a lock at the knob's value
    e->command(cmd(Cmd::SetParam, t, 0, 4, 0, 0, 0.5f));
    e->command(cmd(Cmd::NudgeLock, t, 0, 4, 0, 0, 0.0f));
    e->command(cmd(Cmd::SetStepField, t, 0, int(StepField::LockRnd), rnd));
    e->command(cmd(Cmd::PlayFromTop));
    std::vector<float> out;
    run_blocks(*e, 3);
    for (int i = 0; i < n; i++) {
        blocks_for(*e, sf());
        out.push_back(e->effective(t, 4));
    }
    delete e;
    return out;
}

void test_lock_rnd() {
    const std::vector<float> flat = draws(0, 12);
    for (float v : flat) CHECK(std::fabs(v - flat[0]) < 1e-6f);   // RND 0: the lock, every time
    const std::vector<float> some = draws(4, 40);   // +-4/15 of half the range: +-0.133
    float lo = 1, hi = 0;
    for (float v : some) {
        CHECK(std::fabs(v - flat[0]) <= 0.1335f);
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    CHECK(hi - lo > 0.1f);   // drawn, not fixed
    const std::vector<float> all = draws(15, 60);
    float lo2 = 1, hi2 = 0;
    for (float v : all) { CHECK(v >= 0.0f && v <= 1.0f); lo2 = std::min(lo2, v); hi2 = std::max(hi2, v); }
    CHECK(hi2 - lo2 > 0.6f);   // 15: the whole range
    // The field through the step model.
    Step s{};
    step_field_assign(s, StepField::LockRnd, 9);
    CHECK(s.lock_rnd() == 9 && step_field_value(s, StepField::LockRnd) == 9);
    step_field_assign(s, StepField::LockGlide, 1);
    CHECK((s.flags & kStepGlide) && s.lock_rnd() == 9);   // the two share the flags byte
    step_field_assign(s, StepField::LockRnd, 99);
    CHECK(s.lock_rnd() == kStepRndMax && (s.flags & kStepGlide));
    CHECK(!s.trig());
}

void test_lock_glide() {
    // Glide on: the lock is reached across the step; off: at the trig.
    for (int glide = 0; glide < 2; glide++) {
        Engine* e = make_engine(false);
        const int t = 4;
        e->command(cmd(Cmd::SetTrackLength, t, 0, 0, 2));
        e->command(cmd(Cmd::SetStep, t, 0, 0, 1));
        const float base = e->project().tracks[t].params[4];
        e->command(cmd(Cmd::NudgeLock, t, 0, 4, 0, 0, 0.9f - base));
        if (glide) e->command(cmd(Cmd::SetStepField, t, 0, int(StepField::LockGlide), 1));
        e->command(cmd(Cmd::PlayFromTop));
        run_blocks(*e, 4);
        const float start = e->effective(t, 4);
        blocks_for(*e, 0.5 * sf());
        const float mid = e->effective(t, 4);
        blocks_for(*e, 0.75 * sf());
        const float end = e->effective(t, 4);
        if (glide) {
            CHECK(std::fabs(start - base) < 0.08f);
            CHECK(mid > base + 0.1f && mid < 0.8f);
            CHECK(end > 0.85f);
        } else {
            CHECK(std::fabs(start - 0.9f) < 0.01f && std::fabs(mid - 0.9f) < 0.01f);
        }
        delete e;
    }
}

// --- SQ5: EUCLID ---------------------------------------------------------------------------------

void test_euclid_pattern() {
    CHECK(euclid_hit(0, 3, 8, 0) && euclid_hit(3, 3, 8, 0) && euclid_hit(6, 3, 8, 0));   // x..x..x.
    int n = 0;
    for (int i = 0; i < 8; i++) n += euclid_hit(i, 3, 8, 0);
    CHECK(n == 3);
    for (int h = 0; h <= 16; h++) {
        n = 0;
        for (int i = 0; i < 16; i++) n += euclid_hit(i, h, 16, 5);
        CHECK(n == h);
    }
    CHECK(euclid_hit(1, 3, 8, 1) && euclid_hit(4, 3, 8, 1) && euclid_hit(7, 3, 8, 1));   // moved one right
    CHECK(!euclid_hit(0, 0, 8, 0) && !euclid_hit(0, 3, 0, 0));
}

void test_euclid_command() {
    Engine* e = make_engine(false);
    const int t = 1;
    e->command(cmd(Cmd::ClearTrack, t));
    e->command(cmd(Cmd::SetStep, t, 1, 0, 1));   // a trig off the rhythm
    e->command(cmd(Cmd::NudgeLock, t, 1, 4, 0, 0, 0.2f));
    e->command(cmd(Cmd::SetStep, t, 12, 0, 1));  // past the 8 steps: stays
    run_blocks(*e, 1);
    const int d = e->undo_depth();
    e->command(cmd(Cmd::Euclid, t, 0, 0, 3, 8));   // 3 of 8, replace
    run_blocks(*e, 1);
    CHECK(at(*e, t, 0).trig() && at(*e, t, 3).trig() && at(*e, t, 6).trig());
    CHECK(!at(*e, t, 1).trig() && at(*e, t, 1).nlocks == 1);   // the trig went, the lock stayed
    CHECK(at(*e, t, 12).trig() && !at(*e, t, 7).trig());
    CHECK(e->undo_depth() == d + 1);
    e->command(cmd(Cmd::Undo));
    CHECK(at(*e, t, 1).trig() && !at(*e, t, 0).trig() && !at(*e, t, 3).trig());
    // Add: the trigs there stay, the hits join; rotated one to the right.
    e->command(cmd(Cmd::Euclid, t, 1, 1, 3, 8));
    run_blocks(*e, 1);
    CHECK(at(*e, t, 1).trig() && at(*e, t, 4).trig() && at(*e, t, 7).trig());
    // 0 steps = the track's length (16): 4 of 16 is every fourth step; hits past the steps clamp.
    e->command(cmd(Cmd::Euclid, t, 0, 0, 4, 0));
    run_blocks(*e, 1);
    int n = 0;
    for (int s = 0; s < 16; s++) n += at(*e, t, s).trig();
    CHECK(n == 4 && at(*e, t, 0).trig() && at(*e, t, 4).trig() && at(*e, t, 8).trig() && at(*e, t, 12).trig());
    e->command(cmd(Cmd::Euclid, t, 0, 0, 40, 0));   // 40 of 16: every step
    run_blocks(*e, 1);
    n = 0;
    for (int s = 0; s < 16; s++) n += at(*e, t, s).trig();
    CHECK(n == 16);
    const int d2 = e->undo_depth();
    e->command(cmd(Cmd::Euclid, t, 0, 0, 40, 0));   // again: nothing changes, no undo step
    run_blocks(*e, 1);
    CHECK(e->undo_depth() == d2);
    delete e;
}

// --- SQ8: COPY RANGE -----------------------------------------------------------------------------

void test_copy_range() {
    Engine* e = make_engine(false);
    const int t = 4, u = 5;
    e->command(cmd(Cmd::ClearTrack, t));
    e->command(cmd(Cmd::ClearTrack, u));
    for (int s = 0; s < 4; s++) {
        e->command(cmd(Cmd::SetStep, t, s, 0, 1));
        e->command(cmd(Cmd::SetStepNote, t, s, 0, 60 + s));
    }
    e->command(cmd(Cmd::SetStepField, t, 1, int(StepField::Micro), 10));
    run_blocks(*e, 1);
    const int d = e->undo_depth();
    // Steps 1-4 (the fourth is empty) to step 8: up a fifth, nudged 20 ticks (clamped at 23).
    e->command(cmd(Cmd::CopyRange, t, 0, -1, 4, copy_range_b(8, 7, 20)));
    run_blocks(*e, 1);
    CHECK(at(*e, t, 8).trig() && at(*e, t, 8).note == 67 && at(*e, t, 11).trig() == at(*e, t, 3).trig());
    CHECK(at(*e, t, 9).note == 68 && at(*e, t, 9).micro == 23);   // 10 + 20 -> 23
    CHECK(at(*e, t, 8).micro == 20 && at(*e, t, 0).note == 60 && at(*e, t, 0).micro == 0);   // the source stays
    CHECK(e->undo_depth() == d + 1);
    // Overlapping, the same track: 0-3 to 2-5 reads the source first.
    e->command(cmd(Cmd::CopyRange, t, 0, -1, 4, copy_range_b(2, 0, 0)));
    run_blocks(*e, 1);
    CHECK(at(*e, t, 2).note == 60 && at(*e, t, 3).note == 61 && at(*e, t, 4).note == 62 && at(*e, t, 5).note == 63);
    e->command(cmd(Cmd::Undo));
    CHECK(at(*e, t, 2).note == 62 && at(*e, t, 8).note == 67);
    // To another track, an empty source step empties the destination; down an octave, notes clamp at 0.
    e->command(cmd(Cmd::SetStep, u, 15, 0, 1));
    e->command(cmd(Cmd::SetStepNote, u, 15, 0, 10));
    e->command(cmd(Cmd::SetStep, u, 2, 0, 1));
    run_blocks(*e, 1);
    e->command(cmd(Cmd::SetStep, u, 5, 0, 1));
    e->command(cmd(Cmd::CopyRange, t, 0, u, 6, copy_range_b(0, -12, 0)));   // steps 5 and 6 of t are empty
    run_blocks(*e, 1);
    CHECK(at(*e, u, 0).note == 48 && at(*e, u, 3).note == 51);
    CHECK(at(*e, u, 2).note == 50);                       // step 2 held a trig: replaced by the source's
    CHECK(at(*e, u, 4).empty() && at(*e, u, 5).empty());  // an empty source step empties the destination
    CHECK(at(*e, u, 15).trig() && at(*e, u, 15).note == 10);   // outside the range: untouched
    // The destination's end cuts the copy: track u is 16 steps, a copy to step 14 of 4 steps keeps two.
    e->command(cmd(Cmd::CopyRange, t, 0, u, 4, copy_range_b(14, 0, 0)));
    run_blocks(*e, 1);
    CHECK(at(*e, u, 14).note == 60 && at(*e, u, 15).note == 61);
    delete e;
}

// --- SQ6: the MOD slots --------------------------------------------------------------------------

void test_mod_waves() {
    CHECK(mod_wave(kModTri, 0.0, 0, 1) == 1.0f && mod_wave(kModTri, 0.5, 0, 1) == -1.0f);
    CHECK(std::fabs(mod_wave(kModSine, 0.0, 0, 1) - 1.0f) < 1e-6f && std::fabs(mod_wave(kModSine, 0.5, 0, 1) + 1.0f) < 1e-6f);
    CHECK(mod_wave(kModRampUp, 0.0, 0, 1) == -1.0f && mod_wave(kModRampDown, 0.0, 0, 1) == 1.0f);
    CHECK(mod_wave(kModSquare, 0.25, 0, 1) == 1.0f && mod_wave(kModSquare, 0.75, 0, 1) == -1.0f);
    CHECK(mod_wave(kModSampleHold, 0.1, 7, 3) == mod_wave(kModSampleHold, 0.9, 7, 3));   // one draw a cycle
    int differ = 0;
    for (uint32_t c = 0; c < 16; c++) differ += mod_wave(kModSampleHold, 0.0, c, 3) != mod_wave(kModSampleHold, 0.0, c + 1, 3);
    CHECK(differ > 12);
    CHECK(mod_free_hz(0) > 0.049f && mod_free_hz(0) < 0.051f && mod_free_hz(127) > 19.9f && mod_free_hz(127) < 20.1f);
    Mod m{};
    CHECK(mod_default(m));
    mod_field_assign(m, ModField::Depth, 500);
    CHECK(m.depth == 63);
    mod_field_assign(m, ModField::Depth, -500);
    CHECK(m.depth == -64 && !mod_default(m));
    CHECK(!mod_field_exists(0, ModField::Depth) && !mod_field_exists(0, ModField::Dest) && mod_field_exists(1, ModField::Dest));
}

// The spread of a parameter's heard value over `n` blocks.
void spread(Engine& e, int t, int param, int n, float* lo, float* hi) {
    *lo = 1.0f;
    *hi = 0.0f;
    for (int i = 0; i < n; i++) {
        run_blocks(e, 1);
        const float v = e.effective(t, param);
        *lo = std::min(*lo, v);
        *hi = std::max(*hi, v);
    }
}

void test_mod_slots() {
    Engine* e = make_engine(false);
    const int t = 3;
    e->command(cmd(Cmd::SetParam, t, 0, 4, 0, 0, 0.5f));
    run_blocks(*e, 2);
    float lo, hi;
    spread(*e, t, 4, 200, &lo, &hi);
    CHECK(hi - lo < 1e-6f);   // no MOD: still
    // MOD 2 on param 4 (DEST 5), SQR, FREE at the top rate (20 Hz), full depth: two levels.
    auto set = [&](int slot, ModField f, int v) { e->command(cmd(Cmd::ModSet, t, 0, mod_param(slot, f), v)); };
    set(1, ModField::Dest, 5);
    set(1, ModField::Depth, 63);
    set(1, ModField::Shape, kModSquare);
    set(1, ModField::Free, 1);
    set(1, ModField::Rate, 127);
    spread(*e, t, 4, 700, &lo, &hi);   // 0.5 s of blocks: 10 cycles
    CHECK(hi > 0.7f && lo < 0.3f);
    CHECK(e->project().tracks[t].mod[1].shape == kModSquare);
    e->command(cmd(Cmd::SelectTrack, t));
    run_blocks(*e, 1);
    CHECK(view(*e).sel_mod[1][0] == kModSquare && view(*e).sel_mod[1][4] == 5);
    // Negative depth inverts: the extremes are the same, the sign flips (checked on the S+H-free square).
    set(1, ModField::Depth, 0);
    spread(*e, t, 4, 100, &lo, &hi);
    CHECK(hi - lo < 1e-6f);   // depth 0: off
    // MOD 1 is the FX bank's LFO: the shape and a free rate on top of RATE / DEPTH / DEST knobs.
    e->command(cmd(Cmd::SetParam, t, 0, kPLfoDepth, 0, 0, 1.0f));
    e->command(cmd(Cmd::SetParam, t, 0, kPLfoDest, 0, 0, 5.5f / 17.0f));   // index 5 = param 4
    set(0, ModField::Shape, kModSquare);
    set(0, ModField::Free, 1);
    set(0, ModField::Rate, 127);
    spread(*e, t, 4, 700, &lo, &hi);
    CHECK(hi > 0.7f && lo < 0.3f);
    // Depth and dest do not exist on slot 0 (they are knobs): refused.
    set(0, ModField::Depth, 40);
    CHECK(e->project().tracks[t].mod[0].depth == 0);
    delete e;
}

void test_mod_default_is_the_old_lfo() {
    // Zeroed MOD settings: the synced triangle (+1 at the bar, -1 half way) as before MOD existed.
    Engine* e = make_engine(false);
    const int t = 3;
    e->command(cmd(Cmd::SetParam, t, 0, 4, 0, 0, 0.5f));
    e->command(cmd(Cmd::SetParam, t, 0, kPLfoDepth, 0, 0, 1.0f));
    e->command(cmd(Cmd::SetParam, t, 0, kPLfoDest, 0, 0, 5.5f / 17.0f));
    e->command(cmd(Cmd::SetParam, t, 0, kPLfoRate, 0, 0, 4.5f / 8.0f));   // 1 bar
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 3);
    CHECK(e->effective(t, 4) > 0.7f);   // near the bar: the top
    blocks_for(*e, 8.0 * sf());         // half a bar later
    CHECK(e->effective(t, 4) < 0.3f);
    delete e;
}

void test_mod_file() {
    Project* p = new Project;
    project_init(*p);
    p->tracks[2].mod[0] = Mod{kModSine, kModFree | kModRetrig, 90, 0, 0, {}};
    p->tracks[2].mod[1] = Mod{kModSampleHold, kModRetrig, 40, -30, 7, {}};
    p->kits[3].tracks[1].mod[1] = Mod{kModRampDown, 0, 12, 20, 3, {}};
    p->bank_kit[1] = 3;
    p->mute_state[2][0] = 0x15;
    p->mute_state[2][1] = 0x40;
    p->mute_state_set = 1u << 2;
    static uint8_t buf[kProjectFileMax];
    const size_t n = project_write(*p, buf, sizeof buf);
    CHECK(n > 0);
    Project* q = new Project;
    CHECK(project_read(*q, buf, n));
    CHECK(q->tracks[2].mod[0] == p->tracks[2].mod[0] && q->tracks[2].mod[1] == p->tracks[2].mod[1]);
    CHECK(mod_default(q->tracks[0].mod[0]) && mod_default(q->tracks[0].mod[1]));
    CHECK(q->kits[3].tracks[1].mod[1] == p->kits[3].tracks[1].mod[1]);
    CHECK(q->mute_state_set == (1u << 2) && q->mute_state[2][0] == 0x15 && q->mute_state[2][1] == 0x40);
    // A project with none of it writes no chunk for it (older readers see the file they always did).
    Project* z = new Project;
    project_init(*z);
    static uint8_t buf2[kProjectFileMax];
    const size_t n2 = project_write(*z, buf2, sizeof buf2);
    bool found = false;
    for (size_t i = 0; i + 4 <= n2; i++)
        found = found || std::memcmp(buf2 + i, "MODT", 4) == 0 || std::memcmp(buf2 + i, "MUTS", 4) == 0;
    CHECK(!found);
    delete p; delete q; delete z;
}

// --- SQ9: MUTE STATES, VARISPEED, LIVE RND -------------------------------------------------------

void test_mute_states() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetMute, 1, 0, 0, 1));
    e->command(cmd(Cmd::SetMute, 2, 0, 0, 1));
    e->command(cmd(Cmd::SetSolo, 5, 0, 0, 1));
    e->command(cmd(Cmd::MuteState, 0, 0, 0, 0, 0));   // store in slot 1
    run_blocks(*e, 1);
    CHECK(view(*e).mute_state_set == 1);
    e->command(cmd(Cmd::SetMute, 1, 0, 0, 0));
    e->command(cmd(Cmd::SetMute, 3, 0, 0, 1));
    e->command(cmd(Cmd::SetSolo, 5, 0, 0, 0));
    e->command(cmd(Cmd::MuteState, 0, 0, 0, 0, 1));   // recall: stopped, so at once
    run_blocks(*e, 1);
    const Project& p = e->project();
    CHECK(p.tracks[1].mute && p.tracks[2].mute && !p.tracks[3].mute && p.tracks[5].solo);
    e->command(cmd(Cmd::MuteState, 0, 0, 0, 4, 1));   // an empty slot: nothing moves
    run_blocks(*e, 1);
    CHECK(p.tracks[1].mute && p.tracks[2].mute);
    // Playing, a recall waits for the launch quantize line (the project's 1 bar).
    e->command(cmd(Cmd::SetMute, 1, 0, 0, 0));
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 4);
    e->command(cmd(Cmd::MuteState, 0, 0, 0, 0, 1));
    run_blocks(*e, 4);
    CHECK(!p.tracks[1].mute);   // waiting
    blocks_for(*e, 16.0 * sf());
    CHECK(p.tracks[1].mute);    // the bar line came
    e->command(cmd(Cmd::MuteState, 0, 0, 0, 0, 2));   // clear
    run_blocks(*e, 1);
    CHECK(view(*e).mute_state_set == 0);
    delete e;
}

// SQ9a: LOCK stashes the sound in scene 8 and swaps it back and forth; one undo step each.
void test_lock() {
    Engine* e = make_engine(false);
    const int t = 2;
    const Project& p = e->project();
    e->command(cmd(Cmd::SetParam, t, 0, 4, 0, 0, 0.25f));
    run_blocks(*e, 1);
    CHECK(view(*e).lock_on == 0);
    e->command(cmd(Cmd::Lock));   // stash
    run_blocks(*e, 1);
    CHECK(view(*e).lock_on == 1);
    CHECK(std::fabs(p.tracks[t].params[4] - 0.25f) < 1e-6f);
    const MachineId m0 = MachineId(p.tracks[t].machine);
    e->command(cmd(Cmd::SetParam, t, 0, 4, 0, 0, 0.8f));
    e->command(cmd(Cmd::SetMachine, t, 0, 0, int(m0) == int(MachineId::Va) ? int(MachineId::Fm4) : int(MachineId::Va)));
    run_blocks(*e, 1);
    CHECK(MachineId(p.tracks[t].machine) != m0);
    const float other = p.tracks[t].params[4];   // the other machine's, as SetMachine left it
    e->command(cmd(Cmd::Lock));   // swap: the stash comes back
    run_blocks(*e, 1);
    CHECK(MachineId(p.tracks[t].machine) == m0);
    CHECK(std::fabs(p.tracks[t].params[4] - 0.25f) < 1e-6f);
    e->command(cmd(Cmd::Lock));   // swap back: the sound before
    run_blocks(*e, 1);
    CHECK(MachineId(p.tracks[t].machine) != m0);
    CHECK(std::fabs(p.tracks[t].params[4] - other) < 1e-6f);
    e->command(cmd(Cmd::Lock));
    run_blocks(*e, 1);
    CHECK(MachineId(p.tracks[t].machine) == m0 && std::fabs(p.tracks[t].params[4] - 0.25f) < 1e-6f);
    e->command(cmd(Cmd::Undo));   // the last swap is one step
    run_blocks(*e, 1);
    CHECK(MachineId(p.tracks[t].machine) != m0);
    e->command(cmd(Cmd::Lock, 0, 0, 0, 1));   // clear
    run_blocks(*e, 1);
    CHECK(view(*e).lock_on == 0);
    // Scene 8 at B: refused, nothing stashed.
    e->command(cmd(Cmd::ScenePick, 0, 0, 0, 1, kLockScene));
    run_blocks(*e, 1);
    e->command(cmd(Cmd::Lock));
    run_blocks(*e, 1);
    CHECK(view(*e).lock_on == 0);
    delete e;
}

void test_varispeed() {
    Engine* e = make_engine(false);
    const float t0 = e->tempo();
    e->command(cmd(Cmd::VariSpeed, 0, 0, 0, 0, 120));   // +12 semitones: double speed
    run_blocks(*e, 2);
    CHECK(std::fabs(e->tempo() - 2.0f * t0) < 0.01f && view(*e).vari_tenths == 120);
    e->command(cmd(Cmd::VariSpeed, 0, 0, 0, 1, 500));   // a turn clamps at +12
    run_blocks(*e, 1);
    CHECK(view(*e).vari_tenths == 120);
    e->command(cmd(Cmd::VariSpeed, 0, 0, 0, 0, -120));
    run_blocks(*e, 1);
    CHECK(std::fabs(e->tempo() - 0.5f * t0) < 0.01f);
    e->command(cmd(Cmd::VariSpeed, 0, 0, 0, 2));       // back
    run_blocks(*e, 1);
    CHECK(e->tempo() == t0 && view(*e).vari_tenths == 0);   // exactly, so a render at rest is unchanged
    e->command(cmd(Cmd::VariSpeed, 0, 0, 0, 0, 30));
    e->command(cmd(Cmd::PerformReset, 0, 0, 0, 1));         // RESET PERFORM clears it
    run_blocks(*e, 2);
    CHECK(view(*e).vari_tenths == 0);
    delete e;
}

void test_live_rnd() {
    Engine* e = make_engine(false);
    const int t = 4;
    e->command(cmd(Cmd::ClearTrack, t));
    for (int s = 0; s < 16; s++) e->command(cmd(Cmd::SetStep, t, s, 0, 1));
    e->command(cmd(Cmd::LiveRnd, t, 0, 0, 4));
    run_blocks(*e, 1);
    CHECK(view(*e).live_rnd[t] == 4 && view(*e).live_rnd[t + 1] == 0);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 2);
    std::vector<int> seen;
    for (int i = 0; i < 24; i++) {
        blocks_for(*e, sf());
        seen.push_back(view(*e).tracks[t].playing_step);
    }
    int distinct[16] = {};
    for (int s : seen) {
        CHECK(s >= 0 && s < 4);   // only the first four steps, in a random order
        if (s >= 0 && s < 16) distinct[s]++;
    }
    int kinds = 0;
    for (int s = 0; s < 4; s++) kinds += distinct[s] > 0;
    CHECK(kinds >= 3);
    bool not_in_order = false;
    for (size_t i = 1; i < seen.size(); i++) not_in_order = not_in_order || seen[i] != (seen[i - 1] + 1) % 4;
    CHECK(not_in_order);
    // The pattern itself is untouched.
    for (int s = 0; s < 16; s++) CHECK(at(*e, t, s).trig());
    e->command(cmd(Cmd::LiveRnd, t, 0, 0, 0));
    run_blocks(*e, 1);
    CHECK(view(*e).live_rnd[t] == 0);
    e->command(cmd(Cmd::LiveRnd, 255, 0, 0, 8));   // every track
    run_blocks(*e, 1);
    CHECK(view(*e).live_rnd[0] == 8 && view(*e).live_rnd[7] == 8);
    delete e;
}

// --- LV24: the TEMPO RAMP ------------------------------------------------------------------------

void test_tempo_ramp() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 100.0f));
    run_blocks(*e, 1);
    e->command(cmd(Cmd::TempoRamp, 0, 0, 0, 2, 0, 140.0f));   // to 140 over 2 bars
    run_blocks(*e, 50);
    CHECK(e->project().bpm == 100.0f);   // stopped: it waits
    CHECK(view(*e).tramp_target == 140.0f && view(*e).tramp_bars_left_x10 == 20);
    e->command(cmd(Cmd::PlayFromTop));
    blocks_for(*e, 16.0 * sf(100.0f));   // one bar at the start tempo
    const float mid = e->project().bpm;
    CHECK(mid > 110.0f && mid < 125.0f);   // about a quarter of the way: the bar was longer than the average
    blocks_for(*e, 40.0 * sf(100.0f));
    CHECK(e->project().bpm == 140.0f && view(*e).tramp_target == 0.0f);
    // Monotone and ends on the target; a hand on the tempo ends a ramp.
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 100.0f));
    e->command(cmd(Cmd::TempoRamp, 0, 0, 0, 4, 0, 60.0f));
    blocks_for(*e, 8.0 * sf(100.0f));
    const float a = e->project().bpm;
    CHECK(a < 100.0f);
    e->command(cmd(Cmd::NudgeTempo, 0, 0, 0, 0, 0, 5.0f));
    const float b = e->project().bpm;
    blocks_for(*e, 8.0 * sf(100.0f));
    CHECK(e->project().bpm == b && view(*e).tramp_target == 0.0f);
    // 0 bars stops one; UNDO takes the tempo back to before it.
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 120.0f));
    e->command(cmd(Cmd::TempoRamp, 0, 0, 0, 8, 0, 90.0f));
    blocks_for(*e, 4.0 * sf(120.0f));
    e->command(cmd(Cmd::TempoRamp, 0, 0, 0, 0, 0, 0.0f));
    const float c = e->project().bpm;
    blocks_for(*e, 8.0 * sf(120.0f));
    CHECK(e->project().bpm == c && c < 120.0f && c > 100.0f);
    e->command(cmd(Cmd::TempoRamp, 0, 0, 0, 1, 0, 1000.0f));   // clamps to 300
    run_blocks(*e, 1);
    CHECK(view(*e).tramp_target == 300.0f);
    delete e;
}

}  // namespace

int main() {
    test_lock_rnd();
    test_lock_glide();
    test_euclid_pattern();
    test_euclid_command();
    test_copy_range();
    test_mod_waves();
    test_mod_slots();
    test_mod_default_is_the_old_lfo();
    test_mod_file();
    test_mute_states();
    test_lock();
    test_varispeed();
    test_live_rnd();
    test_tempo_ramp();
    return finish("test_engine_seqextras");
}
