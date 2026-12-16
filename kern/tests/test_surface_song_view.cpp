// KS3 (docs/concept/21-kits-and-sections.md): personalities/step/song_view.hpp, what the OLEDs and
// the screen read of kits and song sections. Its section field names, ranges, values and texts
// mirror core/song.cpp; checked here against the engine's own, field by field and value by value.
// Then the kit helpers on an EngineView: the kits shown, the kit the next pattern brings, the
// playing slot's repeats, the held slot.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "core/song.hpp"
#include "personalities/step/song_view.hpp"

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
namespace sv = kern::song_view;

namespace {

void test_fields_mirror_core() {
    for (int i = 0; i < kSectionFields; ++i) {
        const SectionField f = SectionField(i);
        CHECK(std::strcmp(sv::field_name(f), section_field_name(f)) == 0);
        CHECK(sv::field_def(f).lo == section_field_min(f));
        CHECK(sv::field_def(f).hi == section_field_max(f));
        // Every value of the field (keep included), assigned by the engine's own code: the same
        // value and the same words.
        for (int v = section_field_keep(f); v <= section_field_max(f); ++v) {
            Section s;
            section_default(s);
            section_field_assign(s, f, v);
            if (f == SectionField::Mutes) s.mutes = 0x15;   // three tracks
            CHECK(sv::field_value(s, f) == section_field_value(s, f));
            char a[24], b[24];
            sv::field_text(s, f, a, sizeof a);
            section_field_text(s, f, b, sizeof b);
            if (std::strcmp(a, b)) std::fprintf(stderr, "field %d value %d: %s vs %s\n", i, v, a, b);
            CHECK(std::strcmp(a, b) == 0);
            const float p = sv::field_pos(s, f);
            CHECK(p <= 1.f);
            CHECK((p < 0.f) == (!sv::field_set(s, f) || f == SectionField::Mutes || f == SectionField::Ramp));
        }
    }
    Section s;
    section_default(s);
    CHECK(sv::plain(s));
    CHECK(sv::repeats(s) == section_repeats(s));
    s.repeats = 0;
    CHECK(sv::repeats(s) == 1 && section_repeats(s) == 1);
    s.repeats = 40;
    CHECK(sv::repeats(s) == section_repeats(s));
    CHECK(!sv::plain(s));
}

void test_tokens() {
    Section s;
    section_default(s);
    char buf[96];
    const char* tok[8];
    CHECK(sv::field_tokens(s, buf, sizeof buf, tok, 8) == 0);
    section_field_assign(s, SectionField::SceneA, 1);
    section_field_assign(s, SectionField::SceneB, 4);
    section_field_assign(s, SectionField::Energy, 20);
    section_field_assign(s, SectionField::Tempo, 128);
    section_field_assign(s, SectionField::Transpose, -3);
    section_field_assign(s, SectionField::Mutes, 1);
    s.mutes = 0x3;
    const int n = sv::field_tokens(s, buf, sizeof buf, tok, 8);
    CHECK(n == 5);
    CHECK(!std::strcmp(tok[0], "SCN 2/5"));
    CHECK(!std::strcmp(tok[1], "E+20"));
    CHECK(!std::strcmp(tok[2], "128 BPM"));
    CHECK(!std::strcmp(tok[3], "T-3"));
    CHECK(!std::strcmp(tok[4], "2 MUTED"));
    CHECK(sv::field_count(s) == 6);
    // A buffer too small keeps whole tokens only.
    char small[12];
    CHECK(sv::field_tokens(s, small, sizeof small, tok, 8) == 1);
    CHECK(!std::strcmp(tok[0], "SCN 2/5"));
    // One scene end only.
    section_field_assign(s, SectionField::SceneA, section_field_keep(SectionField::SceneA));
    CHECK(sv::field_tokens(s, buf, sizeof buf, tok, 1) == 1 && !std::strcmp(tok[0], "SCN B5"));
}

void test_kits() {
    EngineView* v = new EngineView{};
    v->version = kViewVersion;
    v->queued_pattern = 255;
    v->chain_next = 255;
    v->kits_used = 1;
    CHECK(!sv::kits_shown(*v));
    CHECK(sv::kit_next(*v) == -1);
    // Bank C plays kit 2 (index 1); A plays.
    v->bank_kit[2] = 1;
    v->kits_used = 0x3;
    CHECK(sv::kits_shown(*v));
    CHECK(sv::kits_count(*v) == 2);
    CHECK(sv::banks_on_kit(*v, 0) == 15 && sv::banks_on_kit(*v, 1) == 1);
    CHECK(sv::pattern_kit(*v, 18) == 1);   // C3
    CHECK(sv::pattern_kit(*v, 7) == 0);    // A8
    // A queued C3: kit 2 waits for the line.
    v->pattern = 0;
    v->queued_pattern = 18;
    CHECK(sv::next_pattern(*v) == 18);
    CHECK(sv::kit_next(*v) == 1);
    // The chain's next slot, only while playing with the chain on.
    v->queued_pattern = 255;
    v->chain_len = 2;
    v->chain[0] = 0;
    v->chain[1] = 16;   // C1
    v->chain_next = 1;
    CHECK(sv::kit_next(*v) == -1);
    v->playing = 1;
    v->chain_on = 1;
    CHECK(sv::kit_next(*v) == 1);
    v->kit_live = 1;   // C plays now: the next one (C1) keeps it
    CHECK(sv::kit_next(*v) == -1);
    // Only kit 3 in use, everywhere: shown (it is not kit 1).
    std::memset(v->bank_kit, 2, sizeof v->bank_kit);
    v->kit_live = 2;
    v->kits_used = 0x4;
    CHECK(sv::kits_shown(*v));
    // An older publisher: no kits, kit 1.
    v->version = 33;
    CHECK(!sv::kits_shown(*v) && sv::kit_live(*v) == 0 && sv::kit_next(*v) == -1);
    delete v;
}

void test_slots() {
    EngineView* v = new EngineView{};
    SurfaceView s{};
    v->version = kViewVersion;
    v->chain_len = 3;
    for (Section& sec : v->section) section_default(sec);
    v->section[1].repeats = 4;
    v->chain_pos = 1;
    v->chain_rep_left = 3;   // the first of four
    int play = 0, of = 0;
    CHECK(sv::slot_play(*v, play, of) && play == 1 && of == 4);
    v->chain_rep_left = 0;   // the last
    CHECK(sv::slot_play(*v, play, of) && play == 4 && of == 4);
    v->chain_pos = 0;
    CHECK(!sv::slot_play(*v, play, of));
    v->chain_pos = 255;
    CHECK(!sv::slot_play(*v, play, of));
    s.held_slot = 255;
    CHECK(sv::held_slot(*v, s) == -1);
    s.held_slot = 2;
    CHECK(sv::held_slot(*v, s) == 2);
    s.held_slot = 3;   // past the chain
    CHECK(sv::held_slot(*v, s) == -1);
    s.held_slot = 0;
    v->version = 33;   // the byte was padding
    CHECK(sv::held_slot(*v, s) == -1);
    CHECK(sv::slot_section(*v, 0) == nullptr);
    delete v;
}

}  // namespace

