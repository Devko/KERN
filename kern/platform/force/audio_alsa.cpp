// KERN platform, Force: AudioDevice on ADA2 (the analog I/O card) through the kernel's ALSA PCM
// ioctls (<sound/asound.h>), not libasound.
//
// Why raw ioctls: spikes/tone/tone.c proved exactly this path on the device (S32_LE, 4 channels,
// 44.1 kHz, MPC's 128 x 3 periods, no xruns, M0b); ADA2 has no mixer controls and we use no ALSA
// plugins, so libasound would only add a dynamic dependency, a sysroot package and its own config
// parsing at open. The engine binary then needs nothing beyond glibc.
//
// Access is read/write interleaved (WRITEI), as proven in M0b. 02 §5 plans mmap; switching is an
// M2 measurement (it saves one copy of 2 KiB per period) and stays inside this file.
//
// Thread: "kern-audio", SCHED_FIFO 80 on core 3 (02 §3). Per period: poll() for room, render
// period/64 engine blocks, convert to S32 with clipping, write. Xrun (EPIPE): count, PREPARE,
// refill silence, carry on. Suspend (ESTRPIPE): RESUME, or PREPARE if the driver can't. If the device
// stops responding (no room for 2 s, or a hard error such as EBADFD/EIO): DROP, PREPARE, refill; if
// that fails, close and reopen with the same settings, then retry a reopen every second (review
// AU-6: one stuck stream used to end audio for the whole set). While there is no device the thread
// keeps calling the engine at the real-time pace without output, so the clock and the UI keep
// running; the counts are logged at stop.
//
// Inputs 1/2 (RESAMPLE's INPUT, SM2): when asked for (AudioConfig::in_channels), the card's capture
// PCM is opened beside playback, 2 channels S32_LE at the same rate and period, NOT linked: an
// overrun or a failure there never touches playback. Each period reads what capture holds (non-
// blocking) before the engine renders; a short read is padded with silence, a backlog past two
// periods is skipped forward, an overrun restarts capture, any other error closes it for the rest
// of the session (the engine then gets no input). Codec and DMA share one clock [V:S13], so the
// offset between the two streams stays where it started [V:S25]; capture alone, unlinked, on a boot
// where MPC never ran is not measured yet [A06].
//
// A USB audio interface as the only device (BACKLOG SM15, docs/concept/38 §3): KERN_ALSA_CARD=usb picks
// the first USB card that plays at 44.1 kHz (platform/posix/alsa_cards.hpp), or names one by id. For any
// card but ADA2 the open also tries S24_3LE and S16_LE when S32_LE is refused, and 2 channels when 4 are:
// the engine renders what it is granted (CLICK OUT 3/4 then plays on MAIN). ADA2's path is exactly as
// before: S32_LE, the channels asked for, nothing else. Untested with an interface (A115, A116).
//
// Overrides (environment, read at open): KERN_ALSA_CARD (card id, default ADA2; "usb" the first USB
// interface), KERN_ALSA_PERIOD (frames, multiple of 64), KERN_ALSA_PERIODS, KERN_AUDIO_INPUT=0 (no capture).
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sound/asound.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "platform/platform.hpp"
#include "platform/posix/alsa_cards.hpp"
#include "platform/posix/audio_null.hpp"
#include "platform/posix/plog.hpp"
#include "platform/posix/sample_convert.hpp"

