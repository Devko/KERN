#include "projfile.hpp"
#include "scales.hpp"

#include "machines.hpp"
#include "project_samples.hpp"
#include "energy.hpp"
#include "song.hpp"
#include "follow.hpp"
#include "xy_layout.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace kern {

namespace {

struct Writer {
    uint8_t* buf;
    size_t cap, n = 0;
    bool ok = true;
    void u8(uint8_t v) {
        if (n + 1 > cap) { ok = false; return; }
        buf[n++] = v;
    }
    void u16(uint16_t v) { u8(uint8_t(v)); u8(uint8_t(v >> 8)); }
    void u32(uint32_t v) { u16(uint16_t(v)); u16(uint16_t(v >> 16)); }
    void f32(float f) { uint32_t v; std::memcpy(&v, &f, 4); u32(v); }
    void bytes(const void* p, size_t k) { for (size_t i = 0; i < k; i++) u8(static_cast<const uint8_t*>(p)[i]); }
    size_t begin(const char* tag) { bytes(tag, 4); const size_t at = n; u32(0); return at; }
    void end(size_t at) {
        if (!ok) return;
        const uint32_t len = uint32_t(n - at - 4);
        for (int i = 0; i < 4; i++) buf[at + size_t(i)] = uint8_t(len >> (8 * i));
    }
};

struct Reader {
    const uint8_t* buf;
    size_t n, at = 0;
    bool ok = true;
    uint8_t u8() {
        if (at + 1 > n) { ok = false; return 0; }
        return buf[at++];
    }
    uint16_t u16() { const uint16_t lo = u8(); return uint16_t(lo | uint16_t(u8()) << 8); }
    uint32_t u32() { const uint32_t lo = u16(); return lo | uint32_t(u16()) << 16; }
    float f32() { const uint32_t v = u32(); float f; std::memcpy(&f, &v, 4); return f; }
};

float sane(float v, float lo, float hi, float def) {
    if (!(v >= lo && v <= hi)) return def;   // also catches NaN
    return v;
}

void write_xy_layouts(Writer& w, const Project& p) {
    bool used = p.xy_layout_slot > 0 && p.xy_layout_slot < kXyLayouts;
    for (const XyLayout& layout : p.xy_layouts) {
        used |= layout.name[0] != 0 || layout.release == kXyStay;
        for (const auto& axis : layout.axes)
            for (const XyTarget& target : axis) used |= xy_target_valid(target, kMaxTracks);
    }
    if (!used) return;
    const size_t chunk = w.begin("XYLY");
    w.u8(p.xy_layout_slot < kXyLayouts ? p.xy_layout_slot : 0);
    for (const XyLayout& layout : p.xy_layouts) {
        const size_t len = strnlen(layout.name, kXyNameLen - 1);
        w.u8(uint8_t(len));
        w.bytes(layout.name, len);
        w.u8(layout.release == kXyStay ? kXyStay : kXyBack);
        for (const auto& axis : layout.axes) {
            for (const XyTarget& target : axis) {
                const bool valid = xy_target_valid(target, kMaxTracks);
                w.u8(valid ? 1 : 0);
                if (!valid) continue;
                w.u8(target.address.track);
                w.u8(target.address.param);
                w.u8(target.mode);
                w.u8(target.curve);
                w.f32(target.address.high);
            }
        }
    }
    w.end(chunk);
}

void read_xy_layouts(Reader& c, Project& p) {
    const int selected = c.u8();
    XyLayout layouts[kXyLayouts - 1] = {};
    for (XyLayout& layout : layouts) {
        const int len = c.u8();
        for (int i = 0; i < len && c.ok; ++i) {
            const uint8_t ch = c.u8();
            if (i < kXyNameLen - 1) layout.name[i] = ch >= 32 && ch <= 126 ? char(ch) : ' ';
        }
        layout.release = c.u8() == kXyStay ? kXyStay : kXyBack;
        for (auto& axis : layout.axes) {
            for (XyTarget& target : axis) {
                if (c.u8() == 0) continue;
                XyTarget read{};
                read.address.on = 1;
                read.address.track = c.u8();
                read.address.param = c.u8();
                read.mode = c.u8();
                read.curve = c.u8();
                read.address.high = c.f32();
                if (c.ok && xy_target_valid(read, kMaxTracks)) target = read;
            }
        }
    }
    if (!c.ok) return;
    p.xy_layout_slot = selected < kXyLayouts ? uint8_t(selected) : 0;
    std::memcpy(p.xy_layouts, layouts, sizeof p.xy_layouts);
}

// A track's sample zones (SMAP, KTRK): nz x (u8 root, key_lo, key_hi, vel_lo, vel_hi, u8 len, path).
void read_zones(Reader& c, Project& p, int nz, SampleMap& m) {
    for (int z = 0; c.ok && z < nz; z++) {
        SampleZone zone = kZoneDefault;
        zone.root = c.u8();
        zone.key_lo = c.u8();
        zone.key_hi = c.u8();
        zone.vel_lo = c.u8();
        zone.vel_hi = c.u8();
        const int len = c.u8();
        char path[kSamplePathLen] = {};
        for (int i = 0; i < len; i++) {
            const char ch = char(c.u8());
            if (i < kSamplePathLen - 1) path[i] = ch;
        }
        if (!c.ok || z >= kSampleZones) continue;
        if (zone.root > 127 && zone.root != kZoneFileRoot) zone.root = 60;
        if (zone.key_hi > 127) zone.key_hi = 127;
        if (zone.vel_lo < 1) zone.vel_lo = 1;
        if (zone.vel_hi > 127) zone.vel_hi = 127;
        const int i = project_sample_add(p, path);
        zone.slot = i < 0 ? kNoSample : uint8_t(i);
        m.zones[m.nzones++] = zone;
    }
}

// The rack's pad fields (55): after a track's zones, only when a zone has a non-default pad, so a file with
// no rack is byte for byte what it was and an older reader, which stops at the zones, skips them with the
// chunk's rest: u8 n, then n x (u8 zone, i8 tune, i8 fine, i8 level, i8 pan, u8 decay, u8 flags, u8 start).
void write_pads(Writer& w, const SampleMap& m) {
    const int nz = m.nzones < kSampleZones ? m.nzones : kSampleZones;
    int n = 0;
    for (int z = 0; z < nz; z++) n += pad_is_default(m.zones[z]) ? 0 : 1;
    if (n == 0) return;
    w.u8(uint8_t(n));
    for (int z = 0; z < nz; z++) {
        const PadVoice& v = m.zones[z].pad;
        if (pad_is_default(m.zones[z])) continue;
        w.u8(uint8_t(z));
        w.u8(uint8_t(v.tune));
        w.u8(uint8_t(v.fine));
        w.u8(uint8_t(v.level));
        w.u8(uint8_t(v.pan));
        w.u8(v.decay);
        w.u8(v.flags);
        w.u8(v.start);
    }
}

void read_pads(Reader& c, SampleMap& m) {
    if (!c.ok || c.at >= c.n) return;
    const int n = c.u8();
    for (int i = 0; i < n && c.ok; i++) {
        const int z = c.u8();
        PadVoice v{};
        v.tune = int8_t(c.u8());
        v.fine = int8_t(c.u8());
        v.level = int8_t(c.u8());
        v.pan = int8_t(c.u8());
        v.decay = c.u8();
        v.flags = c.u8();
        v.start = c.u8();
        if (!c.ok || z >= m.nzones || z >= kSampleZones) continue;
        SampleZone& zone = m.zones[z];
        zone.pad = v;
        pad_field_set(zone, kPadFTune, v.tune);   // the ranges, as a command would leave them
        pad_field_set(zone, kPadFFine, v.fine);
        pad_field_set(zone, kPadFLevel, v.level);
        pad_field_set(zone, kPadFPan, v.pan);
        pad_field_set(zone, kPadFDecay, v.decay);
        pad_field_set(zone, kPadFStart, v.start);
        zone.pad.flags = uint8_t(v.flags & (kPadChokeMask | kPadGate | kPadReverse));
        if ((zone.pad.flags & kPadChokeMask) > kPadChokeGroups) zone.pad.flags &= uint8_t(~kPadChokeMask);
    }
}

// File version 4 (KERN sound pass, 2026-12-12; files below 4 migrate): KICK's LEVEL moved from param 7 (bank 0 knob 8,
// now PUNCH) to param 14 (bank 1 knob 7, which a drum left empty). An older file's kick keeps its
// level, its LEVEL locks and scene values, and an LFO aimed at it; PUNCH starts at its default.
void migrate_kick_level(Project& p) {
    constexpr int kOld = 7, kNew = 14;
    for (int t = 0; t < kMaxTracks; t++) {
        Track& tr = p.tracks[t];
        if (MachineId(tr.machine) == MachineId::Kick) {
            tr.params[kNew] = tr.params[kOld];
            tr.params[kOld] = param_def(MachineId::Kick, kOld).def;
            const ParamDef& dest = param_def(MachineId::Kick, kPLfoDest);
            if (param_index(dest, tr.params[kPLfoDest]) == kOld + 1)
                tr.params[kPLfoDest] = param_value_of_index(dest, kNew + 1);
            for (int pat = 0; pat < kPatternSlots; pat++)
                for (uint16_t ref : p.patterns[pat].tracks[t].page) {
                    if (ref == 0) continue;
                    for (Step& st : p.pool.page[ref - 1].steps)
                        for (int i = 0; i < st.nlocks; i++)
                            if (st.locks[i].param == kOld && st.find_lock(kNew) < 0) st.locks[i].param = kNew;
                }
        }
        for (int sc = 0; sc < kSceneSlots; sc++) {
            Scene& scn = p.scenes[sc];
            if (scene_machine(p, sc, t) != MachineId::Kick || !((scn.mask[t] >> kOld) & 1u)) continue;
            scn.mask[t] = (scn.mask[t] & ~(1u << kOld)) | (1u << kNew);
            scn.value[t][kNew] = scn.value[t][kOld];
        }
    }
}

// PATT and PATX share the step encoding.
void write_steps(Writer& w, const TrackPattern& tp, int count) {
    w.u8(uint8_t(count));
    for (int s = 0; s < kTrackSteps; s++) {
        const Step& st = tp.steps[s];
        if (st.empty()) continue;
        w.u8(uint8_t(s));
        w.u8(st.flags);
        w.u8(st.note);
        w.u8(st.velocity);
        w.u8(st.length);
        w.u8(st.prob);
        w.u8(st.nlocks);
        for (int k = 0; k < st.nlocks; k++) {
            w.u8(st.locks[k].param);
            w.u8(st.locks[k].value);
        }
    }
}

void read_steps(Reader& c, TrackPattern& tp) {
    const int count = c.u8();
    for (int k = 0; k < count && c.ok; k++) {
        const int s = c.u8();
        Step st{};
        st.flags = c.u8();
        st.note = uint8_t(c.u8() & 127);
        st.velocity = c.u8();
        if (st.velocity < 1 || st.velocity > 127) st.velocity = 100;
        st.length = uint8_t(c.u8() % kLengths);
        st.prob = c.u8();
        if (st.prob > 100) st.prob = 100;
        const int nl = c.u8();
        for (int l = 0; l < nl; l++) {
            const uint8_t param = c.u8(), value = c.u8();
            if (st.nlocks < kMaxLocks && param < kAddrs) st.locks[st.nlocks++] = Lock{param, value};
        }
        if (s < kTrackSteps && c.ok) tp.steps[s] = st;
    }
}

// What a build before SQ3 reads right: patterns A1-B8, up to 32 steps, 1X FWD. Anything else goes
// in a PATX chunk, which such a build skips (it would cut the track to 32 steps, or 16).
bool fits_patt(int pat, const TrackPattern& tp) {
    if (pat >= kPatterns || tp.length > kMaxSteps || tp.speed != kSpeedX1 || tp.mode != kPlayFwd) return false;
    for (int s = kMaxSteps; s < kTrackSteps; s++)
        if (!tp.steps[s].empty()) return false;
    return true;
}


// The effect slots (25-effects.md FX1, FX2): u8 key length, the key, u8 bypass, u8 mix, u8 feed,
// u8 n, n bytes. OFF (STOCK on RETURN A-C) is a key of length 0; its bypass and feed still count.
void write_fx_slot(Writer& w, const mach::FxSlot& s) {
    const bool on = s.type != 0 && s.type < mach::kFxTypes;
    const char* key = on ? mach::fx_desc(s.type).key : "";
    const size_t len = std::strlen(key);
    w.u8(uint8_t(len));
    w.bytes(key, len);
    w.u8(s.bypass ? 1 : 0);
    w.u8(on ? s.mix : 0);
    w.u8(s.feed);
    w.u8(uint8_t(mach::kFxParams));
    for (int i = 0; i < mach::kFxParams; i++) w.u8(on ? s.p[i] : 0);
}

mach::FxSlot read_fx_slot(Reader& c, ProjectReadNotes* notes) {
    char key[32] = {};
    const int len = c.u8();
    for (int i = 0; i < len; i++) {
        const char ch = char(c.u8());
        if (i < int(sizeof key) - 1) key[i] = ch;
    }
    mach::FxSlot s{};
    const uint8_t bypass = c.u8(), mix = c.u8(), feed = c.u8();
    const int n = c.u8();
    uint8_t bytes[mach::kFxParams] = {};
    for (int i = 0; i < n; i++) {
        const uint8_t b = c.u8();
        if (i < mach::kFxParams) bytes[i] = b > 127 ? 127 : b;
    }
    if (!c.ok) return s;
    s.feed = feed > 127 ? 127 : feed;
    if (len == 0) {
        s.bypass = bypass ? 1 : 0;   // a STOCK return switched off
        return s;
    }
    const mach::FxType t = mach::fx_type_from_key(key, size_t(len < 31 ? len : 31));
    if (t == mach::FxType::count) {   // a type this build lacks: OFF, and said
        if (notes && notes->fx_missing < 255) notes->fx_missing++;
        return s;
    }
    s.type = uint8_t(t);
    s.bypass = bypass ? 1 : 0;
    s.mix = mix > 127 ? 127 : mix;
    for (int i = 0; i < mach::kFxParams; i++) s.p[i] = bytes[i];
    return s;
}

bool track_fx_default(const Track& t) {
    return t.send_d == 0 && t.fx[0].type == 0 && t.fx[1].type == 0;
}

void write_track_fx(Writer& w, const Track& t) {
    w.u8(t.send_d);
    w.u8(uint8_t(kTrackInserts));
    for (int k = 0; k < kTrackInserts; k++) write_fx_slot(w, t.fx[k]);
}

// SQ6: the MOD slots, five bytes a slot (shape, mode, rate, depth, dest). Chunks MODT (the live
// track) and MODK (a stored kit's track); older readers skip them and play the plain LFO.
void write_mods(Writer& w, const Track& t) {
    w.u8(uint8_t(kModSlots));
    for (int k = 0; k < kModSlots; k++) {
        w.u8(t.mod[k].shape);
        w.u8(t.mod[k].mode);
        w.u8(t.mod[k].rate);
        w.u8(uint8_t(t.mod[k].depth));
        w.u8(t.mod[k].dest);
    }
}

void read_mods(Reader& c, Track& t) {
    const int n = c.u8();
    Mod m[kModSlots] = {};
    for (int k = 0; k < n && c.ok; k++) {
        Mod x{};
        x.shape = c.u8();
        x.mode = uint8_t(c.u8() & (kModFree | kModRetrig));
        x.rate = c.u8() & 127;
        x.depth = int8_t(c.u8());
        x.dest = c.u8();
        if (x.shape >= kModShapes) x.shape = kModTri;
        if (x.depth < -64) x.depth = -64;
        if (x.depth > 63) x.depth = 63;
        if (x.dest > 16) x.dest = 0;
        if (k < kModSlots) m[k] = x;
    }
    if (!c.ok) return;
    for (int k = 0; k < kModSlots; k++) t.mod[k] = m[k];
}

bool track_mod_default(const Track& t) { return mod_default(t.mod[0]) && mod_default(t.mod[1]); }

void read_track_fx(Reader& c, Track& t, ProjectReadNotes* notes) {
    const uint8_t send_d = c.u8();
    const int n = c.u8();
    mach::FxSlot slots[kTrackInserts] = {};
    for (int k = 0; k < n && c.ok; k++) {
        const mach::FxSlot s = read_fx_slot(c, notes);
        if (k < kTrackInserts) slots[k] = s;
    }
    if (!c.ok) return;
    t.send_d = send_d > 127 ? 127 : send_d;
    for (int k = 0; k < kTrackInserts; k++) t.fx[k] = slots[k];
}

}  // namespace

