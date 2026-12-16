// Entries never leave the storage thread until a complete sorted page is ready.
#include "expansion_index.hpp"
#include "samples.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string_view>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

namespace kern {
namespace {
constexpr int kDir = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;

// Look only for the program kind in the XML header. An assignment still has to
// pass the entire parser. Unrecognized headers do not enter either program list.
int kind(int parent, const char* name) {
    char buf[4096];
    int fd = openat(parent, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return -1;
    struct stat st{};
    using View = std::string_view;
    ssize_t n = -1;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size <= (2 << 20) && read(fd, buf, 12) == 12) {
        View prefix(buf, 12);
        if (prefix.starts_with("\xef\xbb\xbf"))
            prefix.remove_prefix(3);
        const auto first = prefix.find_first_not_of(" \t\r\n");
        if (first != View::npos && prefix[first] == '<') {
            const auto more = read(fd, buf + 12, sizeof buf - 12);
            if (more >= 0)
                n = 12 + more;
        }
    }
    close(fd);
    if (n <= 0)
        return -1;
    View text(buf, size_t(n));
    if (text.starts_with("\xef\xbb\xbf"))
        text.remove_prefix(3);
    constexpr View ws = " \t\r\n";
    auto trim = [&] { text.remove_prefix(std::min(text.size(), text.find_first_not_of(ws))); };
    trim();
    if (text.starts_with("<?xml")) {
        const auto end = text.find("?>");
        if (end == View::npos)
            return -1;
        text.remove_prefix(end + 2);
        trim();
    }
    if (text.starts_with("<MPCVObject>")) {
        text.remove_prefix(12);
        trim();
        if (text.starts_with("<Version>")) {
            const auto end = text.find("</Version>");
            if (end == View::npos)
                return -1;
            text.remove_prefix(end + 10);
            trim();
        }
    }
    if (!text.starts_with("<Program") || text.size() < 9 || ws.find(text[8]) == View::npos)
        return -1;
    text.remove_prefix(8);
    trim();
    if (!text.starts_with("type"))
        return -1;
    text.remove_prefix(4);
    trim();
    if (!text.starts_with('='))
        return -1;
    text.remove_prefix(1);
    trim();
    if (text.starts_with("\"Drum\"") || text.starts_with("'Drum'"))
        return 0;
    if (text.starts_with("\"Keygroup\"") || text.starts_with("'Keygroup'"))
        return 1;
    return -1;
}
// A cache hit skips only the type header. Playback always parses the file afresh.
uint64_t fingerprint(const std::string& path, const struct stat& st) {
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : path)
        hash = (hash ^ c) * 1099511628211ull;
    for (uint64_t n : {uint64_t(st.st_dev), uint64_t(st.st_ino), uint64_t(st.st_size),
                       uint64_t(st.st_mtim.tv_sec), uint64_t(st.st_mtim.tv_nsec)})
        hash = (hash ^ n) * 1099511628211ull;
    return hash & ~uint64_t(1);
}
bool before(const SampleEntry& a, const SampleEntry& b) {
    const int cmp = strcasecmp(a.name, b.name);
    return cmp ? cmp < 0 : std::strcmp(a.name, b.name) < 0;
}
} // namespace

ExpansionIndex::~ExpansionIndex() {
    while (scanning())
        leave();
}

void ExpansionIndex::leave() {
    closedir(stack_.back().dir);
    stack_.pop_back();
}

bool ExpansionIndex::enter(int parent, const char* name, const std::string& path) {
    int fd = openat(parent, name, kDir);
    if (fd < 0)
        return false;
    DIR* dir = fdopendir(fd);
    if (!dir) {
        close(fd);
        return false;
    }
    stack_.push_back({dir, path});
    return true;
}

void ExpansionIndex::begin(const char* root, bool force) {
    cached_ = false;
    prior_.clear();
    current_.clear();
    if (!force)
        load_cache();
    while (scanning())
        leave();
    for (auto& items : rows_)
        items.clear();
    packs_.clear();
    started_ = true;
    unsupported_ = overlong_ = 0;
    remaining_ = 131072;
    int fd = open(root, kDir);
    if (fd < 0)
        return;
    enter(fd, "USB", "USB");
    close(fd);
}

void ExpansionIndex::step() {
    // Limit each idle turn so project saves and interactive requests can interrupt.
    int headers = 8;
    for (int i = 0; i < 48 && headers > 0 && scanning(); ++i) {
        auto& current = stack_.back();
        dirent* item = readdir(current.dir);
        if (!item) {
            leave();
            continue;
        }
        if (--remaining_ < 0) {
            while (scanning())
                leave();
            break;
        }
        const char* name = item->d_name;
        if (*name == '.' || std::strchr(name, '\\') || std::strchr(name, ':'))
            continue;
        if (stack_.size() == 2 && strcasecmp(name, "Expansions"))
            continue;
        const std::string path = current.path + "/" + name;
        int fd = dirfd(current.dir);
        struct stat st{};
        if (fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW))
            continue;
        if (S_ISDIR(st.st_mode)) {
            if (stack_.size() < 14)
                enter(fd, name, path);
            continue;
        }
        if (stack_.size() < 4 || !S_ISREG(st.st_mode))
            continue;
        if (path.size() >= kSamplePathLen) {
            auto* ext = std::strrchr(name, '.');
            if (ext && (!strcasecmp(ext, ".xpm") || !strcasecmp(ext, ".wav")))
                ++overlong_;
            continue;
        }
        int type = 2;
        if (xpm_path(path.c_str())) {
            uint64_t key = fingerprint(path, st);
            auto it = std::lower_bound(prior_.begin(), prior_.end(), key);
            if (it != prior_.end() && (*it >> 1) == (key >> 1)) {
                cached_ = true;
                type = int(*it & 1);
            } else {
                --headers;
                type = kind(fd, name);
            }
            if (type >= 0)
                current_.push_back(key | uint64_t(type));
            if (type < 0) {
                ++unsupported_;
                continue;
            }
        } else {
            auto* ext = std::strrchr(name, '.');
            if (!ext || strcasecmp(ext, ".wav"))
                continue;
        }
        auto& row = rows_[type].emplace_back();
        std::memcpy(row.name, path.c_str(), path.size() + 1);
        row.flags = kSampleEntryReadOnly;
        if (type != 2)
            row.flags |= kSampleEntryKit;
        if (type == 1)
            row.flags |= kSampleEntryKeys;
    }
    if (!scanning()) {
        save_cache();
        for (auto& items : rows_) {
            std::sort(items.begin(), items.end(), before);
            for (const auto& entry : items) {
                std::string_view path(entry.name);
                // Include drive in the key so identically named packs don't mix.
                auto slash = path.find('/', path.find('/', 4) + sizeof("/Expansions/") - 1);
                if (slash == path.npos)
                    continue;
                auto prefix = path.substr(0, slash + 1);
                if (packs_.empty() || prefix != packs_.back())
                    packs_.emplace_back(prefix);
            }
        }
        std::sort(packs_.begin(), packs_.end());
        packs_.erase(std::unique(packs_.begin(), packs_.end()), packs_.end());
        if (!std::binary_search(packs_.begin(), packs_.end(), pack_))
            pack_.clear();
    }
}