void test_repeat_prediction() {
    EngineView* v = new EngineView{};
    v->version = kViewVersion;
    v->playing = v->chain_on = 1;
    v->chain_len = 2;
    v->chain_pos = 0;
    v->section[0].repeats = 3;
    v->chain_rep_left = 2;
    v->queued_pattern = 255;
    int play = 0, of = 0, next = -1;
    CHECK(sv::repeat_prediction(*v, play, of, next) && play == 1 && of == 3 && next == 1);
    v->chain_rep_left = 0;
    CHECK(sv::repeat_prediction(*v, play, of, next) && play == 3 && next == 1);
    for (uint8_t flags : {kSongFlagHold, kSongFlagNext, kSongFlagBack, kSongFlagTaking}) {
        v->song_flags = flags;
        CHECK(!sv::repeat_prediction(*v, play, of, next));
    }
    v->song_flags = 0;
    v->queued_pattern = 1;
    CHECK(!sv::repeat_prediction(*v, play, of, next));
    v->queued_pattern = 255;
    v->proj_queued = 1;
    CHECK(!sv::repeat_prediction(*v, play, of, next));
    v->proj_queued = 0;
    v->stop_all_pending = 1;
    CHECK(!sv::repeat_prediction(*v, play, of, next));
    delete v;
}

int main() {
    test_fields_mirror_core();
    test_tokens();
    test_kits();
    test_slots();
    test_repeat_prediction();
    std::printf("test_surface_song_view: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
