// The drum rack on the panel (docs/concept/55-drum-rack.md §2, RK3): on a RACK track NOTE's pads are the
// kit's 16 pads (a 4 x 4 block repeated over the grid, pad n = note 36 + n), the pad last struck is the one
// SHIFT + EDIT's page edits (Q1 TUNE .. Q8 FINE send Cmd::RackPad), and the pads and OLEDs say which pads
// have a sample. On any other track NOTE and SHIFT + EDIT are as they were.
#include <cstdio>
#include <cstring>
#include <vector>
#include "core/favourites.hpp"
#include "core/machines.hpp"
#include "personalities/step/layouts.hpp"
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
        v->tracks[0].machine = uint8_t(MachineId::Rack);
        v->tracks[1].machine = uint8_t(MachineId::Kick);
        v->selected_track = 0;
        for (int n : {0, 1, 3}) {   // pads 1, 2 and 4 hold a sample
            v->rack_have = uint16_t(v->rack_have | (1u << n));
            v->rack_pad[n][7] = 1;
        }
        v->rack_pad[1][0] = uint8_t(int8_t(-5));   // pad 2: TUNE -5
        std::memset(v->machine_recent, kRecentNone, sizeof v->machine_recent);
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
    void press(Control c) { ev(c, EventKind::Press, 100); }
    void release(Control c) { ev(c, EventKind::Release); }
    void tap(Control c) { press(c); release(c); }
    void shift_tap(Control c) {
        ev(Control::Shift, EventKind::Press, 127);
        tap(c);
        ev(Control::Shift, EventKind::Release);
    }
    void turn(Control c, int d) { ev(c, EventKind::Turn, d); t += 200 * kMs; }
    void render() { map.render(out, sv, t); }
    const Command* last(Cmd type) const {
        for (auto it = cmds.rbegin(); it != cmds.rend(); ++it)
            if (it->type == type) return &*it;
        return nullptr;
    }
    int count(Cmd type) const {
        int n = 0;
        for (const Command& c : cmds) n += c.type == type;
        return n;
    }
    int lit_oleds() const {
        int n = 0;
        for (int k = 0; k < 8; k++) {
            bool on = false;
            for (int y = 0; y < kOledH && !on; y++)
                for (int x = 0; x < kOledW / 8; x++)
                    if (out.oled[k][y][x]) { on = true; break; }
            n += on;
        }
        return n;
    }
};

Control qlink(int i) { return Control(uint16_t(Control::Qlink1) + i); }

void test_slices() {
    Rig r;
    r.v->tracks[0].machine = uint8_t(MachineId::Sampler);
    r.v->params[2].base = .5f;
    r.v->sample_slices = 9;
    r.sync();
    r.tap(Control::Note);
    r.cmds.clear();
    r.tap(pad(7, 0));
    CHECK(r.last(Cmd::NoteOn) && r.last(Cmd::NoteOn)->a == 60);
    r.tap(pad(6, 0));
    CHECK(r.last(Cmd::NoteOn) && r.last(Cmd::NoteOn)->a == 68);
    r.tap(pad(6, 1));
    CHECK(r.count(Cmd::NoteOn) == 2);
    r.render();
    CHECK(!r.out.pads[49].r && !r.out.pads[49].g && !r.out.pads[49].b);
    r.v->params[2].base = 0.f;
    r.sync();
    r.tap(pad(6, 1));
    CHECK(r.count(Cmd::NoteOn) == 3);
}

