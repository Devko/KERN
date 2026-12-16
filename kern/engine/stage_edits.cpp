#include "stage_edits.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace kern::stage_edits {
namespace {

constexpr size_t kDateLen = 15; // UTC: yyyymmdd-hhmmss
struct Entry {
    File file;
    char date[kDateLen + 1];
    unsigned ordinal; // several snapshots can be written in one second
};

bool directory(const char* root, char (&out)[512]) {
    const int n = std::snprintf(out, sizeof out, "%s/autosave/stage", root);
    return n > 0 && size_t(n) < sizeof out;
}

bool ensure_dir(const char* path) {
    if (::mkdir(path, 0755) == 0) return true;
    struct stat st{};
    return errno == EEXIST && ::lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

bool digits(const char* p, size_t count) {
    return std::all_of(p, p + count, [](char c) { return c >= '0' && c <= '9'; });
}

bool parse_name(const char* leaf, Entry& entry) {
    const size_t len = std::strlen(leaf);
    if (len < kDateLen + 7 || std::strcmp(leaf + len - 5, ".kern") != 0) return false;
    const char* end = leaf + len - 5;
    entry.ordinal = 0;
    if (size_t(end - leaf) > kDateLen + 6 && end[-5] == '-' && digits(end - 4, 4)) {
        entry.ordinal = unsigned((end[-4] - '0') * 1000 + (end[-3] - '0') * 100 +
                                 (end[-2] - '0') * 10 + (end[-1] - '0'));
        if (!entry.ordinal) return false;
        end -= 5;
    }
    const char* date = end - kDateLen;
    if (date <= leaf + 1 || date[-1] != ' ' || date[8] != '-' ||
        !digits(date, 8) || !digits(date + 9, 6)) return false;
    const size_t name_len = size_t(date - leaf - 1);
    if (name_len >= kProjectNameLen) return false;
    std::memcpy(entry.file.name, leaf, name_len);
    std::memcpy(entry.date, date, kDateLen);
    return project_name_valid(entry.file.name);
}

std::vector<Entry> scan(const char* dir) {
    std::vector<Entry> entries;
    DIR* listing = ::opendir(dir);
    if (!listing) return entries;
    while (const dirent* row = ::readdir(listing)) {
        Entry entry{};
        if (!parse_name(row->d_name, entry)) continue;
        char* path = entry.file.path;
        const int n = std::snprintf(path, sizeof entry.file.path, "%s/%s", dir, row->d_name);
        if (n <= 0 || size_t(n) >= sizeof entry.file.path) continue;
        struct stat st{};
        if (::lstat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || uint64_t(st.st_size) >= kProjectFileMax) continue;
        entry.file.modified = uint32_t(st.st_mtime);
        entry.file.bytes = uint32_t(st.st_size);
        entry.file.device = uint64_t(st.st_dev);
        entry.file.inode = uint64_t(st.st_ino);
        entry.file.modified_ns = int64_t(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec;
        entries.push_back(entry);
    }
    ::closedir(listing);
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        const int date = std::strcmp(a.date, b.date);
        if (date) return date > 0;
        if (a.ordinal != b.ordinal) return a.ordinal > b.ordinal;
        return std::strcmp(a.file.path, b.file.path) > 0;
    });
    return entries;
}

} // namespace

std::vector<File> list(const char* root) {
    std::vector<File> files;
    char dir[512];
    if (!directory(root, dir)) return files;
    for (const Entry& entry : scan(dir)) {
        if (files.size() == kKeep) break;
        files.push_back(entry.file);
    }
    return files;
}

bool unchanged(const File& file) {
    struct stat st{};
    return ::lstat(file.path, &st) == 0 && S_ISREG(st.st_mode) && uint64_t(st.st_dev) == file.device &&
           uint64_t(st.st_ino) == file.inode && st.st_size == file.bytes &&
           int64_t(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec == file.modified_ns;
}

bool discard(const char* root, const File& file) {
    const char* leaf = std::strrchr(file.path, '/');
    if (!leaf || !unchanged(file)) return false;
    char path[512];
    for (int i = 0; i < 1000; ++i) {
        const int n = std::snprintf(path, sizeof path, "%s/Trash/STAGE-%03d-%s", root, i, leaf + 1);
        if (n <= 0 || size_t(n) >= sizeof path) return false;
        struct stat st{};
        if (::lstat(path, &st) == 0) continue;
        return errno == ENOENT && ::rename(file.path, path) == 0;
    }
    return false;
}

bool preserve(const char* root, const char* name, const Project& snapshot, uint8_t* scratch, std::time_t now) {
    char dir[512], autosave[512];
    if (!directory(root, dir)) return false; // the shorter parent path fits as well
    std::snprintf(autosave, sizeof autosave, "%s/autosave", root);
    if (!ensure_dir(autosave) || !ensure_dir(dir)) return false;
    std::tm utc{};
    char date[kDateLen + 1];
    if (!::gmtime_r(&now, &utc) || std::strftime(date, sizeof date, "%Y%m%d-%H%M%S", &utc) != kDateLen) return false;

    // Keep the original display name when it is safe for the card format.
    const char* project = name && project_name_valid(name) ? name : "Untitled";
    unsigned ordinal = 0;
    for (const Entry& entry : scan(dir))
        if (std::strcmp(entry.date, date) == 0) ordinal = std::max(ordinal, entry.ordinal + 1);
    char suffix[6] = {};
    char path[512];
    for (; ordinal <= 9999; ++ordinal) {
        if (ordinal) std::snprintf(suffix, sizeof suffix, "-%04u", ordinal);
        const int n = std::snprintf(path, sizeof path, "%s/%s %s%s.kern", dir, project, date, suffix);
        if (n <= 0 || size_t(n) >= sizeof path) return false;
        struct stat st{};
        if (::lstat(path, &st) != 0) {
            if (errno != ENOENT) return false;
            break;
        }
    }
    if (ordinal > 9999) return false;
    const size_t n = project_write(snapshot, scratch, kProjectFileMax);
    if (!n || !file_write_atomic(path, scratch, n, false)) return false;

    // Never evict a prior recovery copy until its replacement has been committed.
    int retained = 1;    // protect the just-written entry even if the device clock went backwards
    for (const Entry& entry : scan(dir)) {
        if (std::strcmp(entry.file.path, path) == 0) continue;
        if (retained++ < kKeep) continue;
        if (::unlink(entry.file.path) != 0)
            std::fprintf(stderr, "kern-engine: could not prune stage copy %s\n", entry.file.path);
    }
    return true;
}

} // namespace kern::stage_edits
