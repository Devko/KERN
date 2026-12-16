#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <cstring>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <vector>
#include <string>
#include "engine/sample_browser.hpp"

#include "core/project_samples.hpp"
#include "core/sample_edit.hpp"
#include "core/projfile.hpp"
#include "core/undo.hpp"
#include "engine/machine_bank.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"
#include "ipc/views.hpp"

using namespace kern;
using namespace kern::test;

namespace {

// A 16-bit mono WAV of `frames` frames at 0.5.
inline std::vector<uint8_t> wav16(int frames) {
    std::vector<uint8_t> b;
    auto u16 = [&](uint32_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); };
    auto u32 = [&](uint32_t v) { u16(v & 0xFFFF); u16(v >> 16); };
    auto id = [&](const char* s) { for (int i = 0; i < 4; i++) b.push_back(uint8_t(s[i])); };
    id("RIFF"); u32(uint32_t(36 + 2 * frames)); id("WAVE");
    id("fmt "); u32(16); u16(1); u16(1); u32(44100); u32(88200); u16(2); u16(16);
    id("data"); u32(uint32_t(2 * frames));
    for (int i = 0; i < frames; i++) u16(uint16_t(16384));
    return b;
}

inline void add_zone(Project& p, int t, const char* path, int root, int lo, int hi) {
    SampleMap& m = p.tracks[t].smap;
    SampleZone z = kZoneDefault;
    const int i = project_sample_add(p, path);
    z.slot = uint8_t(i);
    z.root = uint8_t(root);
    z.key_lo = uint8_t(lo);
    z.key_hi = uint8_t(hi);
    m.zones[m.nzones++] = z;
}

inline void write_file(const char* path, const std::vector<uint8_t>& b) {
    if (std::FILE* f = std::fopen(path, "wb")) {
        std::fwrite(b.data(), 1, b.size(), f);
        std::fclose(f);
    }
}

inline int find_entry(const EngineView& v, const char* name) {
    for (int i = 0; i < v.sample_count; i++)
        if (std::strcmp(v.sample[i].name, name) == 0) return i;
    return -1;
}

}  // namespace
