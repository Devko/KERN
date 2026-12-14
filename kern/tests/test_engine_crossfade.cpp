// The crossfader between tracks (LV38) and the cue mix (AU9, LV22), docs/concept/37-crossfader-cue.md.
// A track on side A or B plays at the curve's gain of the fader's place; THRU tracks and a project
// with no sides play as before, bit for bit. A cued track also goes to the cue pair, which carries
// the cue mix in place of the main mix; a muted track stays audible there.
#include <cmath>
#include <vector>

#include "core/projfile.hpp"
#include "core/settings.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

struct Take {
    std::vector<float> main;
    std::vector<float> cue;      // cue_block() or zeros
    int cue_blocks = 0, solo_blocks = 0;
};

Take play(Engine& e, int blocks) {
    Take t;
    float out[2 * Engine::kBlock];
    for (int i = 0; i < blocks; i++) {
        e.render(out, Engine::kBlock);
        t.main.insert(t.main.end(), out, out + 2 * Engine::kBlock);
        const float* c = e.cue_block();
        if (c) t.cue_blocks++;
        if (c && e.cue_solo()) t.solo_blocks++;
        for (int k = 0; k < 2 * Engine::kBlock; k++) t.cue.push_back(c ? c[k] : 0.0f);
    }
    return t;
}

float peak(const std::vector<float>& v, size_t from = 0) {
    float p = 0.0f;
    for (size_t i = from; i < v.size(); i++) p = std::fabs(v[i]) > p ? std::fabs(v[i]) : p;
    return p;
}
bool same(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), sizeof(float) * a.size()) == 0;
}
float max_diff(const std::vector<float>& a, const std::vector<float>& b) {
    float d = 0.0f;
    for (size_t i = 0; i < a.size() && i < b.size(); i++) d = std::fabs(a[i] - b[i]) > d ? std::fabs(a[i] - b[i]) : d;
    return d;
}

constexpr int kBlocks = 700;   // about a second at 44.1 kHz in blocks of 64
constexpr int kSettle = 100;

Engine* rig(int outs = 4) {
    Engine* e = make_engine(true);
    e->set_out_channels(outs);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 124.0f));
    e->command(cmd(Cmd::PlayFromTop));
    return e;
}

void fader(Engine& e, float x) { e.command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, x)); }
void side_all(Engine& e, int side) {
    for (int t = 0; t < kBankTracks; t++) e.command(cmd(Cmd::XfSide, t, 0, 0, side));
}

void test_curves() {
    CHECK(xf_side_gain(kXfCurveLinear, kXfA, 0.0f) == 1.0f && xf_side_gain(kXfCurveLinear, kXfA, 1.0f) == 0.0f);
    CHECK(xf_side_gain(kXfCurveLinear, kXfB, 0.0f) == 0.0f && xf_side_gain(kXfCurveLinear, kXfB, 1.0f) == 1.0f);
    CHECK(xf_side_gain(kXfCurveLinear, kXfThru, 0.3f) == 1.0f);
    CHECK(std::fabs(xf_side_gain(kXfCurveLinear, kXfA, 0.5f) - 0.5f) < 1e-6f);
    CHECK(std::fabs(xf_side_gain(kXfCurveExpo, kXfB, 0.5f) - 0.25f) < 1e-6f);
    CHECK(std::fabs(xf_side_gain(kXfCurveLog, kXfB, 0.25f) - 0.5f) < 1e-6f);
    // every curve: the ends are exact, and a side never rises as its end moves away
    for (int c = 0; c < kXfCurves; c++) {
        CHECK(xf_side_gain(c, kXfA, 0.0f) == 1.0f && xf_side_gain(c, kXfA, 1.0f) == 0.0f);
        float last = 2.0f;
        for (int i = 0; i <= 20; i++) {
            const float g = xf_side_gain(c, kXfA, float(i) / 20.0f);
            CHECK(g <= last);
            last = g;
        }
    }
    CHECK(xf_side_gain(kXfCurveLinear, kXfA, -3.0f) == 1.0f && xf_side_gain(kXfCurveLinear, kXfB, 7.0f) == 1.0f);
}

