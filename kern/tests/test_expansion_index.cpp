// Synthetic expansion catalog and browser requests. No installed content.
#include "engine_check.hpp"
#include "engine/storage.hpp"
#include <ftw.h>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using namespace kern;
using namespace kern::test;

int main() {
    char dir[] = "/tmp/kern-index-XXXXXX";
    if (!mkdtemp(dir))
        return 1;
    Storage st;
    CHECK(st.init(dir));
    std::unique_ptr<Engine> e(make_engine(false));
    const std::string base = std::string(dir) + "/Samples/";
    const std::string pack = "USB/Drive/Expansions/Pack/";
    for (const char* path : {"USB", "USB/Drive", "USB/Drive/Expansions", "USB/Drive/Expansions/Pack"})
        CHECK(!mkdir((base + path).c_str(), 0755));
    auto put = [&](const std::string& path, const char* text) {
        auto f = std::fopen((base + path).c_str(), "wb");
        CHECK(f);
        if (!f)
            return;
        std::fputs(text, f);
        std::fclose(f);
    };
    put("USB/Drive/other.wav", "outside");
    put(pack + "ignored.xpj", "project");
    put(pack + "opaque.xpm", "unrecognized");
    put(pack + "bad.xpm", "<MPCVObject><Signature/><Program type='Drum'/>");
    put(pack + "long" + std::string(224, 'a') + ".wav", "");
    put(pack + "kit.XPM", "<?xml version='1.0'?><MPCVObject><Program type=\"Drum\"/></MPCVObject>");
    put(pack + "Keys.xpm", "<Program type='Keygroup'/>");
    CHECK(!symlink((base + pack).c_str(), (base + pack + "alias").c_str()));
    CHECK(!symlink((base + "USB/Drive/other.wav").c_str(), (base + pack + "alias.wav").c_str()));
    for (int i = 0; i < kSampleListMax + 3; ++i)
        put(pack + std::to_string(i) + ".wav", "");
    static SampleListData list;
    auto scan = [&](int flag, int idx = 0, bool stale = false) {
        StorageRequest r{};
        r.op = StorageOp::SampleScan;
        r.flag = uint8_t(flag);
        r.index = int16_t(idx);
        r.gen = list.gen - (stale ? 1 : 0);
        CHECK(e->to_samples.push(r));
        CHECK(st.sample_poll(*e));
        CHECK(e->sample_list.read(list, 4));
    };
    auto drain = [&] {
        int calls = 0;
        while (st.sample_poll(*e) && calls < 1000)
            ++calls;
        CHECK(calls > 1 && calls < 1000);
        CHECK(e->sample_list.read(list, 4));
        CHECK(!list.scanning);
    };
    scan(4);
    CHECK(list.scanning && !list.count);
    drain();
    CHECK(list.unsupported == 2 && list.overlong == 1);
    CHECK(list.filter == 4 && list.total == 1 && list.count == 1 && !list.dir[0]);
    CHECK(list.e[0].name == pack + "kit.XPM" && (list.e[0].flags & kSampleEntryKit));
    scan(5);
    CHECK(list.count == 1 && list.e[0].name == pack + "Keys.xpm");
    CHECK((list.e[0].flags & (kSampleEntryKeys | kSampleEntryKit)) == (kSampleEntryKeys | kSampleEntryKit));
    scan(9, 0, true);
    CHECK(!(list.e[0].flags & kSampleEntryFav));
    scan(9);
    CHECK(list.e[0].flags & kSampleEntryFav);
    auto reopen = [&](int expected) {
        Storage second;
        CHECK(second.init(dir));
        auto other = std::unique_ptr<Engine>(make_engine(false));
        StorageRequest favorites{};
        favorites.op = StorageOp::SampleScan;
        favorites.flag = 7;
        CHECK(other->to_samples.push(favorites));
        while (second.sample_poll(*other)) {
        }
        SampleListData restored{};
        CHECK(other->sample_list.read(restored, 4));
        CHECK(restored.count == expected);
        if (expected)
            CHECK(restored.e[0].name == pack + "Keys.xpm");
    };
    reopen(1);
    scan(6);
    CHECK(list.total == kSampleListMax + 3 && list.count == kSampleListMax && list.more);
    scan(6, 1);
    CHECK(list.page == 1 && list.count == 3 && !list.more);
    CHECK(list.e[0].flags & kSampleEntryReadOnly);
    scan(0);
    CHECK(list.filter == 6 && list.page == 1);
    scan(11, '9');
    CHECK(list.page == 0 && list.total > 0 && list.total < kSampleListMax);
    scan(11, 'X');
    CHECK(list.count == 0 && std::string(list.query) == "9X");
    scan(11, 8);
    CHECK(list.count > 0 && std::string(list.query) == "9");
    scan(11, 0);
    CHECK(!list.query[0] && list.total == kSampleListMax + 3);
    scan(7);
    CHECK(list.count == 1 && list.e[0].name == pack + "Keys.xpm");
    scan(9);
    CHECK(!list.count);
    reopen(0);
    scan(8);
    CHECK(!list.count);
    scan(6);
    const auto selected = std::string(list.e[0].name);
    auto wav = std::fopen((base + selected).c_str(), "wb");
    CHECK(wav);
    if (wav) {
        const unsigned char bytes[] = {
            'R', 'I', 'F', 'F', 44, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0, 68, 172,
            0,   0,   136, 88,  1,  0, 2, 0, 16,  0,   'd', 'a', 't', 'a', 8,   0,   0,  0, 0, 8, 0, 8, 0, 8, 0,  8};
        std::fwrite(bytes, 1, sizeof bytes, wav);
        std::fclose(wav);
    }
    StorageRequest q{};
    q.op = StorageOp::SampleAudition;
    q.flag = 2;
    q.slot = 11;
    q.gen = list.gen;
    CHECK(e->to_samples.push(q) && st.sample_poll(*e));
    SampleResult result{};
    CHECK(e->from_samples.pop(result) && result.ok && result.audition == 6 && result.track == 11);
    CHECK(result.z[0].path == selected);
    scan(8);
    CHECK(!list.count);
    scan(6);
    q.op = StorageOp::SampleAssign;
    q.flag = 0;
    q.slot = 0;
    q.gen = list.gen;
    CHECK(e->to_samples.push(q) && st.sample_poll(*e));
    CHECK(e->from_samples.pop(result) && result.ok);
    scan(3);
    scan(8);
    CHECK(list.count == 1 && list.e[0].name == selected);
    scan(4);
    CHECK(!unlink((base + pack + "kit.XPM").c_str()));
    scan(10);
    drain();
    CHECK(!list.count && list.filter == 4);
    CHECK(!mkdir((base + "USB/Drive/Expansions/Second").c_str(), 0755));
    put("USB/Drive/Expansions/Second/tReMoLo.wav", "");
    scan(10);
    drain();
    scan(6);
    CHECK(!list.pack_index && list.pack_count == 2);
    scan(12, 1);
    CHECK(list.pack_index == 1 && std::string(list.pack) == "Pack" && list.total == kSampleListMax + 3);
    scan(12, 1);
    CHECK(list.pack_index == 2 && std::string(list.pack) == "Second" && list.total == 1);
    scan(11, 'R');
    CHECK(list.count == 1);
    scan(11, 'e');
    CHECK(list.count == 1);
    scan(11, 'x');
    CHECK(!list.count);
    scan(11, 0);
    scan(12, 1);
    CHECK(!list.pack_index && !list.pack[0] && list.total == kSampleListMax + 4);
    scan(12, -1);
    CHECK(list.pack_index == 2 && list.count == 1);
    scan(12, 0);
    CHECK(!list.pack_index);
    scan(3);
    CHECK(!list.filter && !list.scanning && !list.dir[0]);
    CHECK(!nftw(
        dir, [](const char* p, const struct stat*, int, struct FTW*) { return std::remove(p); }, 16,
        FTW_DEPTH | FTW_PHYS));
    return finish("test_expansion_index");
}
