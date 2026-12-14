#include "platform/posix/audio_null.hpp"
#include <pthread.h>
#include <time.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include "platform/posix/plog.hpp"

namespace kern::plat {
namespace {

class NullAudio final : public AudioDevice {
public:
    ~NullAudio() override { stop(); }

    bool open(const AudioConfig& cfg) override {
        cfg_ = cfg;
        if (cfg_.block <= 0 || cfg_.block > kMaxBlock) cfg_.block = 64;
        if (cfg_.out_channels <= 0 || cfg_.out_channels > kMaxChannels) cfg_.out_channels = 2;
        cfg_.in_channels = 0;
        plog("audio: null device, %d Hz, block %d, %d channels (output discarded)", cfg_.rate, cfg_.block,
             cfg_.out_channels);
        return true;
    }

    bool start(AudioCallback cb, void* user) override {
        if (running_.load()) return false;
        cb_ = cb;
        user_ = user;
        running_.store(true);
        if (pthread_create(&thread_, nullptr, &NullAudio::entry, this) != 0) {
            running_.store(false);
            plog("audio: null device thread failed to start");
            return false;
        }
        return true;
    }

    void stop() override {
        if (!running_.exchange(false)) return;
        pthread_join(thread_, nullptr);
    }

    const AudioConfig& config() const override { return cfg_; }
    uint32_t xruns() const override { return 0; }
    const char* name() const override { return "null"; }

private:
    static constexpr int kMaxBlock = 1024;
    static constexpr int kMaxChannels = 8;

    static void* entry(void* self) {
        static_cast<NullAudio*>(self)->run();
        return nullptr;
    }

    void run() {
        sys::set_thread_realtime("kern-audio", 80, 3);
        sys::set_flush_denormals();
        const int64_t period_ns = static_cast<int64_t>(cfg_.block) * 1000000000LL / cfg_.rate;
        timespec next{};
        clock_gettime(CLOCK_MONOTONIC, &next);
        while (running_.load(std::memory_order_relaxed)) {
            std::memset(buf_, 0, sizeof(float) * static_cast<size_t>(cfg_.block * cfg_.out_channels));
            cb_(user_, buf_, cfg_.out_channels, nullptr, 0, cfg_.block);
            next.tv_nsec += period_ns;
            while (next.tv_nsec >= 1000000000L) {
                next.tv_nsec -= 1000000000L;
                ++next.tv_sec;
            }
            // Fell more than 100 ms behind (debugger, suspended VM): resynchronise instead of bursting.
            timespec now{};
            clock_gettime(CLOCK_MONOTONIC, &now);
            const int64_t behind = (now.tv_sec - next.tv_sec) * 1000000000LL + (now.tv_nsec - next.tv_nsec);
            if (behind > 100000000LL) next = now;
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
        }
    }

    AudioConfig cfg_{};
    AudioCallback cb_ = nullptr;
    void* user_ = nullptr;
    pthread_t thread_{};
    std::atomic<bool> running_{false};
    float buf_[kMaxBlock * kMaxChannels]{};
};

class Fallback final : public AudioDevice {
public:
    explicit Fallback(AudioDevice* primary) : primary_(primary) {}
    ~Fallback() override {
        stop();
        delete primary_;
        delete null_;
    }

    bool open(const AudioConfig& cfg) override {
        const char* force = std::getenv("KERN_AUDIO");
        if (primary_ && !(force && std::strcmp(force, "null") == 0)) {
            if (primary_->open(cfg)) {
                active_ = primary_;
                return true;
            }
            plog("audio: %s did not open; running on the null device (silent, clock keeps running)",
                 primary_->name());
        }
        null_ = make_null_audio_device();
        active_ = null_;
        return null_->open(cfg);
    }
    bool start(AudioCallback cb, void* user) override { return active_ && active_->start(cb, user); }
    void stop() override {
        if (active_) active_->stop();
    }
    const AudioConfig& config() const override { return active_ ? active_->config() : empty_; }
    uint32_t xruns() const override { return active_ ? active_->xruns() : 0; }
    const char* name() const override { return active_ ? active_->name() : "none"; }

private:
    AudioDevice* primary_;
    AudioDevice* null_ = nullptr;
    AudioDevice* active_ = nullptr;
    AudioConfig empty_{};
};

}  // namespace

AudioDevice* make_null_audio_device() { return new NullAudio(); }
AudioDevice* with_null_fallback(AudioDevice* primary) { return new Fallback(primary); }

}  // namespace kern::plat
