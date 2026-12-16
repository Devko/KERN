// KERN-DATA/Kits/01.kit ... 32.kit. All numbers are bytes except the LE checksum.
// KERNKIT, version, counted program path, zero or more (note, PadVoice,
// XpadShape, lo, counted replacement path), FNV-1a checksum over preceding bytes.
#include "kit_file.hpp"
#include <cstdio>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace kern {
namespace {
constexpr int dirflags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
constexpr size_t maxBytes = 19 + kSamplePathLen + 129 * (1 + 7 + XpadShape::fields + 1 + kSamplePathLen) + 4;
constexpr uint8_t header[] = {'K', 'E', 'R', 'N', 'K', 'I', 'T', 1};
static_assert(sizeof(PadVoice) == 7 && sizeof(XpadShape) == 10);

struct FD {
    int fd;
    ~FD() {
        if (fd >= 0)
            close(fd);
    }
};
int folder(const char* root, bool create) {
    if (!root || !*root)
        return -1;
    FD base{open(root, dirflags)};
    if (base.fd < 0)
        return -1;
    if (create)
        mkdirat(base.fd, "Kits", 0755);
    return openat(base.fd, "Kits", dirflags);
}

bool valid(const char* path, const char* suffix) {
    const size_t n = strnlen(path, kSamplePathLen);
    if (n >= kSamplePathLen || n < 5 || strcasecmp(path + n - 4, suffix))
        return false;
    int part = 0;
    for (const char* start = path; *start;) {
        const char* p = start;
        for (; *p && *p != '/'; ++p)
            if (*p == '\\' || *p == ':' || static_cast<unsigned char>(*p) < 32)
                return false;
        if (start == p || *start == '.')
            return false;
        if (part == 0 && (p - start != 3 || strncasecmp(start, "USB", 3)))
            return false;
        if (part == 2 && (p - start != 10 || strncasecmp(start, "Expansions", 10)))
            return false;
        ++part;
        start = p + (*p == '/');
    }
    return part >= 5;
}

bool valid_zone(const KitFile::Zone& item) {
    const auto& z = item.zone;
    const size_t n = strnlen(item.path,kSamplePathLen);
    if (n < 5 || n == kSamplePathLen || strcasecmp(item.path+n-4,".wav")) return false;
    bool first = true;
    for (const char* s=item.path; *s; ++s) {
        if (*s == '\\' || *s == ':' || static_cast<unsigned char>(*s)<32 || (first && (*s=='.' || *s=='/')))
            return false;
        first = *s=='/';
    }
    return (z.root<=127 || z.root==kZoneFileRoot) && z.key_lo<=z.key_hi && z.key_hi<=127 &&
           z.vel_lo<=z.vel_hi && z.vel_hi<=127;
}

bool valid_hit(int note, const KitFile::Hit& hit) {
    if (hit.active != 1 || hit.lo > 127 || (hit.lo && note == 128))
        return false;
    if (hit.lo ? !valid(hit.path, ".wav") : hit.path[0] != 0)
        return false;
    const auto& p = hit.pad;
    if (p.tune < -24 || p.tune > 24 || p.fine < -50 || p.fine > 50 || p.level < -24 || p.level > 12 || p.pan < -63 ||
        p.pan > 63 || p.decay > 127 || p.start > 127 || (p.flags & kPadChokeMask) > 8 || p.flags > 63)
        return false;
    for (int f = 0; f < XpadShape::fields; ++f)
        if (hit.shape.get(f) > XpadShape::limit(f))
            return false;
    return true;
}

uint32_t checksum(const uint8_t* b, size_t n) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < n; ++i)
        hash = (hash ^ b[i]) * 16777619u;
    return hash;
}

bool decode(const uint8_t* b, size_t size, KitFile& out) {
    if (size < sizeof header + 5 || std::memcmp(b, header, 7) || (b[7]!=1 && b[7]!=2))
        return false;
    const size_t end = size - 4;
    uint32_t sum = checksum(b, end);
    for (int i = 0; i < 4; i++)
        if (b[end + i] != uint8_t(sum >> (i * 8)))
            return false;
    size_t pos = sizeof header;
    auto read_path = [&](char* path) {
        if (pos >= end)
            return false;
        const size_t n = b[pos++];
        if (n >= kSamplePathLen || n > end - pos || std::memchr(b + pos, 0, n))
            return false;
        std::memcpy(path, b + pos, n);
        pos += n;
        return true;
    };
    KitFile kit{};
    if (b[7] == 2) {
        if (pos == end) return false;
        kit.count = b[pos++];
        if (kit.count > kSampleZones) return false;
        if (kit.count) {
            for (int i=0;i<kit.count;++i) {
                auto& item = kit.zones[i];
                if (!read_path(item.path) || end-pos < 5) return false;
                item.zone = kZoneDefault;
                auto& z = item.zone;
                z.root=b[pos++]; z.key_lo=b[pos++]; z.key_hi=b[pos++];
                z.vel_lo=b[pos++]; z.vel_hi=b[pos++];
                if (!valid_zone(item)) return false;
            }
            if (pos!=end) return false;
            out=kit;
            return true;
        }
        if (end-pos < KeyPerformance::fields) return false;
        for (int f=0;f<KeyPerformance::fields;++f) {
            int value=b[pos++];
            if (value>KeyPerformance::limit(f)) return false;
            kit.performance.set(f,value);
        }
    }
    if (!read_path(kit.program) || !valid(kit.program, ".xpm"))
        return false;
    while (pos < end) {
        const int note = b[pos++];
        if (note > 128 || kit.hits[note].active || end - pos < sizeof(PadVoice) + sizeof(XpadShape) + 2)
            return false;
        auto& hit = kit.hits[note];
        hit.active = 1;
        std::memcpy(&hit.pad, b + pos, sizeof hit.pad);
        pos += sizeof hit.pad;
        std::memcpy(&hit.shape, b + pos, sizeof hit.shape);
        pos += sizeof hit.shape;
        hit.lo = b[pos++];
        if (!read_path(hit.path) || !valid_hit(note, hit))
            return false;
    }
    out = kit;
    return true;
}
} // namespace

