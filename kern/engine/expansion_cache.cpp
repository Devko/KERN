// Disposable native-endian catalog of unchanged XML header classifications.
// No sample paths, XML or audio. Discovery always walks the actual volumes.
#include "expansion_index.hpp"
#include <algorithm>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace kern {
namespace {
constexpr char file[] = "ExpansionIndex-v1.cache";
constexpr char tmp[] = "ExpansionIndex-v1.cache.tmp";
constexpr int dflags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
constexpr off_t limit = 131072 * sizeof(uint64_t);
}

void ExpansionIndex::load_cache() {
    int dir = open(data_dir_.c_str(), dflags);
    if (dir < 0)
        return;
    int fd = openat(dir, file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    close(dir);
    if (fd < 0)
        return;
    struct stat st{};
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= limit &&
        !(st.st_size % sizeof(uint64_t))) {
        prior_.resize(st.st_size / sizeof(uint64_t));
        if (read(fd, prior_.data(), st.st_size) != st.st_size || !std::is_sorted(prior_.begin(), prior_.end()))
            prior_.clear();
    }
    close(fd);
}

void ExpansionIndex::save_cache() {
    std::sort(current_.begin(), current_.end());
    if (current_ == prior_ || remaining_ < 0)
        return;
    int dir = open(data_dir_.c_str(), dflags);
    if (dir < 0)
        return;
    unlinkat(dir, tmp, 0);
    int fd = openat(dir, tmp, O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL, 0644);
    if (fd >= 0) {
        size_t bytes = current_.size() * sizeof(uint64_t);
        bool ok = !bytes || write(fd, current_.data(), bytes) == ssize_t(bytes);
        ok = close(fd) == 0 && ok;
        if (!ok || renameat(dir, tmp, dir, file))
            unlinkat(dir, tmp, 0);
    }
    close(dir);
}
} // namespace kern
