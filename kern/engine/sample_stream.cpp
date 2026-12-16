#include "sample_stream.hpp"

#include <algorithm>
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>

namespace kern {
namespace {
bool read_at(int fd, size_t offset, uint8_t* dst, size_t n) {
    while (n) {
        const auto count = pread(fd, dst, n, off_t(offset));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        offset += size_t(count);
        dst += count;
        n -= size_t(count);
    }
    return true;
}
} // namespace

SampleLoad sample_header(int fd, WavInfo& info, uint64_t& need) {
    struct stat st{};
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode)) return SampleLoad::NoFile;
    if (st.st_size < 12) return SampleLoad::NotWav;
    if (uint64_t(st.st_size) > SampleStore::kBudgetBytes) return SampleLoad::OverBudget;
    // Bound the number of seeks even for a malformed chain of empty chunks.
    struct Input { int fd; mutable unsigned reads; } source{fd, 0};
    auto reader = [](const void* ctx, size_t pos, uint8_t* dst, size_t n) {
        const auto& file = *static_cast<const Input*>(ctx);
        return ++file.reads <= 65536 && read_at(file.fd, pos, dst, n);
    };
    if (!wav_parse_reader(reader, &source, size_t(st.st_size), info)) return SampleLoad::NotWav;
    if (uint64_t(info.frames) > uint64_t(info.rate) * SampleStore::kMaxSeconds) return SampleLoad::TooLong;
    need = uint64_t(info.frames) * info.channels * sizeof(float);
    return SampleLoad::Ok;
}

bool sample_decode(int fd, const WavInfo& info, float* pcm) {
    uint8_t block[32 * 1024];
    const size_t stride = size_t(info.channels) * (info.bits / 8);
    WavInfo part = info;
    part.data_offset = 0;
    for (size_t frame = 0; frame < info.frames; frame += part.frames) {
        part.frames = uint32_t(std::min(sizeof block / stride, info.frames - frame));
        if (!read_at(fd, info.data_offset + frame * stride, block, stride * part.frames)) return false;
        wav_decode(block, part, pcm + frame * size_t(info.channels));
    }
    return true;
}
} // namespace kern
