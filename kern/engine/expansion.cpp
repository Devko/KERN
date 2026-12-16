// Read-only SM32 program loading. Resolve names in one pack, then publish the whole
// kit at once. A missing or ambiguous sample must never silently change a drum.
#include "expansion.hpp"
#include "samples.hpp"
#include "sample_stream.hpp"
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
SampleLoad read_program(int base, const string& path, Buffer& data, size_t& n) {
    File f(open_path(base, path));
    struct stat st{};
    if (f.fd < 0 || fstat(f.fd, &st) || !S_ISREG(st.st_mode))
        return SampleLoad::NoFile;
    if (st.st_size < 12 || uint64_t(st.st_size) > (2u << 20))
        return SampleLoad::Unsupported;
    n = size_t(st.st_size);
    uint8_t head[12];
    if (read(f.fd, head, sizeof head) != ssize_t(sizeof head))
        return SampleLoad::NoFile;
    {
        size_t i = std::memcmp(head, "\xef\xbb\xbf", 3) ? 0 : 3;
        while (i < sizeof head && head[i] && std::strchr(" \r\n\t", head[i]))
            ++i;
        if (i == sizeof head || head[i] != '<')
            return SampleLoad::Unsupported;
    }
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

// Relink by the complete expansion-relative suffix. Never search by basename.
bool expansion_relink(const char* root, const char* missing, char out[kSamplePathLen]) {
    if (!expansion_path(missing) || !safe(missing) || (!xpm_path(missing) && !wav(missing)))
        return false;
    File base(open(root, dir_flags));
    File existing(open_path(base.fd, missing));
    if (existing.fd >= 0)
        return false; // a missing member isn't a missing program
    const auto suffix = std::strchr(missing + 4, '/');
    int fd = open_path(base.fd, "USB", true);
    if (fd < 0)
        return false;
    DIR* d = fdopendir(fd);
    if (!d) {
        close(fd);
        return false;
    }
    string match;
    for (;;) {
        errno = 0;
        auto e = readdir(d);
        if (!e) {
            if (errno)
                match.clear();
            break;
        }
        if (e->d_name[0] == '.')
            continue;
        string rel = string("USB/") + e->d_name + suffix;
        File found(open_path(base.fd, rel));
        if (found.fd < 0)
            continue;
        if (!match.empty()) {
            match.clear();
            break;
        }
        match = rel;
    }
    closedir(d);
    if (match.empty() || match.size() >= kSamplePathLen)
        return false;
    std::memcpy(out, match.c_str(), match.size() + 1);
    return true;
}

namespace {
// Header-only plan. Recheck each member before decoding from the opened descriptor.
uint64_t estimate_wave(int dir, const string& name) {
    File file(open_path(dir, name));
    WavInfo w;
    uint64_t need = 0;
    return sample_header(file.fd, w, need) == SampleLoad::Ok ? need : 0;
}
} // namespace

struct ExpansionJob {
    string name, pack, dir;
    XpmKit parsed;
    std::vector<string> files;
    size_t next = 0;
    std::unique_ptr<KitStorage> kit;
    double power = 0;
    uint64_t reservation = 0;
    std::shared_ptr<uint64_t> reserved;
    void release() {
        if (reserved) *reserved -= reservation;
        reserved.reset();
    }
    ~ExpansionJob() { release(); }

    SampleLoad plan(const char* root, const char* program, uint64_t& estimate) {
        dir = root;
        name = program;
        File base(open(root, dir_flags));
        Buffer data(nullptr, &std::free);
        size_t n = 0;
        auto err = read_program(base.fd, name, data, n);
        if (err != SampleLoad::Ok)
            return err;
        if (!parse_xpm(string(reinterpret_cast<char*>(data.get()), n), parsed) || parsed.layers.empty())
            return SampleLoad::Unsupported;
        size_t end = name.find('/', name.find('/', 4) + sizeof("/Expansions/") - 1);
        if (end == string::npos)
            return SampleLoad::Unsupported;
        pack = name.substr(0, end);
        File folder(open_path(base.fd, pack, true));
        Index index;
        if (!index.scan(folder.fd, ""))
            return SampleLoad::Unsupported;
        auto prefix = name.substr(end + 1, name.rfind('/') - end);
        kit.reset(new (std::nothrow) KitStorage{});
        if (!kit)
            return SampleLoad::NoMemory;
        kit->keygroup = parsed.keygroup;
        std::map<string, bool> seen;
        estimate = kit->bytes;
        for (auto& layer : parsed.layers) {
            auto rel = index.resolve(layer, prefix);
            if (rel.empty())
                return SampleLoad::NoFile;
            if (seen.emplace(rel, true).second) {
                auto size = estimate_wave(folder.fd, rel);
                if (!size)
                    return SampleLoad::Unsupported;
                estimate += size;
            }
            files.push_back(rel);
        }
        return SampleLoad::Ok;
    }
    SampleLoad decode() {
        File base(open(dir.c_str(), dir_flags));
        const auto& layer = parsed.layers[next];
        if (unsigned(layer.note) >= 128 || kit->notes[layer.note].count >= 4)
            return SampleLoad::Unsupported;
        if (layer.last >= 128 || layer.last < layer.note)
            return SampleLoad::Unsupported;
        const string& rel = files[next];
        if (rel.empty())
            return SampleLoad::NoFile;
        auto [it, fresh] = kit->sounds.try_emplace(pack + "/" + rel);
        SampleData& sound = it->second.data;
        if (fresh) {
            File wave(open_path(base.fd, pack + "/" + rel));
            WavInfo w;
            uint64_t need;
            auto err = sample_header(wave.fd, w, need);
            if (err == SampleLoad::NotWav || (err == SampleLoad::Ok && w.frames < 2))
                return SampleLoad::Unsupported;
            if (err != SampleLoad::Ok)
                return err;
            if (kit->bytes + need > reservation)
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
            if (!sample_decode(wave.fd, w, pcm)) return SampleLoad::NoFile;
            double squares = 0;
            const size_t count = size_t(w.frames) * size_t(w.channels);
            for (size_t i = 0; i < count; ++i)
                squares += double(pcm[i]) * pcm[i];
            sound.rms = float(std::sqrt(squares / double(count)));
            kit->bytes += need;
        }
        const double level = double(sound.rms) * layer.gain;
        power += level * level;
        const int root_note = layer.root >= 0 ? layer.root : sound.root >= 0 ? sound.root : 60;
        for (int key = layer.note; key <= layer.last; ++key) {
            auto& note = kit->notes[key];
            if (note.count >= 4)
                return SampleLoad::Unsupported;
            if (!parsed.keygroup)
                note.pad = layer.pad;
            const float pitch = layer.semis + (layer.track ? float(key - root_note) : 0.f);
            if (std::abs(pitch) > 127.f)
                return SampleLoad::Unsupported;
            note.layers[note.count++] = {&sound,     layer.lo,  layer.hi,  pitch,
                                         layer.gain, layer.pan, layer.env, uint8_t(layer.choke)};
        }

        ++next;
        return SampleLoad::Ok;
    }
};

uint64_t expansion_estimate(const char* root, const char* path) {
    if (!expansion_path(path))
        return 0;
    if (xpm_path(path)) {
        ExpansionJob job;
        uint64_t bytes = 0;
        return job.plan(root, path, bytes) == SampleLoad::Ok ? bytes : 0;
    }
    File d(open(root, dir_flags));
    return wav(path) ? estimate_wave(d.fd, path) : 0;
}

std::shared_ptr<ExpansionJob> SampleStore::prepare(const char* dir, const char* path, SampleLoad& why,
                                                   uint64_t& estimate, bool may_evict) {
    estimate = 0;
    if (!xpm_path(path) || std::strlen(path) >= kSamplePathLen) {
        why = SampleLoad::Unsupported;
        return {};
    }
    if (free_slot() < 0 && may_evict) reclaim(false);
    if (free_slot() < 0) {
        why = SampleLoad::NoSlot;
        return {};
    }
    auto job = std::make_shared<ExpansionJob>();
    why = job->plan(dir, path, estimate);
    if (why != SampleLoad::Ok)
        return {};
    if (may_evict && estimate <= kBudgetBytes && bytes() + estimate > kBudgetBytes)
        reclaim(true);
    if (bytes() + estimate > kBudgetBytes || bytes() + estimate > decode_limit_) {
        why = SampleLoad::OverBudget;
        return {};
    }
    job->reservation = estimate;
    job->reserved = reserved_;
    *reserved_ += estimate;
    return job;
}

int SampleStore::advance(ExpansionJob& job, bool preview, uint8_t& progress, SampleLoad& why) {
    if (job.reserved != reserved_ || !job.kit || job.next >= job.files.size()) {
        why = SampleLoad::Unsupported;
        return -1;
    }
    collect();
    why = job.decode();
    if (why != SampleLoad::Ok)
        return -1;
    progress = uint8_t(1 + 99 * job.next / job.files.size());
    if (job.next < job.files.size())
        return -2;
    const char* name = job.name.c_str();
    if (find(name) >= 0)
        return preview ? audition(job.dir.c_str(), name, why) : acquire(job.dir.c_str(), name, why);
    if (free_slot() < 0) reclaim(false);
    int slot = free_slot();
    if (slot < 0) {
        why = SampleLoad::NoSlot;
        return -1;
    }
    if (job.kit->bytes > job.reservation) {
        why = SampleLoad::OverBudget;
        return -1;
    }
    auto& kit = job.kit;
    // The parent is a program, never expose one child as an editable recording.
    auto d = new (std::nothrow) SampleData{};
    if (!d) {
        why = SampleLoad::NoMemory;
        return -1;
    }
    d->serial = ++serial_;
    d->rms = kit->rms = float(std::sqrt(job.power / double(job.parsed.layers.size())));
    job.release();
    bytes_ += kit->bytes;
    d->kit = kit.release();
    owned_[slot] = d;
    std::snprintf(names_[slot], kSamplePathLen, "%s", name);
    table_.slot[slot].store(d, std::memory_order_seq_cst);
    touch(slot);

    if (preview) {
        aud_slot_ = slot;
        aud_serial_ = d->serial;
    }
    return slot;
}

// Synchronous callers (project load, export) must finish before the project swap.
SampleLoad SampleStore::load_expansion(int slot, const char* dir, const char* name) {
    if (xpm_path(name)) {
        SampleLoad why;
        uint64_t estimate = 0;
        auto job = prepare(dir, name, why, estimate, false);
        if (!job)
            return why;
        uint8_t progress = 0;
        while (advance(*job, false, progress, why) == -2) {
        }
        return why;
    }
    if (!wav(name))
        return SampleLoad::Unsupported;
    File base(open(dir, dir_flags));
    File wave(open_path(base.fd, name));
    if (wave.fd < 0) return SampleLoad::NoFile;
    const auto result = install(slot, nullptr, 0, name, wave.fd);
    return result == SampleLoad::NotWav ? SampleLoad::Unsupported : result;
}
} // namespace kern
