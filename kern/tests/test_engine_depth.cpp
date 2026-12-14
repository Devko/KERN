// Performance depth (03 §3): trig conditions over pattern cycles (A:B, FIRST, FILL, PRE), retrigs
// placed to the sample inside a block, micro-timing late and early (across the pattern's end),
// the ARP's note order and grid, the chain advancing exactly at the pattern's end and jumping, and
// all of it surviving save / load and undo.
#include <cmath>
#include <vector>

#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;

constexpr float kBpm = 124.0f;
double tick_frames() { return double(float(44100.0f * 60.0f / (kBpm * 96.0f))); }
double step_frames() { return 24.0 * tick_frames(); }

// An empty project: every track of every pattern 16 steps, no trigs.
Engine* empty_engine() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, kBpm));
    return e;
}

void trig(Engine& e, int t, int s) { e.command(cmd(Cmd::SetStep, t, s, 0, 1)); }
void field(Engine& e, int t, int s, StepField f, int v) { e.command(cmd(Cmd::SetStepField, t, s, int(f), v)); }

// Plays until `until` and returns every trig frame of track t (one per block at most: the tests
// keep hits further apart than a block).
std::vector<uint32_t> trig_frames(Engine& e, int t, double until, std::vector<int>* notes = nullptr) {
    std::vector<uint32_t> out;
    e.build_view(*g_view);
    uint32_t last = g_view->tracks[t].last_trig_frame;
    while (double(e.frame()) < until) {
        run_blocks(e, 1);
        e.build_view(*g_view);
        const uint32_t f = g_view->tracks[t].last_trig_frame;
        if (f != last) {
            out.push_back(f);
            if (notes) notes->push_back(g_view->arp_last_note);
            last = f;
        }
    }
    return out;
}

double g_f0 = 0.0;   // the frame PlayFromTop started at
// The bar a trig frame falls in (a trig on a bar line may be a frame early by rounding).
int bar_of(uint32_t frame) { return int((double(frame) - g_f0 + 100.0) / (16.0 * step_frames())); }

void test_conditions() {
    Engine* e = empty_engine();
    // Track 0: 2:4 (index 13). Track 1: FIRST. Track 2: FILL. Track 3: NOT FILL.
    // Track 4: 1:2 on step 0, PRE on step 8. Track 5: 1:2 on step 0, NOT PRE on step 8.
    trig(*e, 0, 0); field(*e, 0, 0, StepField::Cond, 13);
    trig(*e, 1, 0); field(*e, 1, 0, StepField::Cond, 5);
    trig(*e, 2, 0); field(*e, 2, 0, StepField::Cond, 1);
    trig(*e, 3, 0); field(*e, 3, 0, StepField::Cond, 2);
    trig(*e, 4, 0); field(*e, 4, 0, StepField::Cond, 7);
    trig(*e, 4, 8); field(*e, 4, 8, StepField::Cond, 3);
    trig(*e, 5, 0); field(*e, 5, 0, StepField::Cond, 7);
    trig(*e, 5, 8); field(*e, 5, 8, StepField::Cond, 4);
    run_blocks(*e, 2);   // a start after frame 0: a trig at frame 0 would not change last_trig_frame
    g_f0 = double(e->frame());
    e->command(cmd(Cmd::PlayFromTop));
    std::vector<int> bars[6];
    std::vector<int> pre_steps[2];
    const double bar = 16.0 * step_frames();
    // FILL held during bars 2 and 3.
    for (int b = 0; b < 8; b++) {
        e->command(cmd(Cmd::Fill, 0, 0, 0, b == 2 || b == 3));
        // Track view per block: collect every track's trigs in this bar.
        uint32_t last[6];
        e->build_view(*g_view);
        for (int t = 0; t < 6; t++) last[t] = g_view->tracks[t].last_trig_frame;
        while (double(e->frame()) + 64.0 < g_f0 + double(b + 1) * bar) {   // up to the block holding the next bar line
            run_blocks(*e, 1);
            e->build_view(*g_view);
            for (int t = 0; t < 6; t++) {
                const uint32_t f = g_view->tracks[t].last_trig_frame;
                if (f != last[t]) {
                    bars[t].push_back(bar_of(f));
                    if (t >= 4) pre_steps[t - 4].push_back(int(std::lround((std::fmod(double(f) - g_f0 + 100.0, bar) - 100.0) / step_frames())));
                    last[t] = f;
                }
            }
        }
    }
    CHECK((bars[0] == std::vector<int>{1, 5}));             // 2:4: the second pass of every four
    CHECK((bars[1] == std::vector<int>{0}));                // FIRST
    CHECK((bars[2] == std::vector<int>{2, 3}));             // FILL
    CHECK((bars[3] == std::vector<int>{0, 1, 4, 5, 6, 7})); // NOT FILL
    // 1:2 plays bars 0 2 4 6; PRE follows it within the bar, NOT PRE fills the other bars.
    CHECK((bars[4] == std::vector<int>{0, 0, 2, 2, 4, 4, 6, 6}));
    CHECK((bars[5] == std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7}));
    for (size_t i = 0; i < pre_steps[1].size(); i++) CHECK(pre_steps[1][i] == (bars[5][i] % 2 == 0 ? 0 : 8));
    e->build_view(*g_view);
    CHECK(g_view->cond_mask[0] == 1u && g_view->cond_mask[4] == ((1u << 0) | (1u << 8)));
    CHECK(g_view->loop_count[0] == 7);
    std::printf("  conditions: 2:4 bars %zu, FIRST %zu, FILL %zu, NOT FILL %zu\n", bars[0].size(), bars[1].size(),
                bars[2].size(), bars[3].size());
    // A pattern switch restarts the count: FIRST plays again.
    e->command(cmd(Cmd::CopyPattern, 0, 0, 0, 0, 1));
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 1));
    const auto f = trig_frames(*e, 1, g_f0 + 10.0 * bar);
    CHECK(f.size() == 1 && bar_of(f[0]) == 8);
    delete e;
}

