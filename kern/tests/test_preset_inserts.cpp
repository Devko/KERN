// Presets carry the track's two inserts (docs/concept/13-presets.md §8, FX7b): the data model (a preset
// speaks for an insert or leaves it), the .kpre lines, the factory rows (every machine that makes sound
// has them, none is heavy, every reference names a real effect preset), and through the engine: a load
// replaces the inserts in one undo step, a browse CANCEL brings them back, a load that would pass the FX
// budget keeps the track's own insert, and the level trim goes with the inserts.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/fx_budget.hpp"
#include "core/presets.hpp"
#include "core/presets_factory.hpp"
#include "core/settings.hpp"
#include "core/undo.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

int find(MachineId m, const char* name) {
    for (int i = 0; i < factory_preset_count(m); i++)
        if (std::strcmp(factory_preset_name(m, i), name) == 0) return i;
    return -1;
}

mach::FxSlot slot_of(mach::FxType t, int mix = 64) {
    mach::FxSlot s{};
    mach::fx_slot_set_type(s, t);
    s.mix = uint8_t(mix);
    return s;
}

// --- the data ------------------------------------------------------------------------------------

void test_model() {
    // A preset that does not speak for the inserts leaves them; one that does replaces them, OFF too.
    Track t;
    track_init(t, MachineId::Va, 0);
    t.fx[0] = slot_of(mach::FxType::drive);
    t.fx[1] = slot_of(mach::FxType::chorus);
    Preset p;
    preset_init(p, MachineId::Va);
    CHECK(p.fx_has == 0);
    CHECK(preset_apply(p, t));
    CHECK(t.fx[0].type == uint8_t(mach::FxType::drive) && t.fx[1].type == uint8_t(mach::FxType::chorus));
    p.fx_has = 2;   // insert 2 only
    p.fx[1] = slot_of(mach::FxType::eq, 100);
    CHECK(preset_apply(p, t));
    CHECK(t.fx[0].type == uint8_t(mach::FxType::drive));   // kept
    CHECK(t.fx[1].type == uint8_t(mach::FxType::eq) && t.fx[1].mix == 100);
    p.fx_has = 3;
    p.fx[0] = mach::FxSlot{};
    CHECK(preset_apply(p, t));
    CHECK(t.fx[0].type == 0);   // an OFF is a statement: it clears
    // with_fx false: the inserts stay whatever the preset says (the showcase generators).
    t.fx[0] = slot_of(mach::FxType::drive);
    CHECK(preset_apply(p, t, false));
    CHECK(t.fx[0].type == uint8_t(mach::FxType::drive));
    // A preset with a heavy-less bogus type or a bypass or a FEED comes out as an insert plays it.
    p.fx[0] = slot_of(mach::FxType::drive);
    p.fx[0].bypass = 1;
    p.fx[0].feed = 99;
    p.fx[1].type = 200;
    CHECK(preset_apply(p, t));
    CHECK(t.fx[0].bypass == 0 && t.fx[0].feed == 0 && t.fx[0].type == uint8_t(mach::FxType::drive));
    CHECK(t.fx[1].type == 0);
    // A return-only type is no insert.
    p.fx[0] = slot_of(mach::FxType::space);
    CHECK(preset_apply(p, t) && t.fx[0].type == 0);

    // Capture: both inserts; a bypassed one is off. The track matches what it captured; turning an
    // insert's byte, or bypassing it, is "modified".
    t.fx[0] = slot_of(mach::FxType::tape_sat, 90);
    t.fx[1] = slot_of(mach::FxType::phaser);
    Preset c;
    preset_capture(t, c);
    CHECK(c.fx_has == 3 && c.fx[0].type == uint8_t(mach::FxType::tape_sat) && c.fx[1].type == uint8_t(mach::FxType::phaser));
    CHECK(preset_matches(c, t));
    Track t2 = t;
    t2.fx[0].p[0] = uint8_t(t2.fx[0].p[0] ^ 20);
    CHECK(!preset_matches(c, t2));
    t2 = t;
    t2.fx[1].bypass = 1;
    CHECK(!preset_matches(c, t2));
    Preset cb;
    preset_capture(t2, cb);
    CHECK(cb.fx[1].type == 0);
    // A byte the type does not use does not count.
    t2 = t;
    t2.fx[0].p[5] = 77;
    CHECK(preset_matches(c, t2));
    // A preset that leaves the inserts out matches whatever they are.
    c.fx_has = 0;
    t2.fx[0] = slot_of(mach::FxType::crush);
    CHECK(preset_matches(c, t2));

    // The undo record carries the inserts.
    SoundState a, b;
    sound_capture(t, a);
    Track u = t;
    u.fx[0] = mach::FxSlot{};
    sound_capture(u, b);
    CHECK(std::memcmp(&a, &b, sizeof a) != 0);
    sound_restore(u, a);
    CHECK(u.fx[0] == t.fx[0] && u.fx[1] == t.fx[1]);
}

