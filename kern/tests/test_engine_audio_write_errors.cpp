// Delayed ENOSPC: stdio accepts audio into its buffer but finalization must fail.
#include <csignal>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include "engine_check.hpp"
#include "engine/export.hpp"
#include "engine/jamrec.hpp"
#include "engine/resample.hpp"
#include "engine/samples.hpp"

using namespace kern;
using namespace kern::test;

int main() {
    char dir[] = "/tmp/kern-write-errors-XXXXXX";
    CHECK(mkdtemp(dir));
    const auto previous_signal = std::signal(SIGXFSZ, SIG_IGN);
    rlimit original{};
    CHECK(getrlimit(RLIMIT_FSIZE, &original) == 0);
    float block[128] = {};
    for (int format : {kExportPcm16, kExportPcm24, kExportFloat32}) {
        char path[512];
        std::snprintf(path, sizeof path, "%s/export-%d.wav", dir, format);
        ExportWav wav;
        CHECK(wav.open(path, format, 44100));
        rlimit limit{58, original.rlim_max};
        CHECK(setrlimit(RLIMIT_FSIZE, &limit) == 0);
        wav.write(block, block, 64);
        CHECK(!wav.close());
        CHECK(wav.failed() && !wav.is_open());
        CHECK(!wav.close());
        CHECK(setrlimit(RLIMIT_FSIZE, &original) == 0);
        struct stat st{};
        CHECK(stat(path, &st) == 0); // Keep the partial recording for rescue.
        FILE* partial = std::fopen(path, "rb");
        CHECK(partial);
        uint8_t header[58]{};
        const size_t header_size = format == kExportFloat32 ? 58 : 44;
        CHECK(std::fread(header, 1, header_size, partial) == header_size);
        CHECK(std::fclose(partial) == 0);
        const size_t at = header_size - 4;
        const uint32_t data = uint32_t(header[at]) | uint32_t(header[at + 1]) << 8 |
                              uint32_t(header[at + 2]) << 16 | uint32_t(header[at + 3]) << 24;
        CHECK(data <= uint64_t(st.st_size) - header_size); // no phantom audio in repaired header
        char marker[550];
        std::snprintf(marker, sizeof marker, "%s.incomplete", path);
        CHECK(stat(marker, &st) == 0);
    }
    { // A delayed error while rolling over must stop, rather than publish the next file.
        JamRing ring;
        CHECK(ring.init());
        JamWriter writer;
        writer.set_limit(64 * 6);
        ring.state = JamRing::Recording;
        writer.service(ring, dir, 44100);
        rlimit limit{44, original.rlim_max};
        CHECK(setrlimit(RLIMIT_FSIZE, &limit) == 0);
        ring.push(block, 64);
        writer.service(ring, dir, 44100);
        ring.push(block, 64);
        writer.service(ring, dir, 44100);
        CHECK(ring.why.load() == JamRing::WriteFailed);
        CHECK(ring.state.load() == JamRing::Failed);
        CHECK(setrlimit(RLIMIT_FSIZE, &original) == 0);
    }
    {
        JamRing ring;
        CHECK(ring.init());
        JamWriter writer;
        ring.state = JamRing::Recording;
        writer.service(ring, dir, 44100);
        rlimit limit{44, original.rlim_max};
        CHECK(setrlimit(RLIMIT_FSIZE, &limit) == 0);
        ring.push(block, 64);
        ring.state = JamRing::Stopping;
        writer.service(ring, dir, 44100);
        CHECK(ring.why.load() == JamRing::WriteFailed);
        CHECK(setrlimit(RLIMIT_FSIZE, &original) == 0);
    }
    {
        Engine* e = make_engine(false);
        TakeWriter writer;
        auto& ring = e->take();
        ring.track = 0xff; // file-only take: no sampler/loop destination
        ring.state = JamRing::Recording;
        writer.service(*e, dir);
        rlimit limit{58, original.rlim_max};
        CHECK(setrlimit(RLIMIT_FSIZE, &limit) == 0);
        ring.push(block, 64);
        ring.state = JamRing::Stopping;
        writer.service(*e, dir);
        CHECK(ring.why.load() == JamRing::WriteFailed);
        SampleResult result{};
        CHECK(!e->from_samples.pop(result) || !result.ok);
        CHECK(setrlimit(RLIMIT_FSIZE, &original) == 0);
        delete e;
    }
    std::signal(SIGXFSZ, previous_signal);
    return finish("test_engine_audio_write_errors");
}
