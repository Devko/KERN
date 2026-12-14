// KERN: the render pool (BACKLOG AU6, docs/concept/49-render-workers.md). A fork-join over helper
// threads for the engine's per-block render jobs: the audio thread (lane 0) publishes a list of jobs,
// the helpers (lanes 1..) and the audio thread itself take them one at a time, and run() returns when
// every job is done. Jobs are handed out in the order given by an atomic ticket, so a list sorted
// longest first balances itself; which lane runs which job never reaches the output (each job writes
// buffers of its own, the audio thread sums them in a fixed order afterwards).
//
// Real time. The helpers spin for a while after each block and then sleep on a futex: M2 measured a
// join of spinning workers at 1.5 us (median) and a futex wake at 8-17 us [V:S24, A46]. wake() is the
// audio thread's early nudge: called before the block's serial part, it gets sleeping helpers spinning
// again by the time the jobs are published. Nothing here allocates after start(). The audio thread
// never sleeps: it spins for the last jobs.
#pragma once
#include <atomic>
#include <cstdint>
#include <pthread.h>

namespace kern {

class RenderPool {
public:
    static constexpr int kMaxHelpers = 2;
    static constexpr int kMaxJobs = 64;
    static constexpr int kLanes = kMaxHelpers + 1;   // lane 0 is the audio thread

    // job `index` of the list, run on `lane` (0 .. helpers()).
    using JobFn = void (*)(void* ctx, int index, int lane);

    RenderPool() = default;
    RenderPool(const RenderPool&) = delete;
    RenderPool& operator=(const RenderPool&) = delete;
    ~RenderPool() { stop(); }

    // Starts `helpers` threads (0 .. kMaxHelpers). `cores[i]` is where helper i + 1 is pinned (-1: not), at
    // SCHED_FIFO `fifo`. `spin_us`: how long a helper spins after a block before it sleeps. Returns the
    // number running. Call once, before the audio thread renders.
    int start(int helpers, const int* cores, int fifo, int spin_us);
    void stop();
    int helpers() const { return helpers_; }

    // The audio thread, before the block's serial part: sleeping helpers start spinning.
    void wake();

    // The audio thread: runs fn(ctx, i, lane) for i in [0, n), n <= kMaxJobs, over the audio thread and
    // the helpers; returns when all are done. `ns` (n entries, or null) gets each job's run time.
    void run(JobFn fn, void* ctx, int n, uint32_t* ns);

    // Work done per lane since start (ns inside jobs, jobs), and how long the audio thread waited in
    // run() for helpers' last jobs. Read from any thread; the numbers are monotonic.
    struct LaneStats {
        uint64_t busy_ns = 0;
        uint64_t jobs = 0;
    };
    LaneStats lane_stats(int lane) const {
        return {busy_ns_[lane].load(std::memory_order_relaxed), jobs_[lane].load(std::memory_order_relaxed)};
    }
    uint64_t wait_ns() const { return wait_ns_.load(std::memory_order_relaxed); }
    uint64_t runs() const { return runs_.load(std::memory_order_relaxed); }
    // The helpers' spin-ups that found them asleep (a futex wake the audio thread paid for or waited on).
    uint64_t sleeps() const { return sleeps_.load(std::memory_order_relaxed); }

private:
    void helper_main(int lane);
    void work(int lane, uint32_t gen);
    bool claim(uint32_t gen, int& index);

    static constexpr uint64_t pack(uint32_t gen, uint32_t n, uint32_t next) {
        return uint64_t(gen) << 32 | uint64_t(n & 0xffffu) << 16 | uint64_t(next & 0xffffu);
    }

    int helpers_ = 0;
    int fifo_ = 0;
    int cores_[kMaxHelpers] = {-1, -1};
    uint64_t spin_ns_ = 0;
    pthread_t th_[kMaxHelpers] = {};
    bool joinable_[kMaxHelpers] = {};
    struct Arg {
        RenderPool* pool;
        int lane;
    } arg_[kMaxHelpers] = {};
    std::atomic<bool> stop_{false};
    std::atomic<int> ready_{0};          // helpers that have set their core and priority (start() waits for them)

    // The run: the ticket (generation, job count, next job) is what a helper claims from; fn_ and ctx_
    // are read between loading the ticket and winning the compare-exchange on it, which fails if a newer
    // run replaced them.
    std::atomic<uint64_t> ticket_{0};
    std::atomic<uint32_t> gen_{0};       // futex word: bumped by every run
    std::atomic<uint32_t> sleepers_{0};  // helpers blocked in (or on their way into) the futex
    std::atomic<uint32_t> done_{0};
    std::atomic<JobFn> fn_{nullptr};
    std::atomic<void*> ctx_{nullptr};
    std::atomic<uint32_t*> ns_{nullptr};

    std::atomic<uint64_t> busy_ns_[kLanes] = {};
    std::atomic<uint64_t> jobs_[kLanes] = {};
    std::atomic<uint64_t> wait_ns_{0};
    std::atomic<uint64_t> runs_{0};
    std::atomic<uint64_t> sleeps_{0};
};

}  // namespace kern
