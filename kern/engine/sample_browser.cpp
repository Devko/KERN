// KERN: the sample folder list (engine/sample_browser.hpp). Storage thread only.
#include "sample_browser.hpp"
#include "samples.hpp"
#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

namespace kern {

namespace {

bool is_wav(const char* n) {
    const size_t k = std::strlen(n);
    return k > 4 && strcasecmp(n + k - 4, ".wav") == 0;
}

// Browsing an alias could bypass the expansion's read-only policy.
DIR* open_folder(const char* root, const char* rel) {
    if (*rel && !sample_name_ok(rel)) return nullptr;
    constexpr int flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
    int fd = ::open(root, flags);
    char path[kSamplePathLen];
    std::snprintf(path, sizeof path, "%s", rel);
    char* state = nullptr;
    for (char* part = ::strtok_r(path, "/", &state); fd >= 0 && part; part = ::strtok_r(nullptr, "/", &state)) {
        const int next = ::openat(fd, part, flags);
        ::close(fd);
        fd = next;
    }
    if (fd < 0) return nullptr;
    DIR* result = ::fdopendir(fd);
    if (!result) ::close(fd);
    return result;
}

// Folders first, then by name, case ignored.
bool before(const SampleEntry& a, const SampleEntry& b) {
    const bool da = a.flags & kSampleEntryDir, db = b.flags & kSampleEntryDir;
    if (da != db) return da;
    return strcasecmp(a.name, b.name) < 0;
}

}  // namespace

bool sample_list_read(const char* root, const char* rel, SampleListData& out) {
    if (std::strlen(rel) >= size_t(kSamplePathLen)) return false;
    out.count = 0;
    out.more = 0;
    std::snprintf(out.dir, sizeof out.dir, "%s", rel);
    DIR* d = open_folder(root, rel);
    if (d == nullptr) return false;
    while (dirent* de = ::readdir(d)) {
        const char* n = de->d_name;
        if (n[0] == '.') continue;   // hidden, . and ..
        struct stat st;
        if (::fstatat(::dirfd(d), n, &st, AT_SYMLINK_NOFOLLOW)) continue;
        const bool dir = S_ISDIR(st.st_mode);
        if (!dir && !S_ISREG(st.st_mode)) continue;
        char path[kSamplePathLen + 256];
        const int len = std::snprintf(path, sizeof path, "%s%s%s", rel, *rel ? "/" : "", n);
        if (len < 0 || size_t(len) >= sizeof path) continue;
        const bool external = expansion_path(path);
        const bool kit = !dir && external && xpm_path(path);
        if (!dir && !is_wav(n) && !kit) continue;
        if (len >= kSamplePathLen) {
            if (external) out.more = 1;
            continue;
        }
        if (out.count == kSampleListMax) {
            out.more = 1;
            continue;
        }
        SampleEntry& e = out.e[out.count++];
        std::memset(&e, 0, sizeof e);
        std::snprintf(e.name, sizeof e.name, "%s", n);
        e.flags = uint8_t((dir ? kSampleEntryDir : 0) | (external ? kSampleEntryReadOnly : 0) | (kit ? kSampleEntryKit : 0));
    }
    ::closedir(d);
    for (int i = 1; i < out.count; i++)
        for (int j = i; j > 0 && before(out.e[j], out.e[j - 1]); j--) {
            const SampleEntry t = out.e[j];
            out.e[j] = out.e[j - 1];
            out.e[j - 1] = t;
        }
    return true;
}

int sample_folder_wavs(const char* root, const char* rel, char (*names)[kSamplePathLen], int max) {
    SampleListData* l = new SampleListData();
    int n = 0;
    if (sample_list_read(root, rel, *l)) {
        for (int i = 0; i < l->count && n < max; i++)
            if (!(l->e[i].flags & (kSampleEntryDir | kSampleEntryKit))) std::snprintf(names[n++], kSamplePathLen, "%s", l->e[i].name);
    }
    delete l;
    return n;
}

}  // namespace kern