bool kit_save(const char* dir, int slot, const KitFile& kit) {
    if (slot < 1 || slot > 32 || kit.count > kSampleZones || (!kit.count && !valid(kit.program, ".xpm")))
        return false;
    std::vector<uint8_t> bytes(header, header + sizeof header);
    bytes.reserve(maxBytes);
    auto append = [&](const void* src, size_t n) {
        auto b = static_cast<const uint8_t*>(src);
        bytes.insert(bytes.end(), b, b + n);
    };
    auto path = [&](const char* p) {
        const size_t n = std::strlen(p);
        bytes.push_back(uint8_t(n));
        append(p, n);
    };
    bytes[7]=2;
    bytes.push_back(kit.count);
    for (int i=0;i<kit.count;++i) {
        const auto& item = kit.zones[i];
        if (!valid_zone(item)) return false;
        path(item.path);
        const auto& z=item.zone;
        bytes.insert(bytes.end(), {z.root,z.key_lo,z.key_hi,z.vel_lo,z.vel_hi});
    }
    if (!kit.count) {
        for (int f=0;f<KeyPerformance::fields;++f) {
            if (kit.performance.get(f)>KeyPerformance::limit(f)) return false;
            bytes.push_back(uint8_t(kit.performance.get(f)));
        }
        path(kit.program);
    }
    for (int i = 0; !kit.count && i < 129; i++) {
        const auto& h = kit.hits[i];
        if (!h.active)
            continue;
        if (!valid_hit(i, h))
            return false;
        bytes.push_back(uint8_t(i));
        append(&h.pad, sizeof h.pad);
        append(&h.shape, sizeof h.shape);
        bytes.push_back(h.lo);
        path(h.path);
    }
    uint32_t sum = checksum(bytes.data(), bytes.size());
    for (int i = 0; i < 4; i++)
        bytes.push_back(uint8_t(sum >> (8 * i)));

    FD d{folder(dir, true)};
    if (d.fd < 0)
        return false;
    char name[16], tmp[16];
    std::snprintf(name, sizeof name, "%02d.kit", slot);
    std::snprintf(tmp, sizeof tmp, "%02d.tmp", slot);
    unlinkat(d.fd, tmp, 0);
    int fd = openat(d.fd, tmp, O_WRONLY | O_CREAT | O_CLOEXEC | O_EXCL | O_NOFOLLOW, 0644);
    if (fd < 0)
        return false;
    bool ok = write(fd, bytes.data(), bytes.size()) == ssize_t(bytes.size()) && fsync(fd) == 0;
    ok = close(fd) == 0 && ok;
    ok = ok && renameat(d.fd, tmp, d.fd, name) == 0;
    if (!ok)
        unlinkat(d.fd, tmp, 0);
    else
        fsync(d.fd);
    return ok;
}

bool kit_load(const char* dir, int slot, KitFile& out) {
    if (slot < 1 || slot > 32)
        return false;
    FD d{folder(dir, false)};
    if (d.fd < 0)
        return false;
    char name[16];
    std::snprintf(name, sizeof name, "%02d.kit", slot);
    FD file{openat(d.fd, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
    struct stat st{};
    if (file.fd < 0 || fstat(file.fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > off_t(maxBytes))
        return false;
    std::vector<uint8_t> bytes(size_t(st.st_size));
    return read(file.fd, bytes.data(), bytes.size()) == st.st_size && decode(bytes.data(), bytes.size(), out);
}

void kit_names(const char* dir, char names[32][32]) {
    std::memset(names, 0, 32 * 32);
    KitFile f{};
    for (int slot = 1; slot <= 32; slot++) {
        if (!kit_load(dir, slot, f))
            continue;
        const char* source = f.count ? f.zones[0].path : f.program;
        const char* base = std::strrchr(source,'/');
        base = base ? base+1 : source;
        size_t n = std::strlen(base) - 4;
        if (n > 31) {
            n = 31;
            while (n && (base[n] & 0xc0) == 0x80)
                --n;
        }
        std::memcpy(names[slot - 1], base, n);
    }
}
} // namespace kern
