// KERN UI kit: evdev touch parser and device reader (touch_evdev.hpp).
#include "ui/kit/touch_evdev.hpp"
#if defined(__linux__)
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#endif

namespace kern::ui {

// Event codes as numbers so the parser builds on any host (values from linux/input-event-codes.h).
namespace ev {
constexpr int kSyn = 0x00, kKey = 0x01, kAbs = 0x03;
constexpr int kSynReport = 0, kSynDropped = 3;
constexpr int kBtnTouch = 0x14a;
constexpr int kAbsX = 0x00, kAbsY = 0x01;
constexpr int kMtSlot = 0x2f, kMtPositionX = 0x35, kMtPositionY = 0x36, kMtTrackingId = 0x39;
}  // namespace ev

int TouchParser::feed(int type, int code, int value, TouchEvent* out) {
    if (type == ev::kSyn) {
        if (code == ev::kSynDropped) { dropped_ = true; return 0; }
        if (code != ev::kSynReport) return 0;
        if (dropped_) {
            // State unknown after an overrun: lift everything; a held finger lands again on its
            // next touch.
            dropped_ = false;
            resync_ = mt_;
            for (Slot& s : s_) { s.active = false; s.moved = false; s.lifted = false; s.id = -1; }
        }
        return report(out);
    }
    if (dropped_) return 0;
    Slot* cur = cur_ >= 0 && cur_ < kSlots ? &s_[cur_] : nullptr;
    if (type == ev::kAbs) {
        switch (code) {
        case ev::kMtSlot: mt_ = true; cur_ = value; break;
        case ev::kMtTrackingId:
            mt_ = true;
            if (cur) {
                // A lift and a new contact in one report (or a new id without a lift): the old
                // contact ends and a new one starts, not a jump of the old one.
                if (value < 0 || (cur->id >= 0 && value != cur->id)) cur->lifted = cur->lifted || cur->reported;
                cur->id = value;
                cur->active = value >= 0;
            }
            break;
        case ev::kMtPositionX: mt_ = true; if (cur) { cur->x = value; cur->moved = true; } break;
        case ev::kMtPositionY: mt_ = true; if (cur) { cur->y = value; cur->moved = true; } break;
        case ev::kAbsX: if (!mt_) { s_[0].x = value; s_[0].moved = true; } break;
        case ev::kAbsY: if (!mt_) { s_[0].y = value; s_[0].moved = true; } break;
        default: break;
        }
    } else if (type == ev::kKey && code == ev::kBtnTouch && !mt_) {
        s_[0].active = value != 0;
    }
    return 0;
}

int TouchParser::report(TouchEvent* out) {
    int n = 0;
    for (int i = 0; i < kSlots; ++i) {
        Slot& s = s_[i];
        if (s.active && s.reported && s.lifted) {
            out[n++] = {TouchEvent::Up, i, s.x, s.y};
            out[n++] = {TouchEvent::Down, i, s.x, s.y};
        } else if (s.active && !s.reported) out[n++] = {TouchEvent::Down, i, s.x, s.y};
        else if (s.active && s.moved) out[n++] = {TouchEvent::Move, i, s.x, s.y};
        else if (!s.active && s.reported) out[n++] = {TouchEvent::Up, i, s.x, s.y};
        s.reported = s.active;
        s.moved = false;
        s.lifted = false;
    }
    return n;
}

int touch_append(TouchEvent* out, int n, int cap, const TouchEvent& e) {
    int last = -1;
    for (int i = n - 1; i >= 0; --i)
        if (out[i].slot == e.slot) { last = i; break; }
    if (e.kind == TouchEvent::Move && last >= 0 && out[last].kind == TouchEvent::Move) {
        out[last] = e;
        return n;
    }
    if (n < cap) {
        out[n] = e;
        return n + 1;
    }
    if (e.kind == TouchEvent::Move) return n;   // full: the slot's next event carries its position
    for (int i = 0; i < n; ++i)
        if (out[i].kind == TouchEvent::Move) {
            for (int j = i; j + 1 < n; ++j) out[j] = out[j + 1];
            out[n - 1] = e;
            return n;
        }
    return n;   // cap full of downs and ups only (cap < 2 x slots): nothing safe to drop
}

#if defined(__linux__)

namespace {

bool env_on(const char* k) {
    const char* v = std::getenv(k);
    return v && *v && std::strcmp(v, "0") != 0;
}

void set_path(char* dst, size_t n, const char* src) {
    const size_t len = std::min(std::strlen(src), n - 1);
    std::memcpy(dst, src, len);
    dst[len] = 0;
}

bool test_bit(const unsigned long* bits, int b) {
    constexpr int W = int(sizeof(unsigned long) * 8);
    return (bits[b / W] >> (b % W)) & 1ul;
}

// Opens `path` and keeps it when it is a touchscreen: BTN_TOUCH and an absolute x position.
int probe(const char* path) {
    const int fd = ::open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    constexpr int W = int(sizeof(unsigned long) * 8);
    unsigned long key[(KEY_MAX + W) / W] = {}, abs[(ABS_MAX + W) / W] = {};
    const bool ok = ioctl(fd, EVIOCGBIT(EV_KEY, sizeof key), key) >= 0 &&
                    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs) >= 0 && test_bit(key, BTN_TOUCH) &&
                    (test_bit(abs, ABS_MT_POSITION_X) || test_bit(abs, ABS_X));
    if (!ok) { ::close(fd); return -1; }
    return fd;
}

}  // namespace

