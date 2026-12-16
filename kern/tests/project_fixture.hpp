#pragma once

#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <fcntl.h>
#include <string>
#include <dirent.h>
#include <new>
#include <sys/stat.h>
#include <unistd.h>

#include "core/settings.hpp"
#include "core/songauto.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

uint8_t* g_buf = new uint8_t[kProjectFileMax];

inline void make_dir(char* tmpl) { CHECK(mkdtemp(tmpl) != nullptr); }

inline bool exists(const char* path) {
    struct stat st;
    return ::stat(path, &st) == 0;
}

inline int count_entries(const char* dir) {
    int n = 0;
    if (DIR* d = opendir(dir)) {
        while (dirent* de = readdir(d))
            if (de->d_name[0] != '.') n++;
        closedir(d);
    }
    return n;
}

// The engine's side of a storage round trip: the command at block start, the storage thread's
// turn, the answer read at the next block, then enough blocks for a switch fade to finish.
inline void round_trip(Engine& e, Storage& st, const Command& c, EngineView& v) {
    e.command(c);
    run_blocks(e, 1);
    CHECK(st.poll(e));
    run_blocks(e, 40);   // > 2 x 20 ms
    e.build_view(v);
}

inline void send_name(Engine& e, const char* name) {
    char buf[kProjectNameLen] = {};
    std::strncpy(buf, name, kProjectNameLen - 1);
    for (int k = 0; k < 3; k++) {
        Command c = cmd(Cmd::ProjectName, 0, 0, 0, k);
        std::memcpy(&c.b, buf + 8 * k, 4);
        std::memcpy(&c.f, buf + 8 * k + 4, 4);
        e.command(c);
    }
}

inline int find(const EngineView& v, const char* name) {
    for (int i = 0; i < v.proj_count; i++)
        if (std::strcmp(v.proj[i].name, name) == 0) return i;
    return -1;
}

// Review A1/A2: real storage requests and disposable files, not a mock recovery selector.
struct RecoveryRig {
    char dir[64] = "/tmp/kern-recovery-regression-XXXXXX";
    Engine* e = nullptr;
    Storage* st = nullptr;
    EngineView* v = new EngineView;
    RecoveryRig() { make_dir(dir); boot(); }
    ~RecoveryRig() { delete st; delete e; delete v; }
    void boot(bool restarted = false) {
        delete st;
        delete e;
        e = new Engine;
        CHECK(e->init(44100.0f));
        st = new Storage;
        CHECK(st->init(dir));
        st->startup(*e, false, restarted);
        e->build_view(*v);
    }
    void tempo(float bpm) { e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, bpm)); }
    void save(const char* name, float bpm) {
        tempo(bpm);
        send_name(*e, name);
        round_trip(*e, *st, cmd(Cmd::ProjectSaveAs), *v);
        CHECK(std::strcmp(e->project_name(), name) == 0);
    }
    void open(const char* name) {
        e->build_view(*v);
        round_trip(*e, *st, cmd(Cmd::ProjectLoad, 0, 1, 0, find(*v, name), int32_t(v->proj_gen)), *v);
        // A dirty switch may need its outgoing snapshot committed before starting the fade.
        while (st->poll(*e)) {}
        run_blocks(*e, 40);
        while (st->poll(*e)) {}
        run_blocks(*e, 2);
        e->build_view(*v);
        CHECK(std::strcmp(v->project_name, name) == 0);
    }
    void interval() { run_blocks(*e, int(Engine::kAutosaveFrames / Engine::kBlock) + 32); }
    void autosave(float bpm) {
        tempo(bpm);
        interval();
        CHECK(st->poll(*e));
        run_blocks(*e, 2);
    }
    std::string session() {
        char path[128];
        std::snprintf(path, sizeof path, "%s/session.cfg", dir);
        const size_t n = file_read(path, g_buf, kProjectFileMax);
        CHECK(n > 0);
        return std::string(reinterpret_cast<char*>(g_buf), n);
    }
    void session(const std::string& text) {
        char path[128];
        std::snprintf(path, sizeof path, "%s/session.cfg", dir);
        CHECK(file_write_atomic(path, reinterpret_cast<const uint8_t*>(text.data()), text.size(), false));
    }
    void tie_times() {
        const timespec ts[2] = {{1700000000, 0}, {1700000000, 0}};
        for (int k = 0; k < Storage::kAutosaves; ++k) {
            char path[512];
            st->autosave_path(k, path, sizeof path);
            if (exists(path)) CHECK(utimensat(AT_FDCWD, path, ts, 0) == 0);
        }
    }
};

}  // namespace
