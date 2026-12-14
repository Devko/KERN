// Effects on the panel, the control map's side (docs/concept/25-effects.md §5, FX4; fx_panel.cpp):
// KNOBS goes past TRIG to INSERT 1 / 2 and past MASTER 2 to RETURN A-D and MASTER FX 1 / 2; a slot
// bank's Q-Links send Cmd::FxSet turns (TYPE two detents a type); a STOCK return's TIME is MASTER's
// DLY TIME; Q1 held makes the pads the type picker (a type, BYPASS, OFF), let go the pads are back;
// MASTER 2's DLY TIME turns a type on return A; MIXER has SEND C and SEND D.
#include <cstdio>
#include <cstring>
#include <vector>
#include "core/fx_addr.hpp"
#include "core/params.hpp"
#include "ipc/fx_panel.hpp"
#include "personalities/step/fx_pick.hpp"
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

Control pad(int n) { return Control(uint16_t(Control::Pad0) + n); }

// A catalogue as the engine's registry lays it out (machines/fx.cpp): OFF, DIGITAL TAPE LONG, HALL
// PLATE SPACE, CHORUS ENSEMBLE ..., the where bits 1 insert, 2 return, 4 master.
constexpr int kTypes = 6;
const char* const kName[kTypes] = {"OFF", "DIGITAL", "TAPE", "LONG", "HALL", "SPACE"};
constexpr uint8_t kCat[kTypes] = {kFxNoCategory, 0, 0, 0, 1, 1};
constexpr uint8_t kWhere[kTypes] = {7, 7, 7, 3, 7, 2};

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
        v->fx_types = kTypes;
        for (int i = 0; i < kTypes; i++) {
            v->fx_type_cat[i] = kCat[i];
            v->fx_type_where[i] = kWhere[i];
            std::snprintf(v->fx_type_name[i], kNameLen, "%s", kName[i]);
        }
        for (int s = 0; s < kFxPanelSlots; s++)
            for (int k = 0; k < 8; k++) std::snprintf(v->fx_knob[s][k].name, kNameLen, "K%d", k);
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
    void tap(Control c) { ev(c, EventKind::Press, 100); ev(c, EventKind::Release); }
    void turn(int k, int detents) { ev(qlink(k), EventKind::Touch); ev(qlink(k), EventKind::Turn, detents); ev(qlink(k), EventKind::Untouch); }
    void render() { map.render(out, sv, t); }
    const Command* last(Cmd type) const {
        for (auto it = cmds.rbegin(); it != cmds.rend(); ++it)
            if (it->type == type) return &*it;
        return nullptr;
    }
    int lum(int n) const { return int(out.pads[n].r) + out.pads[n].g + out.pads[n].b; }
};

void test_picker_layout() {
    Rig r;
    namespace fp = step::fxpick;
    CHECK(fp::type_of_pad(*r.v, 0) == 1 && fp::type_of_pad(*r.v, 1) == 2 && fp::type_of_pad(*r.v, 2) == 3);
    CHECK(fp::type_of_pad(*r.v, 3) == -1);
    CHECK(fp::type_of_pad(*r.v, 8) == 4 && fp::type_of_pad(*r.v, 9) == 5);
    CHECK(fp::pad_of_type(*r.v, 5) == 9 && fp::pad_of_type(*r.v, 0) == -1);
    CHECK(!fp::allowed(*r.v, 0, 5) && fp::allowed(*r.v, 2, 5));   // SPACE: a return only
    CHECK(!fp::allowed(*r.v, 6, 3) && fp::allowed(*r.v, 0, 3));   // LONG: not a master slot
}

