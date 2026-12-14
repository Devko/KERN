// Shared bits of the UI host tests (tests/test_ui_*.cpp): a non-aborting CHECK. Each test file is
// its own binary (linked against the UI library by the Makefile).
#pragma once
#include <cmath>
#include <cstdio>

namespace kern::uitest {
inline int g_fail = 0, g_checks = 0;
}

#define UCHECK(c)                                                                          \
    do {                                                                                   \
        ++::kern::uitest::g_checks;                                                        \
        if (!(c)) {                                                                        \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);     \
            ++::kern::uitest::g_fail;                                                      \
        }                                                                                  \
    } while (0)
#define UNEAR(a, b, eps) UCHECK(std::fabs(double(a) - double(b)) <= double(eps))

inline int uitest_result(const char* name) {
    std::printf("%s: %d checks, %d failed\n", name, ::kern::uitest::g_checks, ::kern::uitest::g_fail);
    return ::kern::uitest::g_fail ? 1 : 0;
}
