// Sample-pressure regressions. Use only hand-written WAVs on disposable storage.
#define main samples_original_tests
#include "test_engine_samples.cpp"
#undef main
#include <ftw.h>
#include <sys/resource.h>
#include <sys/wait.h>

namespace {
void replacements(const char* root) {
    auto* e = make_engine(false);
    auto& bank = e->machine_bank().samples();
    const auto wav = wav16(128);
    auto load = [&](int id) {
        const auto name = std::to_string(id) + ".wav";
        write_file((std::string(root) + "/" + name).c_str(), wav);
        SampleLoad why;
        return bank.acquire(root, name.c_str(), why);
    };
    auto* p = new Project;
    project_init(*p);
    track_init(p->tracks[0], MachineId::Sampler, 0);
    // Keep an old live slot, a cancelled preview's deferred pin and a held voice.
    const int live = load(0), preview = load(1), voice = load(2);
    CHECK(live == 0 && preview == 1 && voice == 2);
    add_zone(*p, 0, "0.wav", 60, 0, 127);
    p->sample_slot[0] = uint8_t(live);
    p->sample_serial[0] = bank.serial(live);
    const auto* held = bank.table().get(voice);
    CHECK(held && held->data[0] == .5f);
    const auto old = bank.serial(live);
    for (int i = 3; i < 303; ++i) {
        e->set_project(*p);
        run_blocks(*e, 2);
        SampleUse sounding{};
        sounding.set(voice);
        bank.publish_use(sounding);
        if (i <= 200) bank.preview_pin(preview); // set_project normally ends preview
        if (i == 200) bank.preview_defer_unpin();
        const int slot = load(i);
        if (slot < 0) { CHECK(slot >= 0); break; }
        p->tracks[1].smap = {};
        const auto name = std::to_string(i) + ".wav";
        add_zone(*p, 1, name.c_str(), 60, 0, 127);
        int index = p->tracks[1].smap.zones[0].slot;
        p->sample_slot[index] = uint8_t(slot);
        p->sample_serial[index] = bank.serial(slot);
    }
    CHECK(bank.find("302.wav") >= 0);
    CHECK(bank.serial(live) == old);
    CHECK(bank.find("1.wav") == preview);
    CHECK(bank.find("2.wav") == voice && bank.table().get(voice) == held);
    bank.preview_release_deferred();
    delete p;
    delete e;
}

void large_chunk(const char* root) {
    // A long metadata chunk before the audio must not become a whole-file buffer.
    constexpr unsigned skip = 128u << 20;
    auto wav = wav16(40000);
    const auto name = std::string(root) + "/large.wav";
    auto* f = std::fopen(name.c_str(), "wb");
    CHECK(f);
    if (!f) return;
    auto le = [](unsigned char* p, unsigned n) {
        for (int i=0; i<4; ++i) p[i] = uint8_t(n >> (8*i));
    };
    le(wav.data()+4, unsigned(wav.size()) + skip + 36);
    unsigned char junk[8] = {'J','U','N','K'};
    le(junk+4, skip);
    CHECK(std::fwrite(wav.data(),1,12,f)==12 && std::fwrite(junk,1,8,f)==8);
    CHECK(!std::fseek(f,skip,SEEK_CUR));
    CHECK(std::fwrite(wav.data()+12,1,wav.size()-12,f)==wav.size()-12);
    unsigned char marker[36] = {'c','u','e',' ',28,0,0,0,1};
    le(marker+32, 17000);
    CHECK(std::fwrite(marker,1,sizeof marker,f)==sizeof marker);
    CHECK(!std::fclose(f));
    auto verify = [&] {
        SampleStore bank;
        if (bank.load_file(0,name.c_str()) != SampleLoad::Ok) return false;
        auto d = bank.table().get(0);
        return d && d->frames == 40000 && d->data[39999] == .5f && d->ncues == 1 && d->cues[0] == 17000;
    };
#if defined(__linux__) && defined(KERN_TARGET_DESKTOP)
    // Restrict only this child. Account for the existing runtime, including shared libraries.
    auto pid = fork();
    CHECK(pid >= 0);
    if (!pid) {
        unsigned long pages = 0;
        FILE* stat = std::fopen("/proc/self/statm","r");
        if (!stat || std::fscanf(stat,"%lu",&pages)!=1) _exit(2);
        std::fclose(stat);
        rlimit lim{};
        if (getrlimit(RLIMIT_AS,&lim)) _exit(3);
        lim.rlim_cur = std::min(lim.rlim_cur, rlim_t(pages)*sysconf(_SC_PAGESIZE)+(32u << 20));
        if (setrlimit(RLIMIT_AS,&lim)) _exit(4);
        _exit(verify() ? 0 : 1);
    }
    if (pid > 0) {
        int status = 0;
        CHECK(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
    }
#else
    CHECK(verify());
#endif
}
}

int main() {
    char dir[] = "/tmp/kern-pressure-XXXXXX";
    if (!mkdtemp(dir)) return 1;
    large_chunk(dir);
    replacements(dir);
    CHECK(!nftw(dir, [](const char* path, const struct stat*, int, struct FTW*) {return std::remove(path);},
                16, FTW_DEPTH|FTW_PHYS));
    return finish("test_sample_pressure");
}