void test_drum_preference_and_program_map() {
    Rig r;
    r.tap(Control::Note);
    r.shift_tap(Control::Note);
    r.turn(qlink(7), 2);
    r.tap(Control::Note);
    r.render();
    CHECK(r.sv.note_layout == 1 && !r.sv.xpm_map);
    r.v->tracks[0].machine = uint8_t(MachineId::Sampler);
    r.v->xpm_kind = 1;
    std::memset(r.v->xpm_notes, 255, sizeof r.v->xpm_notes);
    for (int i = 0; i < 8; ++i) r.v->xpm_notes[i*16] = uint8_t(36 + i);
    r.sync();
    r.render();
    CHECK(r.sv.note_layout == 1 && r.sv.xpm_map == 1 && r.sv.xpm_upper && !r.sv.xpm_page);
    for (int i = 0; i < 8; ++i) {
        if (i == 4) r.tap(Control::Up);
        r.render();
        CHECK(r.sv.xpm_page == i / 4);
        r.tap(pad(i & 2 ? 3 : 7, i & 1 ? 4 : 0));
        CHECK(r.last(Cmd::NoteOn) && r.last(Cmd::NoteOn)->a == 36+i && r.last(Cmd::NoteOn)->track == 0);
    }
    r.v->recording = 1;
    r.sync();
    r.press(Control::Delete);
    r.tap(pad(7, 1));
    CHECK(!r.last(Cmd::RecErase));
    r.press(pad(7, 4));
    CHECK(r.last(Cmd::RecErase) && r.last(Cmd::RecErase)->a == 41 && r.last(Cmd::RecErase)->b == 1);
    r.release(pad(7, 4));
    r.release(Control::Delete);
    r.v->rec_to = 2; // a pinned destination on track 2 must not show track 1's kit
    r.sync();
    r.render();
    CHECK(!r.sv.xpm_map && !r.sv.xpm_upper && r.sv.note_layout == 1);
    r.v->rec_to = 0;
    r.v->recording = 0;
    r.v->xpm_preview = 1;
    r.v->xpm_kind = 2;
    r.sync();
    r.render();
    CHECK(r.sv.xpm_map == 2 && r.sv.xpm_audition && !r.sv.xpm_page && r.sv.note_layout == 1);
    r.v->xpm_preview = 0;
    r.v->xpm_kind = 0;
    r.sync();
    r.render();
    CHECK(!r.sv.xpm_map && !r.sv.xpm_audition && r.sv.note_layout == 1);
    r.tap(pad(7, 1));
    CHECK(r.last(Cmd::NoteOn) && r.last(Cmd::NoteOn)->track == 1);
}

void test_expansion() {
    Rig r;
    r.v->tracks[0].machine = uint8_t(MachineId::Sampler);
    r.v->xpm_kind = 1;
    std::memset(r.v->xpm_notes, 255, sizeof r.v->xpm_notes);
    for (int i : {0, 15, 16, 32, 48, 63, 64}) r.v->xpm_notes[i] = uint8_t(100-i);
    r.sync();
    r.tap(Control::Note);
    r.cmds.clear();
    auto hit = [&](int row, int col, int note) {
        const int before = r.count(Cmd::NoteOn);
        r.tap(pad(row, col));
        auto* c = r.last(Cmd::NoteOn);
        CHECK(r.count(Cmd::NoteOn) == before + 1 && c && c->track == 0 && c->a == note);
        CHECK(r.last(Cmd::NoteOff) && r.last(Cmd::NoteOff)->a == note);
    };
    hit(7, 0, 100);
    hit(4, 3, 85);
    hit(7, 4, 84);
    hit(3, 0, 68);
    hit(3, 4, 52);
    hit(0, 7, 37);
    r.tap(pad(7, 1));
    CHECK(r.count(Cmd::NoteOn) == 6);
    r.render();
    CHECK(std::memcmp(&r.out.pads[56], &r.out.pads[60], sizeof(Rgb)) != 0);
    CHECK(!r.out.pads[57].r && !r.out.pads[57].g && !r.out.pads[57].b);
    r.ev(pad(7, 0), EventKind::Press, 22);
    const int soft = r.last(Cmd::NoteOn)->b;
    r.tap(Control::Up);
    r.release(pad(7, 0));
    CHECK(r.last(Cmd::NoteOff)->a == 100);
    hit(7, 0, 36);
    CHECK(r.last(Cmd::NoteOn)->b > soft);
    r.v->xpm_notes[64] = 255; // loading a smaller kit cannot strand the player on empty banks
    r.sync();
    r.tap(Control::Up);
    hit(7, 0, 100);
    r.v->xpm_kind = 2;
    r.sync();
    hit(7, 0, 48);
    hit(7, 1, 49);
    hit(6, 0, 53);
    r.tap(Control::Up);
    hit(7, 1, 61);
    r.tap(Control::StepSeq);
    r.v->preset_browsing = 1;
    r.v->xp_filter = 4;
    r.v->xpm_kind = 1;
    r.sync();
    hit(7, 0, 100); // select the sounding drum before choosing a WAV
    r.v->xpm_preview = 1;
    r.sync();
    hit(0, 7, 37);
    r.v->xpm_kind = 2;
    r.sync();
    hit(7, 1, 61);
}

