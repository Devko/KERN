// KERN: kits per pattern bank and song sections (core/song.hpp).
#include "song.hpp"

#include <cstdio>
#include <cstring>

#include "energy.hpp"

namespace kern {

// --- kits ----------------------------------------------------------------------------------------

bool kit_used(const Project& p, int kit) {
    if (kit == p.kit_live % kKits) return true;
    for (int b = 0; b < kKitBanks; b++)
        if (bank_kit(p, b) == kit) return true;
    return false;
}

uint16_t kits_used_mask(const Project& p) {
    uint16_t m = uint16_t(1u << (p.kit_live % kKits));
    for (int b = 0; b < kKitBanks; b++) m = uint16_t(m | (1u << bank_kit(p, b)));
    return m;
}

const Track& kit_track(const Project& p, int kit, int t) {
    return kit == p.kit_live % kKits ? p.tracks[t] : p.kits[kit % kKits].tracks[t];
}

Track& kit_track(Project& p, int kit, int t) {
    p.pending_kits |= uint16_t(1u << (kit % kKits));
    return kit == p.kit_live % kKits ? p.tracks[t] : p.kits[kit % kKits].tracks[t];
}

void kit_copy_sound(Track& dst, const Track& src) {
    const uint8_t mute = dst.mute, solo = dst.solo;
    dst = src;
    dst.mute = mute;
    dst.solo = solo;
}

uint64_t kit_switch(Project& p, int kit, int n) {
    kit %= kKits;
    const int live = p.kit_live % kKits;
    if (kit == live) return 0;
    if (n > kMaxTracks) n = kMaxTracks;
    uint64_t changed = 0;
    Kit& out = p.kits[live];
    p.pending_kits |= uint16_t(1u << live);
    const Kit& in = p.kits[kit];
    for (int t = 0; t < n; t++) {
        kit_copy_sound(out.tracks[t], p.tracks[t]);
        if (in.tracks[t].machine != p.tracks[t].machine) changed |= 1ull << t;
        kit_copy_sound(p.tracks[t], in.tracks[t]);
    }
    p.kit_live = uint8_t(kit);
    return changed;
}

bool kit_assign(Project& p, int bank, int kit) {
    if (bank < 0 || bank >= kKitBanks || kit < 0 || kit >= kKits) return false;
    const int from = bank_kit(p, bank);
    if (from == kit) return false;
    if (!kit_used(p, kit)) {   // a fresh kit: the bank's sound, to change from there
        p.pending_kits |= uint16_t(1u << kit);
        for (int t = 0; t < kMaxTracks; t++) kit_copy_sound(p.kits[kit].tracks[t], kit_track(p, from, t));
    }
    p.bank_kit[bank] = uint8_t(kit);
    return true;
}

void kits_init(Project& p) {
    std::memset(p.bank_kit, 0, sizeof p.bank_kit);
    p.kit_live = 0;
    for (Kit& k : p.kits) std::memcpy(k.tracks, p.tracks, sizeof k.tracks);   // no stale bytes in any kit
}

// --- sections ------------------------------------------------------------------------------------

void section_default(Section& s) {
    std::memset(&s, 0, sizeof s);
    s.repeats = 1;
    s.bpm = 124.0f;
}

int section_repeats(const Section& s) {
    return s.repeats < 1 ? 1 : (s.repeats > kSectionRepeats ? kSectionRepeats : s.repeats);
}

namespace {
constexpr int kTransposeMax = 12;
struct FieldDef { const char* name; int lo, hi; uint8_t bit; };
constexpr FieldDef kFields[kSectionFields] = {
    {"REPEAT", 1, kSectionRepeats, 0},
    {"SCN A", 0, kSceneSlots - 1, kSecSceneA},
    {"SCN B", 0, kSceneSlots - 1, kSecSceneB},
    {"MORPH", 0, 100, kSecMorph},
    {"ENERGY", -kEnergyRange, kEnergyRange, kSecEnergy},
    {"TEMPO", 30, 300, kSecTempo},
    {"TRANSP", -kTransposeMax, kTransposeMax, kSecTranspose},
    {"MUTES", 1, 1, kSecMutes},
    {"RAMP", 1, 1, 0},   // WM3: Section::ramp, not a kSec bit; keep = off
};
const FieldDef& def(SectionField f) { return kFields[int(f) < kSectionFields ? int(f) : 0]; }
}  // namespace

int section_field_min(SectionField f) { return def(f).lo; }
int section_field_max(SectionField f) { return def(f).hi; }
int section_field_keep(SectionField f) { return f == SectionField::Repeats ? 1 : def(f).lo - 1; }
const char* section_field_name(SectionField f) { return def(f).name; }

int section_field_value(const Section& s, SectionField f) {
    if (f == SectionField::Repeats) return section_repeats(s);
    if (f == SectionField::Ramp) return s.ramp ? 1 : 0;
    if (!(s.set & def(f).bit)) return section_field_keep(f);
    switch (f) {
        case SectionField::SceneA: return s.scene_a % kSceneSlots;
        case SectionField::SceneB: return s.scene_b % kSceneSlots;
        case SectionField::Morph: return s.morph > 100 ? 100 : s.morph;
        case SectionField::Energy: return s.energy;
        case SectionField::Tempo: return int(s.bpm + 0.5f);
        case SectionField::Transpose: return s.transpose;
        case SectionField::Mutes: return 1;
        default: return 0;
    }
}

void section_field_assign(Section& s, SectionField f, int v) {
    const FieldDef& d = def(f);
    if (f == SectionField::Repeats) {
        s.repeats = uint8_t(v < d.lo ? d.lo : (v > d.hi ? d.hi : v));
        return;
    }
    if (f == SectionField::Ramp) {
        s.ramp = v >= d.lo ? 1 : 0;
        return;
    }
    if (v < d.lo) {   // keep
        s.set = uint8_t(s.set & ~d.bit);
        return;
    }
    if (v > d.hi) v = d.hi;
    s.set = uint8_t(s.set | d.bit);
    switch (f) {
        case SectionField::SceneA: s.scene_a = uint8_t(v); break;
        case SectionField::SceneB: s.scene_b = uint8_t(v); break;
        case SectionField::Morph: s.morph = uint8_t(v); break;
        case SectionField::Energy: s.energy = int8_t(v); break;
        case SectionField::Tempo:   // a turn moves whole BPM; a captured 123.4 stays until then
            if (int(s.bpm + 0.5f) != v || !(s.bpm >= 30.0f && s.bpm <= 300.0f)) s.bpm = float(v);
            break;
        case SectionField::Transpose: s.transpose = int8_t(v); break;
        default: break;   // MUTES: the mask is the engine's to fill (the mutes as they are)
    }
}

void section_field_text(const Section& s, SectionField f, char* out, int n) {
    if (n <= 0) return;
    const int v = section_field_value(s, f);
    if (f == SectionField::Ramp) {
        std::snprintf(out, size_t(n), "%s", v ? "ON" : "OFF");
        return;
    }
    if (f != SectionField::Repeats && v == section_field_keep(f)) {
        std::snprintf(out, size_t(n), "KEEP");
        return;
    }
    switch (f) {
        case SectionField::Repeats: std::snprintf(out, size_t(n), "x%d", v); break;
        case SectionField::SceneA: case SectionField::SceneB: std::snprintf(out, size_t(n), "%d", v + 1); break;
        case SectionField::Morph: std::snprintf(out, size_t(n), "%d%%", v); break;
        case SectionField::Energy: case SectionField::Transpose: std::snprintf(out, size_t(n), "%+d", v); break;
        case SectionField::Tempo: std::snprintf(out, size_t(n), "%.1f", double(s.bpm)); break;
        case SectionField::Mutes: {
            int m = 0;
            for (int t = 0; t < kMaxTracks; t++) m += int((s.mutes >> t) & 1u);
            std::snprintf(out, size_t(n), "%d OFF", m);
            break;
        }
        default: out[0] = 0; break;
    }
}

void chain_state_get(const Project& p, ChainState& out) {
    std::memset(&out, 0, sizeof out);
    out.len = p.chain_len;
    std::memcpy(out.slots, p.chain, kChainLen);
    std::memcpy(out.sections, p.section, sizeof out.sections);
}

void chain_sections_clear(Project& p) {
    for (Section& s : p.section) section_default(s);
}

}  // namespace kern
