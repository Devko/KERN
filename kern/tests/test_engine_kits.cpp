// Kits per pattern bank (SQ10, live review LP8 / LD4; docs/concept/21-kits-and-sections.md): a bank
// given another kit starts it as a copy; a pattern switch into that bank swaps the sound at the
// line (machines through apply_machine, mute and solo stay); edits land in the kit heard and stay
// with it; undo reaches a kit that is no longer heard; KitSet is undoable and the playing bank's
// change is heard at once; project files keep every kit and the sections and read back the same,
// an older reader (no KITS / KTRK) gets the live kit on every bank; a sample a stored kit names is
// kept by the sample garbage collection; nothing allocates on the audio thread.
#include <cstddef>
#include <cstdlib>
#include <new>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/project_samples.hpp"
#include "core/song.hpp"
#include "engine_check.hpp"

namespace {
bool g_forbid = false;
int g_allocs = 0;
}  // namespace

void* operator new(std::size_t n) {
    if (g_forbid) g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

namespace {

uint8_t g_buf[kProjectFileMax];
EngineView* g_view = new EngineView{};

int heard_machine(Engine& e, int t) {
    e.build_view(*g_view);
    return g_view->machine_heard[t];
}

bool has_chunk(const uint8_t* b, size_t n, const char* tag) {
    size_t at = 12;
    while (at + 8 <= n) {
        if (std::memcmp(b + at, tag, 4) == 0) return true;
        const uint32_t len = uint32_t(b[at + 4]) | uint32_t(b[at + 5]) << 8 | uint32_t(b[at + 6]) << 16 | uint32_t(b[at + 7]) << 24;
        at += 8 + len;
    }
    return false;
}

// The file without the chunks a version-8 reader does not know (KITS, KTRK, SECT).
size_t strip_v9(const uint8_t* b, size_t n, uint8_t* out) {
    std::memcpy(out, b, 12);
    size_t at = 12, o = 12;
    while (at + 8 <= n) {
        const uint32_t len = uint32_t(b[at + 4]) | uint32_t(b[at + 5]) << 8 | uint32_t(b[at + 6]) << 16 | uint32_t(b[at + 7]) << 24;
        const bool drop = std::memcmp(b + at, "KITS", 4) == 0 || std::memcmp(b + at, "KTRK", 4) == 0 ||
                          std::memcmp(b + at, "SECT", 4) == 0;
        if (!drop) {
            std::memcpy(out + o, b + at, 8 + len);
            o += 8 + len;
        }
        at += 8 + len;
    }
    return o;
}

constexpr int kB1 = 8, kC1 = 16;   // the first patterns of banks B and C

void test_saved_inserts_follow_the_kit() {
    auto* e = make_engine(false);
    auto* p = new Project;
    project_init(*p);
    mach::fx_slot_set_type(p->tracks[0].fx[0], mach::FxType::eq);
    p->tracks[0].fx[0].p[0] = 21;
    CHECK(kit_assign(*p, 1, 1));
    p->kits[1].tracks[0].fx[0].p[0] = 91;
    e->set_project(*p);
    for (int pattern : {kB1, 0}) {
        e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, pattern));
        run_blocks(*e, 1);
        e->command(cmd(Cmd::RestoreParam, 0, 0, fx_addr(0, 0)));
        CHECK(e->project().tracks[0].fx[0].p[0] == (pattern ? 91 : 21));
    }
    delete p;
    delete e;
}

void test_new_project() {
    Project* p = new Project;
    project_init(*p);
    CHECK(p->kit_live == 0 && kits_used_mask(*p) == 1u);
    for (int b = 0; b < kKitBanks; b++) CHECK(bank_kit(*p, b) == 0);
    const size_t n = project_write(*p, g_buf, kProjectFileMax);
    CHECK(n > 0 && !has_chunk(g_buf, n, "KITS") && !has_chunk(g_buf, n, "KTRK") && !has_chunk(g_buf, n, "SECT"));
    delete p;
}