void test_text() {
    Track t;
    track_init(t, MachineId::Va, 0);
    t.fx[0] = slot_of(mach::FxType::drive, 70);
    t.fx[0].p[0] = 55;
    t.fx[1] = mach::FxSlot{};
    Preset p;
    preset_capture(t, p);
    char buf[2048];
    const size_t n = preset_write_text(p, buf, sizeof buf);
    CHECK(n > 0);
    CHECK(std::strstr(buf, "INSERT 1 = drive\n") != nullptr);
    CHECK(std::strstr(buf, "INSERT 1 MIX = 70\n") != nullptr);
    CHECK(std::strstr(buf, "INSERT 1 P0 = 55\n") != nullptr);
    CHECK(std::strstr(buf, "INSERT 2 = off\n") != nullptr);
    CHECK(std::strstr(buf, "INSERT 2 MIX") == nullptr);   // an OFF writes no more
    Preset r;
    CHECK(preset_read_text(r, MachineId::Va, buf, n));
    CHECK(r.fx_has == 3 && r.fx[0] == p.fx[0] && r.fx[1].type == 0);
    Track t3;
    track_init(t3, MachineId::Va, 0);
    t3.fx[1] = slot_of(mach::FxType::eq);
    CHECK(preset_apply(r, t3));
    CHECK(t3.fx[0] == t.fx[0] && t3.fx[1].type == 0);

    // A file from before inserts: no INSERT line, the track keeps its own.
    const char* old = "KERN PRESET 1\nMACHINE VA\nCUTOFF = 0.3\n";
    CHECK(preset_read_text(r, MachineId::Va, old, std::strlen(old)));
    CHECK(r.fx_has == 0);
    t3.fx[0] = slot_of(mach::FxType::crush);
    CHECK(preset_apply(r, t3) && t3.fx[0].type == uint8_t(mach::FxType::crush));

    // One insert only; bytes missing are the type's defaults; junk is skipped without harm.
    const char* one = "KERN PRESET 1\nMACHINE VA\nINSERT 2 = phaser\nINSERT 2 P1 = 12\nINSERT 2 P9 = 12\nINSERT 2 MIX = 999\n"
                      "INSERT 3 = drive\nINSERT 1 = nosuchtype\nINSERT 1 P0 = 4\nINSERT 2 P2 = x\n";
    CHECK(preset_read_text(r, MachineId::Va, one, std::strlen(one)));
    CHECK(r.fx_has == 2);   // insert 1's type is unknown: not spoken for; its P0 line has nothing to set
    mach::FxSlot want = slot_of(mach::FxType::phaser);
    want.p[1] = 12;
    CHECK(r.fx[1] == want);
    // A type that is a return's only (SPACE) is not an insert's.
    const char* space = "KERN PRESET 1\nMACHINE VA\nINSERT 1 = space\n";
    CHECK(preset_read_text(r, MachineId::Va, space, std::strlen(space)) && r.fx_has == 0);
    // A heavy type is allowed in a file (the budget decides on load).
    const char* hall = "KERN PRESET 1\nMACHINE VA\nINSERT 1 = hall\n";
    CHECK(preset_read_text(r, MachineId::Va, hall, std::strlen(hall)) && r.fx_has == 1 && r.fx[0].type == uint8_t(mach::FxType::hall));
}

// --- the factory rows ------------------------------------------------------------------------------