void test_pads() {
    Rig r;
    r.tap(Control::Note);
    CHECK(r.map.mode() == Mode::Note);
    r.cmds.clear();
    // The bottom left pad is pad 1, the bottom right of the block pad 4, the row above starts at pad 5.
    r.press(pad(7, 0));
    const Command* c = r.last(Cmd::NoteOn);
    CHECK(c && c->track == 0 && c->a == kRackFirstNote);
    r.release(pad(7, 0));
    CHECK(r.last(Cmd::NoteOff) && r.last(Cmd::NoteOff)->a == kRackFirstNote);
    r.tap(pad(7, 3));
    CHECK(r.last(Cmd::NoteOn)->a == kRackFirstNote + 3);
    r.tap(pad(6, 0));
    CHECK(r.last(Cmd::NoteOn)->a == kRackFirstNote + 4);
    r.tap(pad(4, 3));   // the block's top right
    CHECK(r.last(Cmd::NoteOn)->a == kRackFirstNote + 15);
    r.tap(pad(0, 7));   // the block repeats: top right of the grid is column 4, row 4 of a block, pad 12
    CHECK(r.last(Cmd::NoteOn)->a == kRackFirstNote + step::level_index(7 - 0, 7));
    CHECK(r.last(Cmd::NoteOn)->track == 0);
    // Another machine: the keys, as before.
    r.tap(track_sel(1));
    r.cmds.clear();
    r.tap(pad(7, 0));
    CHECK(r.last(Cmd::NoteOn) && r.last(Cmd::NoteOn)->a != kRackFirstNote && r.last(Cmd::NoteOn)->track == 1);
}

void test_page() {
    Rig r;
    r.tap(Control::Note);
    r.tap(pad(7, 1));   // pad 2, the one with TUNE -5
    r.cmds.clear();
    r.shift_tap(Control::Edit);   // the page
    CHECK(r.map.knob_page() == step::KnobPage::SampleEdit);
    r.render();
    CHECK(r.lit_oleds() >= 6);
    // Q1 TUNE: one semitone a detent, SHIFT ten; Q2 LEVEL; Q3 PAN; Q4 DECAY; Q7 START; Q8 FINE.
    struct Want { int q; int detents; int field; int steps; };
    const Want wants[] = {{0, 2, kPadFTune, 2}, {1, -1, kPadFLevel, -1}, {2, 1, kPadFPan, 2}, {3, 3, kPadFDecay, 6},
                          {6, 1, kPadFStart, 2}, {7, -2, kPadFFine, -2}};
    for (const Want& w : wants) {
        r.cmds.clear();
        r.turn(qlink(w.q), w.detents);
        const Command* c = r.last(Cmd::RackPad);
        CHECK(c && c->track == 0 && c->step == w.field && c->param == kRackFirstNote + 1 && c->a == 1 && c->b == w.steps);
    }
    // SHIFT: ten at a time.
    r.cmds.clear();
    r.ev(Control::Shift, EventKind::Press, 127);
    r.turn(qlink(0), 1);
    r.ev(Control::Shift, EventKind::Release);
    CHECK(r.last(Cmd::RackPad) && r.last(Cmd::RackPad)->b == 10);
    // CHOKE and PLAY: one value per two detents.
    r.cmds.clear();
    r.turn(qlink(4), 1);
    CHECK(r.count(Cmd::RackPad) == 0);
    r.turn(qlink(4), 1);
    CHECK(r.last(Cmd::RackPad) && r.last(Cmd::RackPad)->step == kPadFChoke && r.last(Cmd::RackPad)->b == 1);
    r.turn(qlink(5), 2);
    CHECK(r.last(Cmd::RackPad)->step == kPadFPlay && r.last(Cmd::RackPad)->b == 1);
    // A pad with no sample is left alone; the pad struck last is the one edited.
    r.shift_tap(Control::Edit);   // the page closes
    r.tap(pad(7, 2));             // pad 3: no sample
    r.shift_tap(Control::Edit);
    r.cmds.clear();
    r.turn(qlink(0), 2);   // SAMPLE EDIT: one value per two detents
    CHECK(r.count(Cmd::RackPad) == 0);
    r.tap(Control::JogPush);   // no sample on pad 3: nothing to split
    CHECK(r.count(Cmd::RackSplit) == 0 && r.count(Cmd::SampleEdit) == 0);
    r.shift_tap(Control::Edit);
    r.tap(pad(7, 3));             // pad 4
    r.shift_tap(Control::Edit);
    r.cmds.clear();
    r.tap(Control::JogPush);   // the jog push splits pad 4 off to a track of its own
    CHECK(r.last(Cmd::RackSplit) && r.last(Cmd::RackSplit)->param == kRackFirstNote + 3 && r.last(Cmd::RackSplit)->a == -1 &&
          r.count(Cmd::SampleEdit) == 0);
    r.turn(qlink(2), 1);
    CHECK(r.last(Cmd::RackPad) && r.last(Cmd::RackPad)->param == kRackFirstNote + 3);
    // The pads: a pad with a sample is lit, one without is dim.
    r.shift_tap(Control::Edit);
    r.render();
    int lit = 0, dim = 0;
    for (int i = 0; i < 16; i++) {
        const int row = 7 - i / 4, col = i % 4;
        const auto& px = r.out.pads[row * 8 + col];
        const int s = px.r + px.g + px.b;
        if ((r.v->rack_have >> i) & 1u) lit += s > 0;
        else dim += s < 60;
    }
    CHECK(lit == 3 && dim == 13);
    // A track that is no rack keeps SHIFT + EDIT's SAMPLE EDIT page (no RackPad).
    // (the page is closed here; open it on a track that is no rack)
    r.v->selected_track = 1;
    r.sync();
    r.shift_tap(Control::Edit);
    CHECK(r.map.knob_page() == step::KnobPage::SampleEdit);
    r.cmds.clear();
    r.turn(qlink(0), 2);   // SAMPLE EDIT: one value per two detents
    CHECK(r.count(Cmd::RackPad) == 0 && r.count(Cmd::SampleEditSet) == 1);
}