void test_assign_and_switch() {
    Engine* e = make_engine(false);
    const Project& p = e->project();
    const int kick = p.tracks[0].machine;
    const float cut = p.tracks[4].params[0];
    // Bank B plays kit 2: a fresh copy of kit 1, nothing heard changes (A1 plays).
    e->command(cmd(Cmd::KitSet, 0, 0, 0, 1, 1));
    run_blocks(*e, 1);
    CHECK(bank_kit(p, 1) == 1 && p.kit_live == 0 && kits_used_mask(p) == 0x3);
    CHECK(p.kits[1].tracks[0].machine == kick && p.kits[1].tracks[4].params[0] == cut);
    CHECK(e->undo_depth() == 1);
    // B1: kit 2 is heard. Track 1 becomes a VA, track 5's first knob moves, track 3 is muted.
    e->command(cmd(Cmd::SetMute, 2, 0, 0, 1));
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, kB1));
    run_blocks(*e, 1);
    CHECK(p.pattern == kB1 && p.kit_live == 1);
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Va)));
    e->command(cmd(Cmd::NudgeParam, 4, 0, 0, 0, 0, 0.25f));
    run_blocks(*e, 1);
    CHECK(p.tracks[0].machine == uint8_t(MachineId::Va) && heard_machine(*e, 0) == int(MachineId::Va));
    const float cut2 = p.tracks[4].params[0];
    CHECK(cut2 != cut);
    // Back to A1: kit 1 as it was; the mute stays with the track (not the kit).
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 1));
    run_blocks(*e, 1);
    CHECK(p.kit_live == 0 && p.tracks[0].machine == kick && heard_machine(*e, 0) == kick);
    CHECK(p.tracks[4].params[0] == cut && p.tracks[2].mute == 1);
    CHECK(p.kits[1].tracks[0].machine == uint8_t(MachineId::Va) && p.kits[1].tracks[4].params[0] == cut2);
    // And B again.
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, kB1 + 3));
    run_blocks(*e, 1);
    CHECK(p.kit_live == 1 && p.tracks[0].machine == uint8_t(MachineId::Va) && p.tracks[4].params[0] == cut2);
    // Bank C shares kit 2: a turn of +1 from kit 1 (C plays kit 1).
    e->command(cmd(Cmd::KitSet, 0, 0, 1, 2, 1));
    run_blocks(*e, 1);
    CHECK(bank_kit(p, 2) == 1 && p.kit_live == 1);
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, kC1));
    run_blocks(*e, 1);
    CHECK(p.kit_live == 1 && p.tracks[0].machine == uint8_t(MachineId::Va));   // the same kit: nothing swapped
    delete e;
}

void test_undo_reaches_other_kit() {
    Engine* e = make_engine(false);
    const Project& p = e->project();
    e->command(cmd(Cmd::KitSet, 0, 0, 0, 1, 1));
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, kB1));
    run_blocks(*e, 1);
    const float before = p.tracks[1].params[2];
    e->command(cmd(Cmd::NudgeParam, 1, 0, 2, 0, 0, 0.2f));
    run_blocks(*e, 1);
    const float after = p.tracks[1].params[2];
    CHECK(after != before);
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 0));   // A1: kit 1
    run_blocks(*e, 1);
    const float kit1 = p.tracks[1].params[2];
    e->command(cmd(Cmd::Undo));
    run_blocks(*e, 1);
    CHECK(p.kit_live == 0 && p.tracks[1].params[2] == kit1);   // kit 1 untouched
    CHECK(p.kits[1].tracks[1].params[2] == before);              // kit 2's knob back
    e->command(cmd(Cmd::Redo));
    run_blocks(*e, 1);
    CHECK(p.kits[1].tracks[1].params[2] == after && p.tracks[1].params[2] == kit1);
    delete e;
}