void test_retrig_and_micro() {
    Engine* e = empty_engine();
    // Track 0: step 0 retrigs 4 hits at 1/32 (12 ticks), ramp down.
    trig(*e, 0, 0);
    field(*e, 0, 0, StepField::RetrigCount, 4);
    field(*e, 0, 0, StepField::RetrigRate, 2);
    field(*e, 0, 0, StepField::RetrigRamp, 2);
    // Track 1: step 4 late by 12/24, step 8 early by 12/24, step 0 early by 6/24 (fires in the
    // previous pass's last step: across the pattern's end).
    trig(*e, 1, 4); field(*e, 1, 4, StepField::Micro, 12);
    trig(*e, 1, 8); field(*e, 1, 8, StepField::Micro, -12);
    trig(*e, 1, 0); field(*e, 1, 0, StepField::Micro, -6);
    run_blocks(*e, 3);   // a start off the block grid: hits land mid-block
    const double f0 = double(e->frame());
    e->command(cmd(Cmd::PlayFromTop));
    const double tf = tick_frames(), sf = step_frames(), bar = 16.0 * sf;
    const auto r = trig_frames(*e, 0, f0 + 2.0 * bar - 64.0);
    CHECK(r.size() == 8);
    for (size_t i = 0; i < r.size() && i < 8; i++) {
        const double want = f0 + double(i / 4) * bar + double(i % 4) * 12.0 * tf;
        CHECK(std::fabs(double(r[i]) - want) <= 1.0);
        if (i < 4) std::printf("  retrig hit %zu at %u, want %.1f (block offset %d)\n", i, r[i], want, int(r[i] % 64));
    }
    delete e;

    e = empty_engine();
    trig(*e, 1, 4); field(*e, 1, 4, StepField::Micro, 12);
    trig(*e, 1, 8); field(*e, 1, 8, StepField::Micro, -12);
    trig(*e, 1, 0); field(*e, 1, 0, StepField::Micro, -6);
    run_blocks(*e, 5);
    const double g0 = double(e->frame());
    e->command(cmd(Cmd::PlayFromTop));
    const auto m = trig_frames(*e, 1, g0 + 2.0 * bar - 64.0);
    // Pass 1: step 0 on the grid (nothing before the start), step 4 late, step 8 early, step 0 of
    // pass 2 early (before the pattern's end), pass 2's steps 4 and 8.
    const double want[] = {g0, g0 + 4.0 * sf + 12.0 * tf, g0 + 8.0 * sf - 12.0 * tf, g0 + bar - 6.0 * tf,
                           g0 + bar + 4.0 * sf + 12.0 * tf, g0 + bar + 8.0 * sf - 12.0 * tf, g0 + 2.0 * bar - 6.0 * tf};
    CHECK(m.size() == 7);
    for (size_t i = 0; i < m.size() && i < 7; i++) {
        CHECK(std::fabs(double(m[i]) - want[i]) <= 1.0);
        std::printf("  micro trig %zu at %u, want %.1f\n", i, m[i], want[i]);
    }
    delete e;
}

