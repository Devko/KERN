// KERN on the Force: the power button (engine only). MPC normally handles it; with KERN running
// alone nothing did, so the Force could not be shut down. Every /dev/input/event* that reports
// KEY_POWER is watched (gpio-keys, event1 on the measured Force; Akai's az01-power-button.service
// handles only the emergency long press). Held for 1.5 s (PowerHold, RV6: one press used to end
// the set), it sets `poweroff` and `quit`, kern-engine stops the audio, autosaves, and exits with
// status 10, and kern-launch then syncs, unmounts the card and powers off (launch/kern-launch.sh).
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>
#include "../platform.hpp"
#include "../posix/power_hold.hpp"

namespace kern::sys {

namespace {
bool has_key(int fd, int code) {
    unsigned long bits[KEY_MAX / (8 * sizeof(unsigned long)) + 1] = {};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits) < 0) return false;
    return (bits[code / (8 * sizeof(unsigned long))] >> (code % (8 * sizeof(unsigned long)))) & 1;
}
}  // namespace

void watch_power_key(std::atomic<bool>& quit, std::atomic<bool>& poweroff) {
    std::thread([&quit, &poweroff] {
        pollfd fds[8];
        int n = 0;
        for (int i = 0; i < 32 && n < 8; ++i) {
            char path[32];
            std::snprintf(path, sizeof path, "/dev/input/event%d", i);
            const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) continue;
            if (!has_key(fd, KEY_POWER)) { close(fd); continue; }
            char name[64] = "?";
            ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
            std::fprintf(stderr, "kern-engine: power key on %s (%s)\n", path, name);
            fds[n++] = pollfd{fd, POLLIN, 0};
        }
        if (n == 0) std::fprintf(stderr, "kern-engine: no input device reports KEY_POWER\n");
        PowerHold hold;
        while (n > 0 && !quit.load(std::memory_order_acquire)) {
            // While the key is down the hold is timed here (gpio-keys may send no autorepeat).
            const int ready = poll(fds, nfds_t(n), hold.down() ? 20 : 200);
            for (int i = 0; ready > 0 && i < n; ++i) {
                if (!(fds[i].revents & POLLIN)) continue;
                input_event ev;
                while (read(fds[i].fd, &ev, sizeof ev) == sizeof ev) {
                    if (ev.type != EV_KEY || ev.code != KEY_POWER) continue;
                    const bool was = hold.down();
                    hold.key(ev.value, now_ns());
                    if (was && !hold.down()) std::fprintf(stderr, "kern-engine: power key let go before 1.5 s: ignored\n");
                }
            }
            if (hold.due(now_ns())) {
                std::fprintf(stderr, "kern-engine: power key held 1.5 s: autosave, then power off\n");
                poweroff.store(true, std::memory_order_release);
                quit.store(true, std::memory_order_release);
            }
        }
        for (int i = 0; i < n; ++i) close(fds[i].fd);
    }).detach();
}

}  // namespace kern::sys
