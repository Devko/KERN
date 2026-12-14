// KERN: the render pool (render_pool.hpp). Spin, then futex.
#include "render_pool.hpp"

#include <climits>
#include <cstdio>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "../platform/platform.hpp"

namespace kern {

namespace {

inline void cpu_relax() {
#if defined(__arm__) || defined(__aarch64__)
    __asm__ volatile("yield" ::: "memory");
#elif defined(__x86_64__) || defined(__i386__)
    __asm__ volatile("pause" ::: "memory");
#else
    __asm__ volatile("" ::: "memory");
#endif
}

long futex(std::atomic<uint32_t>* addr, int op, uint32_t val) {
    return syscall(SYS_futex, reinterpret_cast<uint32_t*>(addr), op | FUTEX_PRIVATE_FLAG, val, nullptr, nullptr, 0);
}

}  // namespace

int RenderPool::start(int helpers, const int* cores, int fifo, int spin_us) {
    stop();
    helpers = helpers < 0 ? 0 : (helpers > kMaxHelpers ? kMaxHelpers : helpers);
    fifo_ = fifo;
    spin_ns_ = uint64_t(spin_us < 0 ? 0 : spin_us) * 1000u;
    for (int i = 0; i < kMaxHelpers; i++) cores_[i] = cores != nullptr && i < helpers ? cores[i] : -1;
    stop_.store(false, std::memory_order_relaxed);
    ready_.store(0, std::memory_order_relaxed);
    helpers_ = 0;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 1u << 20);   // mlockall holds every byte of a stack: 1 MiB is plenty for a job
    for (int i = 0; i < helpers; i++) {
        arg_[i] = {this, i + 1};
        const int e = pthread_create(
            &th_[i], &attr,
            [](void* a) -> void* {
                const Arg* arg = static_cast<const Arg*>(a);
                arg->pool->helper_main(arg->lane);
                return nullptr;
            },
            &arg_[i]);
        if (e != 0) {
            std::fprintf(stderr, "kern-engine: render helper %d did not start (%d)\n", i + 1, e);
            break;
        }
        joinable_[i] = true;
        helpers_ = i + 1;
    }
    pthread_attr_destroy(&attr);
    // A helper inherits its creator's core and priority until it has set its own; if the creator is a
    // thread that then spins on core 3 at FIFO 80 (the headless bench), a helper that has not run yet
    // never gets a turn. Wait (2 s at most) until each has moved to its core.
    for (int waited = 0; waited < 2000 && ready_.load(std::memory_order_acquire) < helpers_; waited++) usleep(1000);
    return helpers_;
}

void RenderPool::stop() {
    stop_.store(true, std::memory_order_release);
    gen_.fetch_add(1, std::memory_order_seq_cst);
    futex(&gen_, FUTEX_WAKE, INT_MAX);
    for (int i = 0; i < kMaxHelpers; i++) {
        if (!joinable_[i]) continue;
        pthread_join(th_[i], nullptr);
        joinable_[i] = false;
    }
    helpers_ = 0;
}

void RenderPool::wake() {
    if (helpers_ > 0 && sleepers_.load(std::memory_order_seq_cst) > 0) futex(&gen_, FUTEX_WAKE, INT_MAX);
}

// Takes the next job of run `gen`; false when the run is over or a newer one has begun.
bool RenderPool::claim(uint32_t gen, int& index) {
    uint64_t t = ticket_.load(std::memory_order_acquire);
    for (;;) {
        if (uint32_t(t >> 32) != gen) return false;
        const uint32_t n = uint32_t(t >> 16) & 0xffffu, next = uint32_t(t) & 0xffffu;
        if (next >= n) return false;
        if (ticket_.compare_exchange_weak(t, pack(gen, n, next + 1), std::memory_order_acq_rel,
                                          std::memory_order_acquire)) {
            index = int(next);
            return true;
        }
    }
}

