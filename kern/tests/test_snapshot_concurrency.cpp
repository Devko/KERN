// Run with ThreadSanitizer as well as the normal suite: all readers must see whole publications.
#include "ipc/shm.hpp"
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

struct Snapshot { uint32_t values[257]; unsigned char tail[3]; };
int main() {
    struct Odd { unsigned char bytes[7]; };
    kern::Seqlock<Odd> odd{};
    Odd original{{1, 2, 3, 4, 5, 6, 7}}, copy{};
    odd.write(original);
    if (!odd.read(copy) || std::memcmp(&original, &copy, sizeof copy)) return 1;
    kern::Seqlock<Snapshot> shared{};
    std::atomic<bool> done{false};
    std::atomic<int> failures{0}, reads{0};
    std::vector<std::thread> readers;
    for (int r = 0; r < 4; ++r) readers.emplace_back([&] {
        Snapshot out{};
        do {
            if (!shared.read(out, 4)) continue;
            for (auto v : out.values) if (v != out.values[0]) ++failures;
            for (auto v : out.tail) if (v != (out.values[0] & 255)) ++failures;
            ++reads;
        } while (!done.load());
    });
    for (uint32_t i = 1; i < 100000; ++i) {
        Snapshot next{};
        for (auto& v : next.values) v = i;
        for (auto& v : next.tail) v = i & 255;
        shared.write(next);
    }
    done = true;
    for (auto& r : readers) r.join();
    Snapshot final{};
    const bool ok = shared.read(final) && final.values[0] == 99999 && reads > 0 && failures == 0;
    std::printf("snapshot concurrency: %d reads, %d inconsistent, %s\n", reads.load(), failures.load(), ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