void test_arp() {
    // The note cycle itself.
    const uint8_t keys[3] = {64, 60, 67};
    uint8_t c[kArpMaxCycle];
    int n = arp_cycle(keys, 3, 0, 1, c);
    CHECK(n == 3 && c[0] == 60 && c[1] == 64 && c[2] == 67);
    n = arp_cycle(keys, 3, 1, 1, c);
    CHECK(n == 3 && c[0] == 67 && c[1] == 64 && c[2] == 60);
    n = arp_cycle(keys, 3, 2, 2, c);   // up-down over two octaves: 60 64 67 72 76 79 76 72 67 64
    CHECK(n == 10 && c[5] == 79 && c[6] == 76 && c[9] == 64);
    n = arp_cycle(keys, 3, 4, 1, c);   // as played
    CHECK(n == 3 && c[0] == 64 && c[1] == 60 && c[2] == 67);

    Engine* e = empty_engine();
    const int t = 4;   // VA
    e->command(cmd(Cmd::ArpToggle, t, 0, 0, 1));
    e->command(cmd(Cmd::SetArpField, t, 0, int(ArpField::Rate), 3));   // 1/16
    e->command(cmd(Cmd::SetArpField, t, 0, int(ArpField::Mode), 0));   // up
    e->command(cmd(Cmd::SelectTrack, t));
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 1);
    const double start = double(e->frame());
    e->command(cmd(Cmd::NoteOn, t, 0, 0, 64, 100));
    e->command(cmd(Cmd::NoteOn, t, 0, 0, 60, 100));
    e->command(cmd(Cmd::NoteOn, t, 0, 0, 67, 100));
    std::vector<int> notes;
    const auto f = trig_frames(*e, t, start + 8.0 * step_frames(), &notes);
    CHECK(notes.size() >= 7);
    const int want[] = {60, 64, 67, 60, 64, 67, 60};
    for (size_t i = 0; i < 7 && i < notes.size(); i++) CHECK(notes[i] == want[i]);
    // After the key's own hit, the hits sit on the sixteenth grid of the song.
    for (size_t i = 1; i < f.size(); i++) {
        const double steps = (double(f[i]) - (start - 64.0)) / step_frames();
        CHECK(std::fabs(steps - std::round(steps)) * step_frames() <= 1.0);
    }
    e->build_view(*g_view);
    CHECK(g_view->arp_on && g_view->arp_held_count == 3 && (g_view->arp_mask >> t & 1u));
    // Release: the arp stops. Latch: it plays on without keys until a fresh chord replaces it.
    e->command(cmd(Cmd::NoteOff, t, 0, 0, 64));
    e->command(cmd(Cmd::NoteOff, t, 0, 0, 60));
    e->command(cmd(Cmd::NoteOff, t, 0, 0, 67));
    run_blocks(*e, 2);
    auto f2 = trig_frames(*e, t, double(e->frame()) + 4.0 * step_frames());
    CHECK(f2.empty());
    e->command(cmd(Cmd::SetArpField, t, 0, int(ArpField::Latch), 1));
    e->command(cmd(Cmd::NoteOn, t, 0, 0, 48, 90));
    e->command(cmd(Cmd::NoteOff, t, 0, 0, 48));
    e->command(cmd(Cmd::NoteOn, t, 0, 0, 55, 90));   // a fresh chord: 48 is replaced
    e->command(cmd(Cmd::NoteOff, t, 0, 0, 55));
    notes.clear();
    f2 = trig_frames(*e, t, double(e->frame()) + 4.0 * step_frames(), &notes);
    CHECK(f2.size() >= 3);
    for (int nn : notes) CHECK(nn == 55);
    // PLAY from the top moves the arp clock back: the latched arp carries on at once.
    e->command(cmd(Cmd::PlayFromTop));
    f2 = trig_frames(*e, t, double(e->frame()) + 1.5 * step_frames());
    CHECK(!f2.empty());
    // STOP twice (panic) stops a latched arp too.
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    run_blocks(*e, 2);
    f2 = trig_frames(*e, t, double(e->frame()) + 4.0 * step_frames());
    CHECK(f2.empty());
    e->command(cmd(Cmd::ArpToggle, t, 0, 0, 0));
    run_blocks(*e, 2);
    f2 = trig_frames(*e, t, double(e->frame()) + 4.0 * step_frames());
    CHECK(f2.empty());
    delete e;
}