void test_factory() {
    int with = 0, without = 0, total = 0;
    for (int mi = 0; mi < kMachineCount; mi++) {
        const MachineId m = MachineId(mi);
        // The rows name real presets of the machine, and real effect presets.
        const char *name, *a, *b;
        for (int i = 0; factory_insert_row(m, i, &name, &a, &b); i++) {
            CHECK(find(m, name) >= 0);
            CHECK(a == nullptr || factory_insert_ref_ok(a));
            CHECK(b == nullptr || factory_insert_ref_ok(b));
            CHECK(!(a == nullptr && b != nullptr));   // the first insert first
        }
        for (int i = 0; i < factory_preset_count(m); i++) {
            Preset p;
            CHECK(factory_preset(m, i, p));
            total++;
            if (m == MachineId::Midi) {
                CHECK(p.fx_has == 0);   // external gear: no inserts to speak for
                continue;
            }
            CHECK(p.fx_has == 3);
            bool any = false;
            for (int k = 0; k < kTrackInserts; k++) {
                const mach::FxSlot& s = p.fx[k];
                CHECK(s.bypass == 0 && s.feed == 0);
                if (s.type == 0) continue;
                any = true;
                const mach::FxDesc& d = mach::fx_desc(s.type);
                CHECK(d.where & mach::kFxInsert);
                CHECK(!d.heavy);   // reverbs are sends: the pool of four heavy inserts is the user's
                CHECK(s.mix <= 127);
            }
            (any ? with : without)++;
            CHECK(p.fx_trim >= -127 && p.fx_trim <= 127);
            if (!any) CHECK(p.fx_trim == 0);
            // A track starts clean and takes the preset; it matches, trim and all.
            Track t;
            track_init(t, m, 0);
            CHECK(preset_apply(p, t));
            CHECK(preset_matches(p, t));
            CHECK(t.fx[0] == p.fx[0] && t.fx[1] == p.fx[1]);
        }
    }
    std::printf("  factory presets %d: %d with inserts, %d without\n", total, with, without);
    CHECK(with > without && without > 20);   // most have one, some none

    // The first preset of a built-in machine is what a new track is: it has no inserts.
    const MachineId kBuiltin[] = {MachineId::Kick, MachineId::Snare, MachineId::Hat, MachineId::Perc,
                                  MachineId::Va, MachineId::VaPoly, MachineId::Wave, MachineId::WavePoly};
    for (MachineId m : kBuiltin) {
        Preset p;
        CHECK(factory_preset(m, 0, p));
        CHECK(p.fx[0].type == 0 && p.fx[1].type == 0);
    }

    // The trim: where the inserts are applied, the preset is quieter (LEVEL for drums, LVL for the rest);
    // where they are not (with_fx false), it is as it was.
    const int ds = find(MachineId::Va, "ACID");
    CHECK(ds >= 0);
    Preset p;
    CHECK(factory_preset(MachineId::Va, ds, p) && p.fx_trim < 0);
    Track wet, dry;
    track_init(wet, MachineId::Va, 0);
    track_init(dry, MachineId::Va, 0);
    CHECK(preset_apply(p, wet) && preset_apply(p, dry, false));
    auto lvl = [](const Track& t) {
        for (int k = 0; k < t.nvoice; k++)
            if (t.voice[k].index == 11) return int(t.voice[k].value);
        return int(hidden_byte_default(MachineId(t.machine), 11));
    };
    CHECK(lvl(wet) < lvl(dry));
    CHECK(!preset_matches(p, dry));   // dry has no inserts and the untrimmed level
    // Written to a file the preset is what the track got.
    char buf[2048];
    const size_t n = preset_write_text(p, buf, sizeof buf);
    Preset r;
    CHECK(n > 0 && preset_read_text(r, MachineId::Va, buf, n));
    Track from_file;
    track_init(from_file, MachineId::Va, 0);
    CHECK(preset_apply(r, from_file) && lvl(from_file) == lvl(wet));
}

// --- through the engine ----------------------------------------------------------------------------

void settle(Engine& e, Storage& st, EngineView& v) {
    for (int k = 0; k < 4; k++) {
        run_blocks(e, 1);
        while (st.preset_poll(e)) {}
        acknowledge_preview(e);
    }
    run_blocks(e, 1);
    e.build_view(v);
}

void send(Engine& e, Storage& st, EngineView& v, const Command& c) {
    e.command(c);
    settle(e, st, v);
}

int find_in(const EngineView& v, const char* name) {
    for (int i = 0; i < v.preset_count; i++)
        if (std::strcmp(v.preset[i].name, name) == 0) return i;
    return -1;
}