namespace kern {
namespace {

using plat::plog;

// The system calls this file makes, as a table so tests/test_audio_alsa.cpp can drive the recovery
// paths with a scripted device. Production never changes it.
struct PcmOs {
    int (*open)(const char*, int) = [](const char* p, int f) { return ::open(p, f); };
    int (*close)(int) = [](int fd) { return ::close(fd); };
    int (*ioctl)(int, unsigned long, void*) = [](int fd, unsigned long r, void* a) { return ::ioctl(fd, r, a); };
    int (*poll)(pollfd*, nfds_t, int) = [](pollfd* f, nfds_t n, int t) { return ::poll(f, n, t); };
    ssize_t (*readlink)(const char*, char*, size_t) = [](const char* p, char* b, size_t n) { return ::readlink(p, b, n); };
};
PcmOs os;

// ---- hw_params configuration space, as the kernel's refine and spikes/tone/tone.c use it ----

snd_mask* pmask(snd_pcm_hw_params* p, int n) { return &p->masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK]; }
snd_interval* pint(snd_pcm_hw_params* p, int n) { return &p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL]; }

void hw_any(snd_pcm_hw_params* p) {
    std::memset(p, 0, sizeof *p);
    for (int n = SNDRV_PCM_HW_PARAM_FIRST_MASK; n <= SNDRV_PCM_HW_PARAM_LAST_MASK; n++)
        std::memset(pmask(p, n)->bits, 0xff, sizeof pmask(p, n)->bits);
    for (int n = SNDRV_PCM_HW_PARAM_FIRST_INTERVAL; n <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL; n++) {
        pint(p, n)->min = 0;
        pint(p, n)->max = UINT_MAX;
    }
    p->rmask = ~0u;
    p->info = ~0u;
}

void mask_only(snd_pcm_hw_params* p, int n, unsigned bit) {
    snd_mask* m = pmask(p, n);
    std::memset(m->bits, 0, sizeof m->bits);
    m->bits[bit >> 5] |= 1u << (bit & 31);
}

void int_only(snd_pcm_hw_params* p, int n, unsigned v) {
    snd_interval* i = pint(p, n);
    i->min = i->max = v;
    i->openmin = i->openmax = 0;
    i->integer = 1;
}

int card_index(const char* id) {
    char path[96], target[64];
    std::snprintf(path, sizeof path, "/proc/asound/%s", id);
    const ssize_t n = os.readlink(path, target, sizeof target - 1);
    if (n <= 0) return -1;
    target[n] = '\0';
    if (std::strncmp(target, "card", 4) != 0) return -1;
    return std::atoi(target + 4);
}

int env_int(const char* name, int fallback) {
    const char* v = std::getenv(name);
    return (v && *v) ? std::atoi(v) : fallback;
}

void add_ns(timespec& t, int64_t ns) {
    t.tv_nsec += ns;
    while (t.tv_nsec >= 1000000000L) {
        t.tv_nsec -= 1000000000L;
        ++t.tv_sec;
    }
}

class AlsaAudio final : public AudioDevice {
public:
    ~AlsaAudio() override {
        stop();
        if (fd_ >= 0) os.close(fd_);
        if (cap_fd_ >= 0) os.close(cap_fd_);
        delete[] fbuf_;
        delete[] obuf_;
        delete[] cap_i_;
        delete[] cap_f_;
    }

