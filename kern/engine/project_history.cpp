#include "project_history.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "recovery.hpp"

namespace kern::project_history {
namespace {

struct Archive {
    uint32_t sequence = 0;
    uint64_t revision = 0;
};

bool directory(const char* primary, char (&out)[512]) {
    const char* slash = std::strrchr(primary, '/');
    if (!slash) return false;
    const int n = std::snprintf(out, sizeof out, "%.*s/Earlier", int(slash - primary), primary);
    return n > 0 && size_t(n) < sizeof out;
}

bool archive_name(char (&out)[48], const Archive& a) {
    return std::snprintf(out, sizeof out, "%010u-%016llx.kern", unsigned(a.sequence),
                         static_cast<unsigned long long>(a.revision)) == 32;
}

bool parse_name(const char* name, Archive& a) {
    unsigned sequence;
    unsigned long long revision;
    int consumed = 0;
    if (std::sscanf(name, "%10u-%16llx.kern%n", &sequence, &revision, &consumed) != 2 ||
        consumed != 32 || name[consumed] != 0 || !sequence || !revision) return false;
    a = {sequence, uint64_t(revision)};
    char canonical[48];
    return archive_name(canonical, a) && std::strcmp(canonical, name) == 0;
}

bool path_for(const char* dir, const Archive& a, char (&out)[512]) {
    char leaf[48];
    if (!archive_name(leaf, a)) return false;
    const int n = std::snprintf(out, sizeof out, "%s/%s", dir, leaf);
    return n > 0 && size_t(n) < sizeof out;
}

bool stat_saved(const char* path, struct stat& st) {
    return ::stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && uint64_t(st.st_size) < kProjectFileMax;
}

// Keep only the newest few keys on the stack. A long or damaged directory does not increase
// memory usage or lead us to remove files outside of the exact archive naming convention.
int newest(const char* dir, Archive* out, int cap) {
    DIR* entries = ::opendir(dir);
    if (!entries) return 0;
    int count = 0;
    while (const dirent* row = ::readdir(entries)) {
        Archive a;
        if (!parse_name(row->d_name, a)) continue;
        int at = 0;
        while (at < count && out[at].sequence > a.sequence) ++at;
        if (at == cap) continue;
        if (count < cap) ++count;
        for (int i = count - 1; i > at; --i) out[i] = out[i - 1];
        out[at] = a;
    }
    ::closedir(entries);
    return count;
}

bool backup(const char* primary, char (&out)[512]) {
    const int n = std::snprintf(out, sizeof out, "%s.bak", primary);
    return n > 0 && size_t(n) < sizeof out;
}

// The writer puts HEAD first. Preview only its fixed prefix on the storage thread.
// Unusual chunk order or a damaged header leaves the date and size as a fallback.
// Restoring always runs the full project reader.
ProjectEarlierCue preview(const char* path, uint32_t size) {
    uint8_t bytes[26];
    const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    const auto n = ::read(fd, bytes, sizeof bytes);
    ::close(fd);
    if (n != sizeof bytes || std::memcmp(bytes, "KERNPROJ", 8) || (!bytes[8] && !bytes[9]) ||
        std::memcmp(bytes + 12, "HEAD", 4)) return {};
    auto u32 = [](const uint8_t* b) {
        return uint32_t(b[0]) | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24);
    };
    const uint32_t len = u32(bytes + 16), raw = u32(bytes + 20);
    float bpm;
    std::memcpy(&bpm, &raw, sizeof bpm);
    if (len < 6 || size < 20 || len > size - 20 || !(bpm >= 30 && bpm <= 300) || bytes[25] >= kPatternSlots)
        return {};
    return {bpm, bytes[25]};
}

void details(File& file, const char* path, const struct stat& st, uint64_t revision, ProjectEarlierCue cue) {
    std::snprintf(file.path, sizeof file.path, "%s", path);
    file.details = {uint32_t(st.st_mtime), uint32_t(st.st_size)};
    file.revision = revision;
    file.cue = cue;
}

}  // namespace

bool read_file(const char* path, Project& p, uint8_t* bytes, size_t& size, ProjectReadNotes* notes) {
    size = file_read(path, bytes, kProjectFileMax);
    return size != 0 && project_read(p, bytes, size, notes);
}

