// KERN: the preset list and the user preset files. engine/preset_store.hpp says what is where.
#include "preset_store.hpp"

#include <new>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#include "../core/projfile.hpp"

namespace kern {

namespace {

constexpr size_t kTextMax = 4096;
constexpr const char* kExt = ".kpre";

void copy_name(char* dst, size_t cap, const char* src) {
    size_t k = 0;
    for (; k + 1 < cap && src[k]; k++) dst[k] = src[k];
    dst[k] = 0;
}

void mkdirs(const char* a, const char* b, const char* c) {
    char p[512];
    std::snprintf(p, sizeof p, "%s/%s", a, b);
    ::mkdir(p, 0755);
    if (c) {
        std::snprintf(p, sizeof p, "%s/%s/%s", a, b, c);
        ::mkdir(p, 0755);
    }
}

}  // namespace

bool PresetStore::init(const char* data_dir) {
    copy_name(dir_, sizeof dir_, data_dir);
    list_ = new (std::nothrow) PresetListData();
    text_ = new (std::nothrow) char[kTextMax];
    if (!list_ || !text_) return false;
    list_->machine = 255;
    return true;
}

PresetStore::~PresetStore() {
    delete list_;
    delete[] text_;
}

bool PresetStore::file_path(MachineId m, const char* name, char* out, size_t n) const {
    const int k = std::snprintf(out, n, "%s/Presets/%s/%s%s", dir_, preset_folder(m), name, kExt);
    return k > 0 && size_t(k) < n;
}

bool PresetStore::user_taken(const char* name) const {
    for (int i = 0; i < list_->nuser; i++)
        if (strcasecmp(list_->user[i].name, name) == 0) return true;
    return false;
}

void PresetStore::next_free_name(const char* base_in, char* out) const {
    char base[kPresetNameLen];
    copy_name(base, sizeof base, base_in[0] ? base_in : "USER");
    // "ACID 2" counts on from 2.
    int start = 2;
    const size_t n = std::strlen(base);
    size_t sp = n;
    while (sp > 0 && base[sp - 1] >= '0' && base[sp - 1] <= '9') sp--;
    if (sp < n && sp > 0 && base[sp - 1] == ' ') {
        start = std::atoi(base + sp) + 1;
        base[sp - 1] = 0;
    } else if (!base_in[0]) {
        start = 1;
    }
    for (int k = start; k < 1000; k++) {
        char suffix[16];
        std::snprintf(suffix, sizeof suffix, " %d", k);
        const size_t room = size_t(kPresetNameLen) - 1 - std::strlen(suffix);
        char cand[kPresetNameLen];
        std::snprintf(cand, sizeof cand, "%.*s%s", int(room), base, suffix);
        // A trailing space before the number cannot happen; a cut base may end in one.
        if (!user_taken(cand) && preset_name_valid(cand)) {
            copy_name(out, kPresetNameLen, cand);
            return;
        }
    }
    copy_name(out, kPresetNameLen, "USER");
}

int PresetStore::category_of(const char* cat) {
    const char* c = cat[0] ? cat : "USER";
    for (int i = 0; i < list_->ncat; i++)
        if (strcasecmp(list_->cat[i], c) == 0) return i;
    if (list_->ncat < kPresetCategoriesMax) {
        copy_name(list_->cat[list_->ncat], kPresetCatLen, c);
        return list_->ncat++;
    }
    return list_->ncat - 1;
}

void PresetStore::build_list() {
    PresetListData& L = *list_;
    const MachineId m = MachineId(L.machine);
    L.ncat = 0;
    L.count = 0;
    const char* cats[kPresetCategoriesMax];
    const int nc = preset_categories(m, cats, kPresetCategoriesMax);
    for (int i = 0; i < nc; i++) copy_name(L.cat[L.ncat++], kPresetCatLen, cats[i]);
    const int nf = factory_preset_count(m);
    for (int i = 0; i < nf && L.count < kPresetListMax; i++) {
        PresetEntry& e = L.e[L.count++];
        copy_name(e.name, sizeof e.name, factory_preset_name(m, i));
        e.category = uint8_t(category_of(factory_preset_category(m, i)));
        e.flags = 0;
    }
    L.factory = L.count;
    if (L.nuser > kPresetListMax - L.count) L.nuser = uint16_t(kPresetListMax - L.count);
    for (int i = 0; i < L.nuser; i++) {
        PresetEntry& e = L.e[L.count++];
        copy_name(e.name, sizeof e.name, L.user[i].name);
        e.category = uint8_t(category_of(L.user[i].category));
        e.flags = kPresetEntryUser;
    }
    L.gen++;
}

void PresetStore::scan(MachineId m) {
    list_->machine = uint8_t(m);
    int nuser = 0;
    Preset* user = list_->user;
    char base[512];
    std::snprintf(base, sizeof base, "%s/Presets/%s", dir_, preset_folder(m));
    if (DIR* d = ::opendir(base)) {
        while (dirent* de = ::readdir(d)) {
            const char* fn = de->d_name;
            const size_t len = std::strlen(fn);
            const size_t ext = std::strlen(kExt);
            if (len <= ext || strcasecmp(fn + len - ext, kExt) != 0 || fn[0] == '.') continue;
            if (nuser >= kPresetUserMax) break;
            char name[kPresetNameLen];
            if (len - ext >= size_t(kPresetNameLen)) continue;
            std::memcpy(name, fn, len - ext);
            name[len - ext] = 0;
            if (!preset_name_valid(name)) continue;
            char path[640];
            std::snprintf(path, sizeof path, "%s/%s", base, fn);
            const size_t n = file_read(path, reinterpret_cast<uint8_t*>(text_), kTextMax);
            Preset& p = user[nuser];
            if (n == 0 || !preset_read_text(p, m, text_, n)) continue;
            std::memset(p.name, 0, sizeof p.name);
            copy_name(p.name, sizeof p.name, name);
            nuser++;
        }
        ::closedir(d);
    }
    // By name, so the list reads the same on every scan.
    for (int i = 1; i < nuser; i++)
        for (int k = i; k > 0 && strcasecmp(user[k - 1].name, user[k].name) > 0; k--) {
            Preset t = user[k];
            user[k] = user[k - 1];
            user[k - 1] = t;
        }
    list_->nuser = uint16_t(nuser);
    build_list();
}

bool preset_list_get(const PresetListData& L, int index, Preset& out) {
    if (L.machine >= kMachineCount || index < 0 || index >= L.count) return false;
    if (index < L.factory) return factory_preset(MachineId(L.machine), index, out);
    if (index - L.factory >= L.nuser) return false;
    out = L.user[index - L.factory];
    return true;
}

int preset_list_find(const PresetListData& L, const char* name) {
    if (!name || !name[0]) return -1;
    for (int i = L.factory; i < L.count; i++)
        if (std::strncmp(L.e[i].name, name, kPresetNameLen) == 0) return i;
    for (int i = 0; i < L.factory; i++)
        if (std::strncmp(L.e[i].name, name, kPresetNameLen) == 0) return i;
    return -1;
}

PresetErr PresetStore::save(const Preset& p, bool overwrite, int* index_out) {
    const MachineId m = MachineId(p.machine);
    if (m != machine()) return PresetErr::Stale;
    if (!preset_name_valid(p.name)) return PresetErr::Name;
    if (!overwrite && user_taken(p.name)) return PresetErr::Exists;
    if (!overwrite && list_->nuser >= kPresetUserMax) return PresetErr::Full;
    mkdirs(dir_, "Presets", preset_folder(m));
    char path[640];
    if (!file_path(m, p.name, path, sizeof path)) return PresetErr::Name;
    const size_t n = preset_write_text(p, text_, kTextMax);
    if (n == 0 || !file_write_atomic(path, reinterpret_cast<const uint8_t*>(text_), n, false)) return PresetErr::Io;
    char name[kPresetNameLen];
    copy_name(name, sizeof name, p.name);
    scan(m);
    if (index_out) *index_out = preset_list_find(*list_, name);
    return PresetErr::None;
}

PresetErr PresetStore::rename(int index, uint32_t gen, const char* name) {
    const PresetListData& L = *list_;
    if (gen != L.gen || index < 0 || index >= L.count) return PresetErr::Stale;
    if (index < L.factory) return PresetErr::Factory;
    if (!preset_name_valid(name)) return PresetErr::Name;
    const char* old = L.e[index].name;
    if (strcasecmp(old, name) != 0 && user_taken(name)) return PresetErr::Exists;
    const MachineId m = machine();
    char from[640], to[640];
    if (!file_path(m, old, from, sizeof from) || !file_path(m, name, to, sizeof to)) return PresetErr::Name;
    if (std::rename(from, to) != 0) return PresetErr::Io;
    scan(m);
    return PresetErr::None;
}

PresetErr PresetStore::remove(int index, uint32_t gen) {
    const PresetListData& L = *list_;
    if (gen != L.gen || index < 0 || index >= L.count) return PresetErr::Stale;
    if (index < L.factory) return PresetErr::Factory;
    const MachineId m = machine();
    char from[640];
    if (!file_path(m, L.e[index].name, from, sizeof from)) return PresetErr::Name;
    // Moved, never erased: Trash/Presets/<MACHINE>/<name> <yyyymmdd-hhmmss>[ k].kpre
    mkdirs(dir_, "Trash", nullptr);
    mkdirs(dir_, "Trash/Presets", preset_folder(m));
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::tm tmv{};
    localtime_r(&now, &tmv);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
    for (int k = 1; k < 100; k++) {
        char to[700];
        if (k == 1) std::snprintf(to, sizeof to, "%s/Trash/Presets/%s/%s %s%s", dir_, preset_folder(m), L.e[index].name, stamp, kExt);
        else std::snprintf(to, sizeof to, "%s/Trash/Presets/%s/%s %s %d%s", dir_, preset_folder(m), L.e[index].name, stamp, k, kExt);
        struct stat st;
        if (::stat(to, &st) == 0) continue;
        if (std::rename(from, to) != 0) return PresetErr::Io;
        scan(m);
        return PresetErr::None;
    }
    return PresetErr::Io;
}

}  // namespace kern
