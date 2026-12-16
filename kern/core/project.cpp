#include "project.hpp"
#include "song.hpp"

#include <cstdio>
#include <cstring>

namespace kern {

void track_pattern_clear(TrackPattern& tp) {
    std::memset(&tp, 0, sizeof tp);
    tp.length = 16;
}

// --- the step pool (SQ3) --------------------------------------------------------------------------

namespace {
bool page_empty(const StepPage& pg) {
    for (const Step& s : pg.steps)
        if (!s.empty()) return false;
    return true;
}
bool steps_empty(const Step* s, int n) {
    for (int i = 0; i < n; i++)
        if (!s[i].empty()) return false;
    return true;
}
void page_free(StepPool& pool, uint16_t& ref) {
    if (ref == 0) return;
    const int i = ref - 1;
    if ((pool.map[i >> 6] >> (i & 63)) & 1u) {
        pool.map[i >> 6] &= ~(1ull << (i & 63));
        pool.used--;
    }
    ref = 0;
}
// A free page, zeroed and marked; -1 when none.
int page_take(StepPool& pool) {
    for (int w = 0; w < kStepPages / 64; w++) {
        if (pool.map[w] == ~0ull) continue;
        int b = 0;
        while ((pool.map[w] >> b) & 1u) b++;
        const int i = w * 64 + b;
        pool.map[w] |= 1ull << b;
        pool.used++;
        std::memset(&pool.page[i], 0, sizeof pool.page[i]);
        return i;
    }
    return -1;
}
int page_take_collect(Project& p) {
    int i = page_take(p.pool);
    if (i < 0 && pool_collect(p) > 0) i = page_take(p.pool);
    return i;
}
const Step kNoStep{};
}  // namespace

const Step& step_get(const Project& p, int pattern, int t, int s) {
    const uint16_t ref = p.patterns[pattern].tracks[t].page[s / kPageSteps];
    return ref ? p.pool.page[ref - 1].steps[s % kPageSteps] : kNoStep;
}

Step& step_at(Project& p, int pattern, int t, int s) {
    uint16_t& ref = p.patterns[pattern].tracks[t].page[s / kPageSteps];
    if (ref == 0) {
        const int i = page_take_collect(p);
        if (i < 0) {
            p.pool.fails++;
            p.pool.sink = Step{};
            return p.pool.sink;
        }
        p.patterns[pattern].tracks[t].page[s / kPageSteps] = uint16_t(i + 1);   // `ref` survives: collect frees only empty pages, never moves a slot
    }
    p.pool.touch(ref - 1);
    return p.pool.page[ref - 1].steps[s % kPageSteps];
}

void track_get(const Project& p, int pattern, int t, TrackPattern& out) {
    const TrackSlot& ts = p.patterns[pattern].tracks[t];
    out.length = ts.length;
    out.speed = ts.speed;
    out.mode = ts.mode;
    out.pad_ = 0;
    for (int k = 0; k < kTrackPages; k++) {
        Step* dst = out.steps + k * kPageSteps;
        if (ts.page[k]) std::memcpy(dst, p.pool.page[ts.page[k] - 1].steps, sizeof(StepPage));
        else std::memset(dst, 0, sizeof(StepPage));
    }
}

bool track_put(Project& p, int pattern, int t, const TrackPattern& tp) {
    TrackSlot& ts = p.patterns[pattern].tracks[t];
    ts.length = tp.length;
    ts.speed = tp.speed;
    ts.mode = tp.mode;
    bool ok = true;
    // Empty runs first: what they free is there for the rest.
    for (int k = 0; k < kTrackPages; k++)
        if (steps_empty(tp.steps + k * kPageSteps, kPageSteps)) page_free(p.pool, ts.page[k]);
    for (int k = 0; k < kTrackPages; k++) {
        const Step* src = tp.steps + k * kPageSteps;
        if (steps_empty(src, kPageSteps)) continue;
        if (ts.page[k] == 0) {
            const int i = page_take_collect(p);
            if (i < 0) {
                p.pool.fails++;
                ok = false;
                continue;
            }
            ts.page[k] = uint16_t(i + 1);
        }
        p.pool.touch(ts.page[k] - 1);
        std::memcpy(p.pool.page[ts.page[k] - 1].steps, src, sizeof(StepPage));
    }
    return ok;
}

bool track_empty(const Project& p, int pattern, int t) {
    const TrackSlot& ts = p.patterns[pattern].tracks[t];
    for (int k = 0; k < kTrackPages; k++)
        if (ts.page[k] && !page_empty(p.pool.page[ts.page[k] - 1])) return false;
    return true;
}

void track_slot_clear(Project& p, int pattern, int t) {
    TrackSlot& ts = p.patterns[pattern].tracks[t];
    for (uint16_t& ref : ts.page) page_free(p.pool, ref);
    ts = TrackSlot{};
    ts.length = 16;
}

int pool_collect(Project& p) {
    int freed = 0;
    for (Pattern& pat : p.patterns)
        for (TrackSlot& ts : pat.tracks)
            for (uint16_t& ref : ts.page)
                if (ref && page_empty(p.pool.page[ref - 1])) {
                    page_free(p.pool, ref);
                    freed++;
                }
    return freed;
}

int pool_free_pages(const Project& p) { return kStepPages - int(p.pool.used); }

bool pool_valid(const Project& p) {
    static uint8_t seen[kStepPages];
    std::memset(seen, 0, sizeof seen);
    uint32_t refs = 0;
    for (const Pattern& pat : p.patterns)
        for (const TrackSlot& ts : pat.tracks)
            for (uint16_t ref : ts.page) {
                if (ref == 0) continue;
                const int i = ref - 1;
                if (i >= kStepPages || seen[i] || !((p.pool.map[i >> 6] >> (i & 63)) & 1u)) return false;
                seen[i] = 1;
                refs++;
            }
    uint32_t bits = 0;
    for (uint64_t w : p.pool.map) bits += uint32_t(__builtin_popcountll(w));
    return refs == p.pool.used && bits == p.pool.used;
}

// --- SQ4: where a track is ----------------------------------------------------------------------

namespace {
uint64_t mix64(uint64_t x) {   // splitmix64's finaliser
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}
uint64_t ping_period(int len) { return len > 1 ? uint64_t(2 * len - 2) : 1u; }
}  // namespace

int track_play_step(int len, int mode, uint64_t g, int t) {
    if (len < 1) len = 1;
    switch (mode) {
        case kPlayRev: return len - 1 - int(g % uint64_t(len));
        case kPlayPing: {
            const int i = int(g % ping_period(len));
            return i < len ? i : 2 * len - 2 - i;
        }
        case kPlayRnd: return int(mix64(g * 64u + uint64_t(t & 63)) % uint64_t(len));
        default: return int(g % uint64_t(len));
    }
}

int track_play_step_rnd(int len, uint64_t g, int t, uint32_t seed) {
    if (len < 1) len = 1;
    return int(mix64(g * 64u + uint64_t(t & 63) + (uint64_t(seed) << 32)) % uint64_t(len));
}

uint32_t track_play_loop(int len, int mode, uint64_t g, uint64_t g0) {
    const uint64_t per = mode == kPlayPing ? ping_period(len) : uint64_t(len < 1 ? 1 : len);
    return uint32_t(g / per - g0 / per);
}

void track_set_machine(Track& t, MachineId m) {
    t.machine = uint8_t(m);
    t.nvoice = 0;
    std::memset(t.voice, 0, sizeof t.voice);
    std::memset(t.preset, 0, sizeof t.preset);
    for (int i = 0; i < kTrackParams; i++) {
        if (i < kBankFx * 8 || i == kPVolume) t.params[i] = param_def(m, i).def;
    }
}

void track_init(Track& t, MachineId m, int index) {
    std::memset(&t, 0, sizeof t);
    t.machine = uint8_t(m);
    t.colour = uint8_t((index * 5) % int(kTrackColours));   // ipc/palette.hpp default_colour: neighbours far apart
    (void)index;   // the name stays "": the track shows "T<n>" (track_shown_name)
    for (int i = 0; i < kTrackParams; i++) t.params[i] = param_def(m, i).def;
    arp_defaults(t);
    t.swing = 100;   // SQ11: the pattern's whole swing
}

void track_shown_name(const Track& t, int index, char (&out)[kNameLen]) {
    const char* src = t.name[0] ? t.name : t.preset;
    const int cap = src == t.name ? kNameLen : kPresetNameLen;
    int n = 0;
    for (; n < kNameLen - 1 && n < cap && src[n]; n++) out[n] = src[n];
    while (n > 0 && out[n - 1] == ' ') n--;   // a preset name cut after a word
    if (n == 0) {                             // neither: "T" and the number
        const int num = (index < 0 ? 0 : index) + 1;
        out[n++] = 'T';
        if (num >= 10) out[n++] = char('0' + (num / 10) % 10);
        out[n++] = char('0' + num % 10);
    }
    for (; n < kNameLen; n++) out[n] = 0;
}

void track_set_name(Track& t, const char* name) {
    char out[kNameLen] = {};
    int n = 0;
    for (const char* c = name; c && *c && n < kNameLen - 1; c++) {
        char ch = *c;
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
        if (ch < 0x20 || ch > 0x7E) continue;   // printable ASCII: the OLED and screen fonts have it
        if (ch == ' ' && n == 0) continue;      // no leading space
        out[n++] = ch;
    }
    while (n > 0 && out[n - 1] == ' ') out[--n] = 0;
    std::memcpy(t.name, out, kNameLen);
}

bool track_name_was_default(const char* name, int index) {
    char d[kNameLen + 8];
    for (int m = 0; m < kMachineCount; m++) {
        std::snprintf(d, sizeof d, "%.7s %d", machine_name(MachineId(m)), (index + 1) % 100);
        if (std::strncmp(d, name, kNameLen) == 0) return true;
    }
    return false;
}

void pattern_swing_from_master(Project& p) {
    for (Pattern& pt : p.patterns) {
        pt.swing = p.master[kMSwing];
        pt.swing_grid = kSwingGrid16;
    }
}

void project_init(Project& p) {
    std::memset(&p, 0, sizeof p);
    p.bpm = 124.0f;
    for (int i = 0; i < kMasterParams; i++) p.master[i] = master_def(i).def;
    p.track_count = kBankTracks;
    for (Group& g : p.group) g.level = kGroupUnity;   // FX11: the memset's 0 would be silence
    static constexpr MachineId kDefault[kBankTracks] = {
        MachineId::Kick, MachineId::Snare, MachineId::Hat, MachineId::Hat,
        MachineId::Va, MachineId::VaPoly, MachineId::Va, MachineId::Perc,
    };
    for (int t = 0; t < kMaxTracks; t++) track_init(p.tracks[t], kDefault[t % kBankTracks], t);
    for (int pat = 0; pat < kPatternSlots; pat++)
        for (int t = 0; t < kMaxTracks; t++) p.patterns[pat].tracks[t].length = 16;   // the memset left the pool empty
    for (int pat = 0; pat < kPatternSlots; pat++) pattern_identity_default(p, pat);
    p.click_level = 0.7071f;
    p.click_sound = 0;
    p.launch_quantize = kLaunchQuantizeDefault;   // 1 bar
    p.rec_quantize = 1;   // 1/16, as recording always was before the setting existed
    p.rec_length = 0;     // off: a pass runs until REC or STOP
    for (int i = 0; i < kMaster2Params; i++) p.master2[i] = master2_def(i).def;
    p.scene_ab[0] = 0;
    p.scene_ab[1] = 1;
    pattern_swing_from_master(p);
    chain_sections_clear(p);   // SQ7: every slot plays once and sets nothing
    kits_init(p);              // SQ10: every bank plays kit 1
    p.key_root = 0;            // WM1: C MAJOR, TRANSPOSE IN KEY (a new project takes the last key: storage.cpp)
    p.key_scale = 0;
    p.key_follow = 1;
    p.meter_num = kMeterNumDefault;   // SQ13: 4/4
    p.meter_den = kMeterDenDefault;
    std::memcpy(p.mastering, kMasteringDefault, sizeof p.mastering);   // SN10 / SN11: what the engine always did
    std::memcpy(p.sidechain, kSidechainDefault, sizeof p.sidechain);
}

void pattern_identity_default(Project& p, int pattern) {
    std::memset(p.pattern_name[pattern], 0, kPatternNameLen);
    default_pattern_name(pattern, p.pattern_name[pattern]);
    p.pattern_colour[pattern] = uint8_t((pattern * 5) % int(kTrackColours));
}

bool pattern_name_is_default(const Project& p, int pattern) {
    char d[kPatternNameLen] = {};
    default_pattern_name(pattern, d);
    return std::strncmp(d, p.pattern_name[pattern], kPatternNameLen) == 0;
}

void pattern_set_name(Project& p, int pattern, const char* name) {
    char* out = p.pattern_name[pattern];
    std::memset(out, 0, kPatternNameLen);
    int n = 0;
    for (const char* c = name; *c && n < kPatternNameLen - 1; c++) {
        char ch = *c;
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
        if (ch < 0x20 || ch > 0x7E) continue;   // printable ASCII: the OLED and screen fonts have it
        out[n++] = ch;
    }
    while (n > 0 && out[n - 1] == ' ') out[--n] = 0;
    if (n == 0) default_pattern_name(pattern, out);
}

void name_factory_patterns(Project& p) {
    // Track colours: factory.cpp gives 0..7, picked against the screen's former table; these are
    // the same hues in the shared pad/screen palette (ipc/palette.hpp), so the pads match the screen.
    // Applied only while the tracks still carry 0..7 in order (proposed for factory.cpp's name()
    // calls; once it has them, this does nothing).
    static constexpr uint8_t kHue[8] = {0, 6, 2, 10, 4, 13, 8, 3};
    bool plain = true;
    for (int t = 0; t < 8; t++) plain = plain && p.tracks[t].colour == t;
    for (int t = 0; plain && t < 8; t++) p.tracks[t].colour = kHue[t];
    static constexpr const char* kNames[4] = {"GROOVE", "BREAK", "BUILD", "DROP"};
    static constexpr uint8_t kColours[4] = {6, 10, 1, 12};   // cyan, violet, amber, magenta
    for (int i = 0; i < 4; i++) {
        pattern_set_name(p, i, kNames[i]);
        p.pattern_colour[i] = kColours[i];
    }
}

bool pattern_used(const Project& p, int pattern) {
    for (int t = 0; t < p.track_count; t++)
        if (!track_empty(p, pattern, t)) return true;
    return motion_lanes(p, pattern) != 0;   // recorded macro / MASTER moves (LV34)
}

int pattern_master_length(const Project& p, int pattern) {
    int len = 1;
    for (int t = 0; t < p.track_count; t++) {
        const int l = track_time16(p.patterns[pattern].tracks[t]);
        if (l > len) len = l;
    }
    return len > kMaxCycle16 ? kMaxCycle16 : len;
}

void step_make_trig(const Project& p, int t, Step& s) {
    const MachineId m = track_machine(p, t);
    const float* v = p.tracks[t].params;
    s.flags = kStepTrig;
    s.note = uint8_t(param_index(param_def(m, kPNote), v[kPNote]));
    s.velocity = uint8_t(param_index(param_def(m, kPVelocity), v[kPVelocity]) + 1);
    s.length = uint8_t(param_index(param_def(m, kPLength), v[kPLength]));
    s.prob = uint8_t(param_index(param_def(m, kPProb), v[kPProb]));
    if (param_index(param_def(m, kPSlide), v[kPSlide])) s.flags |= kStepSlide;
    if (param_index(param_def(m, kPAccent), v[kPAccent])) s.flags |= kStepAccent;
}

bool step_set_lock(Step& s, int param, float value) {
    if (param < 0 || param >= kAddrs) return false;
    const int i = s.find_lock(param);
    if (i >= 0) {
        s.locks[i].value = lock_byte(value);
        return true;
    }
    if (s.nlocks >= kMaxLocks) return false;
    s.locks[s.nlocks].param = uint8_t(param);
    s.locks[s.nlocks].value = lock_byte(value);
    s.nlocks++;
    return true;
}

void step_clear_lock(Step& s, int param) {
    const int i = s.find_lock(param);
    if (i < 0) return;
    for (int k = i; k + 1 < s.nlocks; k++) s.locks[k] = s.locks[k + 1];
    s.nlocks--;
    s.locks[s.nlocks] = Lock{0, 0};
}

bool step_field_param(int param) { return param >= kPNote && param <= kPAccent; }

float step_field_get(const Step& s, int param) {
    const ParamDef& d = param_def(MachineId::Kick, param);   // the TRIG bank is the same on every machine
    switch (param) {
        case kPNote: return param_value_of_index(d, s.note);
        case kPVelocity: return param_value_of_index(d, s.velocity - 1);
        case kPLength: return param_value_of_index(d, s.length);
        case kPProb: return param_value_of_index(d, s.prob);
        case kPSlide: return param_value_of_index(d, (s.flags & kStepSlide) ? 1 : 0);
        case kPAccent: return param_value_of_index(d, (s.flags & kStepAccent) ? 1 : 0);
        default: return 0.0f;
    }
}

void step_field_set(Step& s, int param, float v) {
    const ParamDef& d = param_def(MachineId::Kick, param);
    const int i = param_index(d, v);
    switch (param) {
        case kPNote: s.note = uint8_t(i); break;
        case kPVelocity: s.velocity = uint8_t(i + 1); break;
        case kPLength: s.length = uint8_t(i); break;
        case kPProb: s.prob = uint8_t(i); break;
        case kPSlide: s.flags = uint8_t(i ? (s.flags | kStepSlide) : (s.flags & ~kStepSlide)); break;
        case kPAccent: s.flags = uint8_t(i ? (s.flags | kStepAccent) : (s.flags & ~kStepAccent)); break;
        default: break;
    }
}

bool param_sceneable(int param) {
    return (param >= 0 && param < kTrackParams && param != kPSteps && !step_field_param(param)) || addr_is_fx(param);
}

MachineId scene_machine(const Project& p, int sc, int t) {
    const int m = int(p.scenes[sc].machine[t]) - 1;
    return m >= 0 && m < kMachineCount ? MachineId(m) : track_machine(p, t);
}

MachineId morph_machine(const Project& p, int t, float xf) { return scene_machine(p, scene_slot(p, xf < 0.5f ? 0 : 1), t); }

float track_value(const Project& p, int t, int param) {
    if (param < kFxAddrBase) return p.tracks[t].params[param];
    if (!addr_is_fx(param)) return 0.0f;
    return fx_byte_value(fx_field_byte(p.tracks[t].fx[fx_addr_slot(param)], fx_addr_field(param)));
}

float scene_morph(const Project& p, int t, int param, float xf) {
    const int sa = scene_slot(p, 0), sb = scene_slot(p, 1);
    const bool ha = scene_has(p, sa, t, param), hb = scene_has(p, sb, t, param);
    const float base = track_value(p, t, param);
    if (!ha && !hb) return base;   // the common case: no scene touches it
    const float a = ha ? scene_value(p, sa, t, param) : base;
    const float b = hb ? scene_value(p, sb, t, param) : base;
    if (param >= kFxAddrBase) {   // an insert's parameter: a choice (division, switch, mode) switches at the centre
        if (fx_addr_stepped(p.tracks[t].fx[fx_addr_slot(param)], fx_addr_field(param))) return xf < 0.5f ? a : b;
        return a + (b - a) * xf;
    }
    const MachineId ma = scene_machine(p, sa, t), mb = scene_machine(p, sb, t);
    if (ma != mb || param_def(ma, param).steps != 0) return xf < 0.5f ? a : b;
    return a + (b - a) * xf;
}

bool scene_used(const Project& p, int sc) {
    for (int t = 0; t < p.track_count; t++)
        if (p.scenes[sc].mask[t] != 0 || p.scenes[sc].machine[t] != 0 || p.scenes[sc].fx_mask[t] != 0) return true;
    return false;
}

bool param_capturable(int param) { return param_sceneable(param) && param != kPVolume && param != kPPan; }

int edit_scene(const Project& p, int t, int param, float xf) {
    const int near = scene_slot(p, xf < 0.5f ? 0 : 1);
    return scene_has(p, near, t, param) ? near : -1;
}

bool xf_any(const Project& p) {
    for (int t = 0; t < p.track_count && t < kMaxTracks; t++)
        if (p.xf_side[t] == 1 || p.xf_side[t] == 2) return true;
    return false;
}

}  // namespace kern
