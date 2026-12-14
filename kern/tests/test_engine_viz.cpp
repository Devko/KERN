// The visualizer (BACKLOG UI24, docs/concept/26-visualizer.md): the master out's analysis
// (engine/spectrum.hpp: a sine lands in its band at its level, silence is the floor, the engine
// publishes it in the view), the shared model (core/viz.hpp: ballistics, columns, the kinds) and the
// control map's side (MASTER pad 57 turns it on; then every pad only leaves it and sends nothing, the
// jog picks the kind, a mode button leaves, the pads (bass rings) and all eight OLEDs show it, a knob in the
// hand shows its own card).
#include <cmath>
#include <cstring>
#include <vector>
#include "core/viz.hpp"
#include "engine/spectrum.hpp"
#include "engine_check.hpp"
#include "personalities/step/step_map.hpp"

using namespace kern;
using namespace kern::test;

namespace {

int band_of(float hz) {
    for (int n = 0; n < kVizBands; ++n)
        if (hz >= viz::band_edge_hz(n) && hz < viz::band_edge_hz(n + 1)) return n;
    return -1;
}

void test_sine() {
    Spectrum* s = new Spectrum;
    s->init(44100.f);
    float db[kVizBands];
    uint32_t seq = 0;
    s->read(db, &seq);
    CHECK(seq == 0 && db[0] == kVizFloorDb);
    CHECK(!s->analyse());   // nothing pushed yet
    for (float hz : {60.f, 1000.f, 8000.f}) {
        float blk[2 * 64];
        double ph = 0.0;
        for (int b = 0; b < 64; ++b) {   // 4096 frames: the window is full
            for (int i = 0; i < 64; ++i) {
                const float v = 0.5f * float(std::sin(ph));
                ph += 2.0 * 3.14159265358979 * double(hz) / 44100.0;
                blk[2 * i] = blk[2 * i + 1] = v;
            }
            s->push(blk, 64);
        }
        CHECK(s->analyse());
        CHECK(!s->analyse());   // no new audio: nothing to do
        s->read(db, &seq);
        const int n = band_of(hz);
        int loudest = 0;
        for (int k = 1; k < kVizBands; ++k)
            if (db[k] > db[loudest]) loudest = k;
        std::printf("  %5.0f Hz: band %d at %.1f dB (loudest %d), band %d far away at %.1f dB\n", double(hz), n,
                    double(db[n]), loudest, (n + 16) % kVizBands, double(db[(n + 16) % kVizBands]));
        CHECK(std::abs(loudest - n) <= 1);       // a low band shares its bin with a neighbour
        CHECK(db[n] > -9.f && db[n] < -3.f);     // 0.5 = -6 dB
        CHECK(db[(n + 16) % kVizBands] < -50.f);
    }
    float zero[2 * 64] = {};
    for (int b = 0; b < 64; ++b) s->push(zero, 64);
    CHECK(s->analyse());
    s->read(db, &seq);
    for (int k = 0; k < kVizBands; ++k) CHECK(db[k] == kVizFloorDb);
    delete s;
}

// The engine pushes what the DAC gets, kern-engine's main thread analyses, the view carries it.
void test_engine() {
    Engine* e = make_engine(true);
    EngineView* v = new EngineView;
    e->command(cmd(Cmd::Play));
    run_blocks(*e, 2000);   // 2.9 s
    CHECK(e->analyse_viz());
    e->build_view(*v);
    CHECK(v->viz_seq > 0);
    viz::State st;
    for (int i = 0; i < 30; ++i) st.step(*v, 1.f / 60.f);
    const viz::Frame& f = st.frame();
    int lit = 0;
    for (int n = 0; n < kVizBands; ++n) lit += f.band[n] > 0.05f;
    std::printf("  factory set: %d of %d bars up, energy %.2f; dB after the tilt:", lit, kVizBands, double(f.energy));
    for (int n = 0; n < kVizBands; n += 4)
        std::printf(" %.0f", double(v->viz_band[n] + 3.f * std::log2(viz::band_hz(n) / 1000.f)));
    std::printf("\n");
    CHECK(f.live && lit >= kVizBands / 2);
    // 8 s more at 60 views a second: the bass hits that start a ring. The factory set is a four on the
    // floor at 124 BPM: about two a second.
    int hits = 0;
    float most_bass = 0.f;
    for (int i = 0; i < 480; ++i) {
        run_blocks(*e, 12);
        e->analyse_viz();
        e->build_view(*v);
        st.step(*v, 1.f / 60.f);
        hits += st.frame().onset > 0.f;
        most_bass = st.frame().bass > most_bass ? st.frame().bass : most_bass;
    }
    std::printf("  bass hits in 8 s: %d (bass up to %.2f)\n", hits, double(most_bass));
    CHECK(hits >= 8 && hits <= 40);
    delete v;
    delete e;
}

// Ballistics: up at once, down slowly; the cap holds then falls; columns take the loudest band.
void test_model() {
    EngineView* v = new EngineView{};
    v->version = kViewVersion;
    v->viz_seq = 1;
    for (int n = 0; n < kVizBands; ++n) v->viz_band[n] = kVizFloorDb;
    v->viz_band[4] = -12.f - 3.f * std::log2(viz::band_hz(4) / 1000.f);   // full after the tilt
    viz::State st;
    st.step(*v, 0.1f);
    CHECK(st.frame().band[4] > 0.99f && st.frame().peak[4] > 0.99f && st.frame().band[3] == 0.f);
    v->viz_band[4] = kVizFloorDb;
    st.step(*v, 0.1f);
    CHECK(st.frame().band[4] > 0.8f && st.frame().band[4] < 0.9f);   // 1.6 a second
    CHECK(st.frame().peak[4] > 0.99f);                                  // held
    for (int i = 0; i < 15; ++i) st.step(*v, 0.1f);   // 0.5 s held, then 0.7 a second
    CHECK(st.frame().band[4] == 0.f && st.frame().peak[4] < 0.5f);
    float col[8];
    v->viz_band[5] = v->viz_band[4] = -12.f;
    viz::State s2;
    s2.step(*v, 0.1f);
    viz::columns(s2.frame(), 8, col);
    CHECK(col[1] > 0.f && col[0] == 0.f && col[2] == 0.f);   // bands 4-7 are column 2
    CHECK(viz::step_kind(0, -1) == viz::kKinds - 1 && viz::step_kind(viz::kKinds - 1, 1) == 0);
    CHECK(std::strcmp(viz::info(0).name, "SPECTRUM") == 0);
    // Onset: a jump of the lows fires once, a held bass does not fire again, a second hit does.
    viz::State s3;
    EngineView* q = new EngineView{};
    q->version = kViewVersion;
    q->viz_seq = 1;
    for (int n = 0; n < kVizBands; ++n) q->viz_band[n] = kVizFloorDb;
    int fired = 0;
    auto run = [&](float secs, bool bass) {
        for (int n = 0; n < 8; ++n) q->viz_band[n] = bass ? -3.f - 3.f * std::log2(viz::band_hz(n) / 1000.f) - 3.f : kVizFloorDb;
        for (float t = 0; t < secs; t += 1.f / 60.f) {
            s3.step(*q, 1.f / 60.f);
            fired += s3.frame().onset > 0.f;
        }
    };
    run(0.5f, false);
    CHECK(fired == 0);
    run(1.0f, true);
    CHECK(fired == 1 && s3.frame().centroid < 0.3f);
    run(0.6f, false);
    run(0.3f, true);
    CHECK(fired == 2);
    delete q;
    delete v;
}

// The control map's side.
struct Rig {
    step::StepMap map;
    std::vector<Command> cmds;
    EngineView* v = new EngineView{};
    SurfaceOut out{};
    SurfaceView sv{};
    uint64_t t = 1000 * step::kMs;
    Rig() {
        map.set_sink({this, &Rig::push});
        v->version = kViewVersion;
        v->track_count = 8;
        v->queued_pattern = 255;
        v->viz_seq = 1;
        for (int n = 0; n < kVizBands; ++n) v->viz_band[n] = n < 4 ? 0.f : kVizFloorDb;   // the lows loud (column 1)
        map.on_view(*v, t);
    }
    ~Rig() { delete v; }
    static bool push(void* u, const Command& c) {
        static_cast<Rig*>(u)->cmds.push_back(c);
        return true;
    }
    void ev(Control c, EventKind k, int val = 0) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(val);
        map.on_event(e, t);
        t += 30 * step::kMs;
    }
    void tap(Control c) { ev(c, EventKind::Press, 100); ev(c, EventKind::Release); }
    void render() { map.render(out, sv, t); t += 16 * step::kMs; }
};