void test_kitset_undo_and_turn_merge() {
    Engine* e = make_engine(false);
    const Project& p = e->project();
    // A1 plays; bank A's kit turned 1 -> 2 -> 3 in one gesture: one undo step, heard at once.
    e->command(cmd(Cmd::SetMachine, 3, 0, 0, int(MachineId::Perc)));
    run_blocks(*e, 1);
    const int depth = e->undo_depth();
    e->command(cmd(Cmd::KitSet, 0, 0, 1, 0, 1));
    e->command(cmd(Cmd::KitSet, 0, 0, 1, 0, 1));
    run_blocks(*e, 1);
    CHECK(bank_kit(p, 0) == 2 && p.kit_live == 2 && e->undo_depth() == depth + 1);
    CHECK(p.tracks[3].machine == uint8_t(MachineId::Perc));   // a copy of kit 1 as it was
    e->command(cmd(Cmd::SetMachine, 3, 0, 0, int(MachineId::Snare)));
    run_blocks(*e, 1);
    CHECK(heard_machine(*e, 3) == int(MachineId::Snare));
    e->command(cmd(Cmd::Undo));   // the machine on kit 3
    e->command(cmd(Cmd::Undo));   // the kit turn: bank A plays kit 1 again, heard now
    run_blocks(*e, 1);
    CHECK(bank_kit(p, 0) == 0 && p.kit_live == 0 && heard_machine(*e, 3) == int(MachineId::Perc));
    delete e;
}

void test_switch_at_the_line() {
    Engine* e = make_engine(false);
    const Project& p = e->project();
    e->command(cmd(Cmd::KitSet, 0, 0, 0, 1, 1));
    run_blocks(*e, 1);
    // Kit 2's track 1 is a VA (edit it while B1 plays, stopped).
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, kB1));
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Va)));
    run_blocks(*e, 1);
    // B1 track 1: a trig on step 1 pulled early (micro -12): it plays on the line, with kit 2.
    e->command(cmd(Cmd::ToggleStep, 0, 0, 0, 0));
    e->command(cmd(Cmd::SetStepField, 0, 0, int(StepField::Micro), -12));
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 0));
    run_blocks(*e, 1);
    CHECK(p.kit_live == 0);
    e->command(cmd(Cmd::Play));
    run_blocks(*e, 4);
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, kB1));
    g_forbid = true;
    g_allocs = 0;
    int guard = 0;
    while (p.pattern != kB1 && guard++ < 2000) run_blocks(*e, 1);
    g_forbid = false;
    CHECK(p.pattern == kB1 && p.kit_live == 1 && heard_machine(*e, 0) == int(MachineId::Va));
    CHECK(g_allocs == 0);
    CHECK(step_get(p, kB1, 0, 0).trig());
    // the queue back to A1 at the next line
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 2));
    guard = 0;
    while (p.pattern != 2 && guard++ < 2000) run_blocks(*e, 1);
    CHECK(p.kit_live == 0 && heard_machine(*e, 0) == int(MachineId::Kick));
    delete e;
}

