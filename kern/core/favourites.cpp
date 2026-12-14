// KERN: FAV and RECENT (core/favourites.hpp, docs/concept/14-machines.md §7).
#include "favourites.hpp"

#include <cstdio>
#include <cstring>

#include "machines.hpp"

namespace kern {

namespace {

bool same_name(const char* a, const char* b) {   // as the card: case does not count
    for (int i = 0; i < kPresetNameLen; i++) {
        const char x = a[i] >= 'a' && a[i] <= 'z' ? char(a[i] - 32) : a[i];
        const char y = b[i] >= 'a' && b[i] <= 'z' ? char(b[i] - 32) : b[i];
        if (x != y) return false;
        if (x == 0) return true;
    }
    return true;
}

int find_preset(const Favourites& f, int machine, const char* name) {
    for (int i = 0; i < f.npresets; i++)
        if (f.presets[i].machine == machine && same_name(f.presets[i].name, name)) return i;
    return -1;
}

void copy_name(char* dst, const char* src) {
    int k = 0;
    for (; k < kPresetNameLen - 1 && src[k]; k++) dst[k] = src[k];
    for (; k < kPresetNameLen; k++) dst[k] = 0;
}

bool valid_machine(int m) { return m >= 0 && m < kMachineCount && m < 64; }

void keep_line(Favourites& f, const char* line, size_t n) {
    if (f.nkept + n + 1 > size_t(kFavKeptMax)) return;   // full: the line is dropped
    std::memcpy(f.kept + f.nkept, line, n);
    f.nkept = uint16_t(f.nkept + n);
    f.kept[f.nkept++] = '\n';
}

// "VA POLY" from a line's value, trailing spaces and a CR cut; false when empty or too long.
bool take(const char* s, size_t n, char* out, size_t cap) {
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\r' || s[n - 1] == '\t')) n--;
    while (n > 0 && (*s == ' ' || *s == '\t')) s++, n--;
    if (n == 0 || n >= cap) return false;
    std::memcpy(out, s, n);
    out[n] = 0;
    return true;
}

}  // namespace

void favourites_clear(Favourites& f) {
    std::memset(&f, 0, sizeof f);
    std::memset(f.recent, kRecentNone, sizeof f.recent);
}

bool fav_machine(const Favourites& f, int machine) {
    return valid_machine(machine) && (f.machines >> machine & 1u) != 0;
}

bool fav_toggle_machine(Favourites& f, int machine) {
    if (!valid_machine(machine)) return false;
    f.machines ^= 1ull << machine;
    return fav_machine(f, machine);
}

bool fav_preset(const Favourites& f, int machine, const char* name) {
    return name && name[0] && find_preset(f, machine, name) >= 0;
}

int fav_toggle_preset(Favourites& f, int machine, const char* name) {
    if (!valid_machine(machine) || !name || !name[0]) return 0;
    const int i = find_preset(f, machine, name);
    if (i >= 0) {
        for (int k = i; k + 1 < f.npresets; k++) f.presets[k] = f.presets[k + 1];
        f.npresets--;
        std::memset(&f.presets[f.npresets], 0, sizeof f.presets[0]);
        return 0;
    }
    if (f.npresets >= kFavPresetsMax) return -1;
    FavPreset& p = f.presets[f.npresets++];
    p.machine = uint8_t(machine);
    copy_name(p.name, name);
    return 1;
}

bool fav_any_preset(const Favourites& f, int machine) {
    for (int i = 0; i < f.npresets; i++)
        if (f.presets[i].machine == machine) return true;
    return false;
}

bool fav_rename_preset(Favourites& f, int machine, const char* from, const char* to) {
    const int i = find_preset(f, machine, from);
    if (i < 0) return false;
    copy_name(f.presets[i].name, to);
    return true;
}

bool fav_remove_preset(Favourites& f, int machine, const char* name) {
    if (find_preset(f, machine, name) < 0) return false;
    fav_toggle_preset(f, machine, name);
    return true;
}

bool fav_recent_touch(Favourites& f, int machine) {
    if (!valid_machine(machine)) return false;
    if (f.recent[0] == machine) return false;
    int at = kRecentMax - 1;   // where it was, else the last slot (dropped off the end)
    for (int i = 1; i < kRecentMax; i++)
        if (f.recent[i] == machine) { at = i; break; }
    for (int i = at; i > 0; i--) f.recent[i] = f.recent[i - 1];
    f.recent[0] = uint8_t(machine);
    return true;
}

int fav_recent_count(const Favourites& f) {
    int n = 0;
    while (n < kRecentMax && f.recent[n] != kRecentNone) n++;
    return n;
}

void favourites_parse(Favourites& f, const char* text, size_t n) {
    favourites_clear(f);
    int nrecent = 0;
    size_t i = 0;
    while (i < n) {
        size_t e = i;
        while (e < n && text[e] != '\n') e++;
        const char* line = text + i;
        const size_t len = e - i;
        i = e + 1;
        char key[kMachineKeyLen + 1], name[kPresetNameLen + 1];
        auto word = [&](const char* w) {
            const size_t wl = std::strlen(w);
            return len > wl && std::strncmp(line, w, wl) == 0 && line[wl] == ' ';
        };
        if (word("MACHINE") || word("RECENT")) {
            const bool recent = line[0] == 'R';
            const size_t wl = recent ? 6 : 7;
            if (!take(line + wl, len - wl, key, kMachineKeyLen)) continue;
            const MachineDesc* d = machine_by_key(key);
            if (!d) {
                if (!recent) keep_line(f, line, len);   // RECENT of a machine this build lacks: dropped
                continue;
            }
            if (!recent) f.machines |= 1ull << int(d->id);
            else if (nrecent < kRecentMax) {
                bool seen = false;
                for (int k = 0; k < nrecent; k++) seen |= f.recent[k] == uint8_t(d->id);
                if (!seen) f.recent[nrecent++] = uint8_t(d->id);
            }
        } else if (word("PRESET")) {
            const char* v = line + 7;
            const size_t vl = len - 7;
            const char* slash = static_cast<const char*>(std::memchr(v, '/', vl));
            if (!slash) continue;
            if (!take(v, size_t(slash - v), key, kMachineKeyLen)) continue;
            if (!take(slash + 1, vl - size_t(slash + 1 - v), name, kPresetNameLen)) continue;
            const MachineDesc* d = machine_by_key(key);
            if (!d) { keep_line(f, line, len); continue; }
            if (find_preset(f, int(d->id), name) < 0 && f.npresets < kFavPresetsMax) {
                FavPreset& p = f.presets[f.npresets++];
                p.machine = uint8_t(d->id);
                copy_name(p.name, name);
            }
        }
    }
}

size_t favourites_write(const Favourites& f, char* buf, size_t cap) {
    size_t n = 0;
    auto put = [&](const char* fmt, const char* a, const char* b) {
        if (n >= cap) return;
        const int w = b ? std::snprintf(buf + n, cap - n, fmt, a, b) : std::snprintf(buf + n, cap - n, fmt, a);
        n = w < 0 ? cap : n + size_t(w);
    };
    put("%s\n", "# KERN favourites: the browser's FAV and RECENT (docs/concept/14-machines.md 7)", nullptr);
    for (int m = 0; m < kMachineCount && m < 64; m++)
        if (fav_machine(f, m)) put("MACHINE %s\n", machine_desc(MachineId(m)).key, nullptr);
    for (int i = 0; i < f.npresets; i++) {
        char name[kPresetNameLen + 1] = {};
        std::memcpy(name, f.presets[i].name, kPresetNameLen);
        put("PRESET %s/%s\n", machine_desc(MachineId(f.presets[i].machine)).key, name);
    }
    for (int i = 0; i < kRecentMax && f.recent[i] != kRecentNone; i++)
        put("RECENT %s\n", machine_desc(MachineId(f.recent[i])).key, nullptr);
    if (n < cap && f.nkept > 0) {
        if (n + f.nkept >= cap) return 0;
        std::memcpy(buf + n, f.kept, f.nkept);
        n += f.nkept;
    }
    if (n >= cap) return 0;
    buf[n] = 0;
    return n;
}

}  // namespace kern
