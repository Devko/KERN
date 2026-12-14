// KERN platform: shared memory on /dev/shm through shm_open + mmap; the same code on the desktop
// and the Force (both are Linux with tmpfs /dev/shm).
//
// Names: /<prefix>-<build id> and /<prefix>-vmidi-<build id>. The build id comes from the Makefile
// (git short hash), so a UI from another build never maps this engine's segment; the prefix
// defaults to "kern" and is overridable with KERN_SHM_PREFIX (tests run in parallel with their own).
//
// Publication: the creator initialises everything, then stores `magic` with release order; an
// attacher sees magic only after the rest is visible. A segment left by a dead engine is detected
// by engine_pid and ignored until the new engine has replaced it.
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <new>
#include "ipc/shm.hpp"
#include "platform/platform.hpp"
#include "platform/posix/plog.hpp"
#include "platform/posix/screen_shm.hpp"

#ifndef KERN_BUILD_ID
#define KERN_BUILD_ID "dev"
#endif

namespace kern {
namespace {

using plat::plog;

void shm_name(char* out, size_t n, const char* kind) {
    const char* prefix = std::getenv("KERN_SHM_PREFIX");
    if (!prefix || !*prefix) prefix = "kern";
    std::snprintf(out, n, "/%s%s-%s", prefix, kind, KERN_BUILD_ID);
}

void sleep_ms(int ms) {
    timespec ts{ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, nullptr);
}

uint32_t load_acquire(const uint32_t* p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
void store_release(uint32_t* p, uint32_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

// Sizes and maps a segment just created with O_EXCL; removes the name on failure.
void* init_created(int fd, const char* name, size_t size) {
    if (ftruncate(fd, static_cast<off_t>(size)) != 0) {
        plog("ftruncate(%s, %zu): %s", name, size, std::strerror(errno));
        close(fd);
        shm_unlink(name);
        return nullptr;
    }
    void* p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) {
        plog("mmap(%s): %s", name, std::strerror(errno));
        shm_unlink(name);
        return nullptr;
    }
    return p;
}

// Creates a fresh segment of `size` bytes (removing any old one of that name) and maps it.
void* create_segment(const char* name, size_t size) {
    shm_unlink(name);
    const int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        plog("shm_open(%s): %s", name, std::strerror(errno));
        return nullptr;
    }
    return init_created(fd, name, size);
}

// Maps an existing segment if it is at least `size` bytes; nullptr if absent or too small.
void* map_existing(const char* name, size_t size) {
    const int fd = shm_open(name, O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) return nullptr;
    struct stat st {};
    if (fstat(fd, &st) != 0 || static_cast<size_t>(st.st_size) < size) {
        close(fd);
        return nullptr;
    }
    void* p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    return p == MAP_FAILED ? nullptr : p;
}

char g_engine_name[96];

void unlink_engine_segment() {
    if (g_engine_name[0]) shm_unlink(g_engine_name);
}

}  // namespace

ShmLayout* shm_create() {
    shm_name(g_engine_name, sizeof g_engine_name, "");
    void* p = create_segment(g_engine_name, sizeof(ShmLayout));
    if (!p) return nullptr;
    auto* s = new (p) ShmLayout();
    s->header.layout_version = kLayoutVersion;
    s->header.layout_size = sizeof(ShmLayout);
    s->header.engine_pid = static_cast<uint32_t>(getpid());
    store_release(&s->header.magic, kShmMagic);
    // Normal exits remove the name; after a crash the next engine replaces it, and attachers skip
    // it because engine_pid is dead.
    static bool registered = false;
    if (!registered) {
        registered = true;
        std::atexit(unlink_engine_segment);
    }
    plog("shm: created %s (%zu bytes)", g_engine_name, sizeof(ShmLayout));
    return s;
}

bool shm_read_previous(EngineView& out) {
    char name[96];
    shm_name(name, sizeof name, "");
    void* p = map_existing(name, sizeof(ShmLayout));
    if (!p) return false;
    auto* s = static_cast<ShmLayout*>(p);
    bool ok = load_acquire(&s->header.magic) == kShmMagic && s->header.layout_version == kLayoutVersion &&
              s->header.layout_size == sizeof(ShmLayout);
    if (ok) {
        const pid_t pid = static_cast<pid_t>(s->header.engine_pid);
        ok = pid > 0 && kill(pid, 0) != 0 && errno == ESRCH;   // its engine is gone
    }
    if (ok) ok = s->engine.read(out, 256) && out.version == kViewVersion && out.seq_publish > 0;
    munmap(p, sizeof(ShmLayout));
    if (ok) plog("shm: read the last view of the engine that left %s", name);
    return ok;
}

ShmLayout* shm_attach(int timeout_ms) {
    char name[96];
    shm_name(name, sizeof name, "");
    const uint64_t deadline = sys::now_ns() + static_cast<uint64_t>(timeout_ms < 0 ? 0 : timeout_ms) * 1000000ull;
    bool said_stale = false;
    for (;;) {
        if (void* p = map_existing(name, sizeof(ShmLayout))) {
            auto* s = static_cast<ShmLayout*>(p);
            if (load_acquire(&s->header.magic) == kShmMagic) {
                if (s->header.layout_version != kLayoutVersion || s->header.layout_size != sizeof(ShmLayout)) {
                    plog("shm: %s has layout %u/%u bytes, this build %u/%zu: refusing", name,
                         s->header.layout_version, s->header.layout_size, kLayoutVersion, sizeof(ShmLayout));
                    munmap(p, sizeof(ShmLayout));
                    return nullptr;
                }
                const pid_t pid = static_cast<pid_t>(s->header.engine_pid);
                if (pid > 0 && kill(pid, 0) != 0 && errno == ESRCH) {
                    if (!said_stale) plog("shm: %s belongs to dead engine pid %d; waiting for a new one", name, pid);
                    said_stale = true;
                } else {
                    plog("shm: attached %s (engine pid %d)", name, pid);
                    return s;
                }
            }
            munmap(p, sizeof(ShmLayout));
        }
        if (timeout_ms >= 0 && sys::now_ns() >= deadline) {
            plog("shm: %s not available within %d ms", name, timeout_ms);
            return nullptr;
        }
        sleep_ms(10);
    }
}

namespace {

// Creates /<prefix><kind>-<build id> holding a T, or attaches to the one another process created.
// Whichever process comes first creates; O_EXCL decides the race. A segment of another layout
// (an old build) is replaced. T has `magic` and the version field `ver` points at.
template <class T, class Init, class Valid>
T* create_or_attach(const char* kind, const char* what, Init init, Valid valid) {
    char name[96];
    shm_name(name, sizeof name, kind);
    for (int attempt = 0; attempt < 2; ++attempt) {
        const int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd >= 0) {
            void* p = init_created(fd, name, sizeof(T));
            if (!p) return nullptr;
            auto* v = new (p) T();
            init(*v);
            store_release(&v->magic, kShmMagic);
            plog("%s: created %s", what, name);
            return v;
        }
        if (errno != EEXIST) {
            plog("%s: shm_open(%s): %s", what, name, std::strerror(errno));
            return nullptr;
        }
        // Someone else created it: wait up to 1 s for it to be published.
        for (int i = 0; i < 100; ++i) {
            if (void* p = map_existing(name, sizeof(T))) {
                auto* v = static_cast<T*>(p);
                if (load_acquire(&v->magic) == kShmMagic && valid(*v)) {
                    plog("%s: attached %s", what, name);
                    return v;
                }
                munmap(p, sizeof(T));
            }
            sleep_ms(10);
        }
        plog("%s: %s is not a valid segment of this layout; replacing it", what, name);
        shm_unlink(name);
    }
    return nullptr;
}

}  // namespace

// Engine and kern-vsurface both call this; whichever comes first creates.
VmidiLayout* vmidi_create_or_attach() {
    return create_or_attach<VmidiLayout>(
        "-vmidi", "vmidi", [](VmidiLayout& v) { v.layout_version = kLayoutVersion; },
        [](const VmidiLayout& v) { return v.layout_version == kLayoutVersion; });
}

// kern-ui --embed and kern-vsurface --screen (desktop simulator, platform/posix/screen_shm.hpp).
ScreenLayout* screen_create_or_attach() {
    return create_or_attach<ScreenLayout>(
        "-screen", "screen",
        [](ScreenLayout& v) {
            v.version = kScreenVersion;
            v.w = kScreenW;
            v.h = kScreenH;
        },
        [](const ScreenLayout& v) { return v.version == kScreenVersion && v.w == kScreenW && v.h == kScreenH; });
}

}  // namespace kern
