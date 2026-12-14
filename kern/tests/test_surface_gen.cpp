// The GEN panel (docs/concept/50-gen-song.md): MASTER pad 58 opens it, its pads, LAUNCH column,
// KNOBS and Q-Links send Cmd::Spine, the pads light from the view, a mode button leaves it.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>
#include "core/spine.hpp"
#include "personalities/step/step_map.hpp"

static int g_fail = 0, g_checks = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        ++g_checks;                                                                      \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using namespace kern;
using kern::step::kMs;

namespace {

struct Rig {
    step::StepMap map;
    std::vector<Command> cmds;
    EngineView* v = new EngineView{};
    SurfaceOut out{};
    SurfaceView sv{};
    uint64_t t = 1000 * kMs;

    Rig() {
        map.set_sink({this, &Rig::push});
        v->version = kViewVersion;
        v->track_count = 8;
        v->queued_pattern = 255;
        v->bpm = 120.f;
        v->gen_dial[kSpineDialSections] = 4;
        v->gen_dial[kSpineDialDensity] = 60;
        sync();
    }
    ~Rig() { delete v; }
    static bool push(void* u, const Command& c) {
        static_cast<Rig*>(u)->cmds.push_back(c);
        return true;
    }
    void sync() { map.on_view(*v, t); }
    void ev(Control c, EventKind k, int val = 0) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(val);
        map.on_event(e, t);
        t += 30 * kMs;
    }
    void press(Control c) { ev(c, EventKind::Press, 127); }
    void release(Control c) { ev(c, EventKind::Release); }
    void tap(Control c) { press(c); release(c); }
    void qlink(int k, int d) { ev(kern::qlink(k), EventKind::Turn, d); }
    void render() { map.render(out, sv, t); }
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
    int sum(int pad) const { return out.pads[pad].r + out.pads[pad].g + out.pads[pad].b; }
};

Control pad(int n) { return Control(uint16_t(Control::Pad0) + n); }
constexpr int kGenPanelPad = 57;   // MASTER row 8 column 2

void open(Rig& r) {
    r.tap(Control::Master);
    r.tap(pad(kGenPanelPad));
    r.render();
}

// A generated draft as the engine would publish it: 4 sections from block 4, five parts placed.
void generated(Rig& r) {
    r.v->gen_have = 1;
    r.v->gen_sections = 4;
    r.v->gen_bars = 2;
    r.v->gen_block = 4;
    r.v->gen_placed = 0b111101;   // the bass has no track
    for (int s = 0; s < 4; s++) r.v->gen_present[s] = uint8_t(spine_arc_parts(spine_arc_kind(4, s)));
    r.v->gen_hist = 1;
    r.sync();
}

}  // namespace

