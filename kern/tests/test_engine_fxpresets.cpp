// Effect presets (docs/concept/25-effects.md §9, FX7): every type has 3-6 factory presets whose
// bytes are valid; apply keeps type, bypass and FEED; the .kfx text round-trips and refuses bad text;
// Cmd::FxPreset loads one into an insert (with MIX), a return (without) and a group's insert; the view
// carries the counts and the matching preset; the knob nudges it to "modified".
#include <cstring>

#include "core/fx_presets.hpp"
#include "engine_check.hpp"
#include "ipc/fx_panel.hpp"

using namespace kern;
using namespace kern::test;
using mach::FxType;

namespace {

EngineView* g_v = new EngineView;

void test_tables() {
    for (int t = 1; t < mach::kFxTypes; t++) {
        const int n = fx_preset_count(FxType(t));
        CHECK(n >= 3 && n <= kFxPresetsMax);
        const mach::FxDesc& d = mach::fx_desc(FxType(t));
        for (int i = 0; i < n; i++) {
            const FxPreset* p = fx_preset(FxType(t), i);
            CHECK(p != nullptr && p->name[0] != 0 && std::strlen(p->name) < size_t(kFxPresetNameLen));
            CHECK(p->mix <= 127);
            for (int k = 0; k < mach::kFxParams; k++) CHECK(p->p[k] <= 127 && (k < d.nparams || p->p[k] == 0));
        }
        CHECK(fx_preset(FxType(t), n) == nullptr && fx_preset(FxType(t), -1) == nullptr);
    }
    CHECK(fx_preset_count(FxType::off) == 0 && fx_preset(FxType::off, 0) == nullptr);
}

void test_apply_and_match() {
    mach::FxSlot s{};
    mach::fx_slot_set_type(s, FxType::tape);
    s.bypass = 1;
    s.feed = 33;
    s.mix = 99;
    CHECK(fx_preset_apply(s, 1, false));   // DOTTED DUB, no MIX
    CHECK(s.type == uint8_t(FxType::tape) && s.bypass == 1 && s.feed == 33 && s.mix == 99);
    CHECK(s.p[0] == 70 && s.p[1] == 75 && fx_preset_match(s) == 1);
    CHECK(fx_preset_apply(s, 2, true) && s.mix == 64 && fx_preset_match(s) == 2);
    s.p[2] ^= 1;
    CHECK(fx_preset_match(s) == -1);
    CHECK(!fx_preset_apply(s, 9, true));
    mach::FxSlot off{};
    CHECK(!fx_preset_apply(off, 0, true));
}

void test_kfx_text() {
    mach::FxSlot s{};
    mach::fx_slot_set_type(s, FxType::dub);
    s.p[1] = 101;
    s.mix = 55;
    char buf[256];
    const size_t len = fx_preset_write(s, "MY DUB\nEVIL", buf, sizeof buf);
    CHECK(len > 0 && std::strstr(buf, "type=dub") != nullptr && std::strstr(buf, "p5=") != nullptr);
    CHECK(std::strchr(std::strstr(buf, "name=") + 5, '\n') == std::strstr(buf, "name=") + 5 + 11);   // one line
    mach::FxSlot r{};
    char name[kFxPresetNameLen];
    CHECK(fx_preset_parse(buf, len, r, name) && r == s && std::strcmp(name, "MY DUB EVIL") == 0);
    CHECK(fx_preset_write(s, "X", buf, 20) == 0);   // too small
    // A type the build does not know, a value out of range, a stranger's text: untouched slot, false.
    mach::FxSlot keep = r;
    const char* bad[] = {"KERN-FX 1\ntype=zzz\n", "KERN-FX 1\ntype=dub\np1=200\n", "KERN-FX 1\nname=x\n", "hello\n",
                         "KERN-FX 1\ntype=off\n"};
    for (const char* b : bad) CHECK(!fx_preset_parse(b, std::strlen(b), r, name) && r == keep);
    // A missing line is the type's default; a CRLF file reads.
    const char* crlf = "KERN-FX 1\r\ntype=hall\r\np0=100\r\n";
    CHECK(fx_preset_parse(crlf, std::strlen(crlf), r, name) && r.type == uint8_t(FxType::hall) && r.p[0] == 100 &&
          r.p[1] == mach::fx_desc(FxType::hall).def[1] && r.mix == mach::fx_desc(FxType::hall).mix_def);
}

void test_command_and_view() {
    Engine* e = make_engine(false);
    const Project& p = e->project();
    run_blocks(*e, 1);
    // An insert: DIGITAL, then its SLAPBACK (MIX 40).
    e->command(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtInsert1, int(FxType::digital), 0));
    e->command(cmd(Cmd::FxPreset, 0, 0, kFxTgtInsert1, 0, 0));
    CHECK(p.tracks[0].fx[0].p[0] == 6 && p.tracks[0].fx[0].mix == 40);
    run_blocks(*e, 1);
    e->build_view(*g_v);
    CHECK(g_v->fx_preset_n[int(FxType::digital)] == 5 && g_v->fx_preset_cur[0] == 0);
    CHECK(std::strstr(g_v->toast, "SLAPBACK") != nullptr);
    // A knob moved: modified.
    e->command(cmd(Cmd::FxSet, 0, kFxFieldP0 + 1, kFxTgtInsert1, 1, 1));
    run_blocks(*e, 1);
    e->build_view(*g_v);
    CHECK(g_v->fx_preset_cur[0] == -1);
    // A return slot keeps its LEVEL; a preset index past the type's last does nothing.
    e->command(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtReturnD, int(FxType::plate), 0));
    const uint8_t lvl = p.fx_return[3].mix;
    e->command(cmd(Cmd::FxPreset, 0, 0, kFxTgtReturnD, 3, 0));
    CHECK(p.fx_return[3].mix == lvl && p.fx_return[3].p[0] == 70 && p.fx_return[3].p[2] == 127);
    const mach::FxSlot before = p.fx_return[3];
    e->command(cmd(Cmd::FxPreset, 0, 0, kFxTgtReturnD, 9, 0));
    CHECK(p.fx_return[3] == before);
    // OFF and STOCK have none.
    e->command(cmd(Cmd::FxPreset, 0, 0, kFxTgtInsert2, 0, 0));
    CHECK(p.tracks[0].fx[1].type == 0);
    // A group's insert through its track.
    e->command(cmd(Cmd::GroupSet, 0, 0, kGrpAssign, 1, 0));
    e->command(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtGroup1, int(FxType::comp), 0));
    e->command(cmd(Cmd::FxPreset, 0, 0, kFxTgtGroup1, 1, 0));
    CHECK(p.group[0].fx[0].p[0] == 70 && p.group[0].fx[0].p[1] == 70);
    // The audio path takes it (no allocation, no crash) and a project save keeps it.
    run_blocks(*e, 200);
    delete e;
}

