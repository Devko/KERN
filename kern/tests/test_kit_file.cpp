// Path-only kit saves. All paths refer to fictitious files.
#include "engine/kit_file.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ftw.h>
#include <string>
#include <unistd.h>

using namespace kern;
int main() {
    int failures = 0;
#define CHECK(test)                                                                                                    \
    do {                                                                                                               \
        if (!(test)) {                                                                                                 \
            std::fprintf(stderr, "%d: %s\n", __LINE__, #test);                                                         \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)
    char root[] = "/tmp/kern-kits-XXXXXX";
    if (!mkdtemp(root))
        return 1;
    KitFile a{}, b{};
    std::strcpy(a.program, "USB/Volume/Expansions/Pack/Programs/Kit A.XPM");
    auto& hit = a.hits[127];
    hit.active = 1;
    hit.pad = {-12, 31, -5, -42, 104, 3, 7};
    hit.shape = {91, 92, 93, 94, 95, 96, 97, 1, 3, 98};
    hit.lo = 31;
    std::strcpy(hit.path, "USB/Volume/Expansions/P2/soft.wav");
    a.hits[128].active = 1;
    a.hits[128].shape.attack = 43;
    CHECK(!kit_save(root, 0, a) && !kit_save(root, 33, a));
    CHECK(!kit_load(root, 1, b));
    CHECK(kit_save(root, 1, a) && kit_save(root, 32, a));
    char names[32][32]{};
    kit_names(root, names);
    CHECK(!std::strcmp(names[0], "Kit A") && !names[1][0] && !std::strcmp(names[31], "Kit A"));
    auto invalid = a;
    invalid.hits[127].pad.pan = 99;
    CHECK(!kit_save(root, 1, invalid));
    invalid = a;
    invalid.hits[127].shape.mode = 3;
    CHECK(!kit_save(root, 1, invalid));
    invalid = a;
    invalid.hits[127].lo = 0;
    CHECK(!kit_save(root, 1, invalid));
    invalid = a;
    std::strcpy(invalid.program, "USB/Volume/Expansions/Pack/../fake.xpm");
    CHECK(!kit_save(root, 1, invalid));
    invalid = a;
    std::strcpy(invalid.hits[127].path, "elsewhere.wav");
    CHECK(!kit_save(root, 1, invalid));
    CHECK(kit_load(root, 1, b));
    CHECK(!std::strcmp(a.program, b.program));
    CHECK(!std::memcmp(&a.hits[127], &b.hits[127], sizeof hit));
    CHECK(!b.hits[126].active && b.hits[128].shape.attack == 43);
    a.performance.mode = 2;
    a.performance.glide = 88;
    CHECK(kit_save(root, 3, a) && kit_load(root, 3, b));
    CHECK(b.performance.mode == 2 && b.performance.glide == 88);
    KitFile multi{};
    multi.count = 2;
    const auto deep = std::string("Samples/") + std::string(243,'z') + ".wav";
    CHECK(deep.size() == 255);
    std::snprintf(multi.zones[0].path,sizeof multi.zones[0].path,"%s",deep.c_str());
    std::strcpy(multi.zones[1].path, "User/Other.wav");
    multi.zones[0].zone = multi.zones[1].zone = kZoneDefault;
    multi.zones[0].zone.key_hi = 62;
    multi.zones[1].zone.key_lo = 63;
    CHECK(kit_save(root, 4, multi) && kit_load(root, 4, b));
    CHECK(b.count == 2 && b.zones[0].path == deep && b.zones[1].zone.key_lo == 63);
    std::strcpy(multi.zones[1].path,"../bad.wav");
    CHECK(!kit_save(root,4,multi));
    auto path = std::string(root) + "/Kits/01.kit";
    auto file = std::fopen(path.c_str(), "r+b");
    CHECK(file);
    if (file) {
        std::fseek(file, -1, SEEK_END);
        int byte = std::fgetc(file);
        std::fseek(file, -1, SEEK_END);
        std::fputc(byte ^ 1, file);
        std::fclose(file);
    }
    CHECK(!kit_load(root, 1, b));
    CHECK(!unlink(path.c_str()));
    CHECK(!symlink("32.kit", path.c_str()));
    CHECK(!kit_load(root, 1, b));
    CHECK(kit_load(root, 32, b));
    CHECK(!nftw(
        root, [](const char* p, const struct stat*, int, struct FTW*) { return std::remove(p); }, 8,
        FTW_DEPTH | FTW_PHYS));
    return failures ? 1 : 0;
}
