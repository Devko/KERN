// The TEST / CHECK macros of STRATA's host tests (STRATA tests/check.hpp, MIT, the owner's own), so
// a harvested test file ports with its bodies unchanged. One binary per file, as every KERN test:
// the file ends with KERN_STRATA_TEST_MAIN.
#pragma once

#include <cmath>
#include <cstdio>
#include <cstring>

namespace kern::stest {

struct Entry { const char* name; void (*fn)(); };
inline Entry g_entries[512];
inline int g_count = 0, g_checks = 0, g_failures = 0;
inline const char* g_current = "";

struct Register {
    Register(const char* name, void (*fn)()) {
        if (g_count < 512) g_entries[g_count++] = {name, fn};
        else g_failures++;
    }
};

inline void fail_header(const char* file, int line) {
    g_failures++;
    std::printf("FAIL %s\n  %s:%d\n", g_current, file, line);
}
inline void print_value(long long v) { std::printf("%lld", v); }
inline void print_value(unsigned long long v) { std::printf("%llu", v); }
inline void print_value(long v) { std::printf("%ld", v); }
inline void print_value(unsigned long v) { std::printf("%lu", v); }
inline void print_value(int v) { std::printf("%d", v); }
inline void print_value(unsigned v) { std::printf("%u", v); }
inline void print_value(double v) { std::printf("%.9g", v); }
inline void print_value(float v) { std::printf("%.9g", double(v)); }
inline void print_value(bool v) { std::printf("%s", v ? "true" : "false"); }
inline void print_value(const char* v) { std::printf("%s", v ? v : "(null)"); }
template <class T> void print_value(const T&) { std::printf("(value)"); }

template <class A, class B>
void check_eq(const A& a, const B& b, const char* ea, const char* eb, const char* file, int line) {
    g_checks++;
    if (a == b) return;
    fail_header(file, line);
    std::printf("    %s == %s\n      left:  ", ea, eb);
    print_value(a);
    std::printf("\n      right: ");
    print_value(b);
    std::printf("\n");
}
inline void check_eq(const char* a, const char* b, const char* ea, const char* eb, const char* file, int line) {
    g_checks++;
    if (a != nullptr && b != nullptr && std::strcmp(a, b) == 0) return;
    fail_header(file, line);
    std::printf("    %s == %s\n      left:  %s\n      right: %s\n", ea, eb, a ? a : "(null)", b ? b : "(null)");
}
inline void check_near(double a, double b, double tol, const char* ea, const char* eb, const char* file, int line) {
    g_checks++;
    if (std::fabs(a - b) <= tol) return;
    fail_header(file, line);
    std::printf("    %s ~= %s (tolerance %g)\n      left:  %.9g\n      right: %.9g\n", ea, eb, tol, a, b);
}

inline int run_all() {
    for (int i = 0; i < g_count; i++) {
        g_current = g_entries[i].name;
        const int before = g_failures;
        g_entries[i].fn();
        if (g_failures != before) std::printf("  in %s\n", g_current);
    }
    std::printf("%d tests, %d checks, %d failures\n", g_count, g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

}  // namespace kern::stest

#define TEST(name)                                                        \
    static void test_##name();                                            \
    static ::kern::stest::Register register_##name(#name, &test_##name); \
    static void test_##name()

#define CHECK(cond)                                                                 \
    do {                                                                            \
        ::kern::stest::g_checks++;                                                  \
        if (!(cond)) {                                                              \
            ::kern::stest::fail_header(__FILE__, __LINE__);                         \
            std::printf("    %s\n", #cond);                                         \
        }                                                                           \
    } while (0)
#define CHECK_EQ(a, b) ::kern::stest::check_eq((a), (b), #a, #b, __FILE__, __LINE__)
#define CHECK_NEAR(a, b, tol) ::kern::stest::check_near(double(a), double(b), double(tol), #a, #b, __FILE__, __LINE__)

#define KERN_STRATA_TEST_MAIN \
    int main() { return ::kern::stest::run_all(); }