void test_engine() {
    char dir[] = "/tmp/kern-preset-ins-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Project* proj = new Project;
    factory_project(*proj);
    int kick = -1;
    for (int t = 0; t < proj->track_count && kick < 0; t++)
        if (proj->tracks[t].machine == uint8_t(MachineId::Kick)) kick = t;
    CHECK(kick >= 0);
    proj->selected = uint8_t(kick);
    proj->tracks[kick].fx[1] = slot_of(mach::FxType::eq);   // what the track had: an EQ on insert 2
    Engine* e = new Engine;
    e->init(44100.0f);
    e->set_project(*proj);
    Storage* st = new Storage;
    CHECK(st->init(dir));
    EngineView* v = new EngineView;
    settle(*e, *st, *v);
    CHECK(v->preset_machine == uint8_t(MachineId::Kick));
    const uint32_t gen = v->preset_gen;
    const int dist = find_in(*v, "DIST"), heavy = find_in(*v, "HEAVY"), techno = find_in(*v, "TECHNO"), n909 = find_in(*v, "PUNCH KICK");
    CHECK(heavy > 0 && dist > 0 && techno > 0 && n909 == 0);
    const mach::FxSlot eq_was = e->project().tracks[kick].fx[1];

    // A load replaces both inserts (HEAVY: a parallel DISTORT, nothing on 2), as one undo step; the
    // undo brings the EQ back, the redo the distortion.
    const int depth0 = e->undo_depth();
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, heavy, int32_t(gen)));
    Preset want;
    CHECK(factory_preset(MachineId::Kick, heavy, want));
    CHECK(want.fx[0].type == uint8_t(mach::FxType::distort));
    {
        const Track& t = e->project().tracks[kick];
        CHECK(t.fx[0] == want.fx[0] && t.fx[1].type == 0);
        CHECK(preset_matches(want, t) && v->preset_modified == 0);
    }
    CHECK(e->undo_depth() == depth0 + 1);
    send(*e, *st, *v, cmd(Cmd::Undo));
    CHECK(e->project().tracks[kick].fx[0].type == 0 && e->project().tracks[kick].fx[1] == eq_was);
    send(*e, *st, *v, cmd(Cmd::Redo));
    CHECK(e->project().tracks[kick].fx[0] == want.fx[0] && e->project().tracks[kick].fx[1].type == 0);

    // A knob of the insert turned: modified. Back to the preset by loading it again.
    send(*e, *st, *v, cmd(Cmd::FxSet, kick, int(mach::FxField::p0), kFxTgtInsert1, 5, 1));
    CHECK(!(e->project().tracks[kick].fx[0] == want.fx[0]) && v->preset_modified == 1);

    // PUNCH KICK has no inserts: it clears them, and is not modified.
    run_blocks(*e, int(Engine::kPresetGesture / Engine::kBlock) + 2);
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, n909, int32_t(gen)));
    CHECK(e->project().tracks[kick].fx[0].type == 0 && e->project().tracks[kick].fx[1].type == 0);
    CHECK(v->preset_current == n909 && v->preset_modified == 0);

    // A browse CANCEL brings the track's own inserts back, and leaves no undo step.
    send(*e, *st, *v, cmd(Cmd::FxSet, kick, int(mach::FxField::type), kFxTgtInsert1, 1, 0));   // insert 1 a DIGITAL
    const mach::FxSlot before1 = e->project().tracks[kick].fx[0];
    CHECK(before1.type != 0);
    const int depth1 = e->undo_depth();
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, techno, int32_t(gen)));
    CHECK(e->project().tracks[kick].fx[0].type == uint8_t(mach::FxType::tape_sat));
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, -1));
    CHECK(e->project().tracks[kick].fx[0] == before1);
    CHECK(e->undo_depth() == depth1);

    // KEEP INSERTS (FX7b, default OFF): on, a load brings the sound only. The track's inserts stay,
    // the level trim is not taken, the browser does not call it modified, and a browse CANCEL leaves
    // inserts that were edited during the browse.
    CHECK(v->set_keep_ins == 0 && e->rig(Engine::kRigKeepIns) == 0);
    send(*e, *st, *v, settings::command(settings::kKeepIns, 1));
    CHECK(e->rig(Engine::kRigKeepIns) == 1 && v->set_keep_ins == 1);
    send(*e, *st, *v, cmd(Cmd::FxSet, kick, int(mach::FxField::type), kFxTgtInsert2, 1, 0));
    const mach::FxSlot mine1 = e->project().tracks[kick].fx[0], mine2 = e->project().tracks[kick].fx[1];
    CHECK(mine2.type != 0);
    run_blocks(*e, int(Engine::kPresetGesture / Engine::kBlock) + 2);
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, heavy, int32_t(gen)));
    {
        const Track& t = e->project().tracks[kick];
        CHECK(t.fx[0] == mine1 && t.fx[1] == mine2);
        CHECK(std::strcmp(t.preset, "HEAVY") == 0);
        Preset plain2 = want;
        CHECK(factory_preset(MachineId::Kick, heavy, plain2));
        CHECK(plain2.fx_trim != 0 || plain2.fx_has != 0);
        plain2.fx_trim = 0;
        plain2.fx_has = 0;
        CHECK(preset_matches(plain2, t) && v->preset_modified == 0);   // the sound alone, untrimmed
    }
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, techno, int32_t(gen)));
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, -1));
    CHECK(e->project().tracks[kick].fx[0] == mine1 && e->project().tracks[kick].fx[1] == mine2);
    send(*e, *st, *v, settings::command(settings::kKeepIns, 0));
    CHECK(e->rig(Engine::kRigKeepIns) == 0 && v->set_keep_ins == 0);
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, n909, int32_t(gen)));   // the 909 clears the inserts again
    CHECK(e->project().tracks[kick].fx[0].type == 0 && e->project().tracks[kick].fx[1].type == 0);
    send(*e, *st, *v, cmd(Cmd::FxSet, kick, int(mach::FxField::type), kFxTgtInsert1, 1, 0));
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, n909, int32_t(gen)));   // (restores the old state for what follows)

    // The budget. Fill the other tracks' inserts (AMPs, then smaller ones) to within 1 % of the limit: DIST's
    // DISTORT would pass it, so the track keeps the insert it has, the toast says so, and the level trim
    // that was for the inserts is not taken.
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, n909, int32_t(gen)));
    Project* p2 = new Project;
    *p2 = e->project();
    const mach::FxType fill[] = {mach::FxType::amp, mach::FxType::tape, mach::FxType::eq};
    const int distort_cost = mach::fx_desc(mach::FxType::distort).cost;
    for (int t = 0; t < p2->track_count; t++)
        for (int k = 0; k < kTrackInserts; k++)
            if (t != kick)
                for (mach::FxType f : fill)
                    if (p2->tracks[t].fx[k].type == 0 && fx_load(*p2).bp + mach::fx_desc(f).cost <= kFxBudgetBp) {
                        p2->tracks[t].fx[k] = slot_of(f);
                        break;
                    }
    CHECK(fx_load(*p2).bp > kFxBudgetBp - distort_cost && fx_load(*p2).bp <= kFxBudgetBp);
    p2->selected = uint8_t(kick);
    Engine* e2 = new Engine;
    e2->init(44100.0f);
    e2->set_project(*p2);
    Storage* st2 = new Storage;
    char dir2[] = "/tmp/kern-preset-ins2-XXXXXX";
    CHECK(mkdtemp(dir2) != nullptr && st2->init(dir2));
    EngineView* v2 = new EngineView;
    settle(*e2, *st2, *v2);
    const uint32_t gen2 = v2->preset_gen;
    send(*e2, *st2, *v2, cmd(Cmd::PresetLoad, kick, 0, 0, dist, int32_t(gen2)));
    CHECK(e2->project().tracks[kick].fx[0].type == 0);   // kept: it was OFF
    CHECK(std::strstr(v2->toast, "FX FULL") != nullptr);
    Preset plain;
    factory_preset(MachineId::Kick, dist, plain);
    CHECK(plain.fx_trim != 0);
    plain.fx_trim = 0;
    plain.fx_has = 0;   // the sound alone: the level is the untrimmed one
    CHECK(preset_matches(plain, e2->project().tracks[kick]));
    CHECK(std::strcmp(e2->project().tracks[kick].preset, "DIST") == 0);
    // A load that adds no cost goes through at the limit: 909 into a track that had the DISTORT.
    delete p2;

    delete v2;
    delete st2;
    delete e2;
    delete v;
    delete st;
    delete e;
    delete proj;
}

}  // namespace

int main() {
    test_model();
    test_text();
    test_factory();
    test_engine();
    return finish("test_preset_inserts");
}