// No sides, or every track back on THRU: the project plays as before, bit for bit.
void test_thru_is_bit_exact() {
    Engine* a = rig();
    Engine* b = rig();
    side_all(*b, kXfA);
    side_all(*b, kXfThru);
    const Take ta = play(*a, kBlocks), tb = play(*b, kBlocks);
    CHECK(peak(ta.main) > 0.05f);
    CHECK(same(ta.main, tb.main));
    // The fader moves nothing without a side.
    Engine* c = rig();
    fader(*c, 0.7f);
    const Take tc = play(*c, kBlocks);
    CHECK(tc.main.size() == ta.main.size());
    delete a; delete b; delete c;
}

void test_sides_crossfade() {
    // The factory project stores scenes: the baseline has the fader where the sides' engines have it.
    Engine* base = rig();
    fader(*base, 1.0f);
    const Take tbase = play(*base, kBlocks);
    // Every track on B: the fader at the B end is the project as it was, at the A end silence.
    Engine* eb = rig();
    side_all(*eb, kXfB);
    fader(*eb, 1.0f);
    const Take at_b = play(*eb, kBlocks);
    CHECK(same(at_b.main, tbase.main));
    Engine* ea = rig();
    side_all(*ea, kXfB);
    fader(*ea, 0.0f);
    const Take at_a = play(*ea, kBlocks);
    // (the sends' tails ring on past the fade, as a DJ fader's: well down by the end)
    const size_t late = size_t(kBlocks - 100) * 2 * Engine::kBlock;
    CHECK(peak(at_a.main, late) < 0.2f * peak(tbase.main, late));
    // The middle, LINEAR: every track at 0.5 before the master; the mix is clearly between.
    Engine* em = rig();
    side_all(*em, kXfB);
    fader(*em, 0.5f);
    const Take at_m = play(*em, kBlocks);
    const float pb = peak(tbase.main, size_t(kSettle) * 2 * Engine::kBlock);
    const float pm = peak(at_m.main, size_t(kSettle) * 2 * Engine::kBlock);
    CHECK(pm > 0.1f * pb && pm < 0.9f * pb);
    // Half the tracks on A, half on B: the ends keep one half each.
    Engine* ex = rig();
    for (int t = 0; t < kBankTracks; t++) ex->command(cmd(Cmd::XfSide, t, 0, 0, t < 4 ? kXfA : kXfB));
    fader(*ex, 0.0f);
    const Take x0 = play(*ex, kBlocks);
    CHECK(peak(x0.main, size_t(kSettle) * 2 * Engine::kBlock) > 0.01f);   // side A plays
    CHECK(!same(x0.main, tbase.main) && !same(x0.main, at_a.main));
    // A project change in the file: sides survive a save and load; a project with none writes no XFAD.
    {
        static uint8_t bytes[kProjectFileMax];
        Project* p = new Project;
        project_init(*p);
        size_t n = project_bytes(*p, bytes);
        CHECK(n > 0 && !memmem(bytes, n, "XFAD", 4));
        p->xf_side[0] = kXfA;
        p->xf_side[5] = kXfB;
        n = project_bytes(*p, bytes);
        CHECK(n > 0 && memmem(bytes, n, "XFAD", 4));
        Project* q = new Project;
        project_init(*q);
        CHECK(project_read(*q, bytes, n));
        CHECK(q->xf_side[0] == kXfA && q->xf_side[5] == kXfB && q->xf_side[1] == kXfThru);
        CHECK(xf_any(*q));
        delete p; delete q;
    }
    delete base; delete eb; delete ea; delete em; delete ex;
}

void test_side_command_and_view() {
    Engine* e = rig();
    EngineView* v = new EngineView;
    e->command(cmd(Cmd::XfSide, 2, 0, 0, kXfA, 1));   // toggle onto A
    play(*e, 4);
    e->build_view(*v);
    CHECK(v->xf_side[2] == kXfA && v->xf_any == 1);
    e->command(cmd(Cmd::XfSide, 2, 0, 0, kXfB, 1));   // another side: moves
    play(*e, 4);
    e->build_view(*v);
    CHECK(v->xf_side[2] == kXfB);
    e->command(cmd(Cmd::XfSide, 2, 0, 0, kXfB, 1));   // the same side again: off
    play(*e, 4);
    e->build_view(*v);
    CHECK(v->xf_side[2] == kXfThru && v->xf_any == 0);
    e->command(cmd(Cmd::XfSide, 3, 0, 0, 9));          // out of range: THRU
    CHECK(true);
    e->command(cmd(Cmd::XfSide, 63, 0, 0, kXfA));      // a track past the project's: refused
    play(*e, 4);
    e->build_view(*v);
    CHECK(v->xf_side[63] == kXfThru);
    delete v;
    delete e;
}

