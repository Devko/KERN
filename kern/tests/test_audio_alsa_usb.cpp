// A USB audio interface as the Force's only audio device (SM15, docs/concept/38 §3): the card lists in
// /proc/asound (a fake tree), the choice of "usb", the S24_3LE and S16_LE converters, and AlsaAudio's
// open on a card that refuses S32_LE and 4 channels (a scripted PCM), where ADA2's path stays exactly
// S32_LE with the channels asked for.
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#define make_audio_device make_alsa_audio_device_for_test
#include "platform/force/audio_alsa.cpp"
#undef make_audio_device

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

namespace fake {
using kern::pint;
using kern::pmask;

// What the "card" accepts: a format bit (SNDRV_PCM_FORMAT_*) mask and a channel set.
std::atomic<unsigned long long> ok_formats{0};   // bit n: format number n (S24_3LE is 32: 64 bits)
std::atomic<unsigned> ok_channels{0};   // bit n: n channels
std::atomic<int> last_fmt{-1}, last_ch{0}, hw_calls{0};
std::atomic<long> frames{0};
std::atomic<int> bytes_ok{0}, bytes_bad{0};
std::atomic<unsigned> want_fmt_bytes{0};   // frame bytes of the granted format, for the content check
constexpr int kFd = 91;

int open(const char* path, int) {
    if (path[std::strlen(path) - 1] == 'c') { errno = ENODEV; return -1; }   // no capture on this card
    return kFd;
}
int close(int) { return 0; }
ssize_t readlink(const char*, char* b, size_t n) {
    const char t[] = "card1";
    const size_t k = sizeof t - 1 < n ? sizeof t - 1 : n;
    std::memcpy(b, t, k);
    return ssize_t(k);
}
int poll(pollfd*, nfds_t, int) { return 1; }

int fmt_of(snd_pcm_hw_params* p) {
    const unsigned long long m = pmask(p, SNDRV_PCM_HW_PARAM_FORMAT)->bits[0] |
                                 (unsigned long long)pmask(p, SNDRV_PCM_HW_PARAM_FORMAT)->bits[1] << 32;
    for (int f = 0; f < 64; ++f)
        if (m & (1ull << f)) return f;
    return -1;
}

int ioctl(int, unsigned long req, void* arg) {
    switch (req) {
    case SNDRV_PCM_IOCTL_HW_PARAMS: {
        auto* p = static_cast<snd_pcm_hw_params*>(arg);
        ++hw_calls;
        const int f = fmt_of(p);
        const unsigned ch = pint(p, SNDRV_PCM_HW_PARAM_CHANNELS)->min;
        if (f < 0 || !(ok_formats.load() & (1ull << f)) || ch > 31 || !(ok_channels.load() & (1u << ch))) {
            errno = EINVAL;
            return -1;
        }
        last_fmt = f;
        last_ch = int(ch);
        const unsigned b = pint(p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->min * pint(p, SNDRV_PCM_HW_PARAM_PERIODS)->min;
        pint(p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->min = pint(p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->max = b;
        p->msbits = 24;
        return 0;
    }
    case SNDRV_PCM_IOCTL_SW_PARAMS: case SNDRV_PCM_IOCTL_PREPARE: case SNDRV_PCM_IOCTL_DROP: return 0;
    case SNDRV_PCM_IOCTL_WRITEI_FRAMES: {
        timespec ts{0, 100000};
        nanosleep(&ts, nullptr);
        auto* x = static_cast<snd_xferi*>(arg);
        // The callback plays +0.5 on every channel: check the bytes of each frame once audio flows.
        const auto* b = static_cast<const uint8_t*>(x->buf);
        const unsigned fb = want_fmt_bytes.load();
        if (frames.load() > 2000 && fb) {   // past the silent prefill
            bool good = true;
            for (unsigned c = 0; c < fb; c += fb / unsigned(last_ch.load())) {
                const uint8_t* s = b + c;
                if (last_fmt == SNDRV_PCM_FORMAT_S24_3LE) good = good && s[0] == 0 && s[1] == 0 && s[2] == 0x40;
                else if (last_fmt == SNDRV_PCM_FORMAT_S16_LE) good = good && s[0] == 0 && s[1] == 0x40;
                else good = good && s[0] == 0 && s[1] == 0 && s[2] == 0 && s[3] == 0x40;
            }
            ++(good ? bytes_ok : bytes_bad);
        }
        x->result = static_cast<snd_pcm_sframes_t>(x->frames);
        frames += long(x->frames);
        return 0;
    }
    default: errno = ENOTTY; return -1;
    }
}
}  // namespace fake

static void cb(void*, float* out, int ch, const float*, int, int n) {
    for (int i = 0; i < n * ch; ++i) out[i] = 0.5f;
}

static void mk(const std::string& d) {
    for (size_t i = 1; i <= d.size(); ++i)
        if (i == d.size() || d[i] == '/') ::mkdir(d.substr(0, i).c_str(), 0755);
}
static void put(const std::string& path, const std::string& text) {
    mk(path.substr(0, path.rfind('/')));
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
    }
}

static void test_cards() {
    char tmpl[] = "/tmp/kern-alsatest-XXXXXX";
    if (!mkdtemp(tmpl)) { CHECK(false); return; }
    const std::string P = tmpl;
    put(P + "/cards",
        " 0 [Force          ]: USB-Audio - Akai Pro Force\n"
        "                      Akai Pro Force at usb-ehci-2-1.5, full speed\n"
        " 1 [ADA2           ]: ADA2 - ADA2\n"
        "                      ADA2\n"
        " 2 [Scarlett2i2    ]: USB-Audio - Scarlett 2i2 USB\n"
        "                      Focusrite Scarlett 2i2 USB at usb-ehci-2-1.1, high speed\n"
        " 3 [Cheap          ]: USB-Audio - Cheap Card\n"
        "                      Cheap at usb-ehci-2-1.2, full speed\n");
    put(P + "/card0/usbid", "09e8:0040\n");
    put(P + "/card2/usbid", "1235:8210\n");
    put(P + "/card3/usbid", "0d8c:0014\n");
    put(P + "/card2/stream0",
        "Focusrite Scarlett 2i2 USB at usb-ehci-2-1.1, high speed : USB Audio\n\n"
        "Playback:\n  Status: Stop\n  Interface 1\n    Altset 1\n    Format: S24_3LE\n    Channels: 2\n"
        "    Endpoint: 0x01 (1 OUT) (ASYNC)\n    Rates: 44100, 48000, 88200, 96000\n\n"
        "Capture:\n  Status: Stop\n  Interface 2\n    Altset 1\n    Format: S24_3LE\n    Channels: 2\n"
        "    Rates: 44100, 48000\n");
    put(P + "/card3/stream0",
        "Cheap at usb-ehci-2-1.2, full speed : USB Audio\n\n"
        "Playback:\n  Status: Stop\n  Interface 1\n    Altset 1\n    Format: S16_LE\n    Channels: 2\n"
        "    Rates: 48000\n");
    const auto cards = kern::plat::alsa_list_cards(P);
    CHECK(cards.size() == 4);
    if (cards.size() == 4) {
        CHECK(cards[0].usb && !cards[0].playback);   // the panel: no PCM
        CHECK(!cards[1].usb && !cards[1].playback);  // ADA2 is not USB
        CHECK(cards[2].usb && cards[2].playback && cards[2].capture && cards[2].rate_44100);
        CHECK(cards[2].play_channels == 2 && cards[2].s24_3 && !cards[2].s32 && !cards[2].s16);
        CHECK(cards[3].playback && !cards[3].rate_44100 && cards[3].s16);
    }
    CHECK(kern::plat::alsa_pick_usb_playback(cards, "Force") == "Scarlett2i2");
    // Without the Scarlett: the only USB playback card does not play at 44.1 kHz: none.
    std::vector<kern::plat::AlsaCardInfo> two = {cards[0], cards[1], cards[3]};
    CHECK(kern::plat::alsa_pick_usb_playback(two, "Force").empty());
    // Ranges in a Rates line.
    kern::plat::AlsaCardInfo r;
    kern::plat::alsa_parse_stream("Playback:\n    Rates: 8000 - 96000\n", r);
    CHECK(r.rate_44100);
    kern::plat::AlsaCardInfo r2;
    kern::plat::alsa_parse_stream("Playback:\n    Rates: 8000 - 22050, 48000\n", r2);
    CHECK(!r2.rate_44100);
    const std::string cmd = "rm -rf '" + P + "'";
    if (std::system(cmd.c_str()) != 0) {}
}

static void test_convert() {
    const float in[6] = {0.5f, -1.0f, 1.0f, 2.0f, NAN, -0.25f};
    uint8_t o[18];
    kern::plat::float_to_s24_3le(in, o, 6);
    CHECK(o[0] == 0 && o[1] == 0 && o[2] == 0x40);        // 0.5 -> 0x400000
    CHECK(o[3] == 0 && o[4] == 0 && o[5] == 0x80);        // -1 -> 0x800000
    CHECK(o[6] == 0xff && o[7] == 0xff && o[8] == 0x7f);  // +1 clips to 0x7fffff
    CHECK(o[9] == 0xff && o[10] == 0xff && o[11] == 0x7f);  // 2.0 clips
    CHECK(o[12] == 0 && o[13] == 0 && o[14] == 0);        // NaN is silence
    CHECK(o[15] == 0 && o[16] == 0 && o[17] == 0xe0);     // -0.25 -> 0xe00000
    int16_t s[6];
    kern::plat::float_to_s16(in, s, 6);
    CHECK(s[0] == 16384 && s[1] == -32768 && s[2] == 32767 && s[3] == 32767 && s[4] == 0 && s[5] == -8192);
}

static void run_open(const char* card, unsigned long long fmts, unsigned chans, bool expect_open, int expect_fmt, int expect_ch) {
    setenv("KERN_ALSA_CARD", card, 1);
    fake::ok_formats = fmts;
    fake::ok_channels = chans;
    fake::last_fmt = -1;
    fake::frames = 0;
    fake::bytes_ok = fake::bytes_bad = 0;
    auto* dev = new kern::AlsaAudio();
    kern::AudioConfig want{};
    want.rate = 44100;
    want.block = 64;
    want.period = 128;
    want.periods = 3;
    want.out_channels = 4;
    const bool opened = dev->open(want);
    CHECK(opened == expect_open);
    if (opened) {
        CHECK(fake::last_fmt == expect_fmt);
        CHECK(dev->config().out_channels == expect_ch);
        const int sb = expect_fmt == SNDRV_PCM_FORMAT_S24_3LE ? 3 : expect_fmt == SNDRV_PCM_FORMAT_S16_LE ? 2 : 4;
        fake::want_fmt_bytes = unsigned(sb * expect_ch);
        CHECK(dev->start(cb, nullptr));
        for (int t = 0; t < 2000 && fake::bytes_ok.load() < 20; t += 5) {
            timespec ts{0, 5000000};
            nanosleep(&ts, nullptr);
        }
        CHECK(fake::bytes_ok.load() >= 20 && fake::bytes_bad.load() == 0);
        dev->stop();
    }
    delete dev;
}

int main() {
    alarm(60);
    kern::os.open = fake::open;
    kern::os.close = fake::close;
    kern::os.ioctl = fake::ioctl;
    kern::os.poll = fake::poll;
    kern::os.readlink = fake::readlink;
    setenv("KERN_AUDIO_INPUT", "0", 1);
    test_cards();
    test_convert();
    const unsigned long long S32 = 1ull << SNDRV_PCM_FORMAT_S32_LE, S24 = 1ull << SNDRV_PCM_FORMAT_S24_3LE,
                             S16 = 1ull << SNDRV_PCM_FORMAT_S16_LE;
    // An interface with S24_3LE and 2 channels only: the open walks down to it; the engine gets 2 channels.
    run_open("Scarlett2i2", S24, 1u << 2, true, SNDRV_PCM_FORMAT_S24_3LE, 2);
    // An 8-channel interface with S32_LE: 4 channels in S32_LE at once, like ADA2.
    run_open("Pro8", S32 | S24, 1u << 4 | 1u << 8, true, SNDRV_PCM_FORMAT_S32_LE, 4);
    // 16-bit only, stereo.
    run_open("Old", S16, 1u << 2, true, SNDRV_PCM_FORMAT_S16_LE, 2);
    // Nothing the open tries: it fails (the engine then runs silent, 02 §11).
    run_open("Odd", 1ull << SNDRV_PCM_FORMAT_FLOAT_LE, 1u << 2, false, 0, 0);
    // ADA2 is never walked down: a refusal of S32_LE x 4 is a failure, as before.
    fake::hw_calls = 0;
    run_open("ADA2", S24, 1u << 2, false, 0, 0);
    CHECK(fake::hw_calls == 1);
    run_open("ADA2", S32, 1u << 4, true, SNDRV_PCM_FORMAT_S32_LE, 4);
    if (g_fail) {
        std::printf("%d checks failed\n", g_fail);
        return 1;
    }
    std::printf("audio alsa usb: ok\n");
    return 0;
}
