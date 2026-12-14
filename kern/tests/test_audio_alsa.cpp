// The Force ALSA driver's recovery paths, against a scripted PCM device (review AU-6): an xrun, a
// suspend that resumes, a hard error that DROP + PREPARE fixes, a stream with no room for 2 s, and a
// device that is gone for a while and comes back. Before the fix any of the last three ended audio
// for the rest of the set.
//
// The driver is compiled into this test from its source (it builds on any Linux: kernel headers
// only); its system calls go through the PcmOs table, which the fake below replaces.
#include <signal.h>
#include <unistd.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#define make_audio_device make_alsa_audio_device_for_test
#include "platform/force/audio_alsa.cpp"
#undef make_audio_device

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

namespace fake {

using kern::pint;

std::atomic<int> opens{0}, closes{0}, prepares{0}, drops{0}, resumes{0};
std::atomic<long> frames{0};
std::atomic<bool> open_fails{false}, prepare_fails{false}, poll_empty{false};
std::atomic<int> write_err{0};        // errno for every WRITEI while set
std::atomic<int> write_err_once{0};   // errno for the next WRITEI only
constexpr int kFd = 77;
// Capture (inputs 1/2, RESAMPLE's INPUT): its own descriptor and its own script.
constexpr int kCapFd = 78;
std::atomic<int> cap_opens{0}, cap_prepares{0}, cap_starts{0}, cap_reads{0};
std::atomic<int> cap_err_once{0}, cap_err{0};
constexpr int32_t kCapValue = 1 << 29;   // 0.25 full scale

int cap_ioctl(unsigned long req, void* arg) {
    switch (req) {
    case SNDRV_PCM_IOCTL_HW_PARAMS: {
        auto* p = static_cast<snd_pcm_hw_params*>(arg);
        const unsigned b = pint(p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->min * pint(p, SNDRV_PCM_HW_PARAM_PERIODS)->min;
        pint(p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->min = pint(p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->max = b;
        return 0;
    }
    case SNDRV_PCM_IOCTL_SW_PARAMS: case SNDRV_PCM_IOCTL_DROP: return 0;
    case SNDRV_PCM_IOCTL_PREPARE: ++cap_prepares; return 0;
    case SNDRV_PCM_IOCTL_START: ++cap_starts; return 0;
    case SNDRV_PCM_IOCTL_DELAY: *static_cast<snd_pcm_sframes_t*>(arg) = 0; return 0;
    case SNDRV_PCM_IOCTL_READI_FRAMES: {
        if (const int e = cap_err_once.exchange(0)) { errno = e; return -1; }
        if (const int e = cap_err.load()) { errno = e; return -1; }
        auto* x = static_cast<snd_xferi*>(arg);
        auto* d = static_cast<int32_t*>(x->buf);
        for (snd_pcm_uframes_t i = 0; i < 2 * x->frames; ++i) d[i] = (i & 1) ? -kCapValue : kCapValue;
        x->result = static_cast<snd_pcm_sframes_t>(x->frames);
        ++cap_reads;
        return 0;
    }
    default: errno = ENOTTY; return -1;
    }
}

int open(const char* path, int) {
    if (path[std::strlen(path) - 1] == 'c') {
        ++cap_opens;
        return kCapFd;
    }
    ++opens;
    if (open_fails) { errno = ENODEV; return -1; }
    return kFd;
}
int close(int) { ++closes; return 0; }
ssize_t readlink(const char*, char* b, size_t n) {
    const char t[] = "card0";
    const size_t k = sizeof t - 1 < n ? sizeof t - 1 : n;
    std::memcpy(b, t, k);
    return ssize_t(k);
}
int poll(pollfd*, nfds_t, int) { return poll_empty ? 0 : 1; }

int ioctl(int fd, unsigned long req, void* arg) {
    if (fd == kCapFd) return cap_ioctl(req, arg);
    switch (req) {
    case SNDRV_PCM_IOCTL_HW_PARAMS: {
        auto* p = static_cast<snd_pcm_hw_params*>(arg);
        const unsigned b = pint(p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->min * pint(p, SNDRV_PCM_HW_PARAM_PERIODS)->min;
        pint(p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->min = pint(p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->max = b;
        p->msbits = 32;
        return 0;
    }
    case SNDRV_PCM_IOCTL_SW_PARAMS: return 0;
    case SNDRV_PCM_IOCTL_PREPARE:
        ++prepares;
        if (prepare_fails) { errno = EIO; return -1; }
        return 0;
    case SNDRV_PCM_IOCTL_DROP: ++drops; return 0;
    case SNDRV_PCM_IOCTL_RESUME: ++resumes; return 0;
    case SNDRV_PCM_IOCTL_WRITEI_FRAMES: {
        timespec ts{0, 100000};   // a little device pacing, so the thread does not spin
        nanosleep(&ts, nullptr);
        if (const int e = write_err_once.exchange(0)) { errno = e; return -1; }
        if (const int e = write_err.load()) { errno = e; return -1; }
        auto* x = static_cast<snd_xferi*>(arg);
        x->result = static_cast<snd_pcm_sframes_t>(x->frames);
        frames += long(x->frames);
        return 0;
    }
    default: errno = ENOTTY; return -1;
    }
}

}  // namespace fake

static std::atomic<long> g_blocks{0};
static std::atomic<long> g_in_blocks{0}, g_in_right{0};   // blocks with an input, and with it right
static void cb(void*, float* out, int ch, const float* in, int in_ch, int n) {
    for (int i = 0; i < n * ch; ++i) out[i] = 0.f;
    ++g_blocks;
    if (in != nullptr && in_ch == 2) {
        ++g_in_blocks;
        bool right = true;
        for (int i = 0; i < n; ++i) right = right && in[2 * i] == 0.25f && in[2 * i + 1] == -0.25f;
        if (right) ++g_in_right;
    }
}

static void sleep_ms(int ms) {
    timespec ts{ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, nullptr);
}

// Waits up to `ms` for the device to take more audio.
static bool frames_move(int ms = 2000) {
    const long f0 = fake::frames.load();
    for (int t = 0; t < ms; t += 5) {
        if (fake::frames.load() > f0 + 4096) return true;
        sleep_ms(5);
    }
    return false;
}

template <class F>
static bool wait_for(F f, int ms = 3000) {
    for (int t = 0; t < ms; t += 5) {
        if (f()) return true;
        sleep_ms(5);
    }
    return f();
}

int main() {
    alarm(60);
    kern::os.open = fake::open;
    kern::os.close = fake::close;
    kern::os.ioctl = fake::ioctl;
    kern::os.poll = fake::poll;
    kern::os.readlink = fake::readlink;
    setenv("KERN_ALSA_CARD", "ADA2", 1);

    auto* dev = new kern::AlsaAudio();
    kern::AudioConfig want{};
    want.rate = 44100;
    want.block = 64;
    want.period = 128;
    want.periods = 3;
    want.out_channels = 4;
    CHECK(dev->open(want));
    CHECK(fake::opens == 1 && fake::prepares == 1);
    CHECK(dev->start(cb, nullptr));
    CHECK(frames_move());

    // Xrun: PREPARE, refill, carry on.
    fake::write_err_once = EPIPE;
    CHECK(wait_for([] { return fake::prepares.load() == 2; }));
    CHECK(frames_move());
    CHECK(dev->xruns() == 1);

    // Suspend that resumes: no PREPARE, which would throw the buffered audio away.
    fake::write_err_once = ESTRPIPE;
    CHECK(wait_for([] { return fake::resumes.load() == 1; }));
    CHECK(frames_move());
    CHECK(fake::prepares == 2);

    // A hard error (EBADFD): DROP, PREPARE, refill. It used to end audio for the session.
    fake::write_err_once = EBADFD;
    CHECK(wait_for([] { return fake::drops.load() == 1; }));
    CHECK(frames_move());
    CHECK(fake::prepares == 3 && fake::opens == 1);

    // No room for 10 polls (2 s on the device): DROP, PREPARE and on.
    fake::poll_empty = true;
    fake::write_err = EAGAIN;
    CHECK(wait_for([] { return fake::drops.load() >= 2; }));
    fake::write_err = 0;
    fake::poll_empty = false;
    CHECK(frames_move());

    // The device is gone (EIO, PREPARE fails, opening fails): the engine keeps its clock; a reopen
    // about every second brings audio back once the device is there again.
    fake::open_fails = true;
    fake::prepare_fails = true;
    fake::write_err = EIO;
    CHECK(wait_for([] { return fake::closes.load() >= 1; }));
    const long f0 = fake::frames.load(), b0 = g_blocks.load();
    sleep_ms(300);
    CHECK(fake::frames.load() == f0);
    CHECK(g_blocks.load() > b0 + 100);   // ~200 blocks in 300 ms at the real-time pace
    fake::open_fails = false;
    fake::prepare_fails = false;
    fake::write_err = 0;
    CHECK(frames_move(3000));
    CHECK(fake::opens.load() >= 2);

    dev->stop();
    delete dev;
    CHECK(fake::cap_opens == 0 && g_in_blocks == 0);   // not asked for: no capture

    // Inputs 1/2 asked for: capture opens beside playback, starts with it, and every block gets
    // its input. An overrun restarts capture alone; a hard error closes it and playback goes on.
    want.in_channels = 2;
    dev = new kern::AlsaAudio();
    CHECK(dev->open(want));
    CHECK(fake::cap_opens == 1 && dev->config().in_channels == 2);
    CHECK(dev->start(cb, nullptr));
    CHECK(frames_move());
    CHECK(fake::cap_starts == 1);
    CHECK(wait_for([] { return g_in_right.load() > 100; }));
    const int pp = fake::prepares.load();
    fake::cap_err_once = EPIPE;
    CHECK(wait_for([] { return fake::cap_prepares.load() == 2 && fake::cap_starts.load() == 2; }));
    CHECK(frames_move());
    CHECK(fake::prepares.load() == pp);   // playback untouched
    fake::cap_err = EIO;
    const long in0 = g_in_blocks.load();
    sleep_ms(100);
    const long in1 = g_in_blocks.load();
    CHECK(frames_move());
    sleep_ms(100);
    CHECK(g_in_blocks.load() == in1 && in1 >= in0);   // no input any more
    CHECK(fake::prepares.load() == pp && fake::closes.load() >= 1);
    dev->stop();
    delete dev;
    unsetenv("KERN_AUDIO_INPUT");
    // KERN_AUDIO_INPUT=0: not opened even when asked for.
    setenv("KERN_AUDIO_INPUT", "0", 1);
    dev = new kern::AlsaAudio();
    CHECK(dev->open(want));
    CHECK(fake::cap_opens == 1 && dev->config().in_channels == 0);
    delete dev;

    if (g_fail) {
        std::printf("%d checks failed\n", g_fail);
        return 1;
    }
    std::printf("audio alsa: ok\n");
    return 0;
}