bool matches(const char* path, const uint8_t* bytes, size_t size, uint64_t& revision) {
    constexpr size_t end_size = 8;
    if (size < end_size) return false;
    FILE* file = std::fopen(path, "rb");
    if (!file) return false;
    uint8_t block[4096];
    size_t off = 0;
    const size_t payload = size - end_size;
    for (; off < payload;) {
        const size_t n = std::min(sizeof block, payload - off);
        if (std::fread(block, 1, n, file) != n || std::memcmp(block, bytes + off, n)) break;
        off += n;
    }
    const size_t tail = off == payload ? std::fread(block, 1, 25, file) : 0;
    std::fclose(file);
    if (tail == end_size && !std::memcmp(block, bytes + payload, end_size)) {
        revision = recovery::saved_revision(bytes, size);
        return true;
    }
    if (tail != 24 || std::memcmp(block, "RVID\x08\0\0\0", 8) || std::memcmp(block + 16, bytes + payload, end_size)) return false;
    revision = recovery::get(block + 8, 8);
    return true;
}

void discard_checkpoint(const char* primary, uint64_t revision) {
    if (!revision) return;
    char dir[512], path[512];
    if (!directory(primary, dir)) return;
    Archive recent[kProjectEarlierMax + 1];
    const int count = newest(dir, recent, kProjectEarlierMax + 1);
    for (int i = 0; i < count; ++i)
        if (recent[i].revision == revision && path_for(dir, recent[i], path)) ::unlink(path);
}

bool preserve(const char* primary, Project& scratch, uint8_t* bytes) {
    // Archive an existing emergency backup as well so pre-history projects retain it on their
    // first save. Preserve oldest first, and reuse a prior checkpoint left by an interrupted save.
    char dir[512], bak[512];
    if (!directory(primary, dir) || !backup(primary, bak)) return false;
    const char* paths[] = {bak, primary};
    for (const char* path : paths) {
        struct stat st{};
        size_t size = 0;
        if (!stat_saved(path, st) || !read_file(path, scratch, bytes, size)) continue;
        const uint64_t revision = recovery::saved_revision(bytes, size);
        Archive old[kProjectEarlierMax + 1];
        const int count = newest(dir, old, kProjectEarlierMax + 1);
        bool have = false;
        for (int i = 0; i < count; ++i) have = have || old[i].revision == revision;
        if (have) continue;
        if (::mkdir(dir, 0755) != 0 && errno != EEXIST) return false;
        const uint32_t next = count ? old[0].sequence + 1 : 1;
        char archive[512];
        if (!next || !path_for(dir, {next, revision}, archive) || !file_write_atomic(archive, bytes, size, false)) return false;
        const timespec times[2] = {{0, UTIME_OMIT}, st.st_mtim};
        ::utimensat(AT_FDCWD, archive, times, 0);   // best effort display date, never used for order
    }
    return true;
}

void prune(const char* primary) {
    char dir[512];
    if (!directory(primary, dir)) return;
    Archive keep[kProjectEarlierMax + 1];
    if (newest(dir, keep, kProjectEarlierMax + 1) <= kProjectEarlierMax) return;
    DIR* entries = ::opendir(dir);
    if (!entries) return;
    while (const dirent* row = ::readdir(entries)) {
        Archive a;
        char path[512];
        if (parse_name(row->d_name, a) && a.sequence < keep[kProjectEarlierMax - 1].sequence && path_for(dir, a, path))
            ::unlink(path);
    }
    ::closedir(entries);
}

int list(const char* primary, File (&files)[kProjectEarlierMax], Project& scratch, uint8_t* bytes) {
    char dir[512], bak[512];
    if (!directory(primary, dir) || !backup(primary, bak)) return 0;
    size_t size = 0;
    const uint64_t current = read_file(primary, scratch, bytes, size) ? recovery::saved_revision(bytes, size) : 0;
    uint64_t backup_revision = 0;
    struct stat st{};
    int count = 0;
    if (stat_saved(bak, st) && read_file(bak, scratch, bytes, size)) {
        backup_revision = recovery::saved_revision(bytes, size);
        if (backup_revision != current) details(files[count++], bak, st, backup_revision, {scratch.bpm, scratch.pattern});
    }
    Archive archives[kProjectEarlierMax + 2];
    const int n = newest(dir, archives, kProjectEarlierMax + 2);
    for (int i = 0; i < n && count < kProjectEarlierMax; ++i) {
        const auto& a = archives[i];
        char path[512];
        if (a.revision != current && a.revision != backup_revision && path_for(dir, a, path) && stat_saved(path, st))
            details(files[count++], path, st, a.revision, preview(path, uint32_t(st.st_size)));
    }
    return count;
}
}  // namespace kern::project_history
