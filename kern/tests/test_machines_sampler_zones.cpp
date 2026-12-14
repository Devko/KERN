// SAMPLER zones from a folder's file names and AUTO slices from onsets (core/sample_zones.hpp,
// docs/concept/15-sampler.md §2, SP6).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "core/sample_zones.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

void test_names() {
    CHECK(sample_note_from_name("Rhodes C3.wav") == 60);
    CHECK(sample_note_from_name("Pad F#2 v100.wav") == 54);
    CHECK(sample_note_from_name("Keys/Piano_Db4_soft.wav") == 73);
    CHECK(sample_note_from_name("bass-A-1.wav") == 21);      // A-1: octave -1
    CHECK(sample_note_from_name("Cs3.wav") == 61);            // s for sharp
    CHECK(sample_note_from_name("C-2.wav") == 0);
    CHECK(sample_note_from_name("G8.wav") == 127);
    CHECK(sample_note_from_name("kick.wav") == -1);
    CHECK(sample_note_from_name("BD3000.wav") == -1);          // not a token on its own
    CHECK(sample_note_from_name("Abstract C3.wav") == 60);     // "Ab" inside a word is no note
    CHECK(sample_note_from_name("C3 then E3.wav") == 64);      // the last one
    CHECK(sample_note_from_name("E3.C5") == 64);               // the extension is not the name
    CHECK(sample_note_from_name(nullptr) == -1);
    CHECK(sample_velocity_from_name("Pad F#2 v100.wav") == 100);
    CHECK(sample_velocity_from_name("Pad_v40_F#2.wav") == 40);
    CHECK(sample_velocity_from_name("vox C3.wav") == 0);
    CHECK(sample_velocity_from_name("Pad v200.wav") == 0);
}

void test_zones() {
    // Three roots, the middle one with two velocity layers, one file with no note.
    const ZoneFile f[] = {
        {3, -1, "Rhodes G3 v127.wav"}, {1, -1, "Rhodes C3.wav"}, {2, -1, "Rhodes G3 v60.wav"},
        {4, 84, "Rhodes top.wav"},     {5, -1, "noise.wav"},
    };
    SampleMap m;
    CHECK(sample_zones_from_files(f, 5, m) == 1);
    CHECK(m.nzones == 4);
    CHECK(m.zones[0].slot == 1 && m.zones[0].root == 60 && m.zones[0].key_lo == 0 && m.zones[0].key_hi == 63);
    CHECK(m.zones[1].slot == 2 && m.zones[1].root == 67 && m.zones[1].key_lo == 64 && m.zones[1].key_hi == 75);
    CHECK(m.zones[1].vel_lo == 1 && m.zones[1].vel_hi == 60);
    CHECK(m.zones[2].slot == 3 && m.zones[2].vel_lo == 61 && m.zones[2].vel_hi == 127 && m.zones[2].key_hi == 75);
    CHECK(m.zones[3].slot == 4 && m.zones[3].root == 84 && m.zones[3].key_lo == 76 && m.zones[3].key_hi == 127);
    CHECK(sample_zone_for(m, 30, 100) == 0 && sample_zone_for(m, 66, 30) == 1 && sample_zone_for(m, 66, 90) == 2);
    CHECK(sample_zone_for(m, 120, 10) == 3);
    // One file with no note plays at 60, everywhere.
    const ZoneFile one[] = {{7, -1, "break.wav"}};
    CHECK(sample_zones_from_files(one, 1, m) == 0 && m.nzones == 1 && m.zones[0].root == 60);
    CHECK(m.zones[0].key_lo == 0 && m.zones[0].key_hi == 127 && m.zones[0].vel_lo == 1 && m.zones[0].vel_hi == 127);
    // More than 16: the rest left out.
    std::vector<ZoneFile> many;
    static char names[20][16];
    for (int i = 0; i < 20; i++) {
        std::snprintf(names[i], sizeof names[i], "x C%d.wav", i % 8);
        many.push_back(ZoneFile{uint8_t(i), 24 + i, names[i]});
    }
    CHECK(sample_zones_from_files(many.data(), 20, m) == 4 && m.nzones == 16);
    bool covered = true;
    for (int n = 0; n < 128; n++) covered = covered && sample_zone_for(m, n, 100) >= 0;
    CHECK(covered);
}

