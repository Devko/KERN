// KERN: sound presets. core/presets.hpp says what a preset is and what it leaves alone.
#include "presets.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>

#include "machines.hpp"
#include "presets_factory.hpp"
#include "projfile.hpp"

namespace kern {

namespace {

constexpr uint32_t kAll15 = (1u << kPresetParams) - 1u;

bool ieq(const char* a, const char* b, size_t n) {   // a's first n chars equal b, case-insensitive
    for (size_t i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (y == 0) return false;
        if (x >= 'a' && x <= 'z') x = char(x - 'a' + 'A');
        if (y >= 'a' && y <= 'z') y = char(y - 'a' + 'A');
        if (x != y) return false;
    }
    return b[n] == 0;
}

void copy_str(char* out, size_t cap, const char* s, size_t n) {
    size_t k = 0;
    for (; k < n && k + 1 < cap && s[k]; k++) out[k] = s[k];
    out[k] = 0;
}

// A preset's SAMPLE stays below the Samples folder: not absolute, no ".." part (as the storage
// thread's sample_name_ok, which checks again before anything is read).
bool sample_path_ok(const char* s) {
    if (s[0] == 0 || s[0] == '/' || s[0] == '\\') return false;
    for (const char* q = s; *q; q++) {
        const bool start = q == s || q[-1] == '/' || q[-1] == '\\';
        if (start && q[0] == '.' && q[1] == '.' && (q[2] == 0 || q[2] == '/' || q[2] == '\\')) return false;
    }
    return true;
}

// POLYWERK's and SUBWERK's factory lists: preset i is the PRESET knob at i, every other knob at its default.
void werk_preset(MachineId m, int index, int count, const char* name, const char* cat, Preset& out) {
    preset_init(out, m);
    out.params[0] = (float(index) + 0.5f) / float(count);
    copy_str(out.name, sizeof out.name, name, std::strlen(name));
    copy_str(out.category, sizeof out.category, cat, std::strlen(cat));
}

}  // namespace

uint32_t preset_mask(MachineId m) {
    if (int(m) >= kMachineCount) return 0;
    return kAll15 & ~machine_desc(m).preset_skip;   // drums' WIDTH (the mix), HAT's GROUP (the kit)
}

bool voice_byte_allowed(MachineId m, int byte) {
    return byte >= 0 && byte < 64 && ((machine_desc(m).voice.allowed >> byte) & 1u) != 0;
}

uint8_t hidden_byte_default(MachineId m, int byte) {
    const VoiceSpec& v = machine_desc(m).voice;
    for (int k = 0; k < v.ndefaults; k++)
        if (v.defaults[k].byte == byte) return v.defaults[k].value;
    return 0;
}

// --- factory --------------------------------------------------------------------------------
// A machine that brings its own list (PRESET knob machines) or core/presets_factory.cpp's tables.

int factory_preset_count(MachineId m) {
    const PresetSource& src = machine_desc(m).presets;
    return src.count ? src.count() : factory_def_count(m);
}

static_assert(kIndexNameLen == kPresetNameLen && kIndexCatLen == kPresetCatLen, "ipc/catalog.hpp PresetIndex");

bool preset_index_build(PresetIndex& out) {
    std::memset(&out, 0, sizeof out);
    bool all = true;
    for (int m = 0; m < kMachineCount; m++) {
        const int n = factory_preset_count(MachineId(m));
        for (int i = 0; i < n; i++) {
            if (out.count >= kPresetIndexMax) { all = false; break; }
            PresetIndexEntry& e = out.e[out.count++];
            std::snprintf(e.name, sizeof e.name, "%s", factory_preset_name(MachineId(m), i));
            std::snprintf(e.category, sizeof e.category, "%s", factory_preset_category(MachineId(m), i));
            e.machine = uint8_t(m);
            e.index = uint16_t(i);
        }
    }
    out.generation = 1;
    return all;
}

void machine_catalog_presets(MachineCatalog& c) {
    for (int i = 0; i < int(c.count) && i < kMachineCount; i++) {
        const int n = factory_preset_count(MachineId(i));
        c.entries[i].presets = uint16_t(n > 0 ? n : 0);
    }
}

bool factory_preset(MachineId m, int index, Preset& out) {
    if (index < 0 || index >= factory_preset_count(m)) return false;
    const PresetSource& src = machine_desc(m).presets;
    if (src.count) werk_preset(m, index, src.count(), src.name(index), src.category(index), out);
    else if (!factory_def_build(m, index, out)) return false;
    factory_inserts(m, out);
    return true;
}

const char* factory_preset_name(MachineId m, int index) {
    const PresetSource& src = machine_desc(m).presets;
    return src.count ? src.name(index) : factory_def_name(m, index);
}

const char* factory_preset_category(MachineId m, int index) {
    const PresetSource& src = machine_desc(m).presets;
    return src.count ? src.category(index) : factory_def_category(m, index);
}

int preset_categories(MachineId m, const char** out, int max) {
    int n = 0;
    const int count = factory_preset_count(m);
    for (int i = 0; i < count; i++) {
        const char* c = factory_preset_category(m, i);
        if (!c[0]) continue;
        bool seen = false;
        for (int k = 0; k < n && !seen; k++) seen = std::strcmp(out[k], c) == 0;
        if (!seen && n < max) out[n++] = c;
    }
    return n;
}

// --- tracks ---------------------------------------------------------------------------------

void preset_init(Preset& p, MachineId m) {
    std::memset(&p, 0, sizeof p);
    p.machine = uint8_t(m);
    for (int i = 0; i < kPresetParams; i++) p.params[i] = param_def(m, i).def;
    std::snprintf(p.name, sizeof p.name, "INIT");
}

namespace {
// A slot as an insert plays it from a preset: not bypassed, no FEED (that is a return's), a type this
// build has on inserts or OFF.
mach::FxSlot insert_slot(const mach::FxSlot& s) {
    mach::FxSlot o = s;
    o.bypass = 0;
    o.feed = 0;
    if (o.type >= mach::kFxTypes || !(mach::fx_desc(o.type).where & mach::kFxInsert)) o = mach::FxSlot{};
    return o;
}
// Whether `a` (a preset's insert) and `b` (the track's) play alike: OFF is OFF whatever its bytes; else
// the type, MIX and the bytes the type uses, and `b` not bypassed.
bool insert_alike(const mach::FxSlot& a, const mach::FxSlot& b) {
    if (a.type == 0) return b.type == 0;
    if (a.type != b.type || b.bypass || a.mix != b.mix) return false;
    const int n = mach::fx_desc(a.type).nparams;
    for (int i = 0; i < n; i++)
        if (a.p[i] != b.p[i]) return false;
    return true;
}
}  // namespace

void preset_level_trim(Preset& p, int tenths) {
    const MachineId m = MachineId(p.machine);
    if (int(m) >= kMachineCount || tenths == 0) return;
    const float k = std::pow(10.0f, float(tenths) / 400.0f);   // square law: the byte moves by 10^(dB/40)
    const uint32_t mask = preset_mask(m);
    for (int i = 0; i < kPresetParams; i++) {
        if (!((mask >> i) & 1u) || std::strcmp(param_def(m, i).name, "LEVEL") != 0) continue;
        p.params[i] = param_quantize(param_def(m, i), std::fmin(1.0f, p.params[i] * k));
        return;
    }
    if (!voice_byte_allowed(m, 11)) return;
    int v = hidden_byte_default(m, 11);
    for (int j = 0; j < p.nvoice; j++)
        if (p.voice[j].index == 11) v = p.voice[j].value;
    const uint8_t nv = uint8_t(std::min(127, int(float(v) * k + 0.5f)));
    for (int j = 0; j < p.nvoice; j++)
        if (p.voice[j].index == 11) {
            p.voice[j].value = nv;
            return;
        }
    if (p.nvoice < kVoiceBytes) p.voice[p.nvoice++] = VoiceByte{11, nv};
}

namespace {
// The preset as a track gets it with its inserts: the level trim taken (a copy; `p` when there is none).
const Preset& trimmed(const Preset& p, Preset& scratch) {
    if (p.fx_has == 0 || p.fx_trim == 0) return p;
    scratch = p;
    preset_level_trim(scratch, p.fx_trim);
    scratch.fx_trim = 0;
    return scratch;
}
}  // namespace

bool preset_apply(const Preset& p_in, Track& t, bool with_fx) {
    Preset scratch;
    const Preset& p = with_fx ? trimmed(p_in, scratch) : p_in;
    if (p.machine != t.machine) return false;
    if (with_fx)
        for (int k = 0; k < kTrackInserts; k++)
            if ((p.fx_has >> k) & 1u) t.fx[k] = insert_slot(p.fx[k]);
    const MachineId m = MachineId(p.machine);
    const uint32_t mask = preset_mask(m);
    for (int i = 0; i < kPresetParams; i++)
        if ((mask >> i) & 1u) t.params[i] = param_quantize(param_def(m, i), p.params[i]);
    t.nvoice = 0;
    for (int k = 0; k < p.nvoice && k < kVoiceBytes; k++)
        if (voice_byte_allowed(m, p.voice[k].index)) t.voice[t.nvoice++] = p.voice[k];
    for (int k = t.nvoice; k < kVoiceBytes; k++) t.voice[k] = VoiceByte{0, 0};
    std::memset(t.preset, 0, sizeof t.preset);
    copy_str(t.preset, sizeof t.preset, p.name, sizeof p.name);
    return true;
}

void preset_capture(const Track& t, Preset& out) {
    const MachineId m = MachineId(t.machine);
    preset_init(out, m);
    out.name[0] = 0;
    const uint32_t mask = preset_mask(m);
    for (int i = 0; i < kPresetParams; i++)
        if ((mask >> i) & 1u) out.params[i] = t.params[i];
    out.nvoice = 0;
    for (int k = 0; k < t.nvoice && k < kVoiceBytes; k++)
        if (voice_byte_allowed(m, t.voice[k].index)) out.voice[out.nvoice++] = t.voice[k];
    out.fx_has = (1u << kTrackInserts) - 1;
    for (int k = 0; k < kTrackInserts; k++) out.fx[k] = t.fx[k].bypass ? mach::FxSlot{} : insert_slot(t.fx[k]);
}

void preset_capture_samples(const Project& p, int t, Preset& out) {
    out.sample[0] = 0;
    out.pad_has = 0;
    std::memset(out.pad, 0, sizeof out.pad);
    if (t < 0 || t >= p.track_count || !machine_has(MachineId(p.tracks[t].machine), kMachSampleMap)) return;
    const SampleMap& m = p.tracks[t].smap;
    if (MachineId(p.tracks[t].machine) == MachineId::Rack)   // a kit keeps its pads' values (55 section 5)
        for (int z = 0; z < m.nzones; z++) {
            const int n = int(m.zones[z].root) - kRackFirstNote;
            if (n >= 0 && n < kRackPads && !pad_is_default(m.zones[z])) {
                out.pad[n] = m.zones[z].pad;
                out.pad_has = uint16_t(out.pad_has | (1u << n));
            }
        }
    if (m.nzones == 0) return;
    const char* first = m.zones[0].slot < kProjectSamples ? p.sample_path[m.zones[0].slot] : "";
    if (!first[0]) return;
    if (m.nzones == 1) {
        copy_str(out.sample, sizeof out.sample, first, std::strlen(first));
        return;
    }
    const char* slash = std::strrchr(first, '/');
    const size_t dir = slash ? size_t(slash - first) : 0;   // the folder's length; 0: the top
    if (dir == 0) return;                                    // the top of Samples/ is no preset's folder
    for (int z = 1; z < m.nzones; z++) {
        const char* f = m.zones[z].slot < kProjectSamples ? p.sample_path[m.zones[z].slot] : "";
        if (std::strncmp(f, first, dir) != 0 || f[dir] != '/' || std::strchr(f + dir + 1, '/')) return;
    }
    copy_str(out.sample, sizeof out.sample, first, dir);
}

const char* preset_sample_wanted(const Preset& p, bool factory, bool track_has_zones) {
    if (!p.sample[0] || p.machine >= kMachineCount || !machine_has(MachineId(p.machine), kMachSampleMap)) return "";
    if (factory && track_has_zones) return "";
    return p.sample;
}

namespace {
int voice_value(const VoiceByte* v, int n, MachineId m, int byte) {
    for (int k = 0; k < n; k++)
        if (v[k].index == byte) return v[k].value;
    return hidden_byte_default(m, byte);
}
}  // namespace

bool preset_matches(const Preset& p_in, const Track& t, bool with_fx) {
    Preset scratch;
    const Preset& p = with_fx ? trimmed(p_in, scratch) : p_in;
    if (p.machine != t.machine) return false;
    const MachineId m = MachineId(p.machine);
    const uint32_t mask = preset_mask(m);
    for (int i = 0; i < kPresetParams; i++) {
        if (!((mask >> i) & 1u)) continue;
        const ParamDef& d = param_def(m, i);
        if (d.steps) {
            if (param_index(d, p.params[i]) != param_index(d, t.params[i])) return false;
        } else if (std::fabs(p.params[i] - t.params[i]) > 0.5f / 127.0f) {
            return false;
        }
    }
    for (int b = 0; b < 64; b++) {
        if (!voice_byte_allowed(m, b)) continue;
        if (voice_value(p.voice, p.nvoice, m, b) != voice_value(t.voice, t.nvoice, m, b)) return false;
    }
    for (int k = 0; k < kTrackInserts && with_fx; k++)
        if (((p.fx_has >> k) & 1u) && !insert_alike(insert_slot(p.fx[k]), t.fx[k])) return false;
    return true;
}

// --- text -----------------------------------------------------------------------------------

const char* preset_folder(MachineId m) {
    const char* key = machine_desc(m).key;
    return key[0] ? key : "?";
}

bool preset_name_valid(const char* name) {
    if (!name) return false;
    const size_t n = std::strlen(name);
    return n >= 1 && n < size_t(kPresetNameLen) && project_name_valid(name);
}

size_t preset_write_text(const Preset& p_in, char* buf, size_t cap) {
    Preset scratch;
    const Preset& p = trimmed(p_in, scratch);   // the sound as a track gets it: a file has no trim line
    const MachineId m = MachineId(p.machine);
    if (int(m) >= kMachineCount || cap == 0) return 0;
    size_t n = 0;
    bool ok = true;
    auto put = [&](const char* fmt, auto... args) {
        if (!ok) return;
        const int k = std::snprintf(buf + n, cap - n, fmt, args...);
        if (k < 0 || size_t(k) >= cap - n) { ok = false; return; }
        n += size_t(k);
    };
    put("KERN PRESET %d\n", kPresetFileVersion);
    put("MACHINE %s\n", machine_desc(m).key);
    if (p.category[0]) put("CATEGORY %s\n", p.category);
    const uint32_t mask = preset_mask(m);
    for (int i = 0; i < kPresetParams; i++) {
        if (!((mask >> i) & 1u)) continue;
        const ParamDef& d = param_def(m, i);
        if (!d.name[0]) continue;
        if (d.fmt == Fmt::Enum && d.names) put("%s = %s\n", d.name, d.names[param_index(d, p.params[i])]);
        else put("%s = %.5f\n", d.name, double(p.params[i]));
    }
    for (int k = 0; k < p.nvoice && k < kVoiceBytes; k++) put("VOICE %d = %d\n", p.voice[k].index, p.voice[k].value);
    if (p.sample[0] && machine_has(m, kMachSampleMap)) put("SAMPLE = %.*s\n", int(kSamplePathLen - 1), p.sample);
    if (m == MachineId::Rack)
        for (int n = 0; n < kRackPads; n++) {
            if (!((p.pad_has >> n) & 1u)) continue;
            SampleZone z{};
            z.pad = p.pad[n];
            put("PAD %d =", n + 1);
            for (int f = 0; f < kPadFields; f++) put(" %d", pad_field_get(z, f));
            put("%s", "\n");
        }
    for (int k = 0; k < kTrackInserts; k++) {
        if (!((p.fx_has >> k) & 1u)) continue;
        const mach::FxSlot s = insert_slot(p.fx[k]);
        put("INSERT %d = %s\n", k + 1, mach::fx_desc(s.type).key);
        if (s.type == 0) continue;
        put("INSERT %d MIX = %d\n", k + 1, int(s.mix));
        for (int i = 0; i < mach::fx_desc(s.type).nparams; i++) put("INSERT %d P%d = %d\n", k + 1, i, int(s.p[i]));
    }
    return ok ? n : 0;
}

// "1", "1 MIX", "2 P3" (the part of the key after "INSERT ", `n` long) and its value.
static void read_insert(Preset& p, const char* key, size_t n, const char* val) {
    if (n < 1 || key[0] < '1' || key[0] > '0' + kTrackInserts) return;
    const int k = key[0] - '1';
    size_t a = 1;
    while (a < n && key[a] == ' ') a++;
    if (a == n) {   // INSERT k = <type key>
        const size_t vl = std::strlen(val);
        const mach::FxType ty = mach::fx_type_from_key(val, vl);
        if (ty == mach::FxType::count || !(mach::fx_desc(ty).where & mach::kFxInsert)) return;
        mach::fx_slot_set_type(p.fx[k], ty);
        p.fx[k].bypass = 0;
        p.fx[k].feed = 0;
        p.fx_has = uint8_t(p.fx_has | (1u << k));
        return;
    }
    if (!((p.fx_has >> k) & 1u) || p.fx[k].type == 0) return;   // the type line comes first
    char* endp = nullptr;
    const long v = std::strtol(val, &endp, 10);
    if (endp == val || v < 0 || v > 127) return;
    if (n - a == 3 && strncasecmp(key + a, "MIX", 3) == 0) p.fx[k].mix = uint8_t(v);
    else if (n - a == 2 && (key[a] == 'P' || key[a] == 'p') && key[a + 1] >= '0' && key[a + 1] < '0' + mach::kFxParams)
        p.fx[k].p[key[a + 1] - '0'] = uint8_t(v);
}

bool preset_read_text(Preset& p, MachineId m, const char* text, size_t n) {
    if (int(m) >= kMachineCount || !text) return false;
    preset_init(p, m);
    p.name[0] = 0;
    bool header = false, machine_ok = false;
    size_t at = 0;
    while (at < n) {
        size_t end = at;
        while (end < n && text[end] != '\n') end++;
        size_t a = at, b = end;
        at = end + 1;
        while (a < b && (text[a] == ' ' || text[a] == '\t')) a++;
        while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' || text[b - 1] == '\r')) b--;
        if (a == b || text[a] == '#') continue;
        const char* line = text + a;
        const size_t len = b - a;
        if (!header) {
            if (len < 11 || strncasecmp(line, "KERN PRESET", 11) != 0) return false;
            header = true;
            continue;
        }
        if (len > 8 && strncasecmp(line, "MACHINE ", 8) == 0) {
            if (!ieq(line + 8, machine_desc(m).key, len - 8)) return false;
            machine_ok = true;
            continue;
        }
        if (len > 9 && strncasecmp(line, "CATEGORY ", 9) == 0) {
            copy_str(p.category, sizeof p.category, line + 9, len - 9);
            continue;
        }
        // KEY = VALUE
        size_t eq = 0;
        while (eq < len && line[eq] != '=') eq++;
        if (eq == len) continue;
        size_t ke = eq;
        while (ke > 0 && line[ke - 1] == ' ') ke--;
        size_t vs = eq + 1;
        while (vs < len && line[vs] == ' ') vs++;
        if (ke == 6 && strncasecmp(line, "SAMPLE", 6) == 0) {
            char path[kSamplePathLen];
            copy_str(path, sizeof path, line + vs, len - vs);
            if (machine_has(m, kMachSampleMap) && len - vs < sizeof path && sample_path_ok(path))
                std::memcpy(p.sample, path, sizeof p.sample);
            continue;
        }
        if (ke > 4 && strncasecmp(line, "PAD ", 4) == 0) {   // PAD n = TUNE FINE LEVEL PAN DECAY CHOKE PLAY START (55 section 5)
            const int n = std::atoi(line + 4) - 1;
            if (m == MachineId::Rack && n >= 0 && n < kRackPads) {
                SampleZone z{};
                const char* q = line + vs;
                const char* end = line + len;
                for (int f = 0; f < kPadFields; f++) {
                    while (q < end && *q == ' ') q++;
                    if (q >= end) break;
                    char* nx = nullptr;
                    const long v = std::strtol(q, &nx, 10);
                    if (nx == q) break;
                    pad_field_set(z, f, int(v));
                    q = nx;
                }
                p.pad[n] = z.pad;
                p.pad_has = uint16_t(p.pad_has | (1u << n));
            }
            continue;
        }
        char val[32];
        copy_str(val, sizeof val, line + vs, len - vs);
        if (ke >= 8 && strncasecmp(line, "INSERT ", 7) == 0) {
            read_insert(p, line + 7, ke - 7, val);
            continue;
        }
        if (ke > 6 && strncasecmp(line, "VOICE ", 6) == 0) {
            const int byte = std::atoi(line + 6);
            const int v = std::atoi(val);
            if (voice_byte_allowed(m, byte) && v >= 0 && v <= 127 && p.nvoice < kVoiceBytes) {
                bool dup = false;
                for (int k = 0; k < p.nvoice; k++) dup = dup || p.voice[k].index == byte;
                if (!dup) p.voice[p.nvoice++] = VoiceByte{uint8_t(byte), uint8_t(v)};
            }
            continue;
        }
        const uint32_t mask = preset_mask(m);
        for (int i = 0; i < kPresetParams; i++) {
            const ParamDef& d = param_def(m, i);
            if (!((mask >> i) & 1u) || !d.name[0] || !ieq(line, d.name, ke)) continue;
            bool set = false;
            if (d.fmt == Fmt::Enum && d.names) {
                for (int k = 0; k < d.steps && !set; k++) {
                    if (ieq(val, d.names[k], std::strlen(val))) {
                        p.params[i] = param_value_of_index(d, k);
                        set = true;
                    }
                }
            }
            if (!set) {
                char* endp = nullptr;
                const float f = std::strtof(val, &endp);
                if (endp != val && f >= 0.0f && f <= 1.0f) p.params[i] = param_quantize(d, f);
            }
            break;
        }
    }
    return header && machine_ok;
}

}  // namespace kern