void test_chain() {
    Engine* e = empty_engine();
    for (int p : {1, 0, 2}) e->command(cmd(Cmd::ChainAppend, 0, 0, 0, p));
    e->build_view(*g_view);
    CHECK(g_view->chain_len == 3 && g_view->chain[0] == 1 && g_view->chain[2] == 2 && !g_view->chain_on);
    e->command(cmd(Cmd::ChainEnable, 0, 0, 0, 1));
    run_blocks(*e, 2);
    const double f0 = double(e->frame());
    e->command(cmd(Cmd::PlayFromTop));   // the song from its first slot
    run_blocks(*e, 1);
    CHECK(e->pattern() == 1);
    e->build_view(*g_view);
    CHECK(g_view->chain_pos == 0 && g_view->chain_next == 1);
    const double bar = 16.0 * step_frames();
    const int seq[] = {0, 2, 1, 0};
    for (int i = 0; i < 4; i++) {
        const double edge = f0 + double(i + 1) * bar;
        while (double(e->frame()) + 64.0 < edge) run_blocks(*e, 1);
        const int before = e->pattern();
        run_blocks(*e, 1);   // the block holding the edge
        CHECK(before == (i == 0 ? 1 : seq[i - 1]));
        CHECK(e->pattern() == seq[i]);
    }
    // Jump to slot 2 at the end of the pattern; SHIFT (b = 1): now.
    e->command(cmd(Cmd::ChainJump, 0, 0, 0, 2, 0));
    CHECK(e->queued() == 2);
    e->build_view(*g_view);
    CHECK(g_view->chain_next == 2);
    while (e->queued() != 255) run_blocks(*e, 1);
    CHECK(e->pattern() == 2);
    e->build_view(*g_view);
    CHECK(g_view->chain_pos == 2 && g_view->chain_next == 0);
    e->command(cmd(Cmd::ChainJump, 0, 0, 0, 1, 1));
    CHECK(e->pattern() == 0);
    e->build_view(*g_view);
    CHECK(g_view->chain_pos == 1);
    // Delete, clear, undo.
    e->command(cmd(Cmd::ChainDelete, 0, 0, 0, 0));
    CHECK(e->project().chain_len == 2 && e->project().chain[0] == 0);
    e->command(cmd(Cmd::ChainClear));
    CHECK(e->project().chain_len == 0);
    e->command(cmd(Cmd::Undo));
    CHECK(e->project().chain_len == 2);
    e->command(cmd(Cmd::Undo));
    CHECK(e->project().chain_len == 3 && e->project().chain[0] == 1);
    // Chain off: the pattern loops.
    e->command(cmd(Cmd::ChainEnable, 0, 0, 0, 0));
    const int p = e->pattern();
    run_blocks(*e, int(2.0 * bar / 64.0) + 2);
    CHECK(e->pattern() == p);
    delete e;
}