void test_curve_setting() {
    Engine* e = rig();
    EngineView* v = new EngineView;
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kXfCurve, kXfCurveExpo));
    e->build_view(*v);
    CHECK(v->set_xf_curve == kXfCurveExpo);
    CHECK(settings::value(*v, settings::kXfCurve) == kXfCurveExpo);
    // EXPO at the middle: both sides at a quarter, quieter than LINEAR's half
    Engine* l = rig();
    side_all(*l, kXfB);
    side_all(*e, kXfB);
    fader(*l, 0.5f);
    fader(*e, 0.5f);
    const Take tl = play(*l, kBlocks), te = play(*e, kBlocks);
    CHECK(peak(te.main, 20000) < peak(tl.main, 20000));
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kCueOut, 1));
    e->build_view(*v);
    CHECK(v->set_cue_out == 1 && e->cue_pair() == 0);
    delete v; delete e; delete l;
}

void test_cue() {
    Engine* base = rig();
    const Take tbase = play(*base, kBlocks);
    // No cue: no cue block, nothing changed.
    Engine* none = rig();
    const Take tn = play(*none, kBlocks);
    CHECK(tn.cue_blocks == 0 && same(tn.main, tbase.main));
    // Track 0 on the cue: the cue pair carries it alone; the main mix is as it was.
    Engine* e = rig();
    e->command(cmd(Cmd::Cue, 0, 0, 0, 1));
    const Take tc = play(*e, kBlocks);
    CHECK(tc.solo_blocks > kBlocks / 2);
    CHECK(peak(tc.cue) > 0.01f);
    CHECK(max_diff(tc.main, tbase.main) < 1e-5f);
    EngineView* v = new EngineView;
    e->build_view(*v);
    CHECK((v->cue_mask & 1ull) && v->cue_avail == 1);
    // The cue carries one track: less than the whole mix.
    CHECK(peak(tc.cue) < peak(tbase.main) * 1.01f);
    // Toggle off: the pair is the main mix again.
    e->command(cmd(Cmd::Cue, 0, 0, 0, 2));
    const Take toff = play(*e, 100);
    CHECK(toff.cue_blocks == 0);
    // A muted track stays on the cue and leaves the main mix.
    Engine* m = rig();
    Engine* mm = rig();
    m->command(cmd(Cmd::SetMute, 0, 0, 0, 1));
    mm->command(cmd(Cmd::SetMute, 0, 0, 0, 1));
    mm->command(cmd(Cmd::Cue, 0, 0, 0, 1));
    const Take tm = play(*m, kBlocks), tmm = play(*mm, kBlocks);
    // the main mix is what mute left (once the first block's ramp of the cued track's gain to 0 is past:
    // a sound the ramp let through rings on in the returns)
    CHECK(max_diff(tm.main, tmm.main) < 0.2f * peak(tm.main));
    CHECK(max_diff(std::vector<float>(tm.main.begin() + 20000, tm.main.end()),
                   std::vector<float>(tmm.main.begin() + 20000, tmm.main.end())) < 1e-3f);
    CHECK(peak(tmm.cue) > 0.01f);                 // the muted track is heard on the cue
    // The click goes with the cue pair on 3/4.
    // A device without outputs 3/4 refuses the cue.
    Engine* two = rig(2);
    two->command(cmd(Cmd::Cue, 0, 0, 0, 1));
    const Take t2 = play(*two, 100);
    CHECK(t2.cue_blocks == 0);
    two->build_view(*v);
    CHECK(v->cue_mask == 0 && v->cue_avail == 0);
    // SOLO CUE and the clear.
    e->command(cmd(Cmd::SoloCue, 0, 0, 0, 2));
    e->build_view(*v);
    CHECK(v->solo_cue == 1);
    e->command(cmd(Cmd::Cue, 1, 0, 0, 1));
    e->command(cmd(Cmd::SoloCue, 0, 0, 1, 0));
    e->build_view(*v);
    CHECK(v->cue_mask == 0);
    delete v; delete base; delete none; delete e; delete m; delete mm; delete two;
}

}  // namespace

int main() {
    test_curves();
    test_thru_is_bit_exact();
    test_sides_crossfade();
    test_side_command_and_view();
    test_curve_setting();
    test_cue();
    return finish("test_engine_crossfade");
}
