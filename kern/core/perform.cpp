// KERN: performance depth in the model: trig conditions, step fields as integers, the ARP's note
// cycle, the chain. The arp cycle is harvested from STRATA core/arp.cpp (MIT, the owner's own;
// machines/LICENSE.strata), without its VAR / rhythm / accent tables.
#include <cstdio>
#include <cstring>

#include "project.hpp"
#include "song.hpp"

namespace kern {

bool trig_cond_passes(int cond, uint32_t loop, bool fill, bool pre) {
    switch (cond) {
        case 0: return true;
        case 1: return fill;
        case 2: return !fill;
        case 3: return pre;
        case 4: return !pre;
        case 5: return loop == 0;
        case 6: return loop != 0;
        default: break;
    }
    if (cond < 7 || cond >= kTrigConds) return true;
    // A:B in the order 1:2 2:2 1:3 2:3 3:3 1:4 2:4 3:4 4:4: plays on pass A of every B.
    int i = cond - 7, b = 2;
    while (i >= b) { i -= b; b++; }
    return int(loop % uint32_t(b)) == i;
}

int step_field_min(StepField f) {
    switch (f) {
        case StepField::Velocity: return 1;
        case StepField::Micro: return -23;
        default: return 0;
    }
}

int step_field_max(StepField f) {
    switch (f) {
        case StepField::Note: return 127;
        case StepField::Velocity: return 127;
        case StepField::Length: return kLengths - 1;
        case StepField::Prob: return 100;
        case StepField::Micro: return 23;
        case StepField::Cond: return kTrigConds - 1;
        case StepField::RetrigRate: return kRetrigRates - 1;
        case StepField::RetrigCount: return 16;
        case StepField::RetrigRamp: return 2;
        case StepField::Slide: case StepField::Accent: case StepField::LockGlide: return 1;
        case StepField::LockRnd: return kStepRndMax;
        default: return 0;
    }
}

int step_field_value(const Step& s, StepField f) {
    switch (f) {
        case StepField::Note: return s.note;
        case StepField::Velocity: return s.velocity;
        case StepField::Length: return s.length;
        case StepField::Prob: return s.prob;
        case StepField::Micro: return s.micro;
        case StepField::Cond: return s.cond;
        case StepField::RetrigRate: return step_retrig_rate(s);
        case StepField::RetrigCount: return s.retrig;
        case StepField::RetrigRamp: return step_retrig_ramp(s);
        case StepField::Slide: return (s.flags & kStepSlide) ? 1 : 0;
        case StepField::Accent: return (s.flags & kStepAccent) ? 1 : 0;
        case StepField::LockRnd: return s.lock_rnd();
        case StepField::LockGlide: return (s.flags & kStepGlide) ? 1 : 0;
        default: return 0;
    }
}

void step_field_assign(Step& s, StepField f, int v) {
    const int lo = step_field_min(f), hi = step_field_max(f);
    v = v < lo ? lo : (v > hi ? hi : v);
    switch (f) {
        case StepField::Note: {   // SQ16: the whole chord moves, and stays within MIDI's top
            int top = 0;
            for (int i = 0; i < kStepChordMax; i++) top = s.chord[i] > top ? s.chord[i] : top;
            s.note = uint8_t(v > 127 - top ? 127 - top : v);
            break;
        }
        case StepField::Velocity: s.velocity = uint8_t(v); break;
        case StepField::Length: s.length = uint8_t(v); break;
        case StepField::Prob: s.prob = uint8_t(v); break;
        case StepField::Micro: s.micro = int8_t(v); break;
        case StepField::Cond: s.cond = uint8_t(v); break;
        case StepField::RetrigRate: s.retrig_mode = uint8_t((s.retrig_mode & 0xF0) | v); break;
        case StepField::RetrigCount: s.retrig = uint8_t(v); break;
        case StepField::RetrigRamp: s.retrig_mode = uint8_t((s.retrig_mode & 0x0F) | (v << 4)); break;
        case StepField::Slide: s.flags = uint8_t(v ? (s.flags | kStepSlide) : (s.flags & ~kStepSlide)); break;
        case StepField::Accent: s.flags = uint8_t(v ? (s.flags | kStepAccent) : (s.flags & ~kStepAccent)); break;
        case StepField::LockGlide: s.flags = uint8_t(v ? (s.flags | kStepGlide) : (s.flags & ~kStepGlide)); break;
        case StepField::LockRnd: s.flags = uint8_t((s.flags & ((1u << kStepRndShift) - 1)) | (v << kStepRndShift)); break;
        default: break;
    }
}

const char* step_field_name(StepField f) {
    static constexpr const char* k[int(StepField::Count)] = {"NOTE", "VELOCITY", "LENGTH", "PROB", "MICRO", "COND",
                                                              "RTRG RATE", "RETRIG", "RTRG RAMP", "SLIDE", "ACCENT", "LOCK RND", "LOCK GLIDE"};
    return int(f) < int(StepField::Count) ? k[int(f)] : "";
}

void step_field_text(const Step& s, StepField f, char* out, int n) {
    const int v = step_field_value(s, f);
    switch (f) {
        case StepField::Note: note_name(v, out, n); break;
        case StepField::Length: param_text(MachineId::Kick, kPLength, param_value_of_index(param_def(MachineId::Kick, kPLength), v), out, n); break;
        case StepField::Prob: std::snprintf(out, size_t(n), "%d%%", v); break;
        case StepField::Micro: std::snprintf(out, size_t(n), v == 0 ? "0" : "%+d", v); break;
        case StepField::Cond: std::snprintf(out, size_t(n), "%s", trig_cond_name(v)); break;
        case StepField::RetrigRate: std::snprintf(out, size_t(n), "%s", retrig_rate_name(v)); break;
        case StepField::RetrigCount: if (v < 2) std::snprintf(out, size_t(n), "OFF"); else std::snprintf(out, size_t(n), "x%d", v); break;
        case StepField::RetrigRamp: std::snprintf(out, size_t(n), "%s", retrig_ramp_name(v)); break;
        case StepField::Slide: case StepField::Accent: case StepField::LockGlide: std::snprintf(out, size_t(n), "%s", v ? "ON" : "OFF"); break;
        case StepField::LockRnd: if (v == 0) std::snprintf(out, size_t(n), "OFF"); else std::snprintf(out, size_t(n), "%d%%", v * 100 / kStepRndMax); break;
        default: std::snprintf(out, size_t(n), "%d", v); break;
    }
}

int arp_field_min(ArpField f) { return f == ArpField::Octaves ? 1 : (f == ArpField::Gate ? 5 : 0); }

int arp_field_max(ArpField f) {
    switch (f) {
        case ArpField::Mode: return kArpModes - 1;
        case ArpField::Rate: return kArpRates - 1;
        case ArpField::Octaves: return 4;
        case ArpField::Gate: return 100;
        case ArpField::Latch: return 1;
        default: return 0;
    }
}

int arp_field_value(const Track& t, ArpField f) {
    switch (f) {
        case ArpField::Mode: return t.arp_mode;
        case ArpField::Rate: return t.arp_rate;
        case ArpField::Octaves: return t.arp_octaves;
        case ArpField::Gate: return t.arp_gate;
        case ArpField::Latch: return t.arp_latch;
        default: return 0;
    }
}

void arp_field_assign(Track& t, ArpField f, int v) {
    const int lo = arp_field_min(f), hi = arp_field_max(f);
    v = v < lo ? lo : (v > hi ? hi : v);
    switch (f) {
        case ArpField::Mode: t.arp_mode = uint8_t(v); break;
        case ArpField::Rate: t.arp_rate = uint8_t(v); break;
        case ArpField::Octaves: t.arp_octaves = uint8_t(v); break;
        case ArpField::Gate: t.arp_gate = uint8_t(v); break;
        case ArpField::Latch: t.arp_latch = uint8_t(v); break;
        default: break;
    }
}

void arp_defaults(Track& t) {
    t.arp_on = 0;
    t.arp_mode = 0;
    t.arp_rate = 3;      // 1/16
    t.arp_octaves = 1;
    t.arp_gate = 50;
    t.arp_latch = 0;
}

int arp_cycle(const uint8_t* notes, int count, int mode, int octaves, uint8_t* out) {
    if (notes == nullptr || count <= 0) return 0;
    const int n = count > kArpMaxInput ? kArpMaxInput : count;
    uint8_t base[kArpMaxInput];
    for (int i = 0; i < n; i++) base[i] = notes[i] > 127 ? 127 : notes[i];
    if (mode != 4) {   // insertion sort: at most 16 notes
        for (int i = 1; i < n; i++) {
            const uint8_t v = base[i];
            int j = i - 1;
            while (j >= 0 && base[j] > v) { base[j + 1] = base[j]; j--; }
            base[j + 1] = v;
        }
    }
    const int oct = octaves < 1 ? 1 : (octaves > 4 ? 4 : octaves);
    uint8_t up[kArpMaxInput * 4];
    int len = 0;
    for (int o = 0; o < oct; o++)
        for (int i = 0; i < n; i++) {
            const int note = int(base[i]) + 12 * o;
            if (note <= 127) up[len++] = uint8_t(note);
        }
    int k = 0;
    if (mode == 1) {
        for (int i = 0; i < len; i++) out[k++] = up[len - 1 - i];
    } else if (mode == 2) {
        for (int i = 0; i < len; i++) out[k++] = up[i];
        for (int i = len - 2; i >= 1; i--) out[k++] = up[i];   // back down without the ends
    } else {
        for (int i = 0; i < len; i++) out[k++] = up[i];
    }
    return k;
}

bool chain_append(Project& p, int pattern) {
    if (p.chain_len >= kChainLen || pattern < 0 || pattern >= kPatternSlots) return false;
    section_default(p.section[p.chain_len]);   // SQ7: a new slot plays once and sets nothing
    p.chain[p.chain_len++] = uint8_t(pattern);
    return true;
}

bool chain_delete(Project& p, int slot) {
    if (slot < 0 || slot >= p.chain_len) return false;
    for (int i = slot; i + 1 < p.chain_len; i++) {
        p.chain[i] = p.chain[i + 1];
        p.section[i] = p.section[i + 1];   // SQ7: a slot's section moves with it
    }
    p.chain_len--;
    p.chain[p.chain_len] = 0;
    section_default(p.section[p.chain_len]);
    return true;
}

bool chain_insert(Project& p, int slot, int pattern) {
    if (p.chain_len >= kChainLen || pattern < 0 || pattern >= kPatternSlots || slot < 0) return false;
    if (slot >= p.chain_len) return chain_append(p, pattern);
    for (int i = p.chain_len; i > slot; i--) {
        p.chain[i] = p.chain[i - 1];
        p.section[i] = p.section[i - 1];   // SQ7: a slot's section moves with it
    }
    p.chain[slot] = uint8_t(pattern);
    section_default(p.section[slot]);
    p.chain_len++;
    return true;
}

}  // namespace kern