void test_track_banks() {
    Rig r;
    r.tap(Control::StepSeq);
    for (int i = 0; i < 4; i++) r.tap(Control::Knobs);   // SOUND -> FILTER -> FX -> TRIG -> INSERT 1
    CHECK(r.map.knob_page() == step::KnobPage::FxSlot && r.map.fx_bank() == 0);
    r.render();
    CHECK(r.sv.fx_bank == 0 && r.sv.knob_page == 14);
    r.tap(Control::Knobs);
    CHECK(r.map.fx_bank() == 1);
    r.tap(Control::Knobs);
    CHECK(r.map.knob_page() == step::KnobPage::Track && r.map.qlink_bank() == 0);
    // Hold KNOBS + touch Q-Link 5: INSERT 1.
    r.ev(Control::Knobs, EventKind::Press, 100);
    r.ev(qlink(4), EventKind::Touch);
    r.ev(qlink(4), EventKind::Untouch);
    r.ev(Control::Knobs, EventKind::Release);
    CHECK(r.map.fx_bank() == 0);
    // Q1: two detents a type; Q3 the second parameter; Q8 MIX.
    r.cmds.clear();
    r.turn(0, 1);
    CHECK(r.last(Cmd::FxSet) == nullptr);
    r.turn(0, 1);
    const Command* c = r.last(Cmd::FxSet);
    CHECK(c && c->param == kFxTgtInsert1 && c->step == kFxFieldType && c->a == 1 && c->b == 2);
    r.turn(2, -3);
    c = r.last(Cmd::FxSet);
    CHECK(c && c->step == kFxFieldP0 + 1 && c->a == -3 && c->b == 2 && c->f < 0.f);
    r.turn(7, 1);
    c = r.last(Cmd::FxSet);
    CHECK(c && c->step == kFxFieldMix);
    // FX4b: a held step locks an insert's parameter (NudgeLock at its address, a = the detents), and sets no slot byte.
    r.cmds.clear();
    r.ev(pad(3), EventKind::Press, 100);
    r.ev(qlink(2), EventKind::Turn, 2);
    r.ev(pad(3), EventKind::Release);
    c = r.last(Cmd::NudgeLock);
    CHECK(r.last(Cmd::FxSet) == nullptr && c && c->step == 3 && c->param == fx_addr(0, 1) && c->a == 2);
    // TYPE (Q1) takes no lock, nor does a return slot's knob.
    r.cmds.clear();
    r.ev(pad(3), EventKind::Press, 100);
    r.ev(qlink(0), EventKind::Turn, 2);
    r.ev(pad(3), EventKind::Release);
    CHECK(r.last(Cmd::FxSet) == nullptr && r.last(Cmd::NudgeLock) == nullptr);
}

