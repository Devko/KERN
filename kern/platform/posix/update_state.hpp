// KERN platform: the card updater as the engine sees it (docs/concept/54-online-update.md §6). The work is
// kern-update's, a shell script next to the binaries (KERN/bin/kern-update): checking a server, downloading,
// verifying, staging, and the swap at the next start. The engine only starts it, reads the state file it
// leaves (KERN-DATA/update/state) and, once INSTALL or PREVIOUS has been agreed, ends with status 11 so
// kern-launch swaps. Storage thread only: reading the state touches files, starting a run forks.
#pragma once
#include <cstddef>
#include <sys/types.h>
#include "../../ipc/views.hpp"

namespace kern::sys {

// The state file's text (key=value lines) into s.upd_state / upd_seq / upd_ver / upd_msg. False when the
// text names no known state (s untouched). Pure, for the tests.
bool parse_update_state(const char* text, SysInfo& s);

// SysInfo.upd_* from <data_dir>/update/state and update/pct, and whether a previous build is on the card.
// kUpdOff when this process has no updater to run (no kern-update next to the binary; see update_script).
void read_update(SysInfo& s, const char* data_dir);

// Where kern-update is: KERN_UPDATE_SCRIPT, else <exe dir>/kern-update. "" when there is none.
void update_script(char* out, size_t n);

// One kern-update run at a time, as a child process (sh kern-update <command>), reaped by poll().
class UpdateRun {
public:
    enum Command : uint8_t { kCheck, kStage, kScan, kApply, kRollback };
    // Starts it (low priority, no terminal). False when one runs already or it cannot start.
    // channel: 0 STABLE, 1 DEV (kern-update looks in that channel of the server).
    bool start(Command c, const char* data_dir, int channel);
    bool busy() const { return pid_ > 0; }
    // Reaps a finished child. True once per run, with its command and exit status (0 = ok).
    bool poll(Command& c, int& status);

private:
    pid_t pid_ = 0;
    Command cmd_ = kCheck;
};

}  // namespace kern::sys
