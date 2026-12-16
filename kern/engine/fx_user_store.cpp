// KERN: the user effect presets. engine/fx_user_store.hpp says what is where.
#include "fx_user_store.hpp"

#include <new>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#include "../core/presets.hpp"
#include "../core/projfile.hpp"

namespace kern {

namespace {

constexpr size_t kTextMax = 512;
constexpr const char* kExt = ".kfx";

void copy_name(char* dst, size_t cap, const char* src) {
    size_t k = 0;
    for (; k + 1 < cap && src[k]; k++) dst[k] = src[k];
    dst[k] = 0;
}

void make_dir(const char* a, const char* b) {
    char p[512];
    std::snprintf(p, sizeof p, "%s/%s", a, b);
    ::mkdir(p, 0755);
}

// A name a user may give: the preset rules, and the 16 characters the list and the OLED hold.
bool name_ok(const char* name) { return preset_name_valid(name) && std::strlen(name) < size_t(kFxPresetNameLen); }

}  // namespace

bool FxUserStore::init(const char* data_dir) {
    copy_name(dir_, sizeof dir_, data_dir);
    lib_ = new (std::nothrow) FxUserLibrary();
    text_ = new (std::nothrow) char[kTextMax];
    return lib_ && text_;
}

FxUserStore::~FxUserStore() {
    delete lib_;
    delete[] text_;
}

bool FxUserStore::file_path(int type, const char* name, char* out, size_t n) const {
    if (type <= 0 || type >= mach::kFxTypes) return false;
    const int k = std::snprintf(out, n, "%s/Presets/FX/%s/%s%s", dir_, mach::fx_desc(type).key, name, kExt);
    return k > 0 && size_t(k) < n;
}

bool FxUserStore::taken(int type, const char* name) const {
    if (type <= 0 || type >= kFxTypesMax) return false;
    for (int i = 0; i < lib_->n[type]; i++)
        if (strcasecmp(lib_->e[type][i].name, name) == 0) return true;
    return false;
}

void FxUserStore::next_free_name(int type, char* out) const {
    const char* base = type > 0 && type < mach::kFxTypes ? mach::fx_desc(type).name : "USER";
    for (int k = 1; k < 1000; k++) {
        char cand[kFxPresetNameLen];
        std::snprintf(cand, sizeof cand, "%.12s %d", base, k);
        if (!taken(type, cand) && name_ok(cand)) {
            copy_name(out, kFxPresetNameLen, cand);
            return;
        }
    }
    copy_name(out, kFxPresetNameLen, "USER");
}

void FxUserStore::scan_type(int type) {
    lib_->n[type] = 0;
    char base[512];
    std::snprintf(base, sizeof base, "%s/Presets/FX/%s", dir_, mach::fx_desc(type).key);
    DIR* d = ::opendir(base);
    if (d == nullptr) return;
    FxUserEntry* user = lib_->e[type];
    int n = 0;
    const size_t ext = std::strlen(kExt);
    while (dirent* de = ::readdir(d)) {
        const char* fn = de->d_name;
        const size_t len = std::strlen(fn);
        if (len <= ext || strcasecmp(fn + len - ext, kExt) != 0 || fn[0] == '.') continue;
        if (n >= kFxUserMax) break;
        char name[kFxPresetNameLen];
        if (len - ext >= sizeof name) continue;
        std::memcpy(name, fn, len - ext);
        name[len - ext] = 0;
        if (!name_ok(name)) continue;
        char path[640];
        std::snprintf(path, sizeof path, "%s/%s", base, fn);
        const size_t got = file_read(path, reinterpret_cast<uint8_t*>(text_), kTextMax);
        mach::FxSlot slot{};
        char inner[kFxPresetNameLen];
        if (got == 0 || !fx_preset_parse(text_, got, slot, inner) || slot.type != uint8_t(type)) continue;
        FxUserEntry& e = user[n++];
        std::memset(&e, 0, sizeof e);
        copy_name(e.name, sizeof e.name, name);   // the file's name is the preset's, as for .kpre
        e.mix = slot.mix;
        std::memcpy(e.p, slot.p, sizeof e.p);
    }
    ::closedir(d);
    for (int i = 1; i < n; i++)   // by name, so the list reads the same on every scan
        for (int k = i; k > 0 && strcasecmp(user[k - 1].name, user[k].name) > 0; k--) {
            const FxUserEntry t = user[k];
            user[k] = user[k - 1];
            user[k - 1] = t;
        }
    lib_->n[type] = uint8_t(n);
}

void FxUserStore::scan() {
    std::memset(lib_->n, 0, sizeof lib_->n);
    for (int t = 1; t < mach::kFxTypes; t++) scan_type(t);
    lib_->gen++;
}

FxUserErr FxUserStore::save(const mach::FxSlot& slot, const char* name, bool overwrite) {
    const int type = slot.type;
    if (type <= 0 || type >= mach::kFxTypes) return FxUserErr::Stale;
    if (!name_ok(name)) return FxUserErr::Name;
    if (!overwrite && taken(type, name)) return FxUserErr::Exists;
    if (!overwrite && lib_->n[type] >= kFxUserMax) return FxUserErr::Full;
    make_dir(dir_, "Presets");
    make_dir(dir_, "Presets/FX");
    char sub[64];
    std::snprintf(sub, sizeof sub, "Presets/FX/%s", mach::fx_desc(type).key);
    make_dir(dir_, sub);
    char path[640];
    if (!file_path(type, name, path, sizeof path)) return FxUserErr::Name;
    const size_t n = fx_preset_write(slot, name, text_, kTextMax);
    if (n == 0 || !file_write_atomic(path, reinterpret_cast<const uint8_t*>(text_), n, false)) return FxUserErr::Io;
    scan();
    return FxUserErr::None;
}

FxUserErr FxUserStore::remove(int type, int index, uint32_t gen) {
    if (gen != lib_->gen || type <= 0 || type >= mach::kFxTypes || index < 0 || index >= lib_->n[type]) return FxUserErr::Stale;
    char from[640];
    if (!file_path(type, lib_->e[type][index].name, from, sizeof from)) return FxUserErr::Name;
    // Moved, never erased: Trash/Presets/FX/<TYPE>/<name> <yyyymmdd-hhmmss>[ k].kfx
    make_dir(dir_, "Trash");
    make_dir(dir_, "Trash/Presets");
    make_dir(dir_, "Trash/Presets/FX");
    char sub[80];
    std::snprintf(sub, sizeof sub, "Trash/Presets/FX/%s", mach::fx_desc(type).key);
    make_dir(dir_, sub);
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::tm tmv{};
    localtime_r(&now, &tmv);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
    for (int k = 1; k < 100; k++) {
        char to[700];
        if (k == 1) std::snprintf(to, sizeof to, "%s/%s/%s %s%s", dir_, sub, lib_->e[type][index].name, stamp, kExt);
        else std::snprintf(to, sizeof to, "%s/%s/%s %s %d%s", dir_, sub, lib_->e[type][index].name, stamp, k, kExt);
        struct stat st;
        if (::stat(to, &st) == 0) continue;
        if (std::rename(from, to) != 0) return FxUserErr::Io;
        scan();
        return FxUserErr::None;
    }
    return FxUserErr::Io;
}

bool fx_user_entry(const FxUserLibrary& L, int type, int index, FxUserEntry& out) {
    if (type <= 0 || type >= kFxTypesMax || index < 0 || index >= L.n[type]) return false;
    out = L.e[type][index];
    return true;
}

}  // namespace kern