size_t project_write(const Project& p, uint8_t* buf, size_t cap) {
    Writer w{buf, cap};
    w.bytes("KERNPROJ", 8);
    w.u16(kProjectFileVersion);
    w.u16(0);

    size_t c = w.begin("HEAD");
    w.f32(p.bpm);
    w.u8(p.track_count);
    w.u8(p.pattern);
    w.u8(p.selected);
    w.u8(p.metronome);
    w.u8(kMasterParams);
    for (int i = 0; i < kMasterParams; i++) w.f32(p.master[i]);
    w.end(c);

    // The machines' keys (file version 6, 14 MR2): every machine an active track or a scene uses,
    // by its number in this file. Before TRCK: the reader needs it to place the machines.
    {
        bool used[kMachineCount] = {};
        const uint16_t kits = kits_used_mask(p);   // SQ10: the other kits' machines too
        for (int t = 0; t < p.track_count; t++) {
            for (int k = 0; k < kKits; k++)
                if (((kits >> k) & 1u) && kit_track(p, k, t).machine < kMachineCount) used[kit_track(p, k, t).machine] = true;
            if (p.tracks[t].machine < kMachineCount) used[p.tracks[t].machine] = true;
            for (int sc = 0; sc < kSceneSlots; sc++) {
                const int m = int(p.scenes[sc].machine[t]) - 1;
                if (m >= 0 && m < kMachineCount) used[m] = true;
            }
        }
        int nused = 0;
        for (bool u : used) nused += u ? 1 : 0;
        c = w.begin("MKEY");
        w.u8(uint8_t(nused));
        for (int m = 0; m < kMachineCount; m++) {
            if (!used[m]) continue;
            const char* key = machine_desc(MachineId(m)).key;
            const size_t len = std::strlen(key);
            w.u8(uint8_t(m));
            w.u8(uint8_t(len));
            w.bytes(key, len);
        }
        w.end(c);
    }

    // Performance settings (workflow pass). A chunk of its own: older readers skip it.
    c = w.begin("PERF");
    w.u8(launch_quantize_legacy(p.launch_quantize));   // old readers: mute quantize 0-2
    w.u8(p.count_in);
    w.f32(p.click_level);   // appended: older readers stop before it
    w.u8(p.click_sound);
    w.u8(p.launch_quantize);   // file version 2: appended, older readers stop before it
    w.end(c);

    // WM1 (file version 12): the project key and TRANSPOSE's mode. Older readers skip it. Written
    // only when it says something a file without it does not (C MAJOR, SEMI).
    if (p.key_root || p.key_scale || p.key_follow) {
        c = w.begin("KEY ");
        w.u8(p.key_root);
        w.u8(p.key_scale);
        w.u8(p.key_follow);
        w.end(c);
    }

    // SQ13 (file version 15): the time signature. Written only when it is not 4/4, so a 4/4 project
    // writes what version 14 wrote. Older readers skip it and play 4/4 bars.
    if (!meter_is_44(p.meter_num, p.meter_den)) {
        c = w.begin("METR");
        w.u8(p.meter_num);
        w.u8(p.meter_den);
        w.end(c);
    }

    // The master page's second bank (file version 3): a chunk of its own, older readers skip it.
    c = w.begin("MST2");
    w.u8(kMaster2Params);
    for (int i = 0; i < kMaster2Params; i++) w.f32(p.master2[i]);
    w.end(c);

    // The PERFORM bank and the scene picks (the STRATA port, 2026-12-12): a chunk of its own, older
    // readers skip it. Written only when it says something a new project does not.
    bool perf_default = p.scene_ab[0] == 0 && p.scene_ab[1] == 1;
    for (int m = 0; m < kMacros; m++) {
        perf_default = perf_default && p.macro_pos[m] == 0.0f;
        for (const MacroTarget& x : p.macros[m].targets) perf_default = perf_default && !x.on;
    }
    if (!perf_default) {
        c = w.begin("PRFM");
        w.u8(p.scene_ab[0]);
        w.u8(p.scene_ab[1]);
        w.u8(kMacros);
        w.u8(kMacroTargets);
        for (int m = 0; m < kMacros; m++) {
            w.f32(p.macro_pos[m]);
            for (const MacroTarget& x : p.macros[m].targets) {
                w.u8(x.on);
                w.u8(x.track);
                w.u8(x.param);
                w.f32(x.high);
            }
        }
        w.end(c);
    }

    // Pattern identity, only where it differs from the slot's default.
    for (int pat = 0; pat < kPatternSlots; pat++) {
        if (pattern_name_is_default(p, pat) && p.pattern_colour[pat] == uint8_t((pat * 5) % int(kTrackColours))) continue;
        c = w.begin("PNAM");
        w.u8(uint8_t(pat));
        w.u8(p.pattern_colour[pat]);
        w.bytes(p.pattern_name[pat], kPatternNameLen);
        w.end(c);
    }

    // LV37 (under file version 12): a pattern's clips' follow actions, only the patterns that have
    // one: u8 pattern, u8 n, then n x (u8 track, u8 follow byte). Older readers skip the chunk and
    // every clip plays on.
    for (int pat = 0; pat < kPatternSlots; pat++) {
        int n = 0;
        for (int t = 0; t < p.track_count; t++) n += p.patterns[pat].tracks[t].follow != 0;
        if (n == 0) continue;
        c = w.begin("FOLW");
        w.u8(uint8_t(pat));
        w.u8(uint8_t(n));
        for (int t = 0; t < p.track_count; t++)
            if (p.patterns[pat].tracks[t].follow != 0) {
                w.u8(uint8_t(t));
                w.u8(p.patterns[pat].tracks[t].follow);
            }
        w.end(c);
    }

    if (p.mute_state_set != 0) {   // SQ9
        c = w.begin("MUTS");
        int n = 0;
        for (int i = 0; i < kMuteStates; i++) n += (p.mute_state_set >> i) & 1;
        w.u8(uint8_t(n));
        for (int i = 0; i < kMuteStates; i++) {
            if (!((p.mute_state_set >> i) & 1u)) continue;
            w.u8(uint8_t(i));
            w.u32(uint32_t(p.mute_state[i][0])); w.u32(uint32_t(p.mute_state[i][0] >> 32));
            w.u32(uint32_t(p.mute_state[i][1])); w.u32(uint32_t(p.mute_state[i][1] >> 32));
        }
        w.end(c);
    }

    for (int t = 0; t < p.track_count; t++) {
        const Track& tr = p.tracks[t];
        c = w.begin("TRCK");
        w.u8(uint8_t(t));
        w.u8(tr.machine);
        w.u8(tr.colour);
        w.u8(tr.mute);
        w.u8(tr.solo);
        w.bytes(tr.name, kNameLen);
        w.u8(kTrackParams);
        for (int i = 0; i < kTrackParams; i++) w.f32(tr.params[i]);
        w.end(c);
        // The track's effect slots and SEND D (file version 11): only where set.
        if (!track_fx_default(tr)) {
            c = w.begin("FXTR");
            w.u8(uint8_t(t));
            write_track_fx(w, tr);
            w.end(c);
        }
        if (!track_mod_default(tr)) {   // SQ6
            c = w.begin("MODT");
            w.u8(uint8_t(t));
            write_mods(w, tr);
            w.end(c);
        }
        // The track's preset (file version 5): a chunk of its own, older readers skip it.
        if (tr.nvoice == 0 && tr.preset[0] == 0) continue;
        c = w.begin("VOIC");
        w.u8(uint8_t(t));
        w.u8(tr.nvoice);
        for (int k = 0; k < tr.nvoice && k < kVoiceBytes; k++) {
            w.u8(tr.voice[k].index);
            w.u8(tr.voice[k].value);
        }
        w.bytes(tr.preset, kPresetNameLen);
        w.end(c);
    }
    for (int sc = 0; sc < kSceneSlots; sc++) {   // slots 2-7: older readers skip them
        for (int t = 0; t < p.track_count; t++) {
            const uint32_t mask = p.scenes[sc].mask[t];
            const uint8_t machine = p.scenes[sc].machine[t];
            if (mask == 0 && machine == 0) continue;
            c = w.begin("SCNE");
            w.u8(uint8_t(sc));
            w.u8(uint8_t(t));
            w.u32(mask);
            for (int i = 0; i < kTrackParams; i++)
                if ((mask >> i) & 1u) w.f32(p.scenes[sc].value[t][i]);
            w.u8(machine);   // appended after the values: older readers stop before it
            w.end(c);
        }
    }
    for (int sc = 0; sc < kSceneSlots; sc++) {   // FX4b: a scene's insert parameters (core/fx_addr.hpp); older readers skip it
        for (int t = 0; t < p.track_count; t++) {
            const Scene& scn = p.scenes[sc];
            if (scn.fx_mask[t] == 0) continue;
            c = w.begin("SCFX");
            w.u8(uint8_t(sc));
            w.u8(uint8_t(t));
            w.u32(scn.fx_mask[t]);
            for (int k = 0; k < kTrackInserts; k++) {   // the type's KEY, not its number (this build's only)
                const char* key = scn.fx_type[t][k] != 0 ? mach::fx_desc(scn.fx_type[t][k]).key : "";
                const size_t len = std::strlen(key);
                w.u8(uint8_t(len));
                for (size_t i = 0; i < len; i++) w.u8(uint8_t(key[i]));
            }
            for (int i = 0; i < kFxAddrs; i++)
                if ((scn.fx_mask[t] >> i) & 1u) w.u8(scn.fx_val[t][i]);
            w.end(c);
        }
    }
    TrackPattern tp;   // 1.7 KB on the storage thread's stack
    for (int pat = 0; pat < kPatternSlots; pat++) {
        for (int t = 0; t < p.track_count; t++) {
            const TrackSlot& ts = p.patterns[pat].tracks[t];
            if (ts.length == 16 && ts.speed == kSpeedX1 && ts.mode == kPlayFwd && track_empty(p, pat, t)) continue;
            track_get(p, pat, t, tp);
            int count = 0;
            for (const Step& s : tp.steps) count += s.empty() ? 0 : 1;
            if (fits_patt(pat, tp)) {
                c = w.begin("PATT");
                w.u8(uint8_t(pat));
                w.u8(uint8_t(t));
                w.u8(tp.length);
            } else {
                c = w.begin("PATX");   // file version 7 (SQ3, SQ4)
                w.u8(uint8_t(pat));
                w.u8(uint8_t(t));
                w.u8(tp.length);
                w.u8(tp.speed);
                w.u8(tp.mode);
            }
            write_steps(w, tp, count);
            w.end(c);
        }
    }
    // Performance depth: step conditions / micro / retrigs (after their PATT, which clears the
    // track's steps on read), track ARP settings, the chain. Older readers skip all three.
    for (int pat = 0; pat < kPatternSlots; pat++) {
        for (int t = 0; t < p.track_count; t++) {
            if (track_empty(p, pat, t)) continue;
            track_get(p, pat, t, tp);
            int count = 0;
            for (const Step& s : tp.steps)
                count += (!s.empty() && (s.cond || s.micro || s.retrig || s.retrig_mode)) ? 1 : 0;
            if (count == 0) continue;
            c = w.begin("STPX");
            w.u8(uint8_t(pat));
            w.u8(uint8_t(t));
            w.u8(uint8_t(count));
            for (int s = 0; s < kTrackSteps; s++) {
                const Step& st = tp.steps[s];
                if (st.empty() || !(st.cond || st.micro || st.retrig || st.retrig_mode)) continue;
                w.u8(uint8_t(s));
                w.u8(st.cond);
                w.u8(uint8_t(st.micro));
                w.u8(st.retrig);
                w.u8(st.retrig_mode);
            }
            w.end(c);
        }
    }
    // SQ16 (file version 14): chords on steps, after PATT / PATX and STPX. Older readers skip it and play
    // each step's lowest note.
    for (int pat = 0; pat < kPatternSlots; pat++) {
        for (int t = 0; t < p.track_count; t++) {
            if (track_empty(p, pat, t)) continue;
            track_get(p, pat, t, tp);
            int count = 0;
            for (const Step& s : tp.steps) count += (s.trig() && s.chord[0] > 0) ? 1 : 0;
            if (count == 0) continue;
            c = w.begin("STPC");
            w.u8(uint8_t(pat));
            w.u8(uint8_t(t));
            w.u8(uint8_t(count));
            for (int s = 0; s < kTrackSteps; s++) {
                const Step& st = tp.steps[s];
                if (!st.trig() || st.chord[0] <= 0) continue;
                w.u8(uint8_t(s));
                const int n = step_chord_size(st);
                w.u8(uint8_t(n));
                for (int i = 0; i < n; i++) w.u8(uint8_t(st.chord[i]));
            }
            w.end(c);
        }
    }
    for (int t = 0; t < p.track_count; t++) {
        const Track& tr = p.tracks[t];
        Track d{};
        arp_defaults(d);
        if (tr.arp_on == d.arp_on && tr.arp_mode == d.arp_mode && tr.arp_rate == d.arp_rate &&
            tr.arp_octaves == d.arp_octaves && tr.arp_gate == d.arp_gate && tr.arp_latch == d.arp_latch)
            continue;
        c = w.begin("ARPS");
        w.u8(uint8_t(t));
        w.u8(tr.arp_on);
        w.u8(tr.arp_mode);
        w.u8(tr.arp_rate);
        w.u8(tr.arp_octaves);
        w.u8(tr.arp_gate);
        w.u8(tr.arp_latch);
        w.end(c);
    }
    if (p.chain_len > 0 || p.chain_on || p.chain_end != kChainEndLoop) {
        c = w.begin("CHAN");
        w.u8(p.chain_on);
        w.u8(p.chain_len);
        for (int i = 0; i < p.chain_len; i++) w.u8(p.chain[i]);
        // The chain's END after the slots, only when it is not LOOP: older readers stop reading at
        // the last slot and loop, as before.
        if (p.chain_end != kChainEndLoop) w.u8(p.chain_end);
        w.end(c);
    }
    // SQ11 (file version 8): swing per pattern and each track's share of it. HEAD's master SWING is
    // the playing pattern's (the knob mirrors it); a pattern listed here has another swing or the
    // 1/8 grid, a track listed another share than 100 %. Written only when it says something, so
    // a project with one swing writes what a file before SQ11 wrote; an older reader plays HEAD's
    // swing on every pattern.
    {
        int npat = 0, ntr = 0;
        for (const Pattern& pt : p.patterns) npat += pt.swing != p.master[kMSwing] || pt.swing_grid != kSwingGrid16;
        for (int t = 0; t < p.track_count; t++) ntr += p.tracks[t].swing != 100;
        if (npat > 0 || ntr > 0) {
            c = w.begin("SWNG");
            w.u8(uint8_t(npat));
            for (int pat = 0; pat < kPatternSlots; pat++) {
                const Pattern& pt = p.patterns[pat];
                if (pt.swing == p.master[kMSwing] && pt.swing_grid == kSwingGrid16) continue;
                w.u8(uint8_t(pat));
                w.f32(pt.swing);
                w.u8(pt.swing_grid);
            }
            w.u8(uint8_t(ntr));
            for (int t = 0; t < p.track_count; t++) {
                if (p.tracks[t].swing == 100) continue;
                w.u8(uint8_t(t));
                w.u8(p.tracks[t].swing);
            }
            w.end(c);
        }
    }
    // Live recording settings (recording agent).
    c = w.begin("RECS");
    w.u8(p.rec_quantize);
    w.u8(p.rec_length);   // appended: older readers skip it
    if (p.motion.res) w.u8(p.motion.res);   // appended (LV34), when not the default 1/16: a file
                                            // without moves stays byte for byte as before
    w.end(c);
    // SAMPLER zones (15 SP5): a chunk a track with zones, older readers skip it. Each zone names its
    // sample by path, so a file never depends on the table's order.
    for (int t = 0; t < p.track_count; t++) {
        const SampleMap& m = p.tracks[t].smap;
        if (m.nzones == 0) continue;
        c = w.begin("SMAP");
        w.u8(uint8_t(t));
        const int nz = m.nzones < kSampleZones ? m.nzones : kSampleZones;
        w.u8(uint8_t(nz));
        for (int z = 0; z < nz; z++) {
            const SampleZone& zone = m.zones[z];
            w.u8(zone.root);
            w.u8(zone.key_lo);
            w.u8(zone.key_hi);
            w.u8(zone.vel_lo);
            w.u8(zone.vel_hi);
            const char* path = zone.slot < kProjectSamples ? p.sample_path[zone.slot] : "";
            const size_t len = strnlen(path, kSamplePathLen - 1);
            w.u8(uint8_t(len));
            w.bytes(path, len);
        }
        write_pads(w, m);
        w.end(c);
    }
    // SQ7 (file version 9): the chain slots' song sections, the slots that are not plain. Older
    // readers skip it: the chain plays each slot once, as before.
    {
        int ns = 0;
        for (int i = 0; i < p.chain_len; i++) ns += p.section[i].set != 0 || section_repeats(p.section[i]) != 1;
        if (ns > 0) {
            c = w.begin("SECT");
            w.u8(uint8_t(ns));
            for (int i = 0; i < p.chain_len; i++) {
                const Section& s = p.section[i];
                if (s.set == 0 && section_repeats(s) == 1) continue;
                w.u8(uint8_t(i));
                w.u8(uint8_t(section_repeats(s)));
                w.u8(s.set);
                w.u8(s.scene_a);
                w.u8(s.scene_b);
                w.u8(s.morph);
                w.u8(uint8_t(s.energy));
                w.u8(uint8_t(s.transpose));
                w.f32(s.bpm);
                w.u32(uint32_t(s.mutes));
                w.u32(uint32_t(s.mutes >> 32));
            }
            w.end(c);
        }
        // WM3 (under file version 11): the slots whose MORPH / ENERGY ramp over the slot. Older
        // readers skip the chunk: the fields land on the slot's first step, as before.
        int nr = 0;
        for (int i = 0; i < p.chain_len; i++) nr += p.section[i].ramp != 0;
        if (nr > 0) {
            c = w.begin("SRMP");
            w.u8(uint8_t(nr));
            for (int i = 0; i < p.chain_len; i++)
                if (p.section[i].ramp) {
                    w.u8(uint8_t(i));
                    w.u8(1);
                }
            w.end(c);
        }
    }
    // SQ14: the song automation lines (core/songauto.hpp), written only when there is one. Older
    // readers skip the chunk: the knobs stay where they are.
    {
        const SongAuto& a = p.song_auto;
        int nl = 0;
        for (const AutoLane& l : a.lane) nl += l.used() && l.n > 0;
        if (nl > 0) {
            c = w.begin("SAUT");
            w.u8(uint8_t(nl));
            for (const AutoLane& l : a.lane) {
                if (!l.used() || l.n == 0) continue;
                w.u8(uint8_t(l.target1 - 1));
                w.u8(l.n);
                for (int i = 0; i < l.n; i++) {
                    w.u8(l.pt[i].slot);
                    w.u16(l.pt[i].pos);
                    w.u8(l.pt[i].v);
                }
            }
            w.end(c);
        }
    }
    // SQ10 (file version 9): the kit each pattern bank plays, and each kit but the live one (the
    // live one is TRCK / VOIC / ARPS / SWNG / SMAP above), a chunk a track. Written only when a
    // bank plays another kit than kit 1. An older reader skips both and opens the live kit on
    // every bank.
    {
        bool any = p.kit_live % kKits != 0;
        for (int b = 0; b < kKitBanks; b++) any = any || p.bank_kit[b] != 0;
        if (any) {
            c = w.begin("KITS");
            w.u8(uint8_t(p.kit_live % kKits));
            w.u8(kKitBanks);
            for (int b = 0; b < kKitBanks; b++) w.u8(uint8_t(bank_kit(p, b)));
            w.end(c);
            const uint16_t used = kits_used_mask(p);
            bool any_fx = false;
            for (int k = 0; k < kKits; k++)
                for (int t = 0; t < p.track_count; t++) any_fx = any_fx || !track_fx_default(kit_track(p, k, t));
            for (int k = 0; k < kKits; k++) {
                if (!((used >> k) & 1u) || k == p.kit_live % kKits) continue;
                for (int t = 0; t < p.track_count; t++) {
                    const Track& tr = p.kits[k].tracks[t];
                    c = w.begin("KTRK");
                    w.u8(uint8_t(k));
                    w.u8(uint8_t(t));
                    w.u8(tr.machine);
                    w.u8(tr.colour);
                    w.bytes(tr.name, kNameLen);
                    w.u8(kTrackParams);
                    for (int i = 0; i < kTrackParams; i++) w.f32(tr.params[i]);
                    w.u8(tr.arp_on);
                    w.u8(tr.arp_mode);
                    w.u8(tr.arp_rate);
                    w.u8(tr.arp_octaves);
                    w.u8(tr.arp_gate);
                    w.u8(tr.arp_latch);
                    w.u8(tr.swing);
                    const int nv = tr.nvoice < kVoiceBytes ? tr.nvoice : kVoiceBytes;
                    w.u8(uint8_t(nv));
                    for (int v = 0; v < nv; v++) {
                        w.u8(tr.voice[v].index);
                        w.u8(tr.voice[v].value);
                    }
                    w.bytes(tr.preset, kPresetNameLen);
                    const SampleMap& m = tr.smap;
                    const int nz = m.nzones < kSampleZones ? m.nzones : kSampleZones;
                    w.u8(uint8_t(nz));
                    for (int z = 0; z < nz; z++) {
                        const SampleZone& zone = m.zones[z];
                        w.u8(zone.root);
                        w.u8(zone.key_lo);
                        w.u8(zone.key_hi);
                        w.u8(zone.vel_lo);
                        w.u8(zone.vel_hi);
                        const char* path = zone.slot < kProjectSamples ? p.sample_path[zone.slot] : "";
                        const size_t len = strnlen(path, kSamplePathLen - 1);
                        w.u8(uint8_t(len));
                        w.bytes(path, len);
                    }
                    write_pads(w, m);
                    w.end(c);
                    if (!track_mod_default(tr)) {   // SQ6
                        c = w.begin("MODK");
                        w.u8(uint8_t(k));
                        w.u8(uint8_t(t));
                        write_mods(w, tr);
                        w.end(c);
                    }
                    // A kit track takes the live track's sound where the file says less (KTRK's
                    // reader), so with any slot in the project every kit track says its own.
                    if (any_fx) {
                        c = w.begin("FXKT");
                        w.u8(uint8_t(k));
                        w.u8(uint8_t(t));
                        write_track_fx(w, tr);
                        w.end(c);
                    }
                }
            }
        }
    }
    // The motion lanes (LV34, core/motion.hpp): one chunk a lane of a pattern, its points as
    // (slot u16, value u8). Under file version 8; older readers skip the chunk (and lose the moves).
    for (int pat = 0; pat < kPatternSlots; pat++) {
        const uint32_t lanes = motion_lanes(p, pat);
        for (int lane = 0; lane < kMotionLanes && lanes; lane++) {
            if (!((lanes >> lane) & 1u)) continue;
            int count = 0;
            for (int s = 0; s < kMotionSlots; s++) count += motion_get(p, pat, lane, s, nullptr) ? 1 : 0;
            c = w.begin("MOTN");
            w.u8(uint8_t(pat));
            w.u8(uint8_t(lane));
            w.u16(uint16_t(count));
            for (int s = 0; s < kMotionSlots; s++) {
                uint8_t v;
                if (!motion_get(p, pat, lane, s, &v)) continue;
                w.u16(uint16_t(s));
                w.u8(v);
            }
            w.end(c);
        }
    }
    // RETURN A-D and the master's slots (file version 11): only where set. u8 returns, the slots,
    // u8 master slots, the slots.
    bool any_fx = p.fx_master[0].type != 0 || p.fx_master[1].type != 0;
    for (const mach::FxSlot& r : p.fx_return) any_fx = any_fx || !(r == mach::FxSlot{});
    if (any_fx) {
        c = w.begin("FXPR");
        w.u8(uint8_t(Project::kFxReturns));
        for (const mach::FxSlot& r : p.fx_return) write_fx_slot(w, r);
        w.u8(2);
        write_fx_slot(w, p.fx_master[0]);
        write_fx_slot(w, p.fx_master[1]);
        w.end(c);
    }
    // The group buses (file version 13, FX11): only where used. u8 groups, each (level, mute, its two
    // slots); u8 grouped tracks, each (track, group).
    bool any_group = false;
    for (const Group& g : p.group) any_group = any_group || !group_default(g);
    int grouped = 0;
    for (int t = 0; t < p.track_count; t++) grouped += p.track_group[t] != 0 ? 1 : 0;
    if (any_group || grouped > 0) {
        c = w.begin("GRPS");
        w.u8(uint8_t(kGroups));
        for (const Group& g : p.group) {
            w.u8(g.level);
            w.u8(g.mute);
            for (const mach::FxSlot& s : g.fx) write_fx_slot(w, s);
        }
        w.u8(uint8_t(grouped));
        for (int t = 0; t < p.track_count; t++) {
            if (p.track_group[t] == 0) continue;
            w.u8(uint8_t(t));
            w.u8(p.track_group[t]);
        }
        w.end(c);
    }
    // MASTERING and SIDECHAIN (SN10 / SN11): the two byte arrays, only when off their defaults. u8 count,
    // the bytes, twice; a reader takes what it knows of each.
    if (std::memcmp(p.mastering, kMasteringDefault, sizeof p.mastering) != 0 ||
        std::memcmp(p.sidechain, kSidechainDefault, sizeof p.sidechain) != 0) {
        c = w.begin("MSTR");
        w.u8(uint8_t(sizeof p.mastering));
        for (uint8_t b : p.mastering) w.u8(b);
        w.u8(uint8_t(sizeof p.sidechain));
        for (uint8_t b : p.sidechain) w.u8(b);
        w.end(c);
    }
    // CHOKE groups: u8 tracks in a group, each (track, group).
    int choked = 0;
    for (int t = 0; t < p.track_count; t++) choked += p.choke_group[t] != 0 ? 1 : 0;
    if (choked > 0) {
        c = w.begin("CHOK");
        w.u8(uint8_t(choked));
        for (int t = 0; t < p.track_count; t++) {
            if (p.choke_group[t] == 0) continue;
            w.u8(uint8_t(t));
            w.u8(p.choke_group[t]);
        }
        w.end(c);
    }
    // LV38: each track's side on the crossfader (u8 count, a byte a track: 0 THRU, 1 A, 2 B), only
    // where a track is on a side. Older readers skip it.
    {
        int last = -1;
        for (int t = 0; t < kMaxTracks; t++)
            if (p.xf_side[t] == 1 || p.xf_side[t] == 2) last = t;
        if (last >= 0) {
            c = w.begin("XFAD");
            w.u8(uint8_t(last + 1));
            for (int t = 0; t <= last; t++) w.u8(p.xf_side[t] == 1 || p.xf_side[t] == 2 ? p.xf_side[t] : 0);
            w.end(c);
        }
    }
    // XPAD follows the maps. Bind each override to its track's program on read.
    for (const auto& x : p.xpads) {
        if (!x.active || x.kit >= kKits || x.track >= p.track_count || x.program >= kProjectSamples ||
            !(kits_used_mask(p) & (1u << x.kit))) continue;
        const auto& m = kit_track(p, x.kit, x.track).smap;
        if (m.nzones != 1 || m.zones[0].slot != x.program) continue;
        const char* path = x.lo && x.replacement < kProjectSamples ? p.sample_path[x.replacement] : "";
        size_t len = strnlen(path, kSamplePathLen);
        if (len >= kSamplePathLen || (x.lo && !len)) return 0;
        bool shaped = false;
        for (int f=0; f<XpadShape::fields; ++f) shaped |= x.shape.get(f) != 0;
        bool performance = false;
        for (int f=0; f<KeyPerformance::fields; ++f) performance |= x.performance.get(f) != 0;
        auto at = w.begin(performance ? "XPS3" : shaped ? "XPS2" : "XPAD");
        w.u8(x.kit); w.u8(x.track); w.u8(x.note);
        w.u8(uint8_t(x.pad.tune)); w.u8(uint8_t(x.pad.fine)); w.u8(uint8_t(x.pad.level));
        w.u8(uint8_t(x.pad.pan)); w.u8(x.pad.decay); w.u8(x.pad.flags);
        if (shaped || performance) for (int f=0; f<XpadShape::fields; ++f) w.u8(uint8_t(x.shape.get(f)));
        if (performance) for (int f=0; f<KeyPerformance::fields; ++f) w.u8(uint8_t(x.performance.get(f)));
        w.u8(x.lo); w.u8(uint8_t(len)); w.bytes(path, len);
        w.end(at);
    }
    write_xy_layouts(w, p);
    w.bytes("END ", 4);
    w.u32(0);
    return w.ok ? w.n : 0;
}

