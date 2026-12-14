// Host tests for the POSIX platform layer: sample conversion, shm create/attach, vmidi, null audio.
#include <dirent.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "ipc/shm.hpp"
#include "platform/platform.hpp"
#include "platform/posix/audio_null.hpp"
#include "platform/posix/sample_convert.hpp"

static int g_fail = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                         \
        }                                                                     \
    } while (0)

using namespace kern;

static void test_convert() {
    const float in[] = {0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 2.0f, -3.0f, NAN, INFINITY, -INFINITY, 1e-9f};
    int32_t out[11];
    plat::float_to_s32(in, out, 11);
    CHECK(out[0] == 0);
    CHECK(out[1] == 1073741824);
    CHECK(out[2] == -1073741824);
    CHECK(out[3] == 2147483520);     // clipped just below 2^31
    CHECK(out[4] == INT32_MIN);
    CHECK(out[5] == 2147483520);
    CHECK(out[6] == INT32_MIN);
    CHECK(out[7] == 0);              // NaN -> silence
    CHECK(out[8] == 2147483520);
    CHECK(out[9] == INT32_MIN);
    CHECK(out[10] == 2);             // 1e-9 * 2^31 = 2.1, truncated
    float back[2];
    plat::s32_to_float(out + 1, back, 2);
    CHECK(back[0] == 0.5f && back[1] == -0.5f);
}

static void test_shm() {
    char prefix[64];
    std::snprintf(prefix, sizeof prefix, "kern-test-%d", static_cast<int>(getpid()));
    setenv("KERN_SHM_PREFIX", prefix, 1);

    CHECK(shm_attach(0) == nullptr);   // nothing there yet
    ShmLayout* e = shm_create();
    CHECK(e != nullptr);
    if (!e) return;
    CHECK(e->header.magic == kShmMagic);
    e->header.heartbeat.store(42);
    Command c{};
    CHECK(e->ui_to_engine.size() == 0);

    // A child process attaches, reads the heartbeat and pushes a command back.
    const pid_t pid = fork();
    if (pid == 0) {
        ShmLayout* u = shm_attach(1000);
        if (!u || u->header.heartbeat.load() != 42) _exit(1);
        Command x{};
        if (!u->ui_to_engine.push(x)) _exit(2);
        _exit(0);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
    CHECK(e->ui_to_engine.pop(c));

    // vmidi: two mappings of the same segment share their rings.
    VmidiLayout* a = vmidi_create_or_attach();
    VmidiLayout* b = vmidi_create_or_attach();
    CHECK(a && b && a != b);
    if (a && b) {
        CHECK(a->to_engine[1].push(0xF0));
        uint8_t byte = 0;
        CHECK(b->to_engine[1].pop(byte) && byte == 0xF0);
    }

    // D7: the restarted engine reads what the crashed one last published, never a live engine's.
    EngineView* v = new EngineView{};
    v->version = kViewVersion;
    v->seq_publish = 9;
    v->bpm = 133.0f;
    v->pattern = 5;
    e->engine.write(*v);
    EngineView* got = new EngineView{};
    CHECK(!shm_read_previous(*got));   // engine_pid is this process: alive
    const pid_t gone = fork();
    if (gone == 0) _exit(0);
    waitpid(gone, &st, 0);
    e->header.engine_pid = uint32_t(gone);   // as if that engine had crashed
    CHECK(shm_read_previous(*got));
    CHECK(got->bpm == 133.0f && got->pattern == 5);
    e->header.layout_version = kLayoutVersion + 1;   // another build's segment: not read
    CHECK(!shm_read_previous(*got));
    e->header.layout_version = kLayoutVersion;
    delete got;
    delete v;
}

// Removes this test's segments from /dev/shm (the vmidi one has no owner that unlinks it).
static void cleanup_shm() {
    const char* prefix = std::getenv("KERN_SHM_PREFIX");
    DIR* d = opendir("/dev/shm");
    if (!d || !prefix) return;
    while (dirent* e = readdir(d)) {
        if (std::strncmp(e->d_name, prefix, std::strlen(prefix)) == 0) {
            char n[300];
            std::snprintf(n, sizeof n, "/%s", e->d_name);
            shm_unlink(n);
        }
    }
    closedir(d);
}

static std::atomic<int> g_blocks{0};
static void count_cb(void*, float* out, int ch, const float*, int, int frames) {
    out[0] = 0.0f;
    if (ch == 2 && frames == 64) g_blocks.fetch_add(1);
}

static void test_null_audio() {
    setenv("KERN_AUDIO", "null", 1);
    AudioDevice* d = plat::with_null_fallback(nullptr);
    AudioConfig cfg;
    CHECK(d->open(cfg));
    CHECK(std::strcmp(d->name(), "null") == 0);
    const uint64_t t0 = sys::now_ns();
    CHECK(d->start(&count_cb, nullptr));
    usleep(200000);
    d->stop();
    const double secs = (sys::now_ns() - t0) * 1e-9;
    const double expect = secs * 44100.0 / 64.0;
    const int got = g_blocks.load();
    std::printf("null audio: %d blocks in %.3f s (expected %.0f)\n", got, secs, expect);
    CHECK(got > expect * 0.8 && got < expect * 1.1);
    delete d;
}

int main() {
    test_convert();
    test_shm();
    test_null_audio();
    cleanup_shm();
    if (g_fail) std::fprintf(stderr, "%d checks failed\n", g_fail);
    else std::printf("test_platform: ok\n");
    return g_fail ? 1 : 0;
}