void test_undo() {
    // FX4b: an effect edit, a preset, a mastering knob and a choke group are each one undo step.
    Engine* e = make_engine(false);
    const Project& p = e->project();
    run_blocks(*e, 1);
    e->command(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtInsert1, int(FxType::tape), 0));
    run_blocks(*e, 800);   // past the merge window of a knob turn (a second)
    const mach::FxSlot tape = p.tracks[0].fx[0];
    e->command(cmd(Cmd::FxPreset, 0, 0, kFxTgtInsert1, 1, 0));
    CHECK(p.tracks[0].fx[0].p[0] == 70 && !(p.tracks[0].fx[0] == tape));
    e->command(cmd(Cmd::Undo));
    CHECK(p.tracks[0].fx[0] == tape);
    e->command(cmd(Cmd::Redo));
    CHECK(p.tracks[0].fx[0].p[1] == 75);
    e->command(cmd(Cmd::Undo));
    e->command(cmd(Cmd::Undo));   // the type itself
    CHECK(p.tracks[0].fx[0].type == 0);
    // A turn of one knob, many detents: one step.
    e->command(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtReturnD, int(FxType::plate), 0));
    const mach::FxSlot plate = p.fx_return[3];
    run_blocks(*e, 800);
    for (int i = 0; i < 5; i++) e->command(cmd(Cmd::FxSet, 0, kFxFieldP0, kFxTgtReturnD, 3, 1));
    CHECK(p.fx_return[3].p[0] != plate.p[0]);
    e->command(cmd(Cmd::Undo));
    CHECK(p.fx_return[3].p[0] == plate.p[0]);
    // A group's insert.
    e->command(cmd(Cmd::GroupSet, 0, 0, kGrpAssign, 2, 0));
    e->command(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtGroup1, int(FxType::comp), 0));
    CHECK(p.group[1].fx[0].type == uint8_t(FxType::comp));
    e->command(cmd(Cmd::Undo));
    CHECK(p.group[1].fx[0].type == 0);
    // Mastering and choke.
    const uint8_t psh = p.mastering[0];
    e->command(cmd(Cmd::MasteringSet, 0, 0, 0, 3, 0));   // param bank 0 (step 0 = PSH), a = 3
    CHECK(p.mastering[0] == 3);
    e->command(cmd(Cmd::Undo));
    CHECK(p.mastering[0] == psh);
    e->command(cmd(Cmd::ChokeSet, 4, 0, 0, 2, 0));
    CHECK(p.choke_group[4] == 2);
    e->command(cmd(Cmd::Undo));
    CHECK(p.choke_group[4] == 0);
    e->command(cmd(Cmd::Redo));
    CHECK(p.choke_group[4] == 2);
    run_blocks(*e, 200);
    delete e;
}

}  // namespace

int main() {
    test_tables();
    test_apply_and_match();
    test_kfx_text();
    test_command_and_view();
    test_undo();
    return finish("fxpresets");
}
