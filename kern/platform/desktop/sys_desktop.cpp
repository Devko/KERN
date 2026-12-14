// KERN platform, desktop: real-time setup is a no-op (02 §2); threads still get their names so
// they show in top/gdb. Denormals are flushed on x86 too, so the desktop's CPU profile of quiet
// tails resembles the Force's (NEON flushes regardless).
#include <pthread.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <cstring>
#include "platform/platform.hpp"
#if defined(__x86_64__) || defined(__i386__)
#include <xmmintrin.h>
#endif

namespace kern::sys {

void set_thread_realtime(const char* name, int, int) {
    char n[16];
    std::strncpy(n, name ? name : "kern", sizeof n - 1);
    n[sizeof n - 1] = 0;
    pthread_setname_np(pthread_self(), n);
}

void set_thread_background(const char* name) {
    char n[16];
    std::strncpy(n, name ? name : "kern", sizeof n - 1);
    n[sizeof n - 1] = 0;
    pthread_setname_np(pthread_self(), n);
    (void)setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 15);
}

void lock_memory() {}

void set_flush_denormals() {
#if defined(__x86_64__) || defined(__i386__)
    _mm_setcsr(_mm_getcsr() | 0x8040);   // FTZ | DAZ
#endif
}

// SETTINGS' BRIGHTNESS: the desktop has no backlight of KERN's to set.
bool set_backlight(int) { return false; }

void tune_audio_irqs(int, int) {}
void restore_audio_irqs() {}

}  // namespace kern::sys