void test_save_load_and_undo() {
    Engine* e = empty_engine();
    trig(*e, 2, 3);
    field(*e, 2, 3, StepField::Cond, 11);
    field(*e, 2, 3, StepField::Micro, -17);
    field(*e, 2, 3, StepField::RetrigCount, 6);
    field(*e, 2, 3, StepField::RetrigRate, 4);
    field(*e, 2, 3, StepField::RetrigRamp, 1);
    e->command(cmd(Cmd::ArpToggle, 5, 0, 0, 1));
    e->command(cmd(Cmd::SetArpField, 5, 0, int(ArpField::Mode), 2));
    e->command(cmd(Cmd::SetArpField, 5, 0, int(ArpField::Octaves), 3));
    e->command(cmd(Cmd::SetArpField, 5, 0, int(ArpField::Gate), 80));
    e->command(cmd(Cmd::SetArpField, 5, 0, int(ArpField::Latch), 1));
    for (int p : {3, 3, 7, 0}) e->command(cmd(Cmd::ChainAppend, 0, 0, 0, p));
    e->command(cmd(Cmd::ChainEnable, 0, 0, 0, 1));
    static uint8_t buf[kProjectFileMax], buf2[kProjectFileMax];
    const size_t n = project_write(e->project(), buf, sizeof buf);
    CHECK(n > 0);
    Project* p = new Project;
    CHECK(project_read(*p, buf, n));
    const Step& s = step_at(*p, 0, 2, 3);
    CHECK(s.trig() && s.cond == 11 && s.micro == -17 && s.retrig == 6 && step_retrig_rate(s) == 4 &&
          step_retrig_ramp(s) == 1);
    const Track& tr = p->tracks[5];
    CHECK(tr.arp_on && tr.arp_mode == 2 && tr.arp_octaves == 3 && tr.arp_gate == 80 && tr.arp_latch);
    CHECK(p->chain_on && p->chain_len == 4 && p->chain[0] == 3 && p->chain[2] == 7 && p->chain[3] == 0);
    CHECK(project_write(*p, buf2, sizeof buf2) == n && std::memcmp(buf, buf2, n) == 0);
    // An older reader skips the new chunks: strip them and the rest still loads.
    // (Here: a file without them reads as plain trigs, arp off, no chain.)
    Project* q = new Project;
    project_init(*q);
    step_at(*q, 0, 2, 3) = Step{};
    step_at(*q, 0, 2, 3).flags = kStepTrig;
    step_at(*q, 0, 2, 3).velocity = 100;
    const size_t nq = project_write(*q, buf2, sizeof buf2);
    CHECK(project_read(*p, buf2, nq) && p->chain_len == 0 && !p->tracks[5].arp_on &&
          step_at(*p, 0, 2, 3).cond == 0);
    delete q;
    delete p;
    // Undo: a knob turn on a field is one step.
    for (int i = 0; i < 10; i++) e->command(cmd(Cmd::NudgeStepField, 2, 3, int(StepField::Micro), 1));
    CHECK(step_at(e->project(), 0, 2, 3).micro == -7);
    e->command(cmd(Cmd::Undo));
    CHECK(step_at(e->project(), 0, 2, 3).micro == -17);
    // Clamped ranges.
    field(*e, 2, 3, StepField::Micro, 99);
    CHECK(step_at(e->project(), 0, 2, 3).micro == 23);
    field(*e, 2, 3, StepField::Cond, 99);
    CHECK(step_at(e->project(), 0, 2, 3).cond == kTrigConds - 1);
    // A field on a step without a trig does nothing.
    field(*e, 2, 4, StepField::Cond, 3);
    CHECK(step_at(e->project(), 0, 2, 4).cond == 0);
    // The view carries the selected track's fields.
    e->command(cmd(Cmd::SelectTrack, 2));
    e->build_view(*g_view);
    CHECK((g_view->detail_flags & kDetailTrig) && g_view->step_micro[3] == 23 && g_view->step_retrig[3] == 6 &&
          g_view->step_retrig_rate[3] == 4 && g_view->step_retrig_ramp[3] == 1);
    CHECK(g_view->retrig_mask[2] == (1u << 3) && g_view->micro_mask[2] == (1u << 3));
    delete e;
}

void test_cond_table() {
    // 1:2 2:2 1:3 2:3 3:3 1:4 2:4 3:4 4:4 at indices 7..15.
    const int a[] = {1, 2, 1, 2, 3, 1, 2, 3, 4}, b[] = {2, 2, 3, 3, 3, 4, 4, 4, 4};
    for (int i = 0; i < 9; i++)
        for (uint32_t loop = 0; loop < 12; loop++)
            CHECK(trig_cond_passes(7 + i, loop, false, false) == (int(loop % uint32_t(b[i])) == a[i] - 1));
    char name[8];
    std::snprintf(name, sizeof name, "%d:%d", a[6], b[6]);
    CHECK(std::strcmp(trig_cond_name(13), name) == 0);
}

}  // namespace

int main() {
    test_cond_table();
    test_conditions();
    test_retrig_and_micro();
    test_arp();
    test_chain();
    test_save_load_and_undo();
    return finish("test_engine_depth");
}