void test_picker() {
    Rig r;
    r.tap(Control::StepSeq);
    for (int i = 0; i < 4; i++) r.tap(Control::Knobs);
    r.v->fx_type[0] = 2;   // TAPE on INSERT 1
    r.sync();
    r.ev(qlink(0), EventKind::Touch);
    CHECK(r.map.fx_picker());
    r.render();
    CHECK(r.sv.fx_picker == 1);
    CHECK(r.lum(1) > r.lum(0) && r.lum(0) > 0);   // TAPE lit full, DIGITAL dim
    CHECK(r.lum(9) == 0);                          // SPACE cannot go on an insert: dark
    CHECK(r.lum(16) == 0 && r.lum(3) == 0);        // no type there
    r.cmds.clear();
    r.tap(pad(0));   // DIGITAL
    const Command* c = r.last(Cmd::FxSet);
    CHECK(c && c->param == kFxTgtInsert1 && c->step == kFxFieldType && c->a == 1 && c->b == 0);
    r.cmds.clear();
    r.tap(pad(9));   // SPACE on an insert: refused here
    CHECK(r.last(Cmd::FxSet) == nullptr);
    r.tap(pad(kFxPickBypassPad));
    c = r.last(Cmd::FxSet);
    CHECK(c && c->step == kFxFieldBypass && c->a == 1 && c->b == 1);
    r.tap(pad(kFxPickOffPad));
    c = r.last(Cmd::FxSet);
    CHECK(c && c->step == kFxFieldType && c->a == 0 && c->b == 0);
    // FX7: row 8's pads 2-7 load the type's factory presets, as many as it has; the matching one lights.
    r.v->fx_preset_n[2] = 3;
    r.v->fx_preset_cur[0] = 1;
    r.sync();
    r.render();
    CHECK(r.lum(kFxPickPreset0 + 1) > r.lum(kFxPickPreset0) && r.lum(kFxPickPreset0) > 0 && r.lum(kFxPickPreset0 + 3) == 0);
    r.cmds.clear();
    r.tap(pad(kFxPickPreset0 + 2));
    c = r.last(Cmd::FxPreset);
    CHECK(c && c->param == kFxTgtInsert1 && c->a == 2 && c->b == 0);
    r.cmds.clear();
    r.tap(pad(kFxPickPreset0 + 3));   // past the type's last: nothing
    CHECK(r.last(Cmd::FxPreset) == nullptr && r.last(Cmd::FxSet) == nullptr);
    CHECK(r.last(Cmd::SetStep) == nullptr);   // no step pad acted under the picker
    // FX7b: yours follow the factory presets on the same pads (white), carry the library's generation;
    // DELETE + one of yours moves it to the Trash, on a factory pad it does nothing; jog steps the list;
    // SAVE keeps the slot as a user preset.
    r.v->fx_user_n[2] = 2;
    r.v->fx_user_gen = 7;
    r.v->fx_preset_cur[0] = 2;
    r.sync();
    r.render();
    CHECK(r.lum(kFxPickPreset0 + 3) > 0 && r.lum(kFxPickPreset0 + 4) > 0 && r.lum(kFxPickPreset0 + 5) == 0);
    r.cmds.clear();
    r.tap(pad(kFxPickPreset0 + 4));
    c = r.last(Cmd::FxPreset);
    CHECK(c && c->param == kFxTgtInsert1 && c->a == 4 && c->b == 7);
    r.cmds.clear();
    r.ev(Control::Delete, EventKind::Press, 100);
    r.tap(pad(kFxPickPreset0 + 4));
    c = r.last(Cmd::FxUser);
    CHECK(c && c->step == kFxUserDelete && c->param == kFxTgtInsert1 && c->a == 1 && c->b == 7);
    r.cmds.clear();
    r.tap(pad(kFxPickPreset0 + 1));   // a factory preset: not deletable
    CHECK(r.last(Cmd::FxUser) == nullptr && r.last(Cmd::FxPreset) == nullptr);
    r.ev(Control::Delete, EventKind::Release);
    r.cmds.clear();
    r.ev(Control::Jog, EventKind::Turn, 1);   // from 2 (the last factory one) to the first of yours
    c = r.last(Cmd::FxPreset);
    CHECK(c && c->param == kFxTgtInsert1 && c->a == 3 && c->b == 7);
    r.cmds.clear();
    r.ev(Control::Jog, EventKind::Turn, -1);
    c = r.last(Cmd::FxPreset);
    CHECK(c && c->a == 1);
    r.v->fx_preset_cur[0] = 4;   // the end of the list: the jog stays
    r.sync();
    r.cmds.clear();
    r.ev(Control::Jog, EventKind::Turn, 1);
    CHECK(r.last(Cmd::FxPreset) == nullptr && r.last(Cmd::SelectTrack) == nullptr);
    r.cmds.clear();
    r.tap(Control::Save);
    c = r.last(Cmd::FxUser);
    CHECK(c && c->step == kFxUserSave && c->param == kFxTgtInsert1 && c->a == 0 && r.last(Cmd::ProjectSave) == nullptr);
    r.ev(qlink(0), EventKind::Untouch);
    CHECK(!r.map.fx_picker());
    r.cmds.clear();
    r.tap(pad(0));   // STEP SEQ's step 1 again
    CHECK(r.last(Cmd::FxSet) == nullptr && r.last(Cmd::SetStep) != nullptr);
}

