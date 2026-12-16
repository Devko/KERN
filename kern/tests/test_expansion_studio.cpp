// Synthetic catalog, unique drive relinking and staged audition. No external files.
#include "engine_check.hpp"
#include "engine/expansion.hpp"
#include "engine/storage.hpp"
#include "engine/machine_bank.hpp"
#include <ftw.h>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
using namespace kern;
using namespace kern::test;

int main() {
    char dir[] = "/tmp/kern-expansion-studio-XXXXXX";
    if (!mkdtemp(dir))
        return 1;
    const auto base = std::string(dir) + "/Samples/";
    const std::string path = "USB/B/Expansions/Drums/Kit.xpm";
    Storage st;
    CHECK(st.init(dir));
    auto e = std::unique_ptr<Engine>(make_engine(false));
    auto put = [&](const std::string& p, const std::string& text) {
        auto f = std::fopen((base + p).c_str(), "wb");
        CHECK(f);
        if (f) {
            std::fwrite(text.data(), 1, text.size(), f);
            std::fclose(f);
        }
    };
    CHECK(!mkdir((base + "USB").c_str(), 0755));
    auto drive = [&](const std::string& volume) {
        auto d = "USB/" + volume;
        for (auto sub : {"", "/Expansions", "/Expansions/Drums"})
            CHECK(!mkdir((base + d + sub).c_str(), 0755));
        return d + "/Expansions/Drums/";
    };
    auto pack = drive("B");
    const unsigned char wave[] = {'R', 'I', 'F', 'F', 44, 0, 0,  0,   'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0,
                                  0,   0,   1,   0,   1,  0, 68, 172, 0,   0,   136, 88,  1,   0,   2,   0,   16, 0,
                                  'd', 'a', 't', 'a', 8,  0, 0,  0,   0,   8,   0,   8,   0,   8,   0,   8};
    std::string xml = "<Program type='Drum'><Instruments>";
    for (int i = 1; i <= 16; i++) {
        const auto n = std::to_string(i);
        put(pack + n + ".wav", std::string(reinterpret_cast<const char*>(wave), sizeof wave));
        xml += "<Instrument number='" + n + "'><Layers><Layer><SampleName>" + n +
               "</SampleName></Layer></Layers></Instrument>";
    }
    put(path, xml + "</Instruments></Program>");
    auto old = "USB/A/Expansions/Drums/Kit.xpm";
    char moved[kSamplePathLen]{};
    CHECK(expansion_relink(base.c_str(), old, moved) && path == moved);
    CHECK(!expansion_relink(base.c_str(), "USB/A/Expansions/Other/Kit.xpm", moved));
    auto second = drive("C");
    put(second + "Kit.xpm", "ambiguous");
    CHECK(!expansion_relink(base.c_str(), old, moved));
    CHECK(!unlink((base + second + "Kit.xpm").c_str()));
    static SampleListData list;
    auto scan = [&](int flag) {
        StorageRequest req{};
        req.op = StorageOp::SampleScan;
        req.gen = list.gen;
        req.flag = uint8_t(flag);
        CHECK(e->to_samples.push(req));
        while (st.sample_poll(*e)) {
        }
        CHECK(e->sample_list.read(list, 4));
    };
    scan(4);
    CHECK(list.count == 1 && !list.cached);
    scan(13);
    CHECK(list.estimate_entry == 0 && list.estimate_bytes >= 16 * sizeof(float) * 4 &&
          list.free_bytes > list.estimate_bytes);
    StorageRequest q{};
    q.op = StorageOp::SampleAudition;
    q.flag = 2;
    q.gen = list.gen;
    CHECK(e->to_samples.push(q) && st.sample_poll(*e));
    SampleResult result{};
    CHECK(!e->from_samples.pop(result));
    CHECK(e->sample_list.read(list, 4) && list.load_percent > 0);
    CHECK(e->machine_bank().samples().find(path.c_str()) < 0);
    CHECK(st.sample_poll(*e)); // partially decoded, cancel before publishing any slot
    CHECK(e->machine_bank().samples().bytes() >= list.estimate_bytes);
    q.flag = 0;
    CHECK(e->to_samples.push(q) && st.sample_poll(*e));
    CHECK(!st.sample_poll(*e) && !e->from_samples.pop(result));
    CHECK(e->sample_list.read(list, 4) && list.load_percent == 0);
    CHECK(e->machine_bank().samples().bytes() == 0);
    // Failed kit loads must release only this request's new members.
    KitFile multi{};
    multi.count = 3;
    for (auto& z : multi.zones) z.zone = kZoneDefault;
    std::strcpy(multi.zones[0].path, "cached.wav");
    std::strcpy(multi.zones[1].path, "fresh.wav");
    std::strcpy(multi.zones[2].path, "missing.wav");
    put("cached.wav", std::string(reinterpret_cast<const char*>(wave), sizeof wave));
    put("fresh.wav", std::string(reinterpret_cast<const char*>(wave), sizeof wave));
    CHECK(kit_save(dir, 1, multi));
    auto& store = e->machine_bank().samples();
    SampleLoad why;
    const int cached = store.acquire(base.c_str(), "cached.wav", why);
    StorageRequest recall{};
    recall.op = StorageOp::KitLoad;
    recall.index = 1;
    CHECK(cached >= 0 && e->to_samples.push(recall) && st.sample_poll(*e));
    CHECK(e->from_samples.pop(result) && !result.ok && result.err == uint8_t(SampleLoad::NoFile));
    CHECK(store.find("cached.wav") == cached && store.find("fresh.wav") < 0);
    store.retire(cached);
    store.publish_use({});
    store.publish_use({});
    store.collect();
    CHECK(e->machine_bank().samples().find(path.c_str()) < 0);
    q.flag = 2;
    CHECK(e->to_samples.push(q) && st.sample_poll(*e));
    CHECK(!unlink((base + pack + "16.wav").c_str()));
    while (st.sample_poll(*e)) {
    }
    CHECK(e->from_samples.pop(result) && !result.ok && result.err == uint8_t(SampleLoad::NoFile));
    CHECK(e->machine_bank().samples().find(path.c_str()) < 0 && !e->machine_bank().samples().bytes());
    put(pack + "16.wav", std::string(reinterpret_cast<const char*>(wave), sizeof wave));
    CHECK(e->to_samples.push(q) && st.sample_poll(*e));
    int steps = 0;
    while (st.sample_poll(*e) && steps < 1000)
        ++steps;
    CHECK(steps > 1 && steps < 1000);
    CHECK(e->from_samples.pop(result) && result.ok && result.audition == 6);
    CHECK(e->sample_list.read(list, 4) && !list.load_percent);
    auto reopen = [&](bool cached, int count) {
        Storage again;
        CHECK(again.init(dir));
        auto fresh = std::unique_ptr<Engine>(make_engine(false));
        StorageRequest r{};
        r.op = StorageOp::SampleScan;
        r.flag = 4;
        CHECK(fresh->to_samples.push(r));
        while (again.sample_poll(*fresh)) {
        }
        CHECK(fresh->sample_list.read(list, 4));
        CHECK(bool(list.cached) == cached && list.count == count);
    };
    reopen(true, 1);
    put(path, "<Program type='Keygroup'/>");
    reopen(false, 0); // changed size/type, no stale drum entry
    put(path, xml + "</Instruments></Program>");
    reopen(false, 1);
    reopen(true, 1);
    CHECK(!unlink((base + path).c_str()));
    reopen(false, 0);
    // Two overlapping kit plans would each fit by themselves. Planning the first must block
    // the second before either allocates PCM. The sparse payload is never read or decoded.
    auto wide = std::string(reinterpret_cast<const char*>(wave), 44);
    const uint32_t payload = 128u << 20;
    auto word = [&](int pos, uint32_t value) {
        for (int i = 0; i < 4; ++i) wide[pos+i] = char(value >> (i*8));
    };
    word(4, payload + 36);
    word(24, 384000);
    word(28, 384000);
    wide[32] = 1;
    wide[34] = 8;
    word(40, payload);
    put(pack + "wide.wav", wide);
    CHECK(!truncate((base + pack + "wide.wav").c_str(), payload + 44));
    put(path, "<Program type='Drum'><Instruments><Instrument number='1'><Layers><Layer>"
              "<SampleName>wide</SampleName></Layer></Layers></Instrument></Instruments></Program>");
    const auto prior = store.bytes();
    uint64_t estimate = 0;
    auto pending = store.prepare(base.c_str(), path.c_str(), why, estimate);
    CHECK(pending && estimate >= 4ull * payload && store.bytes() == prior + estimate);
    CHECK(!store.prepare(base.c_str(), path.c_str(), why, estimate) && why == SampleLoad::OverBudget);
    pending.reset();
    CHECK(store.bytes() == prior);
    CHECK(!nftw(
        dir, [](const char* p, const struct stat*, int, struct FTW*) { return std::remove(p); }, 16,
        FTW_DEPTH | FTW_PHYS));
    return finish("test_expansion_studio");
}
