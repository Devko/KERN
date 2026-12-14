// The power key acts only when held 1.5 s (RV6; review SF-6): a bump mid-set no longer powers off.
#include <cstdio>
#include "platform/posix/power_hold.hpp"

static int g_fail = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using kern::sys::PowerHold;
constexpr uint64_t kMs = 1000000ull;

int main() {
    {   // a tap, and a 1.4 s press: nothing
        PowerHold h;
        uint64_t t = 1000 * kMs;
        h.key(1, t);
        CHECK(!h.due(t + 100 * kMs));
        h.key(0, t + 100 * kMs);
        CHECK(!h.due(t + 5000 * kMs));
        t += 10000 * kMs;
        h.key(1, t);
        CHECK(!h.due(t + 1400 * kMs));
        h.key(0, t + 1400 * kMs);
        CHECK(!h.due(t + 1600 * kMs));
    }
    {   // held 1.5 s: once; autorepeat does not restart the timing
        PowerHold h;
        const uint64_t t = 1000 * kMs;
        h.key(1, t);
        h.key(2, t + 600 * kMs);
        h.key(2, t + 1200 * kMs);
        CHECK(!h.due(t + 1499 * kMs));
        CHECK(h.due(t + 1500 * kMs));
        CHECK(!h.due(t + 1600 * kMs));
    }
    {   // a release lost (value 1 twice): the first press still counts
        PowerHold h;
        h.key(1, 0);
        h.key(1, 1000 * kMs);
        CHECK(h.due(1500 * kMs));
    }
    if (g_fail) { std::fprintf(stderr, "%d checks failed\n", g_fail); return 1; }
    std::printf("platform power key: ok\n");
    return 0;
}
