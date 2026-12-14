// KERN platform, Force: SurfacePort on the surface MCU's three rawmidi subdevices (Public, Private,
// MIDI Port; 01 §5) through the kernel's rawmidi ioctls, like spikes/surface/surf.c: no libasound,
// static-friendly. The card is found by its ALSA id ("Force", KERN_SURFACE_CARD overrides), never by
// number; failing that, by scanning /proc/asound/card*/id for an id containing "Force".
//
// Read-only on the system: opens /dev/snd/controlC<n> and /dev/snd/midiC<n>D0, nothing else. The
// ports are free only while MPC is stopped (EBUSY otherwise), which kern-launch takes care of.
//
// Owner: surface agent.
#include <fcntl.h>
#include <sound/asound.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../platform.hpp"
#include "../posix/plog.hpp"

namespace kern {

namespace {

int card_by_id(const char* id) {
    char path[96], target[64];
    std::snprintf(path, sizeof path, "/proc/asound/%s", id);
    const ssize_t n = readlink(path, target, sizeof target - 1);
    if (n > 4) {
        target[n] = 0;
        if (std::strncmp(target, "card", 4) == 0) return std::atoi(target + 4);
    }
    for (int c = 0; c < 32; ++c) {               // fallback: any card whose id mentions it
        std::snprintf(path, sizeof path, "/proc/asound/card%d/id", c);
        FILE* f = std::fopen(path, "r");
        if (!f) continue;
        char buf[64] = {};
        const bool ok = std::fgets(buf, sizeof buf, f) != nullptr;
        std::fclose(f);
        if (ok && std::strstr(buf, id)) return c;
    }
    return -1;
}

class RawmidiPort final : public SurfacePort {
public:
    ~RawmidiPort() override { close_all(); }

    bool open() override {
        if (fd_[0] >= 0) return true;
        const char* id = std::getenv("KERN_SURFACE_CARD");
        if (!id || !*id) id = "Force";
        const int card = card_by_id(id);
        if (card < 0) { plat::plog("surface: ALSA card '%s' not found", id); return false; }
        char path[64];
        std::snprintf(path, sizeof path, "/dev/snd/controlC%d", card);
        const int ctl = ::open(path, O_RDWR | O_CLOEXEC);
        if (ctl < 0) { plat::plog("surface: %s: %s", path, std::strerror(errno)); return false; }
        std::snprintf(path, sizeof path, "/dev/snd/midiC%dD0", card);
        for (int p = 0; p < 3; ++p) {
            int sub = p;
            ioctl(ctl, SNDRV_CTL_IOCTL_RAWMIDI_PREFER_SUBDEVICE, &sub);
            fd_[p] = ::open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
            if (fd_[p] < 0) {
                plat::plog("surface: %s subdevice %d: %s%s", path, p, std::strerror(errno),
                           errno == EBUSY ? " (is MPC still running?)" : "");
                ::close(ctl);
                close_all();
                return false;
            }
            snd_rawmidi_info info{};
            info.stream = SNDRV_RAWMIDI_STREAM_INPUT;
            if (ioctl(fd_[p], SNDRV_RAWMIDI_IOCTL_INFO, &info) == 0 && int(info.subdevice) != p) {
                plat::plog("surface: %s: asked for subdevice %d, got %u", path, p, info.subdevice);
                ::close(ctl);
                close_all();
                return false;
            }
        }
        ::close(ctl);
        // One pollable fd for the three ports: the surface thread waits on it.
        ep_ = epoll_create1(EPOLL_CLOEXEC);
        for (int p = 0; p < 3 && ep_ >= 0; ++p) {
            epoll_event ev{};
            ev.events = EPOLLIN;
            ev.data.u32 = uint32_t(p);
            epoll_ctl(ep_, EPOLL_CTL_ADD, fd_[p], &ev);
        }
        std::snprintf(name_, sizeof name_, "rawmidi %s (card %d)", id, card);
        plat::plog("surface: opened %s", name_);
        return true;
    }
    int read(int port, uint8_t* buf, int max) override {
        if (port < 0 || port >= 3 || fd_[port] < 0) return -1;
        const ssize_t n = ::read(fd_[port], buf, size_t(max));
        if (n < 0) return errno == EAGAIN || errno == EINTR ? 0 : -1;
        return int(n);
    }
    int write(int port, const uint8_t* buf, int n) override {
        if (port < 0 || port >= 3 || fd_[port] < 0) return -1;
        const ssize_t w = ::write(fd_[port], buf, size_t(n));
        if (w < 0) return errno == EAGAIN || errno == EINTR ? 0 : -1;
        return int(w);
    }
    void close() override { close_all(); }
    int poll_fd() const override { return ep_; }
    const char* name() const override { return name_; }

private:
    void close_all() {
        for (int& f : fd_)
            if (f >= 0) { ::close(f); f = -1; }
        if (ep_ >= 0) { ::close(ep_); ep_ = -1; }
    }
    int fd_[3] = {-1, -1, -1};
    int ep_ = -1;
    char name_[64] = "rawmidi (closed)";
};

}  // namespace

SurfacePort* make_surface_port() { return new RawmidiPort(); }

}  // namespace kern
