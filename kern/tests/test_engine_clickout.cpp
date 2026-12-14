// CLICK OUT (LV26; live review LP2/LD1, A68): where the click and the count-in leave. MAIN: in the
// main mix (outputs 1/2, and 3/4, which copy it). 3/4: the main mix keeps none of it, bit for bit,
// and outputs 3/4 get it alone through Engine::cue_block(); JAM REC (which records the main mix)
// leaves it out. BOTH: as MAIN. A device with 2 outputs plays it as MAIN whatever is set. The
// setting is the rig's: session.cfg click_out=, 3/4 when the file has none.
#include <cmath>
#include <cstdlib>
#include <unistd.h>
#include <vector>

#include "engine/jamrec.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

struct Take {
    std::vector<float> main;   // outputs 1/2: what render() wrote
    std::vector<float> cue;    // the click for outputs 3/4 alone (0 when cue_block() is null)
    int cue_blocks = 0;        // blocks with a cue_block()
};

Take play(Engine& e, int blocks) {
    Take t;
    float out[2 * Engine::kBlock];
    for (int i = 0; i < blocks; i++) {
        e.render(out, Engine::kBlock);
        t.main.insert(t.main.end(), out, out + 2 * Engine::kBlock);
        const float* c = e.cue_block();
        if (c) t.cue_blocks++;
        for (int k = 0; k < 2 * Engine::kBlock; k++) t.cue.push_back(c ? c[k] : 0.0f);
    }
    return t;
}

float peak(const std::vector<float>& v) {
    float p = 0.0f;
    for (float x : v) p = std::fabs(x) > p ? std::fabs(x) : p;
    return p;
}

bool same(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), sizeof(float) * a.size()) == 0;
}

// An engine with `outs` outputs, CLICK OUT `mode`, the metronome `on`, playing from the top.
Engine* rig(bool factory, int outs, int mode, bool on) {
    Engine* e = make_engine(factory);
    e->set_out_channels(outs);
    e->command(cmd(Cmd::ClickOut, 0, 0, 0, mode));
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 120.0f));
    e->command(cmd(Cmd::Metronome, 0, 0, 0, on ? 1 : 0));
    e->command(cmd(Cmd::PlayFromTop));
    return e;
}

constexpr int kSecond = 689;   // blocks of 64 at 44.1 kHz

// An empty project: the click is all there is, so where it lands is plain.
void test_click_lands_where_set() {
    Engine* m = rig(false, 4, kClickOutMain, true);
    Engine* c = rig(false, 4, kClickOut34, true);
    Engine* b = rig(false, 4, kClickOutBoth, true);
    const Take tm = play(*m, kSecond), tc = play(*c, kSecond), tb = play(*b, kSecond);
    CHECK(peak(tm.main) > 0.05f);   // MAIN: in the main mix (3/4 copy it)
    CHECK(tm.cue_blocks == 0);
    CHECK(same(tb.main, tm.main));  // BOTH: the same while 3/4 copy the main mix
    CHECK(tb.cue_blocks == 0);
    CHECK(peak(tc.main) == 0.0f);   // 3/4: none on outputs 1/2
    CHECK(tc.cue_blocks > 0);
    CHECK(same(tc.cue, tm.main));   // the same click, at the same level, on 3/4 alone
    EngineView* v = new EngineView;
    c->build_view(*v);
    CHECK(v->click_out == kClickOut34 && v->click_out_main == 0);
    delete v;
    delete m;
    delete c;
    delete b;
}

// The factory set playing: on 3/4 the main mix is bit for bit the one without a click.
void test_main_mix_untouched() {
    Engine* off = rig(true, 4, kClickOut34, false);
    Engine* c = rig(true, 4, kClickOut34, true);
    const Take to = play(*off, 2 * kSecond), tc = play(*c, 2 * kSecond);
    CHECK(peak(to.main) > 0.05f);
    CHECK(same(tc.main, to.main));
    CHECK(to.cue_blocks == 0 && tc.cue_blocks > 0);
    CHECK(peak(tc.cue) > 0.05f);
    delete off;
    delete c;
}

