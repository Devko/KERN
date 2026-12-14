// KERN platform, Force: real-time setup (02 §4). Every call logs what it did and never fails the
// program: a thread that cannot get SCHED_FIFO still runs, just with worse timing.
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include "platform/platform.hpp"
#include "platform/posix/plog.hpp"

namespace kern::sys {

using plat::plog;

void set_thread_realtime(const char* name, int fifo_priority, int core) {
    char n[16];
    std::strncpy(n, name ? name : "kern", sizeof n - 1);
    n[sizeof n - 1] = 0;
    pthread_setname_np(pthread_self(), n);

    sched_param sp{};
    sp.sched_priority = fifo_priority;
    int e = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (e != 0) plog("sys: %s: SCHED_FIFO %d failed: %s", n, fifo_priority, std::strerror(e));
    else plog("sys: %s: SCHED_FIFO %d", n, fifo_priority);

    if (core >= 0) {
        // Akai's kernel isolates cores 2-3 (isolcpus), so a thread pinned there runs alone (02 §4).
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(core, &set);
        e = pthread_setaffinity_np(pthread_self(), sizeof set, &set);
        if (e != 0) plog("sys: %s: pin to core %d failed: %s", n, core, std::strerror(e));
        else plog("sys: %s: pinned to core %d", n, core);
    }
}

void set_thread_background(const char* name) {
    char n[16];
    std::strncpy(n, name ? name : "kern", sizeof n - 1);
    n[sizeof n - 1] = 0;
    pthread_setname_np(pthread_self(), n);
    if (setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 15) != 0)
        plog("sys: %s: nice 15 failed: %s", n, std::strerror(errno));
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int c = 0; c < 3; ++c) CPU_SET(c, &set);   // not core 3: kern-audio and its DMA interrupt (02 §4)
    const int e = pthread_setaffinity_np(pthread_self(), sizeof set, &set);
    if (e != 0) plog("sys: %s: cores 0-2 failed: %s", n, std::strerror(e));
    else plog("sys: %s: background, cores 0-2, nice 15", n);
}

void lock_memory() {
    if (mlockall(MCL_CURRENT | MCL_FUTURE) != 0) {
        rlimit rl{};
        getrlimit(RLIMIT_MEMLOCK, &rl);
        plog("sys: mlockall failed: %s (RLIMIT_MEMLOCK %llu)", std::strerror(errno),
             static_cast<unsigned long long>(rl.rlim_cur));
    } else {
        plog("sys: memory locked (mlockall current+future)");
    }
}

// FPSCR.FZ (bit 24): denormal results flush to zero on VFP; NEON always flushes. Per thread.
void set_flush_denormals() {
#if defined(__arm__)
    uint32_t fpscr;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
    fpscr |= (1u << 24);
    __asm__ volatile("vmsr fpscr, %0" : : "r"(fpscr));
#elif defined(__x86_64__) || defined(__i386__)
    // Host builds of the Force backend (compile checks) only.
    unsigned csr;
    __asm__ volatile("stmxcsr %0" : "=m"(csr));
    csr |= 0x8040;
    __asm__ volatile("ldmxcsr %0" : : "m"(csr));
#endif
}

// SETTINGS' BRIGHTNESS (docs/concept/23-settings.md): MPC OS 3.10.1 has one backlight,
// /sys/class/backlight/mipi-backlight, 0-255 (S27). The first device in the class is taken, so a
// renamed one still works. A sysfs attribute: nothing is stored, MPC sets its own level at its start.
bool set_backlight(int percent) {
    DIR* d = opendir("/sys/class/backlight");
    if (!d) return false;
    char base[300] = {};   // room for a 255-byte d_name (GCC format-truncation on the Force build)
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        std::snprintf(base, sizeof base, "/sys/class/backlight/%s", e->d_name);
        break;
    }
    closedir(d);
    if (!base[0]) return false;
    char path[340], buf[32] = {};
    std::snprintf(path, sizeof path, "%s/max_brightness", base);
    int max = 255;
    if (FILE* f = std::fopen(path, "r")) {
        if (std::fgets(buf, sizeof buf, f)) max = std::atoi(buf);
        std::fclose(f);
    }
    if (max <= 0) return false;
    if (percent < 1) percent = 1;
    if (percent > 100) percent = 100;
    const int level = (percent * max + 50) / 100;
    std::snprintf(path, sizeof path, "%s/brightness", base);
    FILE* f = std::fopen(path, "w");
    if (!f) {
        plog("sys: backlight: %s: %s", path, std::strerror(errno));
        return false;
    }
    const bool ok = std::fprintf(f, "%d\n", level) > 0;
    const bool closed = std::fclose(f) == 0;
    plog("sys: backlight %d %% (%d of %d)%s", percent, level, max, ok && closed ? "" : ": write failed");
    return ok && closed;
}

