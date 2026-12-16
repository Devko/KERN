// Read-only SM32 program loading. Resolve names in one pack, then publish the whole
// kit at once. A missing or ambiguous sample must never silently change a drum.
#include "expansion.hpp"
#include "samples.hpp"
#include "xpm.hpp"
#include "../core/wav.hpp"
#include <algorithm>
#include <cstdlib>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <memory>
#include <new>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

namespace kern {
bool expansion_path(const char* name) {
    if (!name || strncasecmp(name, "USB/", 4))
        return false;
    const char* p = std::strchr(name + 4, '/');
    return p && p != name + 4 && !strncasecmp(p, "/Expansions", 11) && (!p[11] || p[11] == '/');
}
bool xpm_path(const char* name) {
    if (!expansion_path(name))
        return false;
    const char* p = std::strchr(name + 4, '/') + 11;
    if (*p != '/' || !std::strchr(p + 1, '/'))
        return false;
    size_t n = std::strlen(name);
    return n > 4 && !strcasecmp(name + n - 4, ".xpm");
}

namespace {
using std::string;
struct File {
    int fd;
    explicit File(int f) : fd(f) {}
    File(const File&) = delete;
    ~File() {
        if (fd >= 0)
            close(fd);
    }
};
constexpr int dir_flags = O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW;
bool safe(const string& path) {
    return path.size() < 2048 && sample_name_ok(path.c_str()) && path.find('\\') == string::npos &&
           path.find(':') == string::npos && path.find("//") == string::npos && path.front() != '.' &&
           path.find("/.") == string::npos && path.back() != '/' && path.find('\0') == string::npos;
}
// Never resolve a symlink, including in an intermediate component. Refuse special files.
int open_path(int base, const string& path, bool directory = false) {
    if (base < 0 || !safe(path))
        return -1;
    int fd = dup(base);
    size_t start = 0;
    for (;;) {
        if (fd < 0)
            return -1;
        size_t slash = path.find('/', start);
        string part = path.substr(start, slash - start);
        bool dir = directory || slash != string::npos;
        struct stat st{};
        int next = -1;
        if (fstatat(fd, part.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0 &&
            (dir ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode))) {
            next = openat(fd, part.c_str(), dir ? dir_flags : O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        }
        close(fd);
        if (slash == string::npos)
            return next;
        start = slash + 1;
        fd = next;
    }
}

using Buffer = std::unique_ptr<uint8_t, decltype(&std::free)>;
SampleLoad read_file(int base, const string& path, bool xml, Buffer& data, size_t& n) {
    File f(open_path(base, path));
    struct stat st{};
    if (f.fd < 0 || fstat(f.fd, &st) || !S_ISREG(st.st_mode))
        return SampleLoad::NoFile;
    if (st.st_size < 12 || uint64_t(st.st_size) > (xml ? 2u << 20 : SampleStore::kBudgetBytes))
        return SampleLoad::Unsupported;
    n = size_t(st.st_size);
    uint8_t head[12];
    if (read(f.fd, head, sizeof head) != ssize_t(sizeof head))
        return SampleLoad::NoFile;
    if (xml) {
        size_t i = std::memcmp(head, "\xef\xbb\xbf", 3) ? 0 : 3;
        while (i < sizeof head && head[i] && std::strchr(" \r\n\t", head[i]))
            ++i;
        if (i == sizeof head || head[i] != '<')
            return SampleLoad::Unsupported;
    } else if (std::memcmp(head, "RIFF", 4) || std::memcmp(head + 8, "WAVE", 4))
        return SampleLoad::Unsupported;
    data.reset(static_cast<uint8_t*>(std::malloc(n)));
    if (!data)
        return SampleLoad::NoMemory;
    std::memcpy(data.get(), head, sizeof head);
    for (size_t pos = sizeof head; pos < n;) {
        ssize_t got = read(f.fd, data.get() + pos, n - pos);
        if (got <= 0)
            return SampleLoad::NoFile;
        pos += size_t(got);
    }
    return SampleLoad::Ok;
}

string lower(string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return s;
}
bool wav(const string& s) {
    return s.size() > 4 && !strcasecmp(s.c_str() + s.size() - 4, ".wav");
}
struct Index {
    std::map<string, string> paths, names;
    int remaining = 32768;
    static void add(std::map<string, string>& table, const string& key, const string& path) {
        auto [it, fresh] = table.emplace(lower(key), path);
        if (!fresh)
            it->second.clear(); // ambiguous
    }
    bool scan(int fd, const string& prefix, int depth = 0) {
        if (fd < 0 || depth > 10)
            return false;
        int copy = dup(fd);
        if (copy < 0)
            return false;
        DIR* d = fdopendir(copy);
        if (!d) {
            close(copy);
            return false;
        }
        bool ok = true;
        while (ok) {
            errno = 0;
            dirent* e = readdir(d);
            if (!e) {
                ok = errno == 0;
                break;
            }
            if (e->d_name[0] == '.')
                continue;
            if (--remaining < 0) {
                ok = false;
                break;
            }
            string rel = prefix + e->d_name;
            struct stat st{};
            if (!safe(rel) || fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW)) {
                ok = false;
                break;
            }
            if (S_ISDIR(st.st_mode)) {
                File child(openat(fd, e->d_name, dir_flags));
                ok = scan(child.fd, rel + "/", depth + 1);
            } else if (S_ISREG(st.st_mode) && wav(rel)) {
                add(paths, rel, rel);
                add(names, e->d_name, rel);
            }
        }
        closedir(d);
        return ok;
    }
    string resolve(const XpmLayer& l, const string& folder) const {
        string ref = l.file.empty() ? l.name : l.file;
        std::replace(ref.begin(), ref.end(), '\\', '/');
        if (!safe(ref))
            return {};
        if (!wav(ref)) {
            if (!l.file.empty())
                return {};
            ref += ".wav";
        }
        ref = lower(ref);
        auto local = paths.find(lower(folder) + ref);
        if (local != paths.end())
            return local->second;
        // A bare sample name doesn't grant precedence to the pack root.
        if (ref.find('/') != string::npos) {
            auto relative = paths.find(ref);
            if (relative != paths.end())
                return relative->second;
        }
        auto it = names.find(ref.substr(ref.rfind('/') + 1));
        return it == names.end() ? string{} : it->second;
    }
};

struct KitStorage : SampleKit {
    struct Sound {
        SampleData data;
        ~Sound() { std::free(const_cast<float*>(data.data)); }
    };
    std::map<string, Sound> sounds;
    uint64_t bytes = sizeof(SampleKit);
};
} // namespace

uint64_t free_kit(const SampleKit* kit) {
    auto children = static_cast<const KitStorage*>(kit);
    auto bytes = children->bytes;
    delete children;
    return bytes;
}

bool expansion_present(const char* root, const char* name, const SampleKit* kit) {
    File dir(open(root, dir_flags));
    File file(open_path(dir.fd, name));
    if (file.fd < 0)
        return false;
    if (kit)
        for (auto& item : static_cast<const KitStorage*>(kit)->sounds) {
            File child(open_path(dir.fd, item.first));
            if (child.fd < 0)
                return false;
        }
    return true;
}

SampleLoad SampleStore::load_expansion(int slot, const char* dir, const char* name) {
    File base(open(dir, dir_flags));
    Buffer data(nullptr, &std::free);
    size_t n = 0;
    bool xml = xpm_path(name);
    if (!xml && !wav(name))
        return SampleLoad::Unsupported;
    auto err = read_file(base.fd, name, xml, data, n);
    if (err != SampleLoad::Ok)
        return err;
    if (!xml)
        return install(slot, data.get(), n, name);

    XpmKit parsed;
    if (!parse_xpm(string(reinterpret_cast<char*>(data.get()), n), parsed) || parsed.layers.empty())
        return SampleLoad::Unsupported;
    data.reset();
    string path(name);
    const auto volume_end = path.find('/', 4);
    const auto pack_start = volume_end + sizeof("/Expansions/") - 1;
    const auto slash = path.find('/', pack_start);
    if (slash == string::npos)
        return SampleLoad::Unsupported;
    string pack = path.substr(0, slash);
    File root(open_path(base.fd, pack, true));
    string folder = path.substr(slash + 1, path.rfind('/') - slash);
    Index index;
    if (!index.scan(root.fd, ""))
        return SampleLoad::Unsupported;
    std::unique_ptr<KitStorage> kit(new (std::nothrow) KitStorage{});
    if (!kit)
        return SampleLoad::NoMemory;
    kit->keygroup = parsed.keygroup;
    double power = 0;
    for (const auto& layer : parsed.layers) {
        if (unsigned(layer.note) >= 128 || kit->notes[layer.note].count >= 4)
            return SampleLoad::Unsupported;
        if (layer.last >= 128 || layer.last < layer.note) return SampleLoad::Unsupported;
        string rel = index.resolve(layer, folder);
        if (rel.empty())
            return SampleLoad::NoFile;
        auto [it, fresh] = kit->sounds.try_emplace(pack + "/" + rel);
        SampleData& sound = it->second.data;
        if (fresh) {
            err = read_file(root.fd, rel, false, data, n);
            if (err != SampleLoad::Ok)
                return err;
            WavInfo w;
            if (!wav_parse(data.get(), n, w) || w.frames < 2)
                return SampleLoad::Unsupported;
            if (uint64_t(w.frames) > uint64_t(w.rate) * kMaxSeconds)
                return SampleLoad::TooLong;
            uint64_t need = uint64_t(w.frames) * w.channels * sizeof(float);
            if (bytes_ + kit->bytes + need > kBudgetBytes)
                return SampleLoad::OverBudget;
            auto pcm = static_cast<float*>(std::malloc(size_t(need)));
            if (!pcm)
                return SampleLoad::NoMemory;
            sound.data = pcm;
            sound.frames = w.frames;
            sound.channels = w.channels;
            sound.rate = w.rate;
            sound.root = w.root_note;
            sound.has_loop = w.has_loop;
            sound.loop_start = w.loop_start;
            sound.loop_end = w.loop_end;
            wav_decode(data.get(), w, pcm);
            double squares = 0;
            const size_t count = size_t(w.frames) * size_t(w.channels);
            for (size_t i = 0; i < count; ++i) squares += double(pcm[i]) * pcm[i];
            sound.rms = float(std::sqrt(squares / double(count)));
            data.reset();
            kit->bytes += need;
        }
        const double level = double(sound.rms) * layer.gain;
        power += level * level;
        const int root_note = layer.root >= 0 ? layer.root : sound.root >= 0 ? sound.root : 60;
        for (int key = layer.note; key <= layer.last; ++key) {
            auto& note = kit->notes[key];
            if (note.count >= 4) return SampleLoad::Unsupported;
            if (!parsed.keygroup) note.pad = layer.pad;
            const float pitch = layer.semis + (layer.track ? float(key - root_note) : 0.f);
            if (std::abs(pitch) > 127.f) return SampleLoad::Unsupported;
            note.layers[note.count++] = {&sound, layer.lo, layer.hi, pitch, layer.gain, layer.pan,
                                         layer.env, uint8_t(layer.choke)};
        }
    }
    // The parent is a program, never expose one child as an editable recording.
    auto d = new (std::nothrow) SampleData{};
    if (!d)
        return SampleLoad::NoMemory;
    d->serial = ++serial_;
    d->rms = kit->rms = float(std::sqrt(power / double(parsed.layers.size())));
    bytes_ += kit->bytes;
    d->kit = kit.release();
    owned_[slot] = d;
    std::snprintf(names_[slot], kSamplePathLen, "%s", name);
    table_.slot[slot].store(d, std::memory_order_seq_cst);
    return SampleLoad::Ok;
}
} // namespace kern