void test_lane() {
    Rig r;   // STEP SEQ, track 1 is a RACK: the step pads are the lane of the pad last struck (55 §6)
    CHECK(r.map.mode() == Mode::StepSeq);
    r.cmds.clear();
    r.tap(pad(0, 0));   // step 1, the lane of pad 1 (nothing struck yet)
    const Command* c = r.last(Cmd::RackStep);
    CHECK(c && c->track == 0 && c->step == 0 && c->param == kRackFirstNote && r.count(Cmd::SetStep) == 0);
    r.tap(pad(7, 1));   // strike pad 2 on the key pads below
    r.cmds.clear();
    r.tap(pad(0, 2));
    c = r.last(Cmd::RackStep);
    CHECK(c && c->step == 2 && c->param == kRackFirstNote + 1);
    CHECK(r.count(Cmd::SetStep) == 0 && r.count(Cmd::SetStepNote) == 0);   // a lift is no toggle off either
    // A step held while another pad is struck toggles that pad in the step.
    r.cmds.clear();
    r.press(pad(0, 4));
    r.cmds.clear();
    r.tap(pad(7, 3));   // pad 4
    c = r.last(Cmd::RackStep);
    CHECK(c && c->step == 4 && c->param == kRackFirstNote + 3 && r.count(Cmd::SetStepNote) == 0 && r.count(Cmd::StepChord) == 0);
    r.release(pad(0, 4));
    // The lane's LEDs: step 1 holds the pad 1 only, the lane is pad 4 now: the step is dim, one with the pad is bright.
    r.v->detail_flags = kDetailSteps;
    r.v->trig_mask64[0] = 0x3;
    r.v->step_note64[0] = kRackFirstNote;
    r.v->step_note64[1] = kRackFirstNote + 3;
    r.sync();
    r.render();
    const auto bright = [&](int i) { const auto& px = r.out.pads[i]; return px.r + px.g + px.b; };
    CHECK(bright(1) > bright(0));
    // A track that is no rack: a step press is a trig as ever.
    r.v->selected_track = 1;
    r.sync();
    r.cmds.clear();
    r.tap(pad(0, 6));
    CHECK(r.count(Cmd::RackStep) == 0 && r.count(Cmd::SetStep) >= 1);
}

}  // namespace

int main() {
    test_slices();
    test_drum_preference_and_program_map();
    test_expansion();
    test_pads();
    test_page();
    test_lane();
    if (g_fail) { std::fprintf(stderr, "%d of %d checks failed\n", g_fail, g_checks); return 1; }
    std::printf("surface rack: %d checks ok\n", g_checks);
    return 0;
}
