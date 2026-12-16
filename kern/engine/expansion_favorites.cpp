// KERN-DATA only. Files on mounted volumes never receive stars or sidecars.
#include "expansion_index.hpp"
#include "samples.hpp"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace kern {
namespace {
constexpr char name[] = "ExpansionFavourites.txt";
constexpr char tmp[] = "ExpansionFavourites.txt.tmp";
constexpr int dflags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
constexpr int limit = 128;
} // namespace

void ExpansionIndex::load_favorites(const char* root) {
    favorites_.clear();
    data_dir_ = root;
    int dir = open(root, dflags);
    if (dir < 0)
        return;
    int fd = openat(dir, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    close(dir);
    if (fd < 0)
        return;
    struct stat st{};
    char bytes[limit * kSamplePathLen];
    const auto n = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size <= off_t(sizeof bytes)
                       ? read(fd, bytes, sizeof bytes)
                       : -1;
    close(fd);
    if (n < 0 || n != st.st_size)
        return;
    for (int start = 0, i = 0; i < n && favorites_.size() < limit; ++i) {
        if (bytes[i] != '\n')
            continue;
        std::string path(bytes + start, i - start);
        start = i + 1;
        if (path.size() >= kSamplePathLen || path.find('\0') != std::string::npos || !expansion_path(path.c_str()) ||
            !sample_name_ok(path.c_str()))
            continue;
        if (std::find(favorites_.begin(), favorites_.end(), path) == favorites_.end())
            favorites_.push_back(path);
    }
}

bool ExpansionIndex::save_favorites() const {
    // Each line is a relative path, including the volume name. The index supplies
    // all playable rows, so an unavailable favorite never triggers a path read.
    std::string bytes;
    for (const auto& path : favorites_)
        bytes += path + '\n';
    int dir = open(data_dir_.c_str(), dflags);
    if (dir < 0)
        return false;
    unlinkat(dir, tmp, 0);
    int fd = openat(dir, tmp, O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL, 0644);
    if (fd < 0) {
        close(dir);
        return false;
    }
    bool ok = write(fd, bytes.data(), bytes.size()) == ssize_t(bytes.size()) && fsync(fd) == 0;
    ok = close(fd) == 0 && ok;
    ok = ok && renameat(dir, tmp, dir, name) == 0;
    if (!ok)
        unlinkat(dir, tmp, 0);
    else
        fsync(dir);
    close(dir);
    return ok;
}

bool ExpansionIndex::toggle(const char* path) {
    if (!expansion_path(path) || std::strchr(path, '\n') || std::strlen(path) >= kSamplePathLen)
        return false;
    auto before = favorites_;
    auto found = std::find(favorites_.begin(), favorites_.end(), path);
    if (found != favorites_.end())
        favorites_.erase(found);
    else if (favorites_.size() < limit)
        favorites_.emplace_back(path);
    else
        return false;
    if (save_favorites())
        return true;
    favorites_.swap(before);
    return false;
}
} // namespace kern
