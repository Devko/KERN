"""Run from repo root on Linux. Compile only a small host probe, no device or project needed."""
import pathlib
import subprocess
import tempfile

root = pathlib.Path("kern").resolve()
probe = r"""
#include "core/project_samples.hpp"
#include "engine/samples.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace kern;
int main(int argc, char **argv) {
    assert(argc == 2);
    static Project p{};
    // 127 paths still live on 8 tracks, one free. The incoming track has no zones yet.
    p.track_count = 9;
    for (int i = 0; i < kProjectSamples-1; ++i) {
        char name[48];
        std::snprintf(name, sizeof name, "%d.wav", i);
        int id = project_sample_add(p, name);
        assert(id == i);
        auto& m = p.tracks[i/kSampleZones].smap;
        m.zones[m.nzones++].slot = static_cast<uint8_t>(id);
    }
    // Same ordering as sample_place. Publish the temporary map only after both adds.
    int a = project_sample_add(p, "first.wav");
    int b = project_sample_add(p, "second.wav");
    std::printf("C1: first=%d second=%d first now points at %s\n", a,b,a<0?"<none>":p.sample_path[a]);
    // Replace a single assignment repeatedly. Exercise the real path and slot allocators.
    static Project live{};
    live.track_count = 1;
    auto& m = live.tracks[0].smap;
    SampleStore bank;
    const unsigned char wave[] = {'R','I','F','F',44,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,
        1,0,1,0,68,172,0,0,136,88,1,0,2,0,16,0,'d','a','t','a',8,0,0,0,0,8,0,8,0,8,0,8};
    for (int i=0; i<=kSampleSlots; ++i) {
        char name[48], full[512];
        std::snprintf(name,sizeof name,"s%d.wav",i);
        std::snprintf(full,sizeof full,"%s/%s",argv[1],name);
        FILE* file=std::fopen(full,"wb");
        assert(file && std::fwrite(wave,1,sizeof wave,file)==sizeof wave && !std::fclose(file));
        SampleLoad why;
        int s=bank.acquire(argv[1],name,why);
        if (s < 0) {
            std::printf("B1: assignment %d failed (%s), %llu PCM bytes, %d active zone\n",
                        i+1, sample_load_text(why), (unsigned long long)bank.bytes(), int(m.nzones));
            break;
        }
        int id=project_sample_add(live,name);
        assert(id>=0);
        live.sample_slot[id]=uint8_t(s);
        live.sample_serial[id]=bank.serial(s);
        m.nzones=1;
        m.zones[0].slot=uint8_t(id);
        bank.publish_use(SampleUse{});
        bank.collect();
    }
}
"""

with tempfile.TemporaryDirectory(prefix="kern-audit-") as tmp:
    scratch = pathlib.Path(tmp)
    exe = scratch / "probe"
    subprocess.run(["g++", "-std=c++20", "-I.", *["-I"+str(d) for d in root.glob("third_party/*/include")],
                    "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "core/project_samples.cpp",
                    "core/song.cpp", "engine/samples.cpp", "engine/expansion.cpp", "engine/xpm.cpp", "core/wav.cpp",
                    "core/sample_zones.cpp", "-o", str(exe), "-x", "c++", "-"], cwd=root, input=probe, text=True, check=True)
    subprocess.run([exe, scratch], check=True)

    # Exercise the exact test plan and runner from the checkout, without desktop prerequisites.
    source = (root / "Makefile").read_text()
    plan = source[source.index("TEST_PLAN ="):source.index("# The complete desktop checkout")]
    recipe = source[source.index("test: $(TEST_BINS)"):source.index("\nrun: all")]
    (scratch / "Makefile").write_text(plan + "\ntest:\n" + recipe.split("\n", 1)[1])
    (scratch / "probe.status").write_text("PASS\n")
    for jobs in ("bad", "1"):
        run = subprocess.run(["make", "test", "TEST_JOBS="+jobs, "TEST_BINS=./probe", "TEST_RUNNER=false"],
                             cwd=scratch, capture_output=True, text=True)
        print(f"H1: jobs={jobs}, exit={run.returncode}", (run.stderr + run.stdout).strip())

    # A changed compiler optimization should invalidate this one engine object.
    obj = scratch / "obj/engine/core/project_samples.cpp.o"
    command = ["make", "-s", "BUILD="+tmp, str(obj)]
    subprocess.run(command+["ENGINE_OPT=-O0"], cwd=root, check=True)
    before = obj.stat().st_mtime_ns
    subprocess.run(command+["ENGINE_OPT=-O3"], cwd=root, check=True)
    print("H2: rebuilt after -O0 to -O3:", before != obj.stat().st_mtime_ns)
