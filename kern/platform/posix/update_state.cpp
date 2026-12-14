#include "update_state.hpp"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <glob.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace kern::sys {

namespace {
bool read_small(const char* path, char* out, size_t n) {
    FILE* f = std::fopen(path, "r");
    if (!f) return false;
    const size_t k = std::fread(out, 1, n - 1, f);
    std::fclose(f);
    out[k] = 0;
    return true;
}

// The value of "key=" at the start of a line, copied up to the line end. False when absent.
bool line_value(const char* text, const char* key, char* out, size_t n) {
    const size_t kl = std::strlen(key);
    for (const char* p = text; *p;) {
        if (!std::strncmp(p, key, kl) && p[kl] == '=') {
            const char* v = p + kl + 1;
            const size_t len = std::strcspn(v, "\r\n");
            const size_t c = len < n - 1 ? len : n - 1;
            std::memcpy(out, v, c);
            out[c] = 0;
            return true;
        }
        p += std::strcspn(p, "\n");
        if (*p) ++p;
    }
    return false;
}

// kern-update's directory of the running binary's: .../KERN/bin
bool exe_dir(char* out, size_t n) {
    char exe[512];
    const ssize_t k = ::readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (k <= 0) return false;
    exe[k] = 0;
    char* slash = std::strrchr(exe, '/');
    if (!slash) return false;
    *slash = 0;
    std::snprintf(out, n, "%s", exe);
    return true;
}
}  // namespace

bool parse_update_state(const char* text, SysInfo& s) {
    static const struct {
        const char* name;
        uint8_t id;
    } kStates[] = {{"NONE", kUpdNone},           {"CHECKING", kUpdChecking},   {"UP_TO_DATE", kUpdUpToDate},
                   {"AVAILABLE", kUpdAvailable}, {"DOWNLOADING", kUpdDownloading}, {"STAGED", kUpdStaged},
                   {"FAILED", kUpdFailed},       {"APPLIED", kUpdApplied},     {"ROLLED_BACK", kUpdRolledBack}};
    char v[32] = {};
    if (!line_value(text, "state", v, sizeof v)) return false;
    int id = -1;
    for (const auto& st : kStates)
        if (!std::strcmp(v, st.name)) id = st.id;
    if (id < 0) return false;
    s.upd_state = uint8_t(id);
    char t[24] = {};
    s.upd_seq = line_value(text, "seq", t, sizeof t) ? uint16_t(std::atoi(t)) : uint16_t(0);
    s.upd_ver[0] = 0;
    char ver[32] = {};
    if (line_value(text, "version", ver, sizeof ver)) std::snprintf(s.upd_ver, sizeof s.upd_ver, "%.11s", ver);
    s.upd_msg[0] = 0;
    char msg[48] = {};
    if (line_value(text, "msg", msg, sizeof msg)) {
        for (char* c = msg; *c; ++c)
            if (*c >= 'a' && *c <= 'z') *c = char(*c - 32);
        std::snprintf(s.upd_msg, sizeof s.upd_msg, "%.19s", msg);
    }
    return true;
}

void update_script(char* out, size_t n) {
    if (n == 0) return;
    out[0] = 0;
    if (const char* env = std::getenv("KERN_UPDATE_SCRIPT")) {
        struct stat st;
        if (env[0] && ::stat(env, &st) == 0) std::snprintf(out, n, "%s", env);
        return;
    }
    char dir[512];
    if (!exe_dir(dir, sizeof dir)) return;
    char path[600];
    std::snprintf(path, sizeof path, "%s/kern-update", dir);
    struct stat st;
    if (::stat(path, &st) == 0) std::snprintf(out, n, "%s", path);
}

void read_update(SysInfo& s, const char* data_dir) {
    char script[600];
    update_script(script, sizeof script);
    s.upd_state = kUpdOff;
    s.upd_pct = 255;
    s.upd_prev = 0;
    s.upd_seq = 0;
    s.upd_ver[0] = s.upd_msg[0] = 0;
    if (!script[0]) return;
    s.upd_state = kUpdNone;
    char path[700], text[512] = {};
    std::snprintf(path, sizeof path, "%s/update/state", data_dir);
    if (read_small(path, text, sizeof text)) parse_update_state(text, s);
    if (s.upd_state == kUpdDownloading) {
        std::snprintf(path, sizeof path, "%s/update/pct", data_dir);
        char p[16] = {};
        if (read_small(path, p, sizeof p)) {
            const int v = std::atoi(p);
            s.upd_pct = uint8_t(v < 0 ? 0 : v > 100 ? 100 : v);
        }
    }
    // A previous build: KERN.old-* beside KERN/ (the card's root is two levels above KERN/bin/kern-update).
    const char* slash = std::strrchr(script, '/');
    if (slash) {
        char card[600];
        std::snprintf(card, sizeof card, "%.*s/../../KERN.old-*", int(slash - script), script);
        glob_t g;
        std::memset(&g, 0, sizeof g);
        if (::glob(card, 0, nullptr, &g) == 0 && g.gl_pathc > 0) s.upd_prev = 1;
        ::globfree(&g);
    }
}

bool UpdateRun::start(Command c, const char* data_dir, int channel) {
    if (pid_ > 0) return false;
    char script[600];
    update_script(script, sizeof script);
    if (!script[0]) return false;
    static const char* const kNames[] = {"check", "stage", "scan", "apply", "rollback"};
    // KERN-DATA as the engine runs with it (a read-only card falls back to /tmp/kern-data): the script writes its state there.
    char envdata[640], envchan[40];
    std::snprintf(envdata, sizeof envdata, "KERN_DATA=%s", data_dir);
    std::snprintf(envchan, sizeof envchan, "KERN_UPD_CHANNEL=%s", channel ? "dev" : "stable");
    char* argv[] = {const_cast<char*>("sh"), script, const_cast<char*>(kNames[c]), nullptr};
    // The environment of this process plus KERN_DATA (KERN_FW and KERN_RUN_DIR come from the starter through kern-launch).
    size_t n = 0;
    while (environ[n]) ++n;
    char** envp = static_cast<char**>(std::malloc((n + 3) * sizeof(char*)));
    if (!envp) return false;
    size_t k = 0;
    for (size_t i = 0; i < n; ++i)
        if (std::strncmp(environ[i], "KERN_DATA=", 10) != 0 && std::strncmp(environ[i], "KERN_UPD_CHANNEL=", 17) != 0) envp[k++] = environ[i];
    envp[k++] = envdata;
    envp[k++] = envchan;
    envp[k] = nullptr;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    const int rc = ::posix_spawn(&pid, "/bin/sh", &fa, nullptr, argv, envp);
    posix_spawn_file_actions_destroy(&fa);
    std::free(envp);
    if (rc != 0) return false;
    ::setpriority(PRIO_PROCESS, static_cast<id_t>(pid), 19);   // downloads and unpacking give way to the audio
    pid_ = pid;
    cmd_ = c;
    return true;
}

bool UpdateRun::poll(Command& c, int& status) {
    if (pid_ <= 0) return false;
    int st = 0;
    const pid_t r = ::waitpid(pid_, &st, WNOHANG);
    if (r == 0) return false;
    if (r < 0 && errno == EINTR) return false;
    pid_ = 0;
    c = cmd_;
    status = r < 0 ? -1 : WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    return true;
}

}  // namespace kern::sys