void ExpansionIndex::edit(int key) {
    if (!key)
        query_.clear();
    else if (key == 8 && !query_.empty())
        query_.pop_back();
    else if (key >= 32 && key <= 126 && query_.size() + 1 < sizeof(SampleListData::query))
        query_.push_back(char(key));
}

void ExpansionIndex::choose(int delta) {
    if (!delta || packs_.empty()) {
        pack_.clear();
        return;
    }
    int idx = 0;
    if (!pack_.empty())
        idx = int(std::lower_bound(packs_.begin(), packs_.end(), pack_) - packs_.begin()) + 1;
    const int count = int(packs_.size()) + 1;
    idx = (idx + count + (delta < 0 ? -1 : 1)) % count;
    pack_ = idx ? packs_[idx - 1] : std::string{};
}

void ExpansionIndex::remember(const char* path, uint8_t flags) {
    if (!expansion_path(path) || std::strlen(path) >= kSamplePathLen)
        return;
    auto old = std::find_if(recent_.begin(), recent_.end(), [&](auto& r) { return !std::strcmp(r.name, path); });
    if (old != recent_.end())
        recent_.erase(old);
    SampleEntry row{};
    std::snprintf(row.name, sizeof row.name, "%s", path);
    row.flags = flags | kSampleEntryReadOnly;
    recent_.insert(recent_.begin(), row);
    if (recent_.size() > 32)
        recent_.pop_back();
}

void ExpansionIndex::show(SampleListData& out, int filter, int page) const {
    out.dir[0] = 0;
    out.count = out.total = out.page = out.more = 0;
    out.scanning = scanning();
    out.cached = cached_;
    out.unsupported = unsupported_;
    out.overlong = overlong_;
    out.filter = uint8_t(filter);
    std::snprintf(out.query, sizeof out.query, "%s", query_.c_str());
    out.pack_count = uint32_t(packs_.size());
    out.pack_index = 0;
    out.pack[0] = 0;
    if (!pack_.empty() && !packs_.empty()) {
        out.pack_index = uint32_t(std::lower_bound(packs_.begin(), packs_.end(), pack_) - packs_.begin()) + 1;
        auto start = pack_.rfind('/', pack_.size() - 2) + 1;
        auto label = pack_.substr(start, pack_.size() - 1 - start);
        std::snprintf(out.pack, sizeof out.pack, "%s", label.c_str());
    }
    if (scanning() || filter < 4 || filter > 8)
        return;
    Rows saved;
    if (filter == 7)
        for (auto& path : favorites_) {
            SampleEntry row{};
            std::memcpy(row.name, path.c_str(), path.size() + 1);
            for (auto& entries : rows_) {
                auto it = std::lower_bound(entries.begin(), entries.end(), row, before);
                if (it != entries.end() && path == it->name) {
                    saved.push_back(*it);
                    break;
                }
            }
        }
    const auto& items = filter == 8 ? recent_ : filter == 7 ? saved : rows_[filter - 4];
    std::vector<const SampleEntry*> matches;
    const bool filtered = !pack_.empty() || !query_.empty();
    if (filtered)
        for (const auto& row : items) {
            std::string_view path(row.name);
            if (!path.starts_with(pack_))
                continue;
            auto name = path.substr(path.rfind('/') + 1);
            if (!query_.empty()) {
                auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? int(c) + 32 : int(c); };
                auto at = std::search(name.begin(), name.end(), query_.begin(), query_.end(),
                                      [&](char c, char q) { return fold(c) == fold(q); });
                if (at == name.end())
                    continue;
            }
            matches.push_back(&row);
        }
    out.total = uint32_t(filtered ? matches.size() : items.size());
    out.page = uint16_t(std::clamp(page, 0, std::max(0, int(out.total) - 1) / kSampleListMax));
    size_t i = size_t(out.page) * kSampleListMax;
    for (; i < out.total && out.count < kSampleListMax; ++i) {
        auto& dst = out.e[out.count++];
        dst = filtered ? *matches[i] : items[i];
        dst.flags &= ~kSampleEntryFav;
        if (std::find(favorites_.begin(), favorites_.end(), dst.name) != favorites_.end())
            dst.flags |= kSampleEntryFav;
    }
    out.more = i < out.total;
}
} // namespace kern