int main() {
    // --- the panel opens from MASTER pad 58 and a mode button leaves it ---
    {
        Rig r;
        r.tap(Control::Master);
        CHECK(!r.map.gen_on());
        r.tap(pad(kGenPanelPad));
        r.render();
        CHECK(r.map.gen_on() && r.sv.gen == 1 && r.sv.gen_bank == 0);
        r.tap(Control::Clip);
        r.render();
        CHECK(!r.map.gen_on() && r.sv.gen == 0);
    }
    // --- before a generation, any matrix pad generates ---
    {
        Rig r;
        open(r);
        r.tap(pad(10));
        const Command* c = r.last(Cmd::Spine);
        CHECK(c && c->param == kSpineOpGenerate && r.count(Cmd::Spine) == 1);
        CHECK(r.count(Cmd::QueuePattern) == 0);   // the pad plays nothing of the master page
    }
    // --- rows 1-7: a part in a section; columns 7 / 8: queue the section's pattern, switch now ---
    {
        Rig r;
        generated(r);
        open(r);
        r.tap(pad(2 * 8 + 3));   // section 3, CHORD
        const Command* c = r.last(Cmd::Spine);
        CHECK(c && c->param == kSpineOpPresent && c->step == 3 && c->a == 2);
        r.tap(pad(2 * 8 + 6));
        const Command* q = r.last(Cmd::QueuePattern);
        CHECK(q && q->a == 4 + 2);
        r.tap(pad(2 * 8 + 7));
        const Command* s = r.last(Cmd::SwitchPattern);
        CHECK(s && s->a == 4 + 2);
        const size_t n = r.cmds.size();
        r.tap(pad(5 * 8 + 1));   // row 6 is past the four sections: nothing
        CHECK(r.cmds.size() == n);
    }
    // --- row 8: re-roll, SHIFT lock, SELECT assign, DELETE automatic, PREVIOUS, GENERATE ---
    {
        Rig r;
        generated(r);
        open(r);
        r.tap(pad(56 + 5));   // LEAD
        CHECK(r.last(Cmd::Spine)->param == kSpineOpReroll && r.last(Cmd::Spine)->step == 5);
        r.press(Control::Shift);
        r.tap(pad(56 + 0));
        r.release(Control::Shift);
        CHECK(r.last(Cmd::Spine)->param == kSpineOpLock && r.last(Cmd::Spine)->step == 0);
        r.press(Control::Select);
        r.tap(pad(56 + 4));
        r.release(Control::Select);
        CHECK(r.last(Cmd::Spine)->param == kSpineOpAssign && r.last(Cmd::Spine)->step == 4 && r.last(Cmd::Spine)->a == 0);
        r.press(Control::Delete);
        r.tap(pad(56 + 4));
        r.release(Control::Delete);
        CHECK(r.last(Cmd::Spine)->param == kSpineOpAssign && r.last(Cmd::Spine)->a == 1);
        r.tap(pad(56 + 6));
        CHECK(r.last(Cmd::Spine)->param == kSpineOpPrev);
        r.tap(pad(56 + 7));
        CHECK(r.last(Cmd::Spine)->param == kSpineOpGenerate);
    }
    // --- LAUNCH: sections and generate ---
    {
        Rig r;
        generated(r);
        open(r);
        r.tap(launch(1));
        CHECK(r.last(Cmd::QueuePattern) && r.last(Cmd::QueuePattern)->a == 5);
        r.tap(launch(7));
        CHECK(r.last(Cmd::Spine)->param == kSpineOpGenerate);
        r.press(Control::Shift);
        r.tap(launch(7));
        r.release(Control::Shift);
        CHECK(r.last(Cmd::Spine)->param == kSpineOpPrev);
        const size_t n = r.cmds.size();
        r.tap(launch(5));   // a section past the four (the release's BeatRepeat off is LAUNCH 6's own)
        for (size_t i = n; i < r.cmds.size(); i++) CHECK(r.cmds[i].type == Cmd::BeatRepeat);
    }
    // --- the Q-Links: SHAPE dials, then HARMONY on KNOBS ---
    {
        Rig r;
        open(r);
        CHECK(r.map.knob_page() == step::KnobPage::Gen);
        r.qlink(3, 1);
        const Command* c = r.last(Cmd::Spine);
        CHECK(c && c->param == kSpineOpDial && c->step == kSpineDialTension && c->b == 1 && c->a >= 1);
        r.qlink(0, -1);
        CHECK(r.last(Cmd::Spine)->step == kSpineDialDensity && r.last(Cmd::Spine)->a <= -1);
        r.tap(Control::Knobs);
        r.render();
        CHECK(r.sv.gen_bank == 1 && r.map.gen_bank() == 1);
        r.v->key_root = 5;
        r.v->key_scale = 1;
        r.sync();
        r.qlink(0, 1);   // KEY: the project's
        c = r.last(Cmd::KeySet);
        CHECK(c && c->a == 6 && c->b == 1);
        r.qlink(1, 1);   // SCALE
        c = r.last(Cmd::KeySet);
        CHECK(c && c->a == 5 && c->b == 2);
        r.qlink(2, 1);   // VIBE: two detents a value
        const size_t n = r.cmds.size();
        r.qlink(2, 1);
        CHECK(r.cmds.size() == n + 1 && r.last(Cmd::Spine)->step == kSpineDialVibe && r.last(Cmd::Spine)->a == 1);
        r.qlink(6, 1);   // TARGET: one a detent
        CHECK(r.last(Cmd::Spine)->step == kSpineDialTarget && r.last(Cmd::Spine)->a == 1);
        r.qlink(7, 2);   // TO
        CHECK(r.last(Cmd::Spine)->step == kSpineDialTo);
        r.tap(Control::Knobs);
        CHECK(r.map.gen_bank() == 0);
    }
    // --- the jog push keeps a candidate (vary_kind 3), the pads light from the view ---
    {
        Rig r;
        generated(r);
        r.v->gen_cand = 1;
        r.v->vary_kind = 3;
        r.sync();
        open(r);
        r.tap(Control::JogPush);
        const Command* c = r.last(Cmd::VaryEnd);
        CHECK(c && c->a == 1);
        r.render();
        CHECK(r.sum(0 * 8 + 0) > 0);                                               // KICK is in the INTRO, lit
        CHECK(r.sum(0 * 8 + 0) > r.sum(0 * 8 + 3));                                // CHORD is not in the INTRO: dimmer
        CHECK(r.sum(2 * 8 + 5) > r.sum(0 * 8 + 5));                                // LEAD plays in the DROP (row 3), not the INTRO
        CHECK(r.sum(56 + 1) < r.sum(56 + 0));                                      // the bass has no track: dark
        CHECK(r.sum(5 * 8 + 0) == 0);                                              // past the sections: off
        r.v->gen_locked = 1u << 0;
        r.sync();
        r.render();
        const Rgb p = r.out.pads[56];
        const int hi = std::max(p.r, std::max(p.g, p.b)), lo = std::min(p.r, std::min(p.g, p.b));
        CHECK(hi > 0 && lo * 10 >= hi * 8);           // KICK locked: near-neutral (white), not a part hue
    }
    std::printf("test_surface_gen: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