void test_file_round_trip() {
    Project* a = new Project;
    Project* b = new Project;
    factory_project(*a);
    // Kit 3 on banks B and D, kit 2 on C; kit 2 is live (C3 plays).
    CHECK(kit_assign(*a, 1, 2) && kit_assign(*a, 3, 2) && kit_assign(*a, 2, 1));
    a->pattern = kC1 + 2;
    kit_switch(*a, 1, a->track_count);
    Track& k3 = a->kits[2].tracks[2];
    track_set_machine(k3, MachineId::VaPoly);
    k3.params[3] = 0.375f;
    std::snprintf(k3.name, kNameLen, "PADS");
    k3.colour = 9;
    k3.arp_on = 1;
    k3.swing = 40;
    k3.nvoice = 1;
    k3.voice[0] = VoiceByte{30, 77};
    std::snprintf(k3.preset, kPresetNameLen, "GLASS");
    const int si = project_sample_add(*a, "Drums/kick.wav");
    CHECK(si >= 0);
    k3.smap.nzones = 1;
    k3.smap.zones[0] = kZoneDefault;
    k3.smap.zones[0].slot = uint8_t(si);
    a->tracks[1].params[5] = 0.125f;   // kit 2 (live)
    // A section on the factory chain (or a chain of one).
    if (a->chain_len == 0) chain_append(*a, 0);
    section_field_assign(a->section[0], SectionField::Repeats, 3);
    section_field_assign(a->section[0], SectionField::Tempo, 98);
    section_field_assign(a->section[0], SectionField::Transpose, -5);
    a->section[0].mutes = 0x5;
    section_field_assign(a->section[0], SectionField::Mutes, 1);
    // A sample only kit 3 names survives the collection.
    CHECK(project_samples_gc(*a) == 0 && a->sample_path[si][0] != 0);

    const size_t n = project_write(*a, g_buf, kProjectFileMax);
    CHECK(n > 0 && has_chunk(g_buf, n, "KITS") && has_chunk(g_buf, n, "KTRK") && has_chunk(g_buf, n, "SECT"));
    CHECK(g_buf[8] == kProjectFileVersion);   // 9 added KITS / KTRK
    CHECK(project_read(*b, g_buf, n));
    CHECK(b->kit_live == 1 && std::memcmp(b->bank_kit, a->bank_kit, kKitBanks) == 0);
    CHECK(b->tracks[1].params[5] == 0.125f);
    const Track& r3 = b->kits[2].tracks[2];
    CHECK(r3.machine == uint8_t(MachineId::VaPoly) && r3.params[3] == 0.375f && std::strcmp(r3.name, "PADS") == 0);
    CHECK(r3.colour == 9 && r3.arp_on == 1 && r3.swing == 40 && r3.nvoice == 1 && r3.voice[0].value == 77);
    CHECK(std::strcmp(r3.preset, "GLASS") == 0 && r3.smap.nzones == 1);
    CHECK(r3.smap.zones[0].slot < kProjectSamples && std::strcmp(b->sample_path[r3.smap.zones[0].slot], "Drums/kick.wav") == 0);
    // Every kit track equal, field by field through a second write.
    uint8_t* again = new uint8_t[kProjectFileMax];
    const size_t n2 = project_write(*b, again, kProjectFileMax);
    CHECK(n2 == n && std::memcmp(again, g_buf, n) == 0);
    const Section& s = b->section[0];
    CHECK(section_repeats(s) == 3 && section_field_value(s, SectionField::Tempo) == 98);
    CHECK(section_field_value(s, SectionField::Transpose) == -5 && s.mutes == 0x5 && (s.set & kSecMutes));
    CHECK(section_field_value(s, SectionField::Energy) == section_field_keep(SectionField::Energy));
    // An older reader: no KITS, KTRK, SECT. The live kit everywhere, plain chain slots.
    const size_t n8 = strip_v9(g_buf, n, again);
    CHECK(project_read(*b, again, n8));
    CHECK(b->kit_live == 0 && kits_used_mask(*b) == 1u && b->tracks[1].params[5] == 0.125f);
    CHECK(section_repeats(b->section[0]) == 1 && b->section[0].set == 0);
    delete[] again;
    delete a;
    delete b;
}

void test_saved_values_follow_the_kit() {
    // SHIFT + touch (RestoreParam) on a kit made after the last save: the machine's default.
    Engine* e = make_engine(false);
    const Project& p = e->project();
    e->command(cmd(Cmd::KitSet, 0, 0, 0, 1, 1));
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, kB1));
    e->command(cmd(Cmd::NudgeParam, 4, 0, 1, 0, 0, 0.3f));
    run_blocks(*e, 1);
    e->command(cmd(Cmd::RestoreParam, 4, 0, 1));
    run_blocks(*e, 1);
    CHECK(p.tracks[4].params[1] == param_def(MachineId(p.tracks[4].machine), 1).def);
    // On kit 1, as the project was opened (saved values: the project at start).
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 0));
    const float was = p.tracks[4].params[1];
    e->command(cmd(Cmd::NudgeParam, 4, 0, 1, 0, 0, 0.3f));
    e->command(cmd(Cmd::RestoreParam, 4, 0, 1));
    run_blocks(*e, 1);
    CHECK(p.tracks[4].params[1] == was);
    delete e;
}

}  // namespace

int main() {
    test_new_project();
    test_assign_and_switch();
    test_undo_reaches_other_kit();
    test_kitset_undo_and_turn_merge();
    test_switch_at_the_line();
    test_file_round_trip();
    test_saved_values_follow_the_kit();
    test_saved_inserts_follow_the_kit();
    delete g_view;
    return finish("test_engine_kits");
}