void test_master_banks() {
    Rig r;
    r.tap(Control::Master);
    r.tap(Control::Knobs);   // MASTER 2
    CHECK(r.map.knob_page() == step::KnobPage::Master);
    // MASTER 2's DLY TIME: STOCK A, MASTER's own knob.
    r.cmds.clear();
    const int dly = master_knob_of(1, MasterKnob::Master, kMDelayTime);
    r.turn(dly, 1);
    CHECK(r.last(Cmd::MasterNudge) && r.last(Cmd::MasterNudge)->param == kMDelayTime && !r.last(Cmd::FxSet));
    // A type on A: the shortcut turns its TIME (Q2).
    r.v->fx_type[kFxPanelReturnA] = 1;
    r.sync();
    r.cmds.clear();
    r.turn(dly, 1);
    const Command* c = r.last(Cmd::FxSet);
    CHECK(c && c->param == kFxTgtReturnA && c->step == kFxFieldP0 && !r.last(Cmd::MasterNudge));
    r.v->fx_type[kFxPanelReturnA] = 0;
    r.sync();
    r.tap(Control::Knobs);   // RETURN A
    CHECK(r.map.fx_bank() == kFxPanelReturnA);
    r.cmds.clear();
    r.turn(1, 1);   // STOCK: TIME is MASTER's DLY TIME
    CHECK(r.last(Cmd::MasterNudge) && r.last(Cmd::MasterNudge)->param == kMDelayTime);
    r.turn(6, 1);   // FEED
    c = r.last(Cmd::FxSet);
    CHECK(c && c->param == kFxTgtReturnA && c->step == kFxFieldFeed);
    for (int i = 0; i < 5; i++) r.tap(Control::Knobs);   // B, C, D, MASTER FX 1, MASTER FX 2
    CHECK(r.map.fx_bank() == kFxPanelMaster1 + 1);
    r.cmds.clear();
    r.turn(6, 1);   // a master slot: Q7 is its sixth parameter
    c = r.last(Cmd::FxSet);
    CHECK(c && c->param == kFxTgtMaster2 && c->step == kFxFieldP0 + 5);
    // FX11: GROUPS (the faders, touch Q5-Q8 mutes), then INSERT 1 / 2 of the selected track's group.
    r.tap(Control::Knobs);
    CHECK(r.map.fx_bank() == kFxPanelGroupsBank && r.map.groups_bank() && !r.map.fx_picker());
    r.cmds.clear();
    r.turn(1, 1);   // Q2: the fader of G2
    c = r.last(Cmd::GroupSet);
    CHECK(c && c->param == kGrpLevel && c->track == 1 && c->b == 2 && c->a > 0);
    r.turn(5, 1);   // Q6: a switch, right is muted (G2)
    c = r.last(Cmd::GroupSet);
    CHECK(c && c->param == kGrpMute && c->track == 1 && c->a == 1);
    r.cmds.clear();
    r.ev(qlink(6), EventKind::Touch);   // a touch of Q7 toggles G3's mute
    r.ev(qlink(6), EventKind::Untouch);
    c = r.last(Cmd::GroupSet);
    CHECK(c && c->param == kGrpMute && c->track == 2 && c->a == 2);
    r.v->group_muted = 2;
    std::snprintf(r.v->group_level_text[0], sizeof r.v->group_level_text[0], "-3.0dB");
    r.sync();
    r.render();   // the GROUPS OLEDs draw
    r.tap(Control::Knobs);
    CHECK(r.map.fx_bank() == kFxPanelGroup1);
    r.v->group_edit = 1;
    r.v->group_fx_type[0] = 1;
    r.sync();
    r.cmds.clear();
    r.turn(2, 1);   // a group insert: FxSet to the group, through the selected track
    c = r.last(Cmd::FxSet);
    CHECK(c && c->param == kFxTgtGroup1 && c->step == kFxFieldP0 + 1);
    r.v->group_edit = 0;   // the selected track has no group: nothing is sent
    r.sync();
    r.cmds.clear();
    r.turn(2, 1);
    CHECK(!r.last(Cmd::FxSet));
    r.tap(Control::Knobs);
    CHECK(r.map.fx_bank() == kFxPanelGroup1 + 1);
    r.render();
    // SN10 / SN11: MASTERING, then SIDECHAIN, no slots.
    r.tap(Control::Knobs);
    CHECK(r.map.mastering_bank() && r.map.fx_bank() == kFxPanelMasteringBank && !r.map.fx_picker());
    std::snprintf(r.v->mg_knob[0][0].name, sizeof r.v->mg_knob[0][0].name, "PSH");
    std::snprintf(r.v->mg_knob[1][3].name, sizeof r.v->mg_knob[1][3].name, "RELEASE");
    r.sync();
    r.cmds.clear();
    r.turn(0, 2);
    c = r.last(Cmd::MasteringSet);
    CHECK(c && c->param == kMgBankMastering && c->step == 0 && c->a == 2 && c->b == 2);
    r.cmds.clear();
    r.turn(5, 1);   // a knob the engine does not name: nothing is sent
    CHECK(!r.last(Cmd::MasteringSet));
    r.render();
    r.tap(Control::Knobs);
    CHECK(r.map.sidechain_bank() && r.map.fx_bank() == kFxPanelSidechainBank);
    r.cmds.clear();
    r.turn(3, 1);
    c = r.last(Cmd::MasteringSet);
    CHECK(c && c->param == kMgBankSidechain && c->step == 3 && c->b == 2);
    r.render();
    r.tap(Control::Knobs);
    CHECK(r.map.knob_page() == step::KnobPage::Master && r.map.fx_bank() == -1);
    r.render();   // the OLEDs of a slot bank draw (no crash), and MASTER's again
    r.tap(Control::Knobs);
    r.tap(Control::Knobs);
    r.render();
    CHECK(r.sv.fx_bank == kFxPanelReturnA);
}