    bool open(const AudioConfig& want) override {
        cfg_ = want;
        if (cfg_.block != 64) {
            plog("audio: block %d requested; the engine block is 64 (ADR-0005)", cfg_.block);
            cfg_.block = 64;
        }
        const char* card = std::getenv("KERN_ALSA_CARD");
        if (!card || !*card) card = "ADA2";
        std::string usb_pick;
        if (std::strcmp(card, "usb") == 0) {   // the first USB interface that plays at 44.1 kHz
            const char* panel = std::getenv("KERN_SURFACE_CARD");
            usb_pick = plat::alsa_pick_usb_playback(plat::alsa_list_cards(), panel && *panel ? panel : "Force");
            if (usb_pick.empty()) {
                plog("audio: KERN_ALSA_CARD=usb: no USB audio interface that plays at 44100 Hz");
                return false;
            }
            plog("audio: KERN_ALSA_CARD=usb: using card '%s'", usb_pick.c_str());
            card = usb_pick.c_str();
        }
        flex_ = std::strcmp(card, "ADA2") != 0;
        int period = env_int("KERN_ALSA_PERIOD", cfg_.period);
        const int periods = env_int("KERN_ALSA_PERIODS", cfg_.periods);
        if (period < cfg_.block) period = cfg_.block;
        if (period > 4096) period = 4096;
        if (cfg_.out_channels < 1 || cfg_.out_channels > 8) cfg_.out_channels = 4;
        period = (period + cfg_.block - 1) / cfg_.block * cfg_.block;   // whole engine blocks per period

        std::snprintf(card_, sizeof card_, "%s", card);
        cfg_.period = period;
        cfg_.periods = periods;
        unsigned msbits = 0;
        if (!open_pcm(true, &msbits)) return false;
        const size_t n = static_cast<size_t>(cfg_.period) * static_cast<size_t>(cfg_.out_channels);
        fbuf_ = new float[n]();
        obuf_ = new uint8_t[n * 4]();   // the widest format, S32_LE
        std::snprintf(name_, sizeof name_, "alsa:%s", card);
        plog("audio: %s: %d Hz, %d ch %s, period %d x %d (buffer %d frames, %.2f ms), msbits %u",
             card, cfg_.rate, cfg_.out_channels, fmt_name(), cfg_.period, cfg_.periods, buffer_,
             1000.0 * buffer_ / cfg_.rate, msbits);
        const char* in_env = std::getenv("KERN_AUDIO_INPUT");
        const bool want_in = want.in_channels > 0 && !(in_env && in_env[0] == '0');
        cfg_.in_channels = 0;
        if (want_in && open_capture()) {
            cfg_.in_channels = kInChannels;
            cap_i_ = new int32_t[size_t(cfg_.period) * kInChannels]();
            cap_f_ = new float[size_t(cfg_.period) * kInChannels]();
            plog("audio: %s: capture %d ch S32_LE, period %d x %d, not linked", card, kInChannels, cfg_.period,
                 cap_periods_);
        }
        return true;
    }