bool project_read(Project& p, const uint8_t* buf, size_t n, ProjectReadNotes* notes) {
    if (n < 12 || std::memcmp(buf, "KERNPROJ", 8) != 0) return false;
    Reader r{buf, n, 8};
    const uint16_t version = r.u16();
    r.u16();
    if (version == 0) return false;
    project_init(p);
    p.key_follow = 0;   // WM1: a file without KEY played TRANSPOSE in semitones; KEY below says otherwise
    if (notes) std::memset(notes, 0, sizeof *notes);
    // The file's machine numbers -> this build's (MKEY). Without MKEY (v1-v5) a number is the
    // MachineId (frozen 0-7, core/params.hpp). kMissing: MKEY names a key this build does not know.
    constexpr uint8_t kMissing = 0xFF;
    uint8_t map[256];
    for (int i = 0; i < 256; i++) map[i] = i < kMachineCount ? uint8_t(i) : uint8_t(0xFE);   // 0xFE: unknown number, as before MKEY
    char missing_key[256][kMachineKeyLen] = {};
    uint64_t lost = 0;   // tracks whose machine was missing: their VOIC is another machine's
    bool swng = false;   // SQ11: a SWNG chunk set the patterns' swing (else HEAD's master, on every one)
    Section sect_set[kChainLen];          // SQ7: SECT's sections, placed at END (CHAN may follow)
    uint64_t sect_have = 0;
    uint64_t sect_ramp = 0;               // WM3: SRMP's slots that ramp (placed at END, as SECT's)
    uint16_t ktrk_kits = 0;              // SQ10: kits a KTRK filled
    while (r.ok && r.at + 8 <= n) {
        char tag[4];
        for (char& ch : tag) ch = char(r.u8());
        const uint32_t len = r.u32();
        if (!r.ok || len > n - r.at) return false;   // not r.at + len: wraps on 32-bit size_t (armhf)
        const size_t next = r.at + len;
        Reader c{buf, next, r.at};
        if (std::memcmp(tag, "END ", 4) == 0) {
            if (version < 4) migrate_kick_level(p);
            // SQ7: the sections of the slots the chain holds (CHAN may come after SECT)
            for (int i = 0; i < p.chain_len; i++) {
                if ((sect_have >> i) & 1u) p.section[i] = sect_set[i];
                p.section[i].ramp = uint8_t((sect_ramp >> i) & 1u);
            }
            // SQ10: the kit live is the one TRCK held. A kit a bank plays that no KTRK filled (a
            // file cut by hand) plays the live kit's sound rather than nothing.
            const int live = p.kit_live % kKits;
            for (int b = 0; b < kKitBanks; b++) {
                const int k = bank_kit(p, b);
                if (k == live || ((ktrk_kits >> k) & 1u)) continue;
                for (int t = 0; t < kMaxTracks; t++) kit_copy_sound(p.kits[k].tracks[t], p.tracks[t]);
                ktrk_kits |= uint16_t(1u << k);
            }
            if (!swng) pattern_swing_from_master(p);   // before SQ11: one swing, the master's
            p.master[kMSwing] = p.patterns[p.pattern].swing;   // the knob shows the playing pattern's
            return true;
        }
        if (std::memcmp(tag, "HEAD", 4) == 0) {
            p.bpm = sane(c.f32(), 30.0f, 300.0f, 124.0f);
            const uint8_t tc = c.u8();
            p.track_count = uint8_t(tc >= kBankTracks && tc <= kMaxTracks ? (tc / kBankTracks) * kBankTracks : kBankTracks);
            p.pattern = uint8_t(c.u8() % kPatternSlots);
            p.selected = c.u8();
            if (p.selected >= p.track_count) p.selected = 0;
            p.metronome = c.u8() ? 1 : 0;
            const int nm = c.u8();
            for (int i = 0; i < nm; i++) {
                const float v = c.f32();
                if (i < kMasterParams) p.master[i] = sane(v, 0.0f, 1.0f, master_def(i).def);
            }
        } else if (std::memcmp(tag, "MKEY", 4) == 0) {
            const int count = c.u8();
            for (int k = 0; k < count && c.ok; k++) {
                const uint8_t num = c.u8(), len = c.u8();
                char key[kMachineKeyLen] = {};
                for (int i = 0; i < len; i++) {
                    const char ch = char(c.u8());
                    if (i < kMachineKeyLen - 1) key[i] = ch;
                }
                if (!c.ok) break;
                const MachineDesc* d = machine_by_key(key);
                map[num] = d ? uint8_t(d->id) : kMissing;
                if (!d) std::memcpy(missing_key[num], key, kMachineKeyLen);
            }
        } else if (std::memcmp(tag, "TRCK", 4) == 0) {
            const int t = c.u8();
            if (t < kMaxTracks) {
                Track& tr = p.tracks[t];
                const uint8_t raw = c.u8();
                const uint8_t m = map[raw];
                const bool missing = m == kMissing;
                tr.machine = m < kMachineCount ? m : 0;
                tr.colour = uint8_t(c.u8() % kTrackColours);
                tr.mute = c.u8() ? 1 : 0;
                tr.solo = c.u8() ? 1 : 0;
                for (char& ch : tr.name) ch = char(c.u8());
                tr.name[kNameLen - 1] = 0;
                for (size_t i = std::strlen(tr.name); i < sizeof tr.name; i++) tr.name[i] = 0;   // old writers left bytes past the 0
                if (version < 10 && track_name_was_default(tr.name, t)) std::memset(tr.name, 0, kNameLen);
                const int np = c.u8();
                for (int i = 0; i < np; i++) {
                    const float v = c.f32();
                    if (i < kTrackParams) tr.params[i] = sane(v, 0.0f, 1.0f, param_def(MachineId(tr.machine), i).def);
                }
                if (missing) {   // another machine's sound: KICK's defaults, muted (a bass line must not
                                 // play as kicks mid-set); VOLUME and banks 2-3 (the mix) kept
                    for (int i = 0; i < kPVolume; i++) tr.params[i] = param_def(MachineId(tr.machine), i).def;
                    tr.mute = 1;
                    lost |= 1ull << t;
                    if (notes) {
                        if (notes->missing_tracks == 0) std::memcpy(notes->missing_key, missing_key[raw], kMachineKeyLen);
                        notes->missing_tracks++;
                    }
                }
            }
        } else if (std::memcmp(tag, "VOIC", 4) == 0) {
            const int t = c.u8();
            const int nv = c.u8();
            if (t < kMaxTracks && nv <= kVoiceBytes && !((lost >> t) & 1u)) {
                Track& tr = p.tracks[t];
                tr.nvoice = 0;
                for (int k = 0; k < nv; k++) {
                    const uint8_t b = c.u8(), v = c.u8();
                    if (c.ok && b < 64 && v < 128) tr.voice[tr.nvoice++] = VoiceByte{b, v};
                }
                char name[kPresetNameLen] = {};
                for (char& ch : name) ch = char(c.u8());
                name[kPresetNameLen - 1] = 0;
                if (c.ok) std::memcpy(tr.preset, name, kPresetNameLen);
            }
        } else if (std::memcmp(tag, "SCNE", 4) == 0) {
            const int sc = c.u8(), t = c.u8();
            const uint32_t mask = c.u32();
            if (sc < kSceneSlots && t < kMaxTracks) {
                p.scenes[sc].mask[t] = mask;
                for (int i = 0; i < kTrackParams; i++)
                    if ((mask >> i) & 1u) p.scenes[sc].value[t][i] = sane(c.f32(), 0.0f, 1.0f, 0.5f);
                if (c.ok && c.at < c.n) {
                    const uint8_t m = c.u8();   // MachineId + 1, through the file's map
                    const uint8_t id = m == 0 ? kMissing : map[m - 1];
                    p.scenes[sc].machine[t] = id < kMachineCount ? uint8_t(id + 1) : 0;
                }
            }
        } else if (std::memcmp(tag, "SCFX", 4) == 0) {   // FX4b: a scene's insert parameters
            const int sc = c.u8(), t = c.u8();
            const uint32_t mask = c.u32() & ((1u << kFxAddrs) - 1u);
            uint8_t type[kTrackInserts] = {};
            for (int k = 0; k < kTrackInserts && c.ok; k++) {
                char key[32] = {};
                const int len = c.u8();
                for (int i = 0; i < len; i++) {
                    const char ch = char(c.u8());
                    if (i < int(sizeof key) - 1) key[i] = ch;
                }
                if (len == 0) continue;
                const mach::FxType ft = mach::fx_type_from_key(key, size_t(len < 31 ? len : 31));
                type[k] = ft == mach::FxType::count ? 0 : uint8_t(ft);   // a type this build lacks: its bytes are dropped
            }
            uint8_t val[kFxAddrs] = {};
            for (int i = 0; i < kFxAddrs && c.ok; i++)
                if ((mask >> i) & 1u) val[i] = uint8_t(c.u8() & 127);
            if (c.ok && sc < kSceneSlots && t < kMaxTracks) {
                Scene& scn = p.scenes[sc];
                scn.fx_mask[t] = 0;
                for (int k = 0; k < kTrackInserts; k++) scn.fx_type[t][k] = type[k];
                for (int i = 0; i < kFxAddrs; i++) {
                    if (!((mask >> i) & 1u) || type[i / kFxFields] == 0) continue;   // no type: nothing to apply to
                    scn.fx_mask[t] = uint16_t(scn.fx_mask[t] | (1u << i));
                    scn.fx_val[t][i] = val[i];
                }
            }
        } else if (std::memcmp(tag, "PERF", 4) == 0) {
            const uint8_t q = c.u8(), ci = c.u8();
            if (c.ok) {
                // A version-1 file has only the mute quantize: 1 beat -> 1/4, else the 1-bar default
                // (its patterns always switched at the pattern's end, never at once).
                p.launch_quantize = q == 1 ? 5 : kLaunchQuantizeDefault;
                p.count_in = ci <= 2 ? ci : 0;
            }
            if (c.ok && c.at + 5 <= c.n) {
                p.click_level = sane(c.f32(), 0.0f, 1.0f, 0.7071f);
                p.click_sound = c.u8() ? 1 : 0;
            }
            if (c.ok && c.at + 1 <= c.n) {
                const uint8_t lq = c.u8();
                if (lq < kLaunchQuantizes) p.launch_quantize = lq;
            }
        } else if (std::memcmp(tag, "PRFM", 4) == 0) {
            const uint8_t a = c.u8(), b = c.u8();
            if (c.ok && a < kSceneSlots && b < kSceneSlots && a != b) {
                p.scene_ab[0] = a;
                p.scene_ab[1] = b;
            }
            const int nm = c.u8(), nt = c.u8();
            for (int m = 0; c.ok && m < nm; m++) {
                const float pos = c.f32();
                if (m < kMacros) p.macro_pos[m] = sane(pos, 0.0f, 1.0f, 0.0f);
                for (int i = 0; c.ok && i < nt; i++) {
                    MacroTarget x{};
                    x.on = c.u8() ? 1 : 0;
                    x.track = c.u8();
                    x.param = c.u8();
                    x.high = sane(c.f32(), 0.0f, 1.0f, 0.5f);
                    if (c.ok && m < kMacros && i < kMacroTargets) p.macros[m].targets[i] = x;
                }
            }
        } else if (std::memcmp(tag, "KEY ", 4) == 0) {
            const uint8_t root = c.u8(), scale = c.u8(), tr = c.u8();
            if (c.ok) {
                p.key_root = root % 12;
                p.key_scale = scale < kScaleCount ? scale : 0;
                p.key_follow = tr == kKeyClose ? kKeyClose : tr ? kKeyIn : kKeyFree;
            }
        } else if (std::memcmp(tag, "METR", 4) == 0) {
            const uint8_t num = c.u8(), den = c.u8();
            if (c.ok && num >= 1 && num <= kMeterNumMax && den < kMeterDens) {
                p.meter_num = num;
                p.meter_den = den;
            }
        } else if (std::memcmp(tag, "MST2", 4) == 0) {
            const int nm = c.u8();
            for (int i = 0; i < nm; i++) {
                const float v = c.f32();
                if (c.ok && i < kMaster2Params) p.master2[i] = sane(v, 0.0f, 1.0f, master2_def(i).def);
            }
        } else if (std::memcmp(tag, "PNAM", 4) == 0) {
            const int pat = c.u8();
            const uint8_t col = c.u8();
            char name[kPatternNameLen] = {};
            for (char& ch : name) ch = char(c.u8());
            name[kPatternNameLen - 1] = 0;
            if (c.ok && pat < kPatternSlots) {
                p.pattern_colour[pat] = uint8_t(col % kTrackColours);
                pattern_set_name(p, pat, name);
            }
        } else if (std::memcmp(tag, "PATT", 4) == 0 || std::memcmp(tag, "PATX", 4) == 0) {
            const bool x = tag[3] == 'X';
            const int pat = c.u8(), t = c.u8();
            if (pat < kPatternSlots && t < kMaxTracks) {
                TrackPattern tp;
                track_pattern_clear(tp);
                const int len = c.u8();
                tp.length = uint8_t(len >= 1 && len <= kTrackSteps ? len : 16);
                if (x) {
                    const uint8_t sp = c.u8(), mode = c.u8();
                    tp.speed = sp < kSpeeds ? sp : kSpeedX1;
                    tp.mode = mode < kPlayModes ? mode : kPlayFwd;
                }
                read_steps(c, tp);
                if (!track_put(p, pat, t, tp) && notes) notes->steps_lost = 1;
            }
        } else if (std::memcmp(tag, "STPX", 4) == 0) {
            const int pat = c.u8(), t = c.u8(), count = c.u8();
            for (int k = 0; k < count && c.ok; k++) {
                const int s = c.u8();
                const uint8_t cond = c.u8(), micro = c.u8(), retrig = c.u8(), mode = c.u8();
                if (!c.ok || pat >= kPatternSlots || t >= kMaxTracks || s >= kTrackSteps) continue;
                if (step_get(p, pat, t, s).empty()) continue;   // only a trig carries these (and an empty step takes no page)
                Step& st = step_at(p, pat, t, s);
                step_field_assign(st, StepField::Cond, cond);
                step_field_assign(st, StepField::Micro, int8_t(micro));
                step_field_assign(st, StepField::RetrigCount, retrig);
                step_field_assign(st, StepField::RetrigRate, mode & 15);
                step_field_assign(st, StepField::RetrigRamp, (mode >> 4) & 3);
            }
        } else if (std::memcmp(tag, "STPC", 4) == 0) {   // SQ16 (v14): chords on steps
            const int pat = c.u8(), t = c.u8(), count = c.u8();
            for (int k = 0; k < count && c.ok; k++) {
                const int s = c.u8(), n = c.u8();
                int notes[1 + 8];
                int cnt = 0;
                bool bad = false;
                if (!c.ok || pat >= kPatternSlots || t >= kMaxTracks || s >= kTrackSteps) bad = true;
                const Step* cur = bad ? nullptr : &step_get(p, pat, t, s);
                if (cur && cur->trig()) notes[cnt++] = cur->note;
                for (int i = 0; i < n && c.ok; i++) {
                    const int off = c.u8();
                    if (cnt > 0 && cnt < 1 + 8 && off > 0 && off < 128) notes[cnt++] = notes[0] + off;
                }
                if (bad || cnt < 2) continue;
                step_set_notes(step_at(p, pat, t, s), notes, cnt);
            }
        } else if (std::memcmp(tag, "XPAD", 4) == 0 || std::memcmp(tag, "XPS2", 4) == 0 || std::memcmp(tag, "XPS3", 4) == 0) {
            XpadEdit x{};
            x.kit = c.u8(); x.track = c.u8(); x.note = c.u8();
            SampleZone z{};
            for (int field = 0; field <= kPadFChoke; ++field)
                pad_field_set(z, field, int(int8_t(c.u8())));
            x.pad = z.pad;
            if (tag[2] == 'S') for (int f=0; f<XpadShape::fields; ++f) {
                const int value = c.u8();
                if (value > XpadShape::limit(f)) return false;
                x.shape.set(f, value);
            }
            if (tag[3]=='3') {
                if (x.note!=128) return false;
                for (int f=0; f<KeyPerformance::fields; ++f) {
                    const int value=c.u8();
                    if (value>KeyPerformance::limit(f)) return false;
                    x.performance.set(f,value);
                }
            }
            x.lo = c.u8();
            const auto len = c.u8();
            if (!c.ok || x.track >= p.track_count || x.kit >= kKits || x.note > (tag[2] == 'S' ? 128 : 127) || (x.note == 128 && x.lo) ||
                x.lo > 127 || (len > 0) != (x.lo > 0) || c.at+len != c.n) return false;
            const auto& map = kit_track(p, x.kit, x.track).smap;
            if (map.nzones != 1 || map.zones[0].slot >= kProjectSamples) return false;
            x.program = map.zones[0].slot;
            if (len) {
                char path[kSamplePathLen]{};
                for (int i=0; i<len; ++i) if (!(path[i] = char(c.u8()))) return false;
                const int idx = project_sample_add(p, path);
                if (idx < 0) return false;
                x.replacement = uint8_t(idx);
            }
            int i = 0;
            while (i < kXpadCount && p.xpads[i].active) ++i;
            if (i == kXpadCount) return false;
            x.active = 1;
            p.xpads[i] = x;
        } else if (std::memcmp(tag, "SMAP", 4) == 0) {
            const int t = c.u8(), nz = c.u8();
            SampleMap m{};
            read_zones(c, p, nz, m);
            read_pads(c, m);
            if (t < kMaxTracks) p.tracks[t].smap = m;
        } else if (std::memcmp(tag, "SAUT", 4) == 0) {   // SQ14: song automation lines
            const int nl = c.u8();
            for (int k = 0; k < nl && c.ok; k++) {
                const int target = c.u8(), n = c.u8();
                AutoLane* l = c.ok && target < kAutoTargets ? auto_take(p.song_auto, target) : nullptr;
                for (int i = 0; i < n && c.ok; i++) {
                    const uint8_t slot = c.u8();
                    const uint16_t pos = c.u16();
                    const uint8_t v = c.u8();
                    if (c.ok && l != nullptr && slot < kChainLen && pos < kAutoPos) auto_put(*l, auto_key(slot, pos), v);
                }
            }
            auto_trim(p.song_auto);
        } else if (std::memcmp(tag, "FOLW", 4) == 0) {   // LV37 (under v12): clips' follow actions
            const int pat = c.u8(), n = c.u8();
            for (int k = 0; k < n && c.ok; k++) {
                const int t = c.u8();
                const uint8_t f = c.u8();
                if (!c.ok || pat >= kPatternSlots || t >= kMaxTracks) continue;
                const int a = follow_action(f);
                p.patterns[pat].tracks[t].follow = follow_make(a, follow_bars_index(f));   // a clean byte
            }
        } else if (std::memcmp(tag, "SRMP", 4) == 0) {   // WM3 (under v11): section ramps
            const int nr = c.u8();
            for (int k = 0; k < nr && c.ok; k++) {
                const uint8_t slot = c.u8(), on = c.u8();
                if (c.ok && slot < kChainLen && on) sect_ramp |= 1ull << slot;
            }
        } else if (std::memcmp(tag, "SECT", 4) == 0) {   // SQ7 (v9)
            const int ns = c.u8();
            for (int k = 0; k < ns && c.ok; k++) {
                Section s{};
                const uint8_t slot = c.u8();
                s.repeats = c.u8();
                s.set = uint8_t(c.u8() & kSecAll);
                s.scene_a = uint8_t(c.u8() % kSceneSlots);
                s.scene_b = uint8_t(c.u8() % kSceneSlots);
                const uint8_t morph = c.u8();
                s.morph = morph > 100 ? 100 : morph;
                const int energy = int8_t(c.u8()), transpose = int8_t(c.u8());
                s.energy = int8_t(energy < -kEnergyRange ? -kEnergyRange : (energy > kEnergyRange ? kEnergyRange : energy));
                s.transpose = int8_t(transpose < -12 ? -12 : (transpose > 12 ? 12 : transpose));
                const float bpm = c.f32();
                const uint32_t lo = c.u32(), hi = c.u32();
                if (!c.ok || slot >= kChainLen) continue;
                s.bpm = sane(bpm, 30.0f, 300.0f, 124.0f);
                s.mutes = uint64_t(lo) | (uint64_t(hi) << 32);
                s.repeats = uint8_t(section_repeats(s));
                sect_set[slot] = s;
                sect_have |= 1ull << slot;
            }
        } else if (std::memcmp(tag, "KITS", 4) == 0) {   // SQ10 (v9)
            const uint8_t live = c.u8();
            const int nb = c.u8();
            for (int b = 0; b < nb && c.ok; b++) {
                const uint8_t k = c.u8();
                if (c.ok && b < kKitBanks) p.bank_kit[b] = uint8_t(k % kKits);
            }
            if (c.ok) p.kit_live = uint8_t(live % kKits);
        } else if (std::memcmp(tag, "KTRK", 4) == 0) {   // SQ10 (v9): a stored kit's track
            const int k = c.u8(), t = c.u8();
            Track tr = p.tracks[t < kMaxTracks ? t : 0];   // the defaults where the file says less
            const uint8_t raw = c.u8();
            const uint8_t m = map[raw];
            const bool missing = m == kMissing;
            tr.machine = m < kMachineCount ? m : 0;
            tr.colour = uint8_t(c.u8() % kTrackColours);
            for (char& ch : tr.name) ch = char(c.u8());
            tr.name[kNameLen - 1] = 0;
            for (size_t i = std::strlen(tr.name); i < sizeof tr.name; i++) tr.name[i] = 0;   // old writers left bytes past the 0
            if (version < 10 && track_name_was_default(tr.name, t)) std::memset(tr.name, 0, kNameLen);
            const int np = c.u8();
            for (int i = 0; i < np; i++) {
                const float v = c.f32();
                if (i < kTrackParams) tr.params[i] = sane(v, 0.0f, 1.0f, param_def(MachineId(tr.machine), i).def);
            }
            uint8_t arp[6];
            for (uint8_t& b : arp) b = c.u8();
            tr.arp_on = arp[0] ? 1 : 0;
            arp_field_assign(tr, ArpField::Mode, arp[1]);
            arp_field_assign(tr, ArpField::Rate, arp[2]);
            arp_field_assign(tr, ArpField::Octaves, arp[3]);
            arp_field_assign(tr, ArpField::Gate, arp[4]);
            arp_field_assign(tr, ArpField::Latch, arp[5]);
            const uint8_t sw = c.u8();
            tr.swing = sw <= 100 ? sw : 100;
            const int nv = c.u8();
            tr.nvoice = 0;
            for (int v = 0; v < nv; v++) {
                const uint8_t b = c.u8(), val = c.u8();
                if (c.ok && v < kVoiceBytes && b < 64 && val < 128) tr.voice[tr.nvoice++] = VoiceByte{b, val};
            }
            for (char& ch : tr.preset) ch = char(c.u8());
            tr.preset[kPresetNameLen - 1] = 0;
            const int nz = c.u8();
            SampleMap zones{};
            read_zones(c, p, nz, zones);
            read_pads(c, zones);
            tr.smap = zones;
            if (missing) {   // as TRCK: KICK's defaults, its voice and preset dropped
                for (int i = 0; i < kPVolume; i++) tr.params[i] = param_def(MachineId(tr.machine), i).def;
                tr.nvoice = 0;
                tr.preset[0] = 0;
                if (notes) {
                    if (notes->missing_tracks == 0) std::memcpy(notes->missing_key, missing_key[raw], kMachineKeyLen);
                    notes->missing_tracks++;
                }
            }
            if (c.ok && k < kKits && t < kMaxTracks) {
                kit_copy_sound(p.kits[k].tracks[t], tr);
                ktrk_kits |= uint16_t(1u << k);
            }
        } else if (std::memcmp(tag, "ARPS", 4) == 0) {
            const int t = c.u8();
            uint8_t v[6];
            for (uint8_t& b : v) b = c.u8();
            if (c.ok && t < kMaxTracks) {
                Track& tr = p.tracks[t];
                tr.arp_on = v[0] ? 1 : 0;
                arp_field_assign(tr, ArpField::Mode, v[1]);
                arp_field_assign(tr, ArpField::Rate, v[2]);
                arp_field_assign(tr, ArpField::Octaves, v[3]);
                arp_field_assign(tr, ArpField::Gate, v[4]);
                arp_field_assign(tr, ArpField::Latch, v[5]);
            }
        } else if (std::memcmp(tag, "SWNG", 4) == 0) {
            if (!swng) pattern_swing_from_master(p);   // HEAD's (first in every file) where not listed
            swng = true;
            const int np = c.u8();
            for (int k = 0; k < np && c.ok; k++) {
                const uint8_t pat = c.u8();
                const float v = c.f32();
                const uint8_t g = c.u8();
                if (!c.ok || pat >= kPatternSlots) continue;
                p.patterns[pat].swing = sane(v, 0.0f, 1.0f, p.master[kMSwing]);
                p.patterns[pat].swing_grid = g < kSwingGrids ? g : kSwingGrid16;
            }
            const int nt = c.u8();
            for (int k = 0; k < nt && c.ok; k++) {
                const uint8_t t = c.u8(), a = c.u8();
                if (c.ok && t < kMaxTracks) p.tracks[t].swing = a <= 100 ? a : 100;
            }
        } else if (std::memcmp(tag, "RECS", 4) == 0) {
            const uint8_t q = c.u8();
            if (c.ok) p.rec_quantize = q <= 2 ? q : 1;
            const uint8_t len = c.u8();   // record length (absent in older files: stays off)
            if (c.ok) p.rec_length = kRecLengthBars[rec_length_index(len)];
            const uint8_t res = c.u8();   // LV34 (absent: 1/16)
            if (c.ok) p.motion.res = res < kMotionRes ? res : 0;
        } else if (std::memcmp(tag, "FXTR", 4) == 0) {   // 25-effects.md FX1 (v11)
            const int t = c.u8();
            Track scratch{};
            read_track_fx(c, t < kMaxTracks ? p.tracks[t] : scratch, notes);
        } else if (std::memcmp(tag, "FXKT", 4) == 0) {   // a stored kit's track's slots (v11)
            const int k = c.u8(), t = c.u8();
            Track scratch{};
            read_track_fx(c, k < kKits && t < kMaxTracks ? p.kits[k].tracks[t] : scratch, notes);
        } else if (std::memcmp(tag, "MODT", 4) == 0) {   // 35-sequencer-extras.md SQ6
            const int t = c.u8();
            Track scratch{};
            read_mods(c, t < kMaxTracks ? p.tracks[t] : scratch);
        } else if (std::memcmp(tag, "MODK", 4) == 0) {
            const int k = c.u8(), t = c.u8();
            Track scratch{};
            read_mods(c, k < kKits && t < kMaxTracks ? p.kits[k].tracks[t] : scratch);
        } else if (std::memcmp(tag, "MUTS", 4) == 0) {   // SQ9: the stored mute states
            const int n = c.u8();
            for (int i = 0; i < n && c.ok; i++) {
                const int slot = c.u8();
                const uint32_t m0 = c.u32(), m1 = c.u32(), s0 = c.u32(), s1 = c.u32();
                if (c.ok && slot < kMuteStates) {
                    p.mute_state[slot][0] = uint64_t(m0) | uint64_t(m1) << 32;
                    p.mute_state[slot][1] = uint64_t(s0) | uint64_t(s1) << 32;
                    p.mute_state_set = uint8_t(p.mute_state_set | (1u << slot));
                }
            }
        } else if (std::memcmp(tag, "FXPR", 4) == 0) {   // RETURN A-D, MASTER FX 1-2 (v11)
            mach::FxSlot returns[Project::kFxReturns] = {}, master[2] = {};
            const int nr = c.u8();
            for (int i = 0; i < nr && c.ok; i++) {
                const mach::FxSlot s = read_fx_slot(c, notes);
                if (i < Project::kFxReturns) returns[i] = s;
            }
            const int nm = c.u8();
            for (int i = 0; i < nm && c.ok; i++) {
                const mach::FxSlot s = read_fx_slot(c, notes);
                if (i < 2) master[i] = s;
            }
            if (c.ok) {
                for (int i = 0; i < Project::kFxReturns; i++) p.fx_return[i] = returns[i];
                p.fx_master[0] = master[0];
                p.fx_master[1] = master[1];
            }
        } else if (std::memcmp(tag, "GRPS", 4) == 0) {   // the group buses (v13, FX11)
            Group groups[kGroups];
            for (Group& g : groups) g = Group{kGroupUnity, 0, {0, 0}, {}};
            uint8_t of[kMaxTracks] = {};
            const int ng = c.u8();
            for (int i = 0; i < ng && c.ok; i++) {
                Group g{};
                g.level = c.u8();
                g.mute = c.u8() ? 1 : 0;
                for (mach::FxSlot& sl : g.fx) sl = read_fx_slot(c, notes);
                if (i < kGroups) groups[i] = g;
            }
            const int nt = c.u8();
            for (int i = 0; i < nt && c.ok; i++) {
                const uint8_t t = c.u8(), g = c.u8();
                if (c.ok && t < kMaxTracks) of[t] = g <= kGroups ? g : 0;
            }
            if (c.ok) {
                for (int i = 0; i < kGroups; i++) p.group[i] = groups[i];
                std::memcpy(p.track_group, of, sizeof of);
            }
        } else if (std::memcmp(tag, "MSTR", 4) == 0) {   // mastering and sidechain bytes (SN10 / SN11)
            uint8_t mg[8], sc[8];
            std::memcpy(mg, p.mastering, sizeof mg);
            std::memcpy(sc, p.sidechain, sizeof sc);
            const int nm = c.u8();
            for (int i = 0; i < nm && c.ok; i++) {
                const uint8_t v = c.u8();
                if (i < 8) mg[i] = v;
            }
            const int ns = c.u8();
            for (int i = 0; i < ns && c.ok; i++) {
                const uint8_t v = c.u8();
                if (i < 8) sc[i] = v;
            }
            if (c.ok) {
                for (uint8_t& b : mg) b = b > 127 ? 127 : b;
                for (uint8_t& b : sc) b = b > 127 ? 127 : b;
                if (sc[kScByteSource] > kMaxTracks) sc[kScByteSource] = 0;
                sc[kScByteSync] = sc[kScByteSync] ? 1 : 0;
                std::memcpy(p.mastering, mg, sizeof mg);
                std::memcpy(p.sidechain, sc, sizeof sc);
            }
        } else if (std::memcmp(tag, "CHOK", 4) == 0) {   // choke groups (SN11)
            uint8_t of[kMaxTracks] = {};
            const int nt = c.u8();
            for (int i = 0; i < nt && c.ok; i++) {
                const uint8_t t = c.u8(), g = c.u8();
                if (c.ok && t < kMaxTracks) of[t] = g <= kChokeGroups ? g : 0;
            }
            if (c.ok) std::memcpy(p.choke_group, of, sizeof of);
        } else if (std::memcmp(tag, "XFAD", 4) == 0) {   // LV38: the tracks' crossfader sides
            const int n = c.u8();
            for (int t = 0; t < n && c.ok; t++) {
                const uint8_t side = c.u8();
                if (c.ok && t < kMaxTracks) p.xf_side[t] = side == 1 || side == 2 ? side : 0;
            }
        } else if (std::memcmp(tag, "XYLY", 4) == 0) {
            read_xy_layouts(c, p);
        } else if (std::memcmp(tag, "MOTN", 4) == 0) {
            const int pat = c.u8(), lane = c.u8(), count = c.u16();
            if (c.ok && pat < kPatternSlots && lane < kMotionLanes)
                for (int k = 0; k < count; k++) {
                    const int s = c.u16();
                    const uint8_t v = c.u8();
                    if (!c.ok) break;
                    if (s < kMotionSlots && !motion_set(p, pat, lane, s, v) && notes) notes->motion_lost = true;
                }
        } else if (std::memcmp(tag, "CHAN", 4) == 0) {
            const uint8_t on = c.u8(), len = c.u8();
            if (c.ok) {
                p.chain_on = on ? 1 : 0;
                p.chain_len = 0;
                for (int i = 0; i < len && c.ok; i++) {
                    const uint8_t pat = c.u8();
                    if (c.ok && pat < kPatternSlots) chain_append(p, pat);
                }
                p.chain_end = kChainEndLoop;
                if (c.ok && c.at < c.n) {
                    const uint8_t end = c.u8();
                    if (c.ok && end < kChainEnds) p.chain_end = end;
                }
            }
        }
        r.at = next;
    }
    // No END: the file was cut short (power loss, a short read). Reject it so the loader falls back
    // to the .bak instead of opening a project with patterns missing and saving over the backup.
    return false;
}