void test_mixer_choke() {
    Rig r;
    r.tap(Control::Mixer);
    for (int i = 0; i < 7; i++) r.tap(Control::Knobs);   // LEVEL .. GROUP -> CHOKE
    CHECK(r.map.mix_page() == step::MixPage::Choke);
    r.cmds.clear();
    r.turn(2, 2);   // two detents: one group up
    const Command* c = r.last(Cmd::ChokeSet);
    CHECK(c && c->track == 2 && c->a == 1 && c->b == 1);
    r.v->choke_of[2] = 3;
    r.sync();
    r.render();     // the pads and OLEDs of the page draw
    r.tap(Control::Knobs);   // wraps to LEVEL
    CHECK(r.map.mix_page() == step::MixPage::Level);
}

void test_mixer_sends() {
    Rig r;
    r.tap(Control::Mixer);
    for (int i = 0; i < 4; i++) r.tap(Control::Knobs);   // LEVEL PAN A B -> SEND C
    CHECK(r.map.mix_page() == step::MixPage::SendC);
    r.cmds.clear();
    r.turn(2, 1);
    const Command* c = r.last(Cmd::NudgeSend);
    CHECK(c && c->track == 2 && c->a == 2);
    r.tap(Control::Knobs);
    CHECK(r.map.mix_page() == step::MixPage::SendD);
    r.turn(3, -1);
    c = r.last(Cmd::FxSet);
    CHECK(c && c->track == 3 && c->param == kFxTgtSendD && c->a == -1 && c->b == 2);
    r.v->send_cd[1][3] = 127;
    r.sync();
    r.render();   // the pads show SEND D as a column
    CHECK(r.lum(3) > 0);
    // FX11: the GROUP page: a group a track per two detents (a turn of one step), a pad per group.
    r.tap(Control::Knobs);
    CHECK(r.map.mix_page() == step::MixPage::Group);
    r.cmds.clear();
    r.turn(2, 1);   // one detent: half a step
    CHECK(!r.last(Cmd::GroupSet));
    r.turn(2, 1);
    const Command* g = r.last(Cmd::GroupSet);
    CHECK(g && g->track == 2 && g->param == kGrpAssign && g->b == 1 && g->a == 1);
    r.v->group_of[3] = 2;
    r.sync();
    r.render();   // the pads show the groups: G2 of track 4 lit above the bottom (none) and G1
    CHECK(r.lum((7 - 2) * 8 + 3) > r.lum((7 - 3) * 8 + 3));
    r.ev(pad((7 - 3) * 8 + 3), EventKind::Press, 100);   // G3 on track 4
    r.ev(pad((7 - 3) * 8 + 3), EventKind::Release);
    g = r.last(Cmd::GroupSet);
    CHECK(g && g->track == 3 && g->param == kGrpAssign && g->a == 3 && g->b == 0);
    r.tap(Control::Knobs);
    CHECK(r.map.mix_page() == step::MixPage::Choke);   // SN11: CHOKE follows GROUP
}

}  // namespace

int main() {
    test_picker_layout();
    test_track_banks();
    test_picker();
    test_master_banks();
    test_mixer_choke();
    test_mixer_sends();
    std::printf("test_surface_fx: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
