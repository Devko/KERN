// KERN: the sample folder list (engine/sample_browser.hpp). Storage thread only.
#include "sample_browser.hpp"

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

bool is_dir(const char* root, const char* rel, const char* name) {
    char p[640];
    std::snprintf(p, sizeof p, "%s/%s%s%s", root, rel, rel[0] ? "/" : "", name);
    struct stat st;
    return ::stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

// Folders first, then by name, case ignored.
bool before(const SampleEntry& a, const SampleEntry& b) {
    const bool da = a.flags & kSampleEntryDir, db = b.flags & kSampleEntryDir;
    if (da != db) return da;
    return strcasecmp(a.name, b.name) < 0;
}

}  // namespace

bool sample_list_read(const char* root, const char* rel, SampleListData& out) {
    char p[640];
    std::snprintf(p, sizeof p, "%s/%s", root, rel);
    out.count = 0;
    out.more = 0;
    std::snprintf(out.dir, sizeof out.dir, "%s", rel);
    DIR* d = ::opendir(p);
    if (d == nullptr) return false;
    while (dirent* de = ::readdir(d)) {
        const char* n = de->d_name;
        if (n[0] == '.') continue;   // hidden, . and ..
        if (std::strlen(n) >= size_t(kSampleEntryLen)) continue;   // a name the list cannot show whole
        if (std::strlen(rel) + 1 + std::strlen(n) >= size_t(kSamplePathLen)) continue;   // nor a project store
        const bool dir = is_dir(root, rel, n);
        if (!dir && !is_wav(n)) continue;
        if (out.count == kSampleListMax) {
            out.more = 1;
            continue;
        }
        SampleEntry& e = out.e[out.count++];
        std::memset(&e, 0, sizeof e);
        std::snprintf(e.name, sizeof e.name, "%s", n);
        e.flags = dir ? kSampleEntryDir : 0;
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
            if (!(l->e[i].flags & kSampleEntryDir)) std::snprintf(names[n++], kSamplePathLen, "%s", l->e[i].name);
    }
    delete l;
    return n;
}

}  // namespace kern