Control pad(int n) { return Control(uint16_t(Control::Pad0) + n); }
bool lit(const Rgb& c) { return c.r || c.g || c.b; }

int lit_pads(const Rig& r) {
    int n = 0;
    for (int i = 0; i < 64; ++i) n += lit(r.out.pads[i]);
    return n;
}
int oled_px(const Rig& r, int k) {
    int on = 0;
    for (int y = 0; y < kOledH; ++y)
        for (int x = 0; x < kOledW / 8; ++x)
            for (int b = 0; b < 8; ++b) on += (r.out.oled[k][y][x] >> b) & 1;
    return on;
}

void test_panel() {
    Rig r;
    r.tap(pad(56));   // STEP SEQ: a step, not the visualizer
    CHECK(!r.map.viz_on());
    r.tap(Control::Master);
    r.cmds.clear();
    r.tap(pad(56));
    CHECK(r.map.viz_on() && r.cmds.empty());
    for (int i = 0; i < 4; ++i) r.render();
    CHECK(r.sv.viz == 1 && r.sv.viz_kind == 0);
    // Rings: the lows loud is a bass hit. A few pads lit (thinned out), never most of the 64; the
    // middle four are always lit while it is up. The pads are not the spectrum's bars.
    int most = 0;
    bool bottom_row = false;
    for (int i = 0; i < 40; ++i) {
        r.render();
        most = lit_pads(r) > most ? lit_pads(r) : most;
        for (int c = 0; c < 8; ++c) bottom_row = bottom_row || lit(r.out.pads[7 * 8 + c]);
    }
    std::printf("  rings: at most %d of 64 pads lit\n", most);
    CHECK(most > 4 && most <= 24);   // 20 for a ring, 4 the middle
    CHECK(lit(r.out.pads[3 * 8 + 3]) && lit(r.out.pads[4 * 8 + 4]));
    // All eight OLEDs show their bands (the lows are loud: OLED 0 has bars; 4-7 have none yet).
    for (int b = 0; b < kVizBands; ++b) r.v->viz_band[b] = 0.f;
    r.map.on_view(*r.v, r.t);
    for (int i = 0; i < 10; ++i) r.render();
    for (int k = 0; k < 8; ++k) CHECK(oled_px(r, k) > 100);
    // A knob in the hand: that OLED shows its own card, the others stay the visualizer.
    const int bars = oled_px(r, 3);
    r.ev(qlink(3), EventKind::Touch);
    r.render();
    CHECK(oled_px(r, 3) != bars && oled_px(r, 2) == bars);
    r.ev(qlink(3), EventKind::Untouch);
    r.t += 1500 * step::kMs;
    r.render();
    CHECK(oled_px(r, 3) == bars);
    // The jog picks the kind; it does not select a track.
    const int sel = r.map.selected_track();
    r.ev(Control::Jog, EventKind::Turn, 1);
    r.render();
    CHECK(r.sv.viz_kind == 1 && r.map.selected_track() == sel);
    CHECK(lit_pads(r) > 0 && lit_pads(r) <= 24);   // SCOPE: a dot a column
    r.ev(Control::Jog, EventKind::Turn, -1);
    CHECK(r.map.viz_kind() == 0);
    // A pad leaves and plays nothing, even a kill pad, even with SHIFT held.
    r.cmds.clear();
    r.ev(Control::Shift, EventKind::Press, 100);
    r.tap(pad(2));
    r.ev(Control::Shift, EventKind::Release);
    CHECK(!r.map.viz_on() && r.cmds.empty());
    r.render();
    CHECK(r.sv.viz == 0);
    r.tap(pad(2));   // the next press is the kill again
    CHECK(!r.cmds.empty());
    // A mode button leaves.
    r.tap(pad(56));
    CHECK(r.map.viz_on());
    r.tap(Control::Clip);
    CHECK(!r.map.viz_on() && r.map.mode() == Mode::Clip);
}

}  // namespace

int main() {
    test_sine();
    test_model();
    test_engine();
    test_panel();
    return finish("test_engine_viz");
}