EvdevTouch::~EvdevTouch() {
    if (fd_ >= 0) ::close(fd_);
}

bool EvdevTouch::open() {
    if (const char* dev = std::getenv("KERN_TOUCH_DEV")) {
        fd_ = probe(dev);
        if (fd_ >= 0) set_path(path, sizeof path, dev);
        else std::fprintf(stderr, "kern-ui: touch: KERN_TOUCH_DEV=%s is not a touchscreen\n", dev);
    }
    // The Force's panel sits on i2c: its by-path link is the stable name.
    if (fd_ < 0) {
        if (DIR* d = opendir("/dev/input/by-path")) {
            while (dirent* e = readdir(d)) {
                if (!std::strstr(e->d_name, "i2c-event")) continue;
                char p[PATH_MAX];
                std::snprintf(p, sizeof p, "/dev/input/by-path/%s", e->d_name);
                char real[PATH_MAX];
                if (!realpath(p, real)) continue;
                if ((fd_ = probe(real)) >= 0) { set_path(path, sizeof path, real); break; }
            }
            closedir(d);
        }
    }
    for (int i = 0; fd_ < 0 && i < 32; ++i) {
        char p[64];
        std::snprintf(p, sizeof p, "/dev/input/event%d", i);
        if ((fd_ = probe(p)) >= 0) set_path(path, sizeof path, p);
    }
    if (fd_ < 0) {
        std::fprintf(stderr, "kern-ui: touch: no touchscreen under /dev/input\n");
        return false;
    }
    if (ioctl(fd_, EVIOCGNAME(sizeof name - 1), name) < 0) std::snprintf(name, sizeof name, "?");
    input_absinfo ax{}, ay{}, slot{};
    const bool mt = ioctl(fd_, EVIOCGABS(ABS_MT_POSITION_X), &ax) >= 0 && ax.maximum > ax.minimum &&
                    ioctl(fd_, EVIOCGABS(ABS_MT_POSITION_Y), &ay) >= 0;
    if (!mt) {
        ax = {}; ay = {};
        ioctl(fd_, EVIOCGABS(ABS_X), &ax);
        ioctl(fd_, EVIOCGABS(ABS_Y), &ay);
    }
    if (mt && ioctl(fd_, EVIOCGABS(ABS_MT_SLOT), &slot) >= 0) parser_.set_slot(slot.value);
    axes_.x_min = ax.minimum; axes_.x_max = ax.maximum;
    axes_.y_min = ay.minimum; axes_.y_max = ay.maximum;
    axes_.swap_xy = env_on("KERN_TOUCH_SWAP_XY");
    axes_.flip_x = env_on("KERN_TOUCH_FLIP_X");
    axes_.flip_y = env_on("KERN_TOUCH_FLIP_Y");
    std::fprintf(stderr,
                 "kern-ui: touch: %s \"%s\" %s x %d..%d y %d..%d slots %d..%d; swap_xy %d flip_x %d flip_y %d\n",
                 path, name, mt ? "multitouch" : "single-touch", ax.minimum, ax.maximum, ay.minimum, ay.maximum,
                 slot.minimum, slot.maximum, axes_.swap_xy, axes_.flip_x, axes_.flip_y);
    return true;
}

int EvdevTouch::poll(TouchEvent* out, int cap) {
    if (fd_ < 0) return 0;
    int n = 0;
    input_event buf[64];
    TouchEvent tmp[TouchParser::kMaxOut];
    for (;;) {
        const ssize_t r = ::read(fd_, buf, sizeof buf);
        if (r <= 0) break;   // EAGAIN: drained (errors: try again next frame)
        for (size_t i = 0; i < size_t(r) / sizeof buf[0]; ++i) {
            const int k = parser_.feed(buf[i].type, buf[i].code, buf[i].value, tmp);
            for (int j = 0; j < k; ++j) n = touch_append(out, n, cap, tmp[j]);
            if (parser_.take_resync()) {
                input_absinfo slot{};
                if (ioctl(fd_, EVIOCGABS(ABS_MT_SLOT), &slot) >= 0) parser_.set_slot(slot.value);
            }
        }
        if (size_t(r) < sizeof buf) break;
    }
    return n;
}

#endif

}  // namespace kern::ui
