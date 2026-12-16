// KERN STEP: kits per pattern bank and song sections as the panel and the screen read them (SQ10,
// SQ7; docs/concept/21-kits-and-sections.md §3, KS3). Pure, header-only, no allocation: the Q-Link
// OLEDs (oled_pages.cpp: the held slot's card) and the screen (ui/app: the header's kit chip, CHAIN's
// sections, the pattern sheet's kit row, the strip under a held slot) read EngineView v34 through
// these, so both say the same thing.
//
// The section fields' names, ranges and texts mirror core/song.cpp (personalities/ and ui/ link
// without core/); tests/test_surface_song_view.cpp compares them field by field and value by value.
//
// Owner: surface agent.
#pragma once
#include <cstdint>
#include <cstdio>
#include "../../ipc/views.hpp"

namespace kern::song_view {

// --- sections ------------------------------------------------------------------------------------

struct FieldDef {
    const char* name;   // as the engine's toast and the OLED name it ("SCN A", "TRANSP")
    int lo, hi;         // the range; keep = lo - 1 (REPEAT has no keep)
    uint8_t bit;        // kSec*, 0 for REPEAT
    bool bipolar;       // the bar runs from the centre (ENERGY, TRANSPOSE)
};
inline constexpr FieldDef kFields[kSectionFields] = {
    {"REPEAT", 1, kSectionRepeats, 0, false},
    {"SCN A", 0, kSceneSlots - 1, kSecSceneA, false},
    {"SCN B", 0, kSceneSlots - 1, kSecSceneB, false},
    {"MORPH", 0, 100, kSecMorph, false},
    {"ENERGY", -64, 64, kSecEnergy, true},
    {"TEMPO", 30, 300, kSecTempo, false},
    {"TRANSP", -12, 12, kSecTranspose, true},
    {"MUTES", 1, 1, kSecMutes, false},
    {"RAMP", 1, 1, 0, false},   // WM3: Section::ramp (SHIFT + Q4 / Q5 on a held slot); keep = off
};
inline const FieldDef& field_def(SectionField f) { return kFields[int(f) < kSectionFields ? int(f) : 0]; }
inline const char* field_name(SectionField f) { return field_def(f).name; }

inline int repeats(const Section& s) { return s.repeats < 1 ? 1 : (s.repeats > kSectionRepeats ? kSectionRepeats : s.repeats); }
// A slot that plays once and sets nothing: a plain chain slot, as before sections.
inline bool plain(const Section& s) { return repeats(s) == 1 && (s.set & kSecAll) == 0; }
// The field takes effect when the chain starts the slot (REPEAT always does).
inline bool field_set(const Section& s, SectionField f) {
    if (f == SectionField::Ramp) return s.ramp != 0;
    return f == SectionField::Repeats || (s.set & field_def(f).bit);
}
// WM3: MORPH and ENERGY glide over the slot (they must be set for the ramp to do anything).
inline bool ramps(const Section& s) { return s.ramp != 0 && (s.set & (kSecMorph | kSecEnergy)) != 0; }
inline int field_count(const Section& s) { return __builtin_popcount(unsigned(s.set & kSecAll)); }
inline int mutes_count(const Section& s) { return __builtin_popcountll(s.mutes); }

// The integer value (Cmd::SectionSet's), keep (lo - 1) when not set: core section_field_value.
inline int field_value(const Section& s, SectionField f) {
    if (f == SectionField::Repeats) return repeats(s);
    if (!field_set(s, f)) return field_def(f).lo - 1;
    switch (f) {
        case SectionField::SceneA: return s.scene_a % kSceneSlots;
        case SectionField::SceneB: return s.scene_b % kSceneSlots;
        case SectionField::Morph: return s.morph > 100 ? 100 : s.morph;
        case SectionField::Energy: return s.energy;
        case SectionField::Tempo: return int(s.bpm + 0.5f);
        case SectionField::Transpose: return s.transpose;
        case SectionField::Mutes: return 1;
        case SectionField::Ramp: return 1;
        default: return 0;
    }
}

// The engine's words for the value (its toast, core section_field_text): "x4", "KEEP", "62%",
// "+12", "128.0", "3 OFF".
inline void field_text(const Section& s, SectionField f, char* out, int n) {
    if (n <= 0) return;
    const int v = field_value(s, f);
    if (f == SectionField::Ramp) {
        std::snprintf(out, size_t(n), "%s", s.ramp ? "ON" : "OFF");
        return;
    }
    if (f != SectionField::Repeats && !field_set(s, f)) {
        std::snprintf(out, size_t(n), "KEEP");
        return;
    }
    switch (f) {
        case SectionField::Repeats: std::snprintf(out, size_t(n), "x%d", v); break;
        case SectionField::SceneA: case SectionField::SceneB: std::snprintf(out, size_t(n), "%d", v + 1); break;
        case SectionField::Morph: std::snprintf(out, size_t(n), "%d%%", v); break;
        case SectionField::Energy: case SectionField::Transpose: std::snprintf(out, size_t(n), "%+d", v); break;
        case SectionField::Tempo: std::snprintf(out, size_t(n), "%.1f", double(s.bpm)); break;
        case SectionField::Mutes: std::snprintf(out, size_t(n), "%d OFF", mutes_count(s)); break;
        default: out[0] = 0; break;
    }
}

// Where the value sits on its scale, 0..1 (REPEAT 1..16, TEMPO 30..300, the bipolar ones from the
// centre); -1 when the field keeps (no scale: nothing is set) and for MUTES (a set, not a value).
inline float field_pos(const Section& s, SectionField f) {
    if (!field_set(s, f) || f == SectionField::Mutes || f == SectionField::Ramp) return -1.f;
    const FieldDef& d = field_def(f);
    const float v = f == SectionField::Tempo ? s.bpm : float(field_value(s, f));
    const float p = (v - float(d.lo)) / float(d.hi - d.lo);
    return p < 0.f ? 0.f : (p > 1.f ? 1.f : p);
}

// The fields a slot sets, short, in Q-Link order (the CHAIN block's fine print): "SCN 2/5",
// "M 50%", "E+20", "124 BPM", "T-3", "3 MUTED". `tokens` receives up to `max` pointers into `buf`;
// returns the number written. REPEAT is not listed (the block shows it as ×n).
inline int field_tokens(const Section& s, char* buf, int cap, const char** tokens, int max) {
    int n = 0, at = 0;
    bool full = false;   // a token that does not fit ends the list (the order stays Q-Link order)
    const auto add = [&](const char* fmt, auto... a) {
        if (full || n >= max || at >= cap) return;
        const int w = std::snprintf(buf + at, size_t(cap - at), fmt, a...);
        if (w < 0 || at + w + 1 > cap) { full = true; buf[at] = 0; return; }
        tokens[n++] = buf + at;
        at += w + 1;
    };
    const bool sa = field_set(s, SectionField::SceneA), sb = field_set(s, SectionField::SceneB);
    if (sa && sb) add("SCN %d/%d", s.scene_a % kSceneSlots + 1, s.scene_b % kSceneSlots + 1);
    else if (sa) add("SCN A%d", s.scene_a % kSceneSlots + 1);
    else if (sb) add("SCN B%d", s.scene_b % kSceneSlots + 1);
    const char* r = ramps(s) ? ">" : "";   // WM3: a ramp reads "M >50%", "E >+20"
    if (field_set(s, SectionField::Morph)) add("M %s%d%%", r, field_value(s, SectionField::Morph));
    if (field_set(s, SectionField::Energy)) add("E%s%+d", r, int(s.energy));
    if (field_set(s, SectionField::Tempo)) add("%d BPM", field_value(s, SectionField::Tempo));
    if (field_set(s, SectionField::Transpose)) add("T%+d", int(s.transpose));
    if (field_set(s, SectionField::Mutes)) add("%d MUTED", mutes_count(s));
    return n;
}

// The chain's sections are published from v34 (older publishers: every slot plain).
inline bool has_sections(const EngineView& v) { return v.version >= 34; }
inline const Section* slot_section(const EngineView& v, int slot) {
    return has_sections(v) && slot >= 0 && slot < v.chain_len && slot < kChainLen ? &v.section[slot] : nullptr;
}
// The playing slot: which play of its repeats this is (1-based) and how many in all; false when no
// slot plays or it plays once.
inline bool slot_play(const EngineView& v, int& play, int& of) {
    const Section* s = slot_section(v, v.chain_pos);
    if (!s || repeats(*s) < 2) return false;
    of = repeats(*s);
    const int left = v.chain_rep_left < of ? v.chain_rep_left : of - 1;
    play = of - left;
    return true;
}
// Only predict the section after these repeats while the song controls the next
// launch. A manual queue, HOLD, NEXT/BACK, arrangement take or project switch wins.
inline bool repeat_prediction(const EngineView& v, int& play, int& of, int& next) {
    if (!v.playing || !v.chain_on || v.queued_pattern != 255 || v.proj_queued || v.stop_all_pending ||
        (v.song_flags & (kSongFlagHold | kSongFlagNext | kSongFlagBack | kSongFlagTaking)) ||
        !slot_play(v, play, of)) return false;
    next = (int(v.chain_pos) + 1) % int(v.chain_len);
    return true;
}
// The slot held on the panel (NAVIGATE, a chain slot pad: its section on the Q-Links), -1 none.
// SurfaceView.held_slot is 255 when none; before v34 the byte was padding (0), hence the version.
inline int held_slot(const EngineView& v, const SurfaceView& sv) {
    return has_sections(v) && sv.held_slot < kChainLen && sv.held_slot < v.chain_len ? sv.held_slot : -1;
}

// --- kits ----------------------------------------------------------------------------------------

inline bool has_kits(const EngineView& v) { return v.version >= 34; }
inline int bank_kit(const EngineView& v, int bank) { return has_kits(v) ? v.bank_kit[((bank % kKitBanks) + kKitBanks) % kKitBanks] % kKits : 0; }
inline int pattern_kit(const EngineView& v, int pattern) { return bank_kit(v, pattern_kit_bank(pattern < 0 ? 0 : pattern)); }
inline int kit_live(const EngineView& v) { return has_kits(v) ? v.kit_live % kKits : 0; }
inline bool kit_used(const EngineView& v, int k) { return has_kits(v) ? ((v.kits_used >> (k & 15)) & 1u) : k == 0; }
inline int kits_count(const EngineView& v) { return has_kits(v) ? __builtin_popcount(unsigned(v.kits_used)) : 1; }
// The banks that play kit k.
inline int banks_on_kit(const EngineView& v, int k) {
    int n = 0;
    for (int b = 0; b < kKitBanks; ++b) n += bank_kit(v, b) == k;
    return n;
}
// The project uses kits: more than one, or another than kit 1 (a project that never gave a bank a
// kit plays kit 1 everywhere and shows nothing).
inline bool kits_shown(const EngineView& v) { return has_kits(v) && (kits_count(v) > 1 || kit_live(v) != 0); }

// The pattern that plays after this one: a queued pattern, else (playing, chain on) the chain's next
// slot's (that may be the same slot again, its repeats); -1 none.
inline int next_pattern(const EngineView& v) {
    if (v.queued_pattern != 255) return v.queued_pattern % kPatternSlots;
    if (v.playing && v.chain_on && v.chain_len > 0 && v.chain_next < v.chain_len) return v.chain[v.chain_next] % kPatternSlots;
    return -1;
}
// The kit that comes with the next pattern when it is not the live one (the swap waits for the
// pattern's line: amber); -1 when the next pattern keeps the kit or nothing comes.
inline int kit_next(const EngineView& v) {
    if (!has_kits(v)) return -1;
    const int p = next_pattern(v);
    if (p < 0) return -1;
    const int k = pattern_kit(v, p);
    return k != kit_live(v) ? k : -1;
}

}  // namespace kern::song_view
