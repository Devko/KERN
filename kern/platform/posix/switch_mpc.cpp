// KERN: "Switch to Akai MPC" (08 §4, ADR-0007). The starter runs KERN as the transient systemd unit
// "kern" with ExecStopPost=/data/kern/kern-exit.sh, which starts MPC. So KERN never runs that script
// itself (MPC would start beside KERN and clash on display, surface and audio): it runs
// `systemctl --no-block stop kern`, in its own session with stdio on /dev/null. systemd sends
// kern-launch SIGTERM, the engine autosaves unsaved edits (engine/main.cpp), kern-launch exits 0,
// then the script starts MPC. posix_spawn, not fork: the engine is large and memory-locked.
// Available when the script is there. KERN_EXIT_SCRIPT overrides the path and KERN_STOP_CMD the
// command (desktop tests). Never call from the audio thread.
#include <cstdlib>
#include <csignal>
#include <spawn.h>
#include <fcntl.h>
#include <unistd.h>
#include "../platform.hpp"
#include "plog.hpp"

extern char** environ;

namespace kern::sys {

static const char* exit_script() {
    const char* s = std::getenv("KERN_EXIT_SCRIPT");
    return s && *s ? s : "/data/kern/kern-exit.sh";
}

bool mpc_switch_available() { return access(exit_script(), R_OK) == 0; }

bool switch_to_mpc() {
    const char* s = exit_script();
    if (access(s, R_OK) != 0) {
        plat::plog("switch to MPC: %s is missing", s);
        return false;
    }
    posix_spawnattr_t at;
    posix_spawn_file_actions_t fa;
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    sigset_t none, all;
    sigemptyset(&none);
    sigfillset(&all);
    posix_spawnattr_setsigmask(&at, &none);
    posix_spawnattr_setsigdefault(&at, &all);
    posix_spawn_file_actions_init(&fa);
    for (int fd = 0; fd < 3; ++fd) posix_spawn_file_actions_addopen(&fa, fd, "/dev/null", O_RDWR, 0);
    const char* cmd = std::getenv("KERN_STOP_CMD");
    if (cmd == nullptr || *cmd == 0) cmd = "exec systemctl --no-block stop kern";
    char* argv[] = {const_cast<char*>("sh"), const_cast<char*>("-c"), const_cast<char*>(cmd), nullptr};
    pid_t pid = 0;
    const int rc = posix_spawn(&pid, "/bin/sh", &fa, &at, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    if (rc != 0) {
        plat::plog("switch to MPC: posix_spawn failed (%d)", rc);
        return false;
    }
    plat::plog("switch to MPC: '%s' (pid %d); %s follows", cmd, int(pid), s);
    return true;
}

}  // namespace kern::sys