// SM24: "rr<n>" in a name is a round-robin take; takes of one root and velocity layer share their
// keys and velocities, and the layers around them are unchanged by how many takes each has.
void test_round_robin() {
    CHECK(sample_round_robin_from_name("Snare C3 v100 rr2.wav") == 2);
    CHECK(sample_round_robin_from_name("Snare_RR12_C3.wav") == 12);
    CHECK(sample_round_robin_from_name("Snare C3.wav") == 0);
    CHECK(sample_round_robin_from_name("Snare errr2.wav") == 0);     // inside a word
    CHECK(sample_round_robin_from_name("Snare rr0.wav") == 0 && sample_round_robin_from_name("Snare rr100.wav") == 0);
    CHECK(sample_round_robin_from_name(nullptr) == 0);
    // C3: soft layer (v60) with two takes, hard layer (no v) with three; C4 one file.
    const ZoneFile f[] = {
        {1, -1, "Tom C3 v60 rr1.wav"}, {2, -1, "Tom C3 rr3.wav"}, {3, -1, "Tom C3 v60 rr2.wav"},
        {4, -1, "Tom C3 rr1.wav"},     {5, -1, "Tom C4.wav"},     {6, -1, "Tom C3 rr2.wav"},
    };
    SampleMap m;
    CHECK(sample_zones_from_files(f, 6, m) == 0 && m.nzones == 6);
    // Soft takes first (slots 1, 3), then hard takes in order (4, 6, 2), then C4.
    const uint8_t order[6] = {1, 3, 4, 6, 2, 5};
    for (int i = 0; i < 6; i++) CHECK(m.zones[i].slot == order[i]);
    for (int i = 0; i < 2; i++) CHECK(m.zones[i].vel_lo == 1 && m.zones[i].vel_hi == 60 && m.zones[i].key_hi == 66);
    for (int i = 2; i < 5; i++) CHECK(m.zones[i].vel_lo == 61 && m.zones[i].vel_hi == 127 && m.zones[i].key_lo == 0);
    CHECK(m.zones[5].key_lo == 67 && m.zones[5].vel_lo == 1 && m.zones[5].vel_hi == 127);
    // A pick takes the group's turns, each group on its own counter.
    uint32_t rr[kSampleZones] = {};
    int soft[4], hard[4];
    for (int k = 0; k < 4; k++) {
        soft[k] = sample_zone_pick(m, 60, 20, rr).zone[0];
        hard[k] = sample_zone_pick(m, 60, 120, rr).zone[0];
    }
    CHECK(soft[0] == 0 && soft[1] == 1 && soft[2] == 0 && soft[3] == 1);
    CHECK(hard[0] == 2 && hard[1] == 3 && hard[2] == 4 && hard[3] == 2);
    // C4 has one zone: no turn taken, always zone 5.
    CHECK(sample_zone_pick(m, 72, 50, rr).zone[0] == 5 && sample_zone_pick(m, 72, 50, rr).n == 1);
    // A miss: no zone.
    SampleMap few = m;
    few.nzones = 1;
    CHECK(sample_zone_pick(few, 100, 20, rr).n == 0);
}

void test_onsets() {
    const int rate = 44100;
    std::vector<float> v(size_t(rate) * 2, 0.0f);
    const uint32_t at[] = {0, 11025, 30000, 52000, 70000};
    uint32_t r = 7;
    for (uint32_t a : at)
        for (int i = 0; i < 6000; i++) {
            r = r * 1664525u + 1013904223u;
            const float n = float(int(r >> 9) % 2001 - 1000) / 1000.0f;
            v[a + uint32_t(i)] += 0.8f * n * std::exp(-float(i) / 1500.0f);
        }
    uint32_t out[64];
    const int n = sample_onsets(v.data(), uint32_t(v.size()), 1, rate, out, 64);
    CHECK(n == 5);
    for (int i = 0; i < n && i < 5; i++) {
        const int d = int(out[i]) - int(at[i]);
        CHECK(d >= -64 && d <= 300);
        std::printf("onset %d: %u (want %u)\n", i, out[i], at[i]);
    }
    // A steady tone: one onset at its start, nothing after.
    std::vector<float> tone(size_t(rate), 0.0f);
    for (size_t i = 0; i < tone.size(); i++) tone[i] = 0.5f * std::sin(float(i) * 0.06f);
    CHECK(sample_onsets(tone.data(), uint32_t(tone.size()), 1, rate, out, 64) == 1 && out[0] < 300);
    // Silence: none. Stereo works on the mid.
    std::vector<float> quiet(size_t(rate), 0.0f);
    CHECK(sample_onsets(quiet.data(), uint32_t(quiet.size()), 1, rate, out, 64) == 0);
    std::vector<float> st(v.size() * 2);
    for (size_t i = 0; i < v.size(); i++) st[2 * i] = st[2 * i + 1] = v[i];
    CHECK(sample_onsets(st.data(), uint32_t(v.size()), 2, rate, out, 64) == 5);
    CHECK(sample_onsets(v.data(), uint32_t(v.size()), 1, rate, out, 3) == 3);   // the cap
}

}  // namespace

int main() {
    test_names();
    test_zones();
    test_round_robin();
    test_onsets();
    return finish("test_machines_sampler_zones");
}
