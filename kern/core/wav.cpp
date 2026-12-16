// KERN: WAV files (core/wav.hpp).
#include "wav.hpp"

#include <cstring>

namespace kern {

namespace {

uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

constexpr uint16_t kFormatPcm = 1, kFormatFloat = 3, kFormatExtensible = 0xFFFE;

}  // namespace

bool wav_parse(const uint8_t* buf, size_t n, WavInfo& out) {
    return wav_parse_reader([](const void* src, size_t at, uint8_t* dst, size_t size) {
        if (!src) return false;
        std::memcpy(dst, static_cast<const uint8_t*>(src) + at, size);
        return true;
    }, buf, n, out);
}

bool wav_parse_reader(WavReader read, const void* context, size_t n, WavInfo& out) {
    out = WavInfo{};
    uint8_t id[12], p[4 + 24 * kWavMaxCues];
    if (!read || n < 12 || !read(context, 0, id, 12) ||
        std::memcmp(id, "RIFF", 4) || std::memcmp(id + 8, "WAVE", 4)) return false;
    bool have_fmt = false, have_data = false;
    uint16_t format = 0;
    int block = 0;
    size_t data_bytes = 0;
    size_t at = 12;
    while (at <= n - 8) {
        if (!read(context, at, id, 8)) return false;
        const uint32_t len = le32(id + 4);
        const size_t body = at + 8;
        const size_t avail = n - body;
        const size_t have = len < avail ? len : avail;   // a cut chunk: what is there
        if (std::memcmp(id, "fmt ", 4) == 0 && have >= 16) {
            if (!read(context, body, p, have >= 26 ? 26 : 16)) return false;
            format = le16(p);
            out.channels = le16(p + 2);
            out.rate = int(le32(p + 4));
            block = le16(p + 12);
            out.bits = le16(p + 14);
            if (format == kFormatExtensible && have >= 26) format = le16(p + 24);   // the subformat GUID's first two bytes
            have_fmt = true;
        } else if (std::memcmp(id, "data", 4) == 0) {
            out.data_offset = body;
            data_bytes = have;
            have_data = true;
        } else if (std::memcmp(id, "smpl", 4) == 0 && have >= 36) {
            if (!read(context, body, p, have >= 60 ? 60 : 36)) return false;
            const uint32_t unity = le32(p + 12);
            if (unity < 128) out.root_note = int(unity);
            const uint32_t loops = le32(p + 28);
            if (loops > 0 && have >= 36 + 24) {
                out.has_loop = true;
                out.loop_start = le32(p + 36 + 8);
                out.loop_end = le32(p + 36 + 12);
            }
        } else if (std::memcmp(id, "cue ", 4) == 0 && have >= 4) {
            if (!read(context, body, p, have < sizeof p ? have : sizeof p)) return false;
            const uint32_t count = le32(p);
            for (uint32_t k = 0; k < count && out.ncues < kWavMaxCues && 4 + (k + 1) * 24 <= have; k++) {
                const uint32_t pos = le32(p + 4 + k * 24 + 20);   // sample offset
                out.cues[out.ncues++] = pos;
            }
        }
        if (len >= avail) break;
        at = body + len + (len & 1u);   // chunks are word-aligned
    }
    if (!have_fmt || !have_data) return false;
    if (out.channels < 1 || out.channels > 2 || out.rate < 1000 || out.rate > 384000) return false;
    if (format == kFormatFloat) {
        if (out.bits != 32) return false;
        out.is_float = true;
    } else if (format != kFormatPcm || (out.bits != 8 && out.bits != 16 && out.bits != 24 && out.bits != 32)) {
        return false;
    }
    const int bytes = out.bits / 8 * out.channels;
    if (block != bytes) return false;
    out.frames = uint32_t(data_bytes / size_t(bytes));
    if (out.frames == 0) return false;
    // Cues: inside the data, sorted, unique.
    int k = 0;
    for (int i = 0; i < out.ncues; i++)
        if (out.cues[i] < out.frames) out.cues[k++] = out.cues[i];
    out.ncues = k;
    for (int i = 1; i < out.ncues; i++)
        for (int j = i; j > 0 && out.cues[j - 1] > out.cues[j]; j--) {
            const uint32_t t = out.cues[j];
            out.cues[j] = out.cues[j - 1];
            out.cues[j - 1] = t;
        }
    k = 0;
    for (int i = 0; i < out.ncues; i++)
        if (k == 0 || out.cues[i] != out.cues[k - 1]) out.cues[k++] = out.cues[i];
    out.ncues = k;
    if (out.has_loop && (out.loop_start >= out.loop_end || out.loop_end >= out.frames)) out.has_loop = false;
    return true;
}

void wav_decode(const uint8_t* buf, const WavInfo& info, float* out) {
    const uint8_t* p = buf + info.data_offset;
    const size_t count = size_t(info.frames) * size_t(info.channels);
    switch (info.bits) {
        case 8:
            for (size_t i = 0; i < count; i++) out[i] = (float(p[i]) - 128.0f) * (1.0f / 128.0f);
            break;
        case 16:
            for (size_t i = 0; i < count; i++) out[i] = float(int16_t(le16(p + 2 * i))) * (1.0f / 32768.0f);
            break;
        case 24:
            for (size_t i = 0; i < count; i++) {
                const uint8_t* s = p + 3 * i;
                const int32_t v = int32_t(uint32_t(s[0]) << 8 | uint32_t(s[1]) << 16 | uint32_t(s[2]) << 24) >> 8;
                out[i] = float(v) * (1.0f / 8388608.0f);
            }
            break;
        case 32:
            for (size_t i = 0; i < count; i++) {
                const uint32_t u = le32(p + 4 * i);
                if (info.is_float) {
                    float f;
                    std::memcpy(&f, &u, 4);
                    out[i] = (f == f) ? (f > 4.0f ? 4.0f : (f < -4.0f ? -4.0f : f)) : 0.0f;   // NaN 0, wild values held
                } else {
                    out[i] = float(int32_t(u)) * (1.0f / 2147483648.0f);
                }
            }
            break;
        default: break;
    }
}

}  // namespace kern