// --- the audio DMA's interrupts (platform.hpp, tune_audio_irqs) -----------------------------------

namespace {

// The I2S DMA controller's name in /proc/interrupts on MPC OS 3.10.1: IRQs 41 and 42 (S12, A30).
constexpr const char* kAudioDma = "ffb20000.dma-controller";
constexpr int kMaxIrqs = 4;

struct SavedIrq {
    int irq = -1;
    char affinity[32] = {};
    int threads = 0;
    int pid[4] = {};
    sched_param param[4] = {};
    int policy[4] = {};
};
SavedIrq g_saved[kMaxIrqs];
int g_saved_n = 0;

bool read_line(const char* path, char* buf, size_t n) {
    FILE* f = std::fopen(path, "r");
    if (!f) return false;
    const bool ok = std::fgets(buf, int(n), f) != nullptr;
    std::fclose(f);
    if (ok) buf[std::strcspn(buf, "\n")] = 0;
    return ok;
}

bool write_line(const char* path, const char* text) {
    FILE* f = std::fopen(path, "w");
    if (!f) return false;
    const bool ok = std::fprintf(f, "%s\n", text) > 0;
    return std::fclose(f) == 0 && ok;
}

// The kernel threads of a threaded IRQ are named "irq/<n>-<name>" (comm, cut at 15 characters).
int irq_threads(int irq, int* pids, int cap) {
    char prefix[16];
    std::snprintf(prefix, sizeof prefix, "irq/%d-", irq);
    const size_t plen = std::strlen(prefix);
    int n = 0;
    DIR* d = opendir("/proc");
    if (!d) return 0;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        char path[300], comm[32];
        std::snprintf(path, sizeof path, "/proc/%s/comm", e->d_name);
        if (read_line(path, comm, sizeof comm) && std::strncmp(comm, prefix, plen) == 0 && n < cap)
            pids[n++] = std::atoi(e->d_name);
    }
    closedir(d);
    return n;
}

}  // namespace

void tune_audio_irqs(int core, int fifo_priority) {
    const char* env = std::getenv("KERN_AUDIO_IRQS");
    if (env && env[0] == '0') {
        plog("sys: audio IRQs left as they are (KERN_AUDIO_IRQS=0)");
        return;
    }
    FILE* f = std::fopen("/proc/interrupts", "r");
    if (!f) {
        plog("sys: audio IRQs: /proc/interrupts: %s", std::strerror(errno));
        return;
    }
    char line[512];
    g_saved_n = 0;
    while (std::fgets(line, sizeof line, f) && g_saved_n < kMaxIrqs) {
        if (!std::strstr(line, kAudioDma)) continue;
        const int irq = std::atoi(line);
        if (irq <= 0) continue;
        SavedIrq& s = g_saved[g_saved_n++];
        s.irq = irq;
        char path[64], mask[16];
        std::snprintf(path, sizeof path, "/proc/irq/%d/smp_affinity", irq);
        read_line(path, s.affinity, sizeof s.affinity);
        std::snprintf(mask, sizeof mask, "%x", 1u << core);
        const bool moved = write_line(path, mask);
        s.threads = irq_threads(irq, s.pid, 4);
        int raised = 0;
        for (int i = 0; i < s.threads; i++) {
            s.policy[i] = sched_getscheduler(s.pid[i]);
            sched_getparam(s.pid[i], &s.param[i]);
            sched_param sp{};
            sp.sched_priority = fifo_priority;
            if (sched_setscheduler(s.pid[i], SCHED_FIFO, &sp) == 0) raised++;
        }
        plog("sys: audio IRQ %d: affinity %s -> %s%s, %d of %d threads to FIFO %d", irq, s.affinity, mask,
             moved ? "" : " (refused)", raised, s.threads, fifo_priority);
    }
    std::fclose(f);
    if (g_saved_n == 0) plog("sys: audio IRQs: no '%s' in /proc/interrupts", kAudioDma);
}

void restore_audio_irqs() {
    for (int k = 0; k < g_saved_n; k++) {
        SavedIrq& s = g_saved[k];
        char path[64];
        std::snprintf(path, sizeof path, "/proc/irq/%d/smp_affinity", s.irq);
        if (s.affinity[0]) write_line(path, s.affinity);
        for (int i = 0; i < s.threads; i++) sched_setscheduler(s.pid[i], s.policy[i], &s.param[i]);
        plog("sys: audio IRQ %d restored (affinity %s)", s.irq, s.affinity);
    }
    g_saved_n = 0;
}

}  // namespace kern::sys