void RenderPool::work(int lane, uint32_t gen) {
    int i;
    while (claim(gen, i)) {
        // The CAS above succeeded, so the run is still `gen` and these are its.
        const JobFn fn = fn_.load(std::memory_order_acquire);
        void* const ctx = ctx_.load(std::memory_order_acquire);
        uint32_t* const ns = ns_.load(std::memory_order_acquire);
        const uint64_t t0 = sys::now_ns();
        fn(ctx, i, lane);
        const uint64_t dt = sys::now_ns() - t0;
        if (ns != nullptr) ns[i] = dt > 0xffffffffu ? 0xffffffffu : uint32_t(dt);
        busy_ns_[lane].fetch_add(dt, std::memory_order_relaxed);
        jobs_[lane].fetch_add(1, std::memory_order_relaxed);
        done_.fetch_add(1, std::memory_order_release);
    }
}

void RenderPool::helper_main(int lane) {
    char name[16];
    std::snprintf(name, sizeof name, "kern-render%d", lane);
    sys::set_thread_realtime(name, fifo_, cores_[lane - 1]);
    sys::set_flush_denormals();
    ready_.fetch_add(1, std::memory_order_release);
    uint32_t seen = gen_.load(std::memory_order_acquire);
    uint64_t spin_until = sys::now_ns() + spin_ns_;
    int tick = 0;
    while (!stop_.load(std::memory_order_acquire)) {
        if (gen_.load(std::memory_order_acquire) != seen) {
            seen = gen_.load(std::memory_order_acquire);
            work(lane, seen);
            spin_until = sys::now_ns() + spin_ns_;
            continue;
        }
        if ((++tick & 31) != 0) {
            cpu_relax();
            continue;
        }
        if (sys::now_ns() < spin_until) continue;
        // Spun long enough: sleep until the audio thread publishes a run or nudges (wake()), which
        // starts the spin again.
        sleepers_.fetch_add(1, std::memory_order_seq_cst);
        if (gen_.load(std::memory_order_seq_cst) == seen && !stop_.load(std::memory_order_acquire)) {
            sleeps_.fetch_add(1, std::memory_order_relaxed);
            futex(&gen_, FUTEX_WAIT, seen);
        }
        sleepers_.fetch_sub(1, std::memory_order_seq_cst);
        spin_until = sys::now_ns() + spin_ns_;
    }
}

void RenderPool::run(JobFn fn, void* ctx, int n, uint32_t* ns) {
    if (n <= 0) return;
    if (n > kMaxJobs) n = kMaxJobs;
    if (helpers_ == 0) {   // no helpers: the audio thread runs the list
        for (int i = 0; i < n; i++) {
            const uint64_t t0 = sys::now_ns();
            fn(ctx, i, 0);
            const uint64_t dt = sys::now_ns() - t0;
            if (ns != nullptr) ns[i] = dt > 0xffffffffu ? 0xffffffffu : uint32_t(dt);
            busy_ns_[0].fetch_add(dt, std::memory_order_relaxed);
            jobs_[0].fetch_add(1, std::memory_order_relaxed);
        }
        return;
    }
    done_.store(0, std::memory_order_relaxed);
    fn_.store(fn, std::memory_order_relaxed);
    ctx_.store(ctx, std::memory_order_relaxed);
    ns_.store(ns, std::memory_order_relaxed);
    const uint32_t gen = gen_.load(std::memory_order_relaxed) + 1;
    ticket_.store(pack(gen, uint32_t(n), 0), std::memory_order_release);
    gen_.store(gen, std::memory_order_seq_cst);
    if (sleepers_.load(std::memory_order_seq_cst) > 0) futex(&gen_, FUTEX_WAKE, INT_MAX);
    work(0, gen);
    const uint64_t w0 = sys::now_ns();
    while (done_.load(std::memory_order_acquire) < uint32_t(n)) cpu_relax();
    wait_ns_.fetch_add(sys::now_ns() - w0, std::memory_order_relaxed);
    runs_.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace kern
