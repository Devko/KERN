// Autosave-only metadata. Stored in the same atomic commit as the project, never a sidecar.
// Saved projects keep their existing encoding. All work here belongs to the storage thread.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include "../core/projfile.hpp"

namespace kern::recovery {
struct Snapshot {
    uint64_t identity = 0, generation = 0;
    uint64_t baseline = 0;
    bool dirty = false;
    char name[kProjectNameLen] = {};
};
constexpr size_t kPayload = 1 + 8 + 8 + 1 + kProjectNameLen + 8 + 4;
constexpr size_t kChunk = 8 + kPayload;
inline uint64_t get(const uint8_t* b, int n) {
    uint64_t v = 0;
    for (int i = 0; i < n; ++i) v |= uint64_t(b[i]) << (8 * i);
    return v;
}
inline void put(uint8_t* b, uint64_t v, int n) {
    for (int i = 0; i < n; ++i) b[i] = uint8_t(v >> (8 * i));
}
inline uint32_t checksum(const uint8_t* b, size_t n) {
    uint32_t crc = ~uint32_t(0);
    for (size_t i = 0; i < n; ++i) {
        crc ^= b[i];
        for (int j = 0; j < 8; ++j) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
inline size_t append(uint8_t* b, size_t n, size_t cap, const Snapshot& s) {
    if (n < 8 || n + kChunk >= cap || std::memcmp(b + n - 8, "END \0\0\0\0", 8)) return 0;
    uint8_t* c = b + n - 8;
    std::memcpy(c, "ASV1", 4);
    put(c + 4, kPayload, 4);
    c[8] = 1;
    put(c + 9, s.identity, 8);
    put(c + 17, s.generation, 8);
    c[25] = s.dirty ? 1 : 0;
    std::memcpy(c + 26, s.name, kProjectNameLen);
    put(c + 26 + kProjectNameLen, s.baseline, 8);
    const size_t crc_at = n - 8 + kChunk - 4;
    put(b + crc_at, checksum(b, crc_at), 4);
    std::memcpy(c + kChunk, "END \0\0\0\0", 8);
    return n + kChunk;
}
inline bool read(const uint8_t* b, size_t n, Snapshot& s) {
    if (n < 12 + kChunk + 8 || std::memcmp(b, "KERNPROJ", 8) ||
        std::memcmp(b + n - 8, "END \0\0\0\0", 8)) return false;
    const uint8_t* c = b + n - 8 - kChunk;
    if (std::memcmp(c, "ASV1", 4) || get(c + 4, 4) != kPayload || c[8] != 1 || c[25] > 1 ||
        c[26 + kProjectNameLen - 1] != 0 || get(b + n - 12, 4) != checksum(b, n - 12)) return false;
    s.identity = get(c + 9, 8);
    s.generation = get(c + 17, 8);
    s.dirty = c[25] != 0;
    std::memcpy(s.name, c + 26, kProjectNameLen);
    s.baseline = get(c + 26 + kProjectNameLen, 8);
    return s.identity != 0 && s.generation != 0 && (!s.name[0] || project_name_valid(s.name));
}
// Update a validated snapshot's display/restore name after an authenticated project rename.
inline void rename_snapshot(uint8_t* b, size_t n, const char* name) {
    std::memcpy(b + n - 8 - kChunk + 26, name, kProjectNameLen);
    put(b + n - 12, checksum(b, n - 12), 4);
}
// Every explicit named save has a new revision, even if its musical bytes are unchanged.
inline size_t append_revision(uint8_t* b, size_t n, size_t cap, uint64_t revision) {
    if (!revision || n < 8 || n + 16 >= cap || std::memcmp(b + n - 8, "END \0\0\0\0", 8)) return 0;
    uint8_t* c = b + n - 8;
    std::memcpy(c, "RVID", 4);
    put(c + 4, 8, 4);
    put(c + 8, revision, 8);
    std::memcpy(c + 16, "END \0\0\0\0", 8);
    return n + 16;
}
inline uint64_t saved_revision(const uint8_t* b, size_t n) {
    if (n >= 36 && !std::memcmp(b + n - 24, "RVID\x08\0\0\0", 8))
        return get(b + n - 16, 8);
    // Existing project files remain readable without rewriting them. Future explicit saves
    // receive RVID; content/size identifies the pre-token baseline in the meantime.
    return uint64_t(checksum(b, n)) << 32 | uint32_t(n);
}
}  // namespace kern::recovery