namespace {
int g_fault = 0;
// True when the injected fault is due at `step`: the caller returns at once, as at a power cut.
bool crash_at(int step) {
    if (g_fault != step) return false;
    g_fault = 0;
    return true;
}
bool write_all(int fd, const uint8_t* p, size_t n) {
    while (n > 0) {
        const ssize_t k = ::write(fd, p, n);
        if (k < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        p += k;
        n -= size_t(k);
    }
    return true;
}
void fsync_dir_of(const char* path) {
    char dir[512];
    std::snprintf(dir, sizeof dir, "%s", path);
    char* slash = std::strrchr(dir, '/');
    if (slash == nullptr) std::snprintf(dir, sizeof dir, ".");
    else if (slash == dir) slash[1] = 0;
    else *slash = 0;
    const int fd = ::open(dir, O_RDONLY | O_DIRECTORY);
    if (fd < 0) return;
    ::fsync(fd);   // exFAT on Linux may refuse a directory fsync; the renames are still ordered
    ::close(fd);
}
}  // namespace

void file_fault_inject(int step) { g_fault = step; }

bool file_write_atomic(const char* path, const uint8_t* data, size_t n, bool keep_bak) {
    char tmp[512], bak[512];
    if (std::snprintf(tmp, sizeof tmp, "%s.tmp", path) >= int(sizeof tmp)) return false;
    if (std::snprintf(bak, sizeof bak, "%s.bak", path) >= int(sizeof bak)) return false;
    if (crash_at(1)) return false;
    const int fd = ::open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;
    if (g_fault == 2) {   // power cut mid-write: half the bytes reach the file
        g_fault = 0;
        write_all(fd, data, n / 2);
        ::close(fd);
        return false;
    }
    bool ok = write_all(fd, data, n);
    if (crash_at(3)) { ::close(fd); return false; }
    ok = ok && ::fsync(fd) == 0;
    ok = ::close(fd) == 0 && ok;
    if (!ok) {
        ::unlink(tmp);
        return false;
    }
    if (crash_at(4)) return false;
    if (keep_bak && ::access(path, F_OK) == 0 && ::rename(path, bak) != 0) {
        ::unlink(tmp);
        return false;
    }
    if (crash_at(5)) return false;
    if (::rename(tmp, path) != 0) return false;
    if (crash_at(6)) return false;
    fsync_dir_of(path);
    return true;
}

size_t file_read(const char* path, uint8_t* buf, size_t cap) {
    FILE* f = std::fopen(path, "rb");
    if (f == nullptr) return 0;
    const size_t n = std::fread(buf, 1, cap, f);
    std::fclose(f);
    return n >= cap ? 0 : n;
}

bool project_save_file(const Project& p, const char* path, uint8_t* scratch, size_t cap) {
    const size_t n = project_write(p, scratch, cap);
    if (n == 0) return false;
    return file_write_atomic(path, scratch, n, true);
}

bool project_load_file(Project& p, const char* path, uint8_t* scratch, size_t cap, bool* from_bak,
                       ProjectReadNotes* notes) {
    if (from_bak) *from_bak = false;
    size_t n = file_read(path, scratch, cap);
    if (n > 0 && project_read(p, scratch, n, notes)) return true;
    char bak[512];
    if (std::snprintf(bak, sizeof bak, "%s.bak", path) >= int(sizeof bak)) return false;
    n = file_read(bak, scratch, cap);
    if (n == 0 || !project_read(p, scratch, n, notes)) return false;
    if (from_bak) *from_bak = true;
    return true;
}

bool project_name_valid(const char* name) {
    if (name == nullptr) return false;
    const size_t n = std::strlen(name);
    if (n == 0 || n >= size_t(kProjectNameLen)) return false;
    if (name[0] == ' ' || name[0] == '.' || name[n - 1] == ' ' || name[n - 1] == '.') return false;
    for (size_t i = 0; i < n; i++) {
        const char c = name[i];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                        std::strchr(" -_.()+&!#", c) != nullptr;
        if (!ok) return false;
    }
    // Windows device names, also with an extension ("CON.kern"): the card is read on desktops.
    char up[8] = {};
    size_t k = 0;
    while (k < n && k < 7 && name[k] != '.') {
        const char c = name[k];
        up[k] = c >= 'a' && c <= 'z' ? char(c - 32) : c;
        k++;
    }
    if (k < n && name[k] != '.') return true;   // longer than any device name
    static const char* const kDev[] = {"CON", "PRN", "AUX", "NUL"};
    for (const char* d : kDev)
        if (std::strcmp(up, d) == 0) return false;
    if (k == 4 && (std::memcmp(up, "COM", 3) == 0 || std::memcmp(up, "LPT", 3) == 0) && up[3] >= '1' && up[3] <= '9')
        return false;
    return true;
}

}  // namespace kern