// The count-in (REC from stop) takes the same way.
void test_count_in() {
    for (int mode : {kClickOutMain, kClickOut34}) {
        Engine* e = make_engine(false);
        e->set_out_channels(4);
        e->command(cmd(Cmd::ClickOut, 0, 0, 0, mode));
        e->command(cmd(Cmd::SetCountIn, 0, 0, 0, 1));
        e->command(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
        const Take t = play(*e, kSecond);   // two of the four beats at 120
        if (mode == kClickOutMain) {
            CHECK(peak(t.main) > 0.05f && t.cue_blocks == 0);
        } else {
            CHECK(peak(t.main) == 0.0f && peak(t.cue) > 0.05f);
        }
        delete e;
    }
}

// Two outputs (the desktop): 3/4 plays as MAIN, and the view says so.
void test_two_outputs_fall_back() {
    Engine* m = rig(false, 2, kClickOutMain, true);
    Engine* c = rig(false, 2, kClickOut34, true);
    const Take tm = play(*m, kSecond), tc = play(*c, kSecond);
    CHECK(peak(tc.main) > 0.05f && tc.cue_blocks == 0);
    CHECK(same(tc.main, tm.main));
    EngineView* v = new EngineView;
    c->build_view(*v);
    CHECK(v->click_out == kClickOut34 && v->click_out_main == 1);
    delete v;
    delete m;
    delete c;
}

// JAM REC records the main mix: the click on MAIN, none on 3/4.
void test_jam_rec() {
    for (int mode : {kClickOutMain, kClickOut34}) {
        Engine* e = rig(false, 4, mode, true);
        e->command(cmd(Cmd::JamRec, 0, 0, 0, 1));
        const Take t = play(*e, kSecond);
        JamRing& g = e->jam();
        const uint32_t n = g.w.load() - g.r.load();
        CHECK(n == uint32_t(kSecond * Engine::kBlock));
        float pk = 0.0f;
        for (uint32_t i = 0; i < 2 * n; i++) pk = std::fabs(g.buf[i]) > pk ? std::fabs(g.buf[i]) : pk;
        if (mode == kClickOutMain) {
            CHECK(pk > 0.05f);
        } else {
            CHECK(pk == 0.0f);
            CHECK(peak(t.cue) > 0.05f);   // while 3/4 had it
        }
        delete e;
    }
}

// The rig keeps it: session.cfg click_out=, 3/4 for a rig without the line, and a change on the
// panel written back. Not an undo step.
void test_session() {
    char dir[] = "/tmp/kern-clickout-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    char path[600];
    std::snprintf(path, sizeof path, "%s/session.cfg", dir);
    {   // a session.cfg from before LV26: no click_out= line
        FILE* f = std::fopen(path, "w");
        std::fputs("dirty=0\nclean=1\nclock=0\n", f);
        std::fclose(f);
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        st.startup(*e, true);
        CHECK(e->click_out() == kClickOut34);
        e->command(cmd(Cmd::ClickOut, 0, 0, 0, kClickOutBoth));
        e->command(cmd(Cmd::Undo));
        run_blocks(*e, 1);
        CHECK(e->click_out() == kClickOutBoth);
        st.poll(*e);
        delete e;
    }
    {
        FILE* f = std::fopen(path, "r");
        char text[512] = {};
        CHECK(f && std::fread(text, 1, sizeof text - 1, f) > 0);
        if (f) std::fclose(f);
        CHECK(std::strstr(text, "click_out=2\n") != nullptr);
    }
    {
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        st.startup(*e, true);
        CHECK(e->click_out() == kClickOutBoth);
        e->command(cmd(Cmd::ClickOut, 0, 0, 0, kClickOutMain));
        st.poll(*e);
        delete e;
    }
    {
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        st.startup(*e, true);
        CHECK(e->click_out() == kClickOutMain);
        delete e;
    }
    {   // a value out of range: the default
        FILE* f = std::fopen(path, "w");
        std::fputs("dirty=0\nclean=1\nclick_out=9\n", f);
        std::fclose(f);
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        st.startup(*e, true);
        CHECK(e->click_out() == kClickOutDefault);
        delete e;
    }
    {   // a new rig: 3/4
        char fresh[] = "/tmp/kern-clickout-XXXXXX";
        CHECK(mkdtemp(fresh) != nullptr);
        Storage st;
        st.init(fresh);
        Engine* e = make_engine();
        st.startup(*e, true);
        CHECK(e->click_out() == kClickOut34);
        delete e;
    }
    // An engine alone (the headless render, the other tests) starts at MAIN.
    Engine* e = make_engine();
    CHECK(e->click_out() == kClickOutMain);
    delete e;
}

}  // namespace

int main() {
    test_click_lands_where_set();
    test_main_mix_untouched();
    test_count_in();
    test_two_outputs_fall_back();
    test_jam_rec();
    test_session();
    return finish("test_engine_clickout");
}