    // The capture PCM beside playback (inputs 1/2), prepared, not started. false: no input, logged.
    bool open_capture() {
        const int idx = card_index(card_);
        char path[64];
        std::snprintf(path, sizeof path, "/dev/snd/pcmC%dD0c", idx);
        cap_fd_ = idx < 0 ? -1 : os.open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
        if (cap_fd_ < 0) {
            plog("audio: %s: no capture (%s): running without input", card_, idx < 0 ? "no card" : std::strerror(errno));
            return false;
        }
        // Four periods of room (MPC runs two [V:S12 "ALSA"]): a late period on this side costs nothing.
        bool ok = false;
        static constexpr int kTry[2] = {4, 2};
        for (int periods : kTry) {
            snd_pcm_hw_params p;
            hw_any(&p);
            mask_only(&p, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
            mask_only(&p, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S32_LE);
            mask_only(&p, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
            int_only(&p, SNDRV_PCM_HW_PARAM_RATE, static_cast<unsigned>(cfg_.rate));
            int_only(&p, SNDRV_PCM_HW_PARAM_CHANNELS, kInChannels);
            int_only(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, static_cast<unsigned>(cfg_.period));
            int_only(&p, SNDRV_PCM_HW_PARAM_PERIODS, static_cast<unsigned>(periods));
            if (os.ioctl(cap_fd_, SNDRV_PCM_IOCTL_HW_PARAMS, &p) < 0) continue;
            if (static_cast<int>(pint(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->min) != cfg_.period) continue;
            cap_periods_ = periods;
            cap_buffer_ = static_cast<int>(pint(&p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->min);
            ok = true;
            break;
        }
        if (ok) {
            snd_pcm_sw_params sw;
            std::memset(&sw, 0, sizeof sw);
            sw.tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
            sw.period_step = 1;
            sw.avail_min = static_cast<snd_pcm_uframes_t>(cfg_.period);
            sw.start_threshold = static_cast<snd_pcm_uframes_t>(INT_MAX);   // started by run()
            sw.stop_threshold = static_cast<snd_pcm_uframes_t>(cap_buffer_);
            sw.proto = SNDRV_PCM_VERSION;
            ok = os.ioctl(cap_fd_, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) == 0 &&
                 os.ioctl(cap_fd_, SNDRV_PCM_IOCTL_PREPARE, nullptr) == 0;
        }
        if (!ok) {
            plog("audio: %s: capture refused 2 ch S32_LE, period %d: %s; running without input", card_, cfg_.period,
                 std::strerror(errno));
            os.close(cap_fd_);
            cap_fd_ = -1;
        }
        return ok;
    }

    // One period of input into cap_f_, before the engine renders it. Never blocks.
    void read_capture() {
        if (cap_fd_ < 0) return;
        const int period = cfg_.period;
        int got = 0;
        while (got < period) {
            snd_xferi x;
            std::memset(&x, 0, sizeof x);
            x.buf = cap_i_ + static_cast<size_t>(got) * kInChannels;
            x.frames = static_cast<snd_pcm_uframes_t>(period - got);
            if (os.ioctl(cap_fd_, SNDRV_PCM_IOCTL_READI_FRAMES, &x) == 0) {
                if (x.result <= 0) break;
                got += static_cast<int>(x.result);
                continue;
            }
            const int e = errno;
            if (e == EINTR) continue;
            if (e == EAGAIN) break;   // not there yet: the rest of this period is silence
            if (e == EPIPE || e == ESTRPIPE) {   // overrun: start again, this period silent
                cap_xruns_.fetch_add(1, std::memory_order_relaxed);
                if (os.ioctl(cap_fd_, SNDRV_PCM_IOCTL_PREPARE, nullptr) == 0 &&
                    os.ioctl(cap_fd_, SNDRV_PCM_IOCTL_START, nullptr) == 0)
                    break;
            }
            cap_errno_ = errno ? errno : e;   // anything else: no input for the rest of the session
            os.close(cap_fd_);
            cap_fd_ = -1;
            return;
        }
        std::memset(cap_i_ + static_cast<size_t>(got) * kInChannels, 0,
                    sizeof(int32_t) * static_cast<size_t>(period - got) * kInChannels);
        plat::s32_to_float(cap_i_, cap_f_, period * kInChannels);
        // A backlog past two periods (after a stall) is skipped, so the input stays this close.
        snd_pcm_sframes_t d = 0;
        if (os.ioctl(cap_fd_, SNDRV_PCM_IOCTL_DELAY, &d) == 0 && d > 2 * period) {
            snd_pcm_uframes_t skip = static_cast<snd_pcm_uframes_t>(d - period);
            if (os.ioctl(cap_fd_, SNDRV_PCM_IOCTL_FORWARD, &skip) == 0) cap_skips_++;
        }
    }

    // Opens the card's playback PCM with cfg_ (rate, channels, period, periods) and prepares it.
    // Also the reopen after a device failure, from the audio thread: no allocation, and `loud` false
    // keeps a retry every second out of the log. The first open may narrow cfg_ to what was granted;
    // a reopen must get exactly that again.
    bool open_pcm(bool loud, unsigned* msbits) {
        const char* card = card_;
        const int period = cfg_.period, periods = cfg_.periods;
        const int idx = card_index(card);
        if (idx < 0) {
            if (loud) plog("audio: ALSA card '%s' not found in /proc/asound", card);
            return false;
        }
        char path[64];
        std::snprintf(path, sizeof path, "/dev/snd/pcmC%dD0p", idx);
        fd_ = os.open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
        if (fd_ < 0) {
            if (loud)
                plog("audio: %s (%s): %s%s", path, card, std::strerror(errno),
                     errno == EBUSY ? " (is MPC still running?)" : "");
            return false;
        }

        // What to try, in order. ADA2 and every reopen: one combination (S32_LE, cfg_.out_channels). Another
        // card's first open: S32_LE, S24_3LE, S16_LE, each with the channels asked for and then 2.
        struct Try { snd_pcm_format_t fmt; int ch; };
        Try tries[6];
        int ntry = 0;
        if (!flex_ || !loud) {
            tries[ntry++] = {loud ? SNDRV_PCM_FORMAT_S32_LE : fmt_, cfg_.out_channels};
        } else {
            static constexpr snd_pcm_format_t kFmts[3] = {SNDRV_PCM_FORMAT_S32_LE, SNDRV_PCM_FORMAT_S24_3LE,
                                                          SNDRV_PCM_FORMAT_S16_LE};
            for (snd_pcm_format_t f : kFmts) {
                tries[ntry++] = {f, cfg_.out_channels};
                if (cfg_.out_channels != 2) tries[ntry++] = {f, 2};
            }
        }
        snd_pcm_hw_params p;
        bool granted = false;
        for (int t = 0; t < ntry && !granted; ++t) {
            hw_any(&p);
            mask_only(&p, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
            mask_only(&p, SNDRV_PCM_HW_PARAM_FORMAT, static_cast<unsigned>(tries[t].fmt));
            mask_only(&p, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
            int_only(&p, SNDRV_PCM_HW_PARAM_RATE, static_cast<unsigned>(cfg_.rate));
            int_only(&p, SNDRV_PCM_HW_PARAM_CHANNELS, static_cast<unsigned>(tries[t].ch));
            int_only(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, static_cast<unsigned>(period));
            int_only(&p, SNDRV_PCM_HW_PARAM_PERIODS, static_cast<unsigned>(periods));
            if (os.ioctl(fd_, SNDRV_PCM_IOCTL_HW_PARAMS, &p) == 0) {
                granted = true;
                if (loud) {
                    fmt_ = tries[t].fmt;
                    cfg_.out_channels = tries[t].ch;
                }
            }
        }
        if (!granted) {
            if (loud)
                plog("audio: %s: %d Hz, %d ch, %s, period %d x %d refused: %s", card, cfg_.rate,
                     cfg_.out_channels, flex_ ? "S32_LE / S24_3LE / S16_LE" : "S32_LE", period, periods,
                     std::strerror(errno));
            os.close(fd_);
            fd_ = -1;
            return false;
        }
        if (!loud && (static_cast<int>(pint(&p, SNDRV_PCM_HW_PARAM_RATE)->min) != cfg_.rate ||
                      static_cast<int>(pint(&p, SNDRV_PCM_HW_PARAM_CHANNELS)->min) != cfg_.out_channels ||
                      static_cast<int>(pint(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->min) != cfg_.period)) {
            os.close(fd_);   // a reopen that came back different would overrun fbuf_/obuf_
            fd_ = -1;
            return false;
        }
        cfg_.rate = static_cast<int>(pint(&p, SNDRV_PCM_HW_PARAM_RATE)->min);
        cfg_.out_channels = static_cast<int>(pint(&p, SNDRV_PCM_HW_PARAM_CHANNELS)->min);
        cfg_.period = static_cast<int>(pint(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->min);
        cfg_.periods = static_cast<int>(pint(&p, SNDRV_PCM_HW_PARAM_PERIODS)->min);
        buffer_ = static_cast<int>(pint(&p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->min);

        snd_pcm_sw_params sw;
        std::memset(&sw, 0, sizeof sw);
        sw.tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
        sw.period_step = 1;
        sw.avail_min = static_cast<snd_pcm_uframes_t>(cfg_.period);
        sw.start_threshold = static_cast<snd_pcm_uframes_t>(buffer_);   // starts once the prefill is in
        sw.stop_threshold = static_cast<snd_pcm_uframes_t>(buffer_);
        sw.proto = SNDRV_PCM_VERSION;
        if (os.ioctl(fd_, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) < 0 || os.ioctl(fd_, SNDRV_PCM_IOCTL_PREPARE, nullptr) < 0) {
            if (loud) plog("audio: %s: sw_params/prepare: %s", card, std::strerror(errno));
            os.close(fd_);
            fd_ = -1;
            return false;
        }
        if (msbits) *msbits = p.msbits;
        return true;
    }

    bool start(AudioCallback cb, void* user) override {
        if (fd_ < 0 || running_.load()) return false;
        cb_ = cb;
        user_ = user;
        running_.store(true);
        if (pthread_create(&thread_, nullptr, &AlsaAudio::entry, this) != 0) {
            running_.store(false);
            plog("audio: thread failed to start");
            return false;
        }
        return true;
    }

    void stop() override {
        if (!running_.exchange(false)) return;
        pthread_join(thread_, nullptr);
        if (fd_ >= 0) os.ioctl(fd_, SNDRV_PCM_IOCTL_DROP, nullptr);
        if (cap_fd_ >= 0) os.ioctl(cap_fd_, SNDRV_PCM_IOCTL_DROP, nullptr);
        if (cfg_.in_channels > 0)
            plog("audio: capture: %u overruns, %u skips forward%s%s", cap_xruns_.load(), cap_skips_,
                 cap_errno_ ? "; closed after: " : "", cap_errno_ ? std::strerror(cap_errno_) : "");
        plog("audio: stopped; %u xruns, %u stalls, %u recoveries, %u reopens%s%s%s", xruns_.load(),
             stalls_.load(), recoveries_, reopens_, last_errno_ ? "; last device error: " : "",
             last_errno_ ? std::strerror(last_errno_) : "", fd_ < 0 ? " (no device at stop)" : "");
        log_render_times();
    }

    const AudioConfig& config() const override { return cfg_; }
    uint32_t xruns() const override { return xruns_.load(std::memory_order_relaxed); }
    const char* name() const override { return name_; }

private:
    static void* entry(void* self) {
        static_cast<AlsaAudio*>(self)->run();
        return nullptr;
    }

    void render_period() {
        const int ch = cfg_.out_channels;
        timespec t0{}, t1{};
        clock_gettime(CLOCK_MONOTONIC, &t0);
        read_capture();
        const bool in = cap_fd_ >= 0;
        for (int off = 0; off < cfg_.period; off += cfg_.block)
            cb_(user_, fbuf_ + static_cast<size_t>(off) * ch, ch,
                in ? cap_f_ + static_cast<size_t>(off) * kInChannels : nullptr, in ? kInChannels : 0, cfg_.block);
        convert(cfg_.period * ch);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        const int64_t us = (t1.tv_sec - t0.tv_sec) * 1000000LL + (t1.tv_nsec - t0.tv_nsec) / 1000;
        const int64_t bin = us / kRenderBinUs;
        ++render_hist_[bin < kRenderBins ? bin : kRenderBins - 1];
        if (us > render_max_us_) render_max_us_ = us;
    }

    // fbuf_ into obuf_ in the device's format.
    void convert(int n) {
        switch (fmt_) {
        case SNDRV_PCM_FORMAT_S24_3LE: plat::float_to_s24_3le(fbuf_, obuf_, n); break;
        case SNDRV_PCM_FORMAT_S16_LE: plat::float_to_s16(fbuf_, reinterpret_cast<int16_t*>(obuf_), n); break;
        default: plat::float_to_s32(fbuf_, reinterpret_cast<int32_t*>(obuf_), n); break;
        }
    }
    int sample_bytes() const { return fmt_ == SNDRV_PCM_FORMAT_S24_3LE ? 3 : fmt_ == SNDRV_PCM_FORMAT_S16_LE ? 2 : 4; }
    const char* fmt_name() const {
        return fmt_ == SNDRV_PCM_FORMAT_S24_3LE ? "S24_3LE" : fmt_ == SNDRV_PCM_FORMAT_S16_LE ? "S16_LE" : "S32_LE";
    }

    // Render time per period (engine blocks + conversion), for M2's period choice [A04]: logged at
    // stop as percentiles of the period. Filled only by the audio thread; read after it joined.
    void log_render_times() const {
        uint64_t n = 0;
        for (uint32_t c : render_hist_) n += c;
        if (n == 0) return;
        const double period_us = 1e6 * cfg_.period / cfg_.rate;
        auto pct = [&](double q) {
            const uint64_t want = static_cast<uint64_t>(q * static_cast<double>(n - 1)) + 1;
            uint64_t acc = 0;
            for (int i = 0; i < kRenderBins; ++i)
                if ((acc += render_hist_[i]) >= want) return (i + 1) * kRenderBinUs;
            return kRenderBins * kRenderBinUs;
        };
        const int p50 = pct(0.5), p99 = pct(0.99), p999 = pct(0.999);
        plog("audio: render per period (%.0f us, %llu periods): p50 <%d us, p99 <%d us, p99.9 <%d us, max %lld us (%.0f%%)",
             period_us, static_cast<unsigned long long>(n), p50, p99, p999,
             static_cast<long long>(render_max_us_), 100.0 * static_cast<double>(render_max_us_) / period_us);
    }

    // Silence for all but one period: the next rendered period fills the buffer and starts the
    // stream (start_threshold = buffer).
    bool prefill() {
        for (int i = 0; i < cfg_.periods - 1; ++i)
            if (!write_period(reinterpret_cast<const uint8_t*>(zeros_), false)) return false;
        return true;
    }

    // Writes one period from `src`. false: the stream failed (dead_errno_ set); run() recovers.
    bool write_period(const uint8_t* src, bool recover) {
        int frames = cfg_.period;
        int stalled = 0;
        while (frames > 0 && running_.load(std::memory_order_relaxed)) {
            snd_xferi x;
            std::memset(&x, 0, sizeof x);
            x.buf = const_cast<uint8_t*>(src);
            x.frames = static_cast<snd_pcm_uframes_t>(frames);
            if (os.ioctl(fd_, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x) == 0) {
                frames -= static_cast<int>(x.result);
                src += static_cast<size_t>(x.result) * static_cast<size_t>(cfg_.out_channels) * static_cast<size_t>(sample_bytes());
                continue;
            }
            const int e = errno;
            if (e == EINTR) continue;
            if (e == EAGAIN) {
                pollfd pfd{fd_, POLLOUT, 0};
                if (os.poll(&pfd, 1, 200) == 0) {   // 200 ms without room: the stream is stuck
                    stalls_.fetch_add(1, std::memory_order_relaxed);
                    if (++stalled >= 10) {
                        dead_errno_ = ETIMEDOUT;
                        return false;
                    }
                }
                continue;
            }
            if ((e == EPIPE || e == ESTRPIPE) && recover) {
                xruns_.fetch_add(1, std::memory_order_relaxed);
                if (e == ESTRPIPE) {
                    int r = -1;
                    for (int i = 0; i < 1000 && (r = os.ioctl(fd_, SNDRV_PCM_IOCTL_RESUME, nullptr)) < 0 && errno == EAGAIN; ++i)
                        usleep(1000);
                    if (r == 0) continue;   // resumed where it stopped: no PREPARE, which would drop it
                }
                if (os.ioctl(fd_, SNDRV_PCM_IOCTL_PREPARE, nullptr) < 0) {
                    dead_errno_ = errno;
                    return false;
                }
                // Silence ahead of the pending data, so the restart begins with a full buffer.
                if (!prefill()) return false;
                continue;
            }
            dead_errno_ = e;
            return false;
        }
        return true;
    }

    // After a failed write: DROP, PREPARE and refill; if the stream won't come back, close and
    // reopen the device. false: no device now (fd_ closed); run() retries a reopen every second.
    bool recover() {
        last_errno_ = dead_errno_;
        dead_errno_ = 0;
        if (fd_ >= 0) {
            os.ioctl(fd_, SNDRV_PCM_IOCTL_DROP, nullptr);
            if (os.ioctl(fd_, SNDRV_PCM_IOCTL_PREPARE, nullptr) == 0 && prefill()) {
                ++recoveries_;
                return true;
            }
            os.close(fd_);
            fd_ = -1;
        }
        return reopen();
    }

    bool reopen() {
        if (!open_pcm(false, nullptr)) return false;
        if (!prefill()) {
            os.close(fd_);
            fd_ = -1;
            return false;
        }
        ++reopens_;
        return true;
    }

    void run() {
        sys::set_thread_realtime("kern-audio", 80, 3);
        sys::set_flush_denormals();
        bool ok = prefill() || recover();
        if (cap_fd_ >= 0 && os.ioctl(cap_fd_, SNDRV_PCM_IOCTL_START, nullptr) < 0) {   // with playback's start
            cap_errno_ = errno;
            os.close(cap_fd_);
            cap_fd_ = -1;
        }
        const int64_t ns = static_cast<int64_t>(cfg_.period) * 1000000000LL / cfg_.rate;
        const int64_t retry_periods = 1000000000LL / ns + 1;   // a reopen try about every second
        while (running_.load(std::memory_order_relaxed)) {
            if (ok) {
                render_period();
                if (!write_period(obuf_, true) && running_.load(std::memory_order_relaxed)) ok = recover();
                continue;
            }
            // No device: keep the engine's clock running at the real-time pace, output discarded.
            timespec next{};
            clock_gettime(CLOCK_MONOTONIC, &next);
            for (int64_t i = 0; i < retry_periods && running_.load(std::memory_order_relaxed); ++i) {
                render_period();
                add_ns(next, ns);
                clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
            }
            if (running_.load(std::memory_order_relaxed)) ok = reopen();
        }
    }

    static constexpr int kZeroSamples = 4096 * 8;   // largest period x channels; silence for refills
    static constexpr int kInChannels = 2;            // ADA2's inputs [V:S13]
    AudioConfig cfg_{};
    int fd_ = -1;
    int buffer_ = 0;
    float* fbuf_ = nullptr;
    uint8_t* obuf_ = nullptr;   // one period in the device format
    snd_pcm_format_t fmt_ = SNDRV_PCM_FORMAT_S32_LE;
    bool flex_ = false;         // a card other than ADA2: other formats and 2 channels may be tried
    int32_t zeros_[kZeroSamples]{};
    AudioCallback cb_ = nullptr;
    void* user_ = nullptr;
    pthread_t thread_{};
    std::atomic<bool> running_{false};
    std::atomic<uint32_t> xruns_{0};
    std::atomic<uint32_t> stalls_{0};
    int dead_errno_ = 0;
    int last_errno_ = 0;        // the last failure recover() handled, for the stop log
    uint32_t recoveries_ = 0;   // DROP + PREPARE brought the stream back (audio thread only)
    uint32_t reopens_ = 0;      // the device had to be closed and opened again
    char card_[32] = "";
    // Capture (inputs 1/2), the audio thread's after open; -1: none.
    int cap_fd_ = -1;
    int cap_periods_ = 0;
    int cap_buffer_ = 0;
    int32_t* cap_i_ = nullptr;
    float* cap_f_ = nullptr;
    std::atomic<uint32_t> cap_xruns_{0};
    uint32_t cap_skips_ = 0;
    int cap_errno_ = 0;
    static constexpr int kRenderBinUs = 10;
    static constexpr int kRenderBins = 1000;   // 10 ms; slower periods count in the last bin
    uint32_t render_hist_[kRenderBins]{};
    int64_t render_max_us_ = 0;
    char name_[48] = "alsa";
};

}  // namespace

AudioDevice* make_audio_device() { return plat::with_null_fallback(new AlsaAudio()); }

}  // namespace kern
