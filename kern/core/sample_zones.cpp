// KERN: zones from a folder, onsets for AUTO slices (core/sample_zones.hpp).
#include "sample_zones.hpp"

#include <cmath>
#include <cstring>

namespace kern {

namespace {

bool is_sep(char c) {
    return c == 0 || c == ' ' || c == '_' || c == '-' || c == '.' || c == '(' || c == ')' || c == '[' || c == ']' ||
           c == ',' || c == '/' || c == '+';
}

// The name without its folders and extension: [*begin, *end).
void stem(const char* name, const char** b, const char** e) {
    const char* s = name;
    for (const char* p = name; *p; p++)
        if (*p == '/' || *p == '\\') s = p + 1;
    const char* end = s + std::strlen(s);
    for (const char* p = end; p > s; p--)
        if (p[-1] == '.') {
            end = p - 1;
            break;
        }
    *b = s;
    *e = end;
}

// A note token at p (p is at a token's start), its length in *len; -1 none.
int note_at(const char* p, const char* end, int* len) {
    static const int kBase[7] = {9, 11, 0, 2, 4, 5, 7};   // A B C D E F G
    char c = *p;
    if (c >= 'a' && c <= 'g') c = char(c - 'a' + 'A');
    if (c < 'A' || c > 'G') return -1;
    int pc = kBase[c - 'A'];
    const char* q = p + 1;
    if (q < end && (*q == '#' || *q == 's')) {
        if (*q == 's' && (q + 1 >= end || q[1] < '0' || q[1] > '9')) return -1;
        pc++;
        q++;
    } else if (q < end && *q == 'b') {
        pc--;
        q++;
    }
    bool neg = false;
    if (q < end && *q == '-') {
        neg = true;
        q++;
    }
    if (q >= end || *q < '0' || *q > '9') return -1;
    int oct = 0, digits = 0;
    while (q < end && *q >= '0' && *q <= '9' && digits < 3) {
        oct = oct * 10 + (*q++ - '0');
        digits++;
    }
    if (oct > 9 || (q < end && *q >= '0' && *q <= '9')) return -1;
    if (q < end && !is_sep(*q)) return -1;
    if (neg) oct = -oct;
    const int note = (oct + 2) * 12 + pc;
    if (note < 0 || note > 127) return -1;
    *len = int(q - p);
    return note;
}

// "Hat", "HH" or "Hihat" as a word of the name (case ignored): the pad's default choke group.
bool name_is_hat(const char* name) {
    if (name == nullptr) return false;
    for (const char* p = name; *p; p++) {
        if (p > name && !is_sep(p[-1])) continue;
        auto low = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
        const char a = low(p[0]), b = low(p[1]), c = low(p[2]);
        if (a == 'h' && b == 'a' && c == 't' && (p[3] == 0 || is_sep(p[3]))) return true;
        if (a == 'h' && b == 'h' && (p[2] == 0 || is_sep(p[2]))) return true;
        if (a == 'h' && b == 'i' && c == 'h' && low(p[3]) == 'a' && low(p[4]) == 't') return true;
    }
    return false;
}

}  // namespace

int sample_note_from_name(const char* name) {
    if (name == nullptr) return -1;
    const char *b, *e;
    stem(name, &b, &e);
    int found = -1;
    for (const char* p = b; p < e; p++) {
        if (p > b && !is_sep(p[-1])) continue;
        int len = 0;
        const int n = note_at(p, e, &len);
        if (n >= 0) found = n;
    }
    return found;
}

int sample_velocity_from_name(const char* name) {
    if (name == nullptr) return 0;
    const char *b, *e;
    stem(name, &b, &e);
    int found = 0;
    for (const char* p = b; p < e; p++) {
        if ((*p != 'v' && *p != 'V') || (p > b && !is_sep(p[-1]))) continue;
        const char* q = p + 1;
        int v = 0, digits = 0;
        while (q < e && *q >= '0' && *q <= '9' && digits < 4) {
            v = v * 10 + (*q++ - '0');
            digits++;
        }
        if (digits == 0 || (q < e && !is_sep(*q)) || v < 1 || v > 127) continue;
        found = v;
    }
    return found;
}

int sample_round_robin_from_name(const char* name) {
    if (name == nullptr) return 0;
    const char *b, *e;
    stem(name, &b, &e);
    int found = 0;
    for (const char* p = b; p + 2 < e; p++) {
        if ((p[0] != 'r' && p[0] != 'R') || (p[1] != 'r' && p[1] != 'R') || (p > b && !is_sep(p[-1]))) continue;
        const char* q = p + 2;
        int v = 0, digits = 0;
        while (q < e && *q >= '0' && *q <= '9' && digits < 3) {
            v = v * 10 + (*q++ - '0');
            digits++;
        }
        if (digits == 0 || (q < e && !is_sep(*q)) || v < 1 || v > 99) continue;
        found = v;
    }
    return found;
}

int sample_zones_from_files(const ZoneFile* files, int n, SampleMap& out) {
    out = SampleMap{};
    struct Item {
        uint8_t slot;
        int root, vel, rr;
    };
    Item items[kSampleZones];
    int count = 0, left = 0;
    // A folder of drum hits (several files, none with a root in its smpl chunk or a note in its name):
    // a kit. The files, in the order given (sorted by name: 01 Kick, 02 Snare ...), take consecutive
    // notes from kRackFirstNote, one key each, so it plays as a drum rack and as a SAMPLER's MULTI.
    bool any_root = false;
    for (int i = 0; i < n && !any_root; i++)
        any_root = (files[i].file_root >= 0 && files[i].file_root < 128) || sample_note_from_name(files[i].name) >= 0;
    if (n > 1 && !any_root) {
        for (int i = 0; i < n; i++) {
            if (i >= kRackPads || i >= kSampleZones) {
                left++;
                continue;
            }
            SampleZone& z = out.zones[count++];
            z = kZoneDefault;
            z.slot = files[i].slot;
            z.root = uint8_t(kRackFirstNote + i);
            z.key_lo = z.key_hi = z.root;
            if (name_is_hat(files[i].name)) z.pad.flags = 1;   // the hats cut each other: a closed one ends an open one
        }
        out.nzones = uint8_t(count);
        return left;
    }
    for (int i = 0; i < n; i++) {
        int root = files[i].file_root >= 0 && files[i].file_root < 128 ? files[i].file_root
                                                                       : sample_note_from_name(files[i].name);
        if (root < 0 && n == 1) root = 60;
        if (root < 0 || count == kSampleZones) {
            left++;
            continue;
        }
        items[count++] = Item{files[i].slot, root, sample_velocity_from_name(files[i].name),
                              sample_round_robin_from_name(files[i].name)};
    }
    // Lowest root first, then the velocity layers upwards (unlayered last on a root), then the
    // round-robin takes of a layer in order.
    for (int i = 1; i < count; i++)
        for (int j = i; j > 0; j--) {
            const Item& a = items[j - 1];
            const Item& b = items[j];
            const int va = a.vel ? a.vel : 128, vb = b.vel ? b.vel : 128;
            if (a.root < b.root || (a.root == b.root && (va < vb || (va == vb && a.rr <= b.rr)))) break;
            const Item t = items[j];
            items[j] = items[j - 1];
            items[j - 1] = t;
        }
    int prev_root = -1, prev_hi = -1;
    for (int i = 0; i < count; i++) {
        SampleZone& z = out.zones[i];
        const Item& it = items[i];
        z.slot = it.slot;
        z.root = uint8_t(it.root);
        // Keys: half way to the neighbouring roots.
        int lower = -1, upper = 128;
        for (int k = i - 1; k >= 0; k--)
            if (items[k].root != it.root) { lower = items[k].root; break; }
        for (int k = i + 1; k < count; k++)
            if (items[k].root != it.root) { upper = items[k].root; break; }
        z.key_lo = uint8_t(lower < 0 ? 0 : (lower + it.root) / 2 + 1);
        z.key_hi = uint8_t(upper > 127 ? 127 : (it.root + upper) / 2);
        // Velocities: from the layer below to this layer's n; the top layer to 127.
        // A round-robin take (same root, same velocity layer as the file before) shares its ranges.
        if (i > 0 && items[i - 1].root == it.root && items[i - 1].vel == it.vel) {
            z.vel_lo = out.zones[i - 1].vel_lo;
            z.vel_hi = out.zones[i - 1].vel_hi;
            continue;
        }
        int next = i + 1;
        while (next < count && items[next].root == it.root && items[next].vel == it.vel) next++;
        const bool same_as_prev = it.root == prev_root;
        const bool top = next >= count || items[next].root != it.root;
        z.vel_lo = uint8_t(same_as_prev ? prev_hi + 1 : 1);
        z.vel_hi = uint8_t(top || it.vel == 0 ? 127 : it.vel);
        if (z.vel_lo > z.vel_hi) z.vel_lo = z.vel_hi;
        prev_root = it.root;
        prev_hi = z.vel_hi;
    }
    out.nzones = uint8_t(count);
    return left;
}

int sample_onsets(const float* data, uint32_t frames, int channels, int rate, uint32_t* out, int max, float rise_db) {
    if (data == nullptr || frames == 0 || channels < 1 || max <= 0) return 0;
    const int hop = rate >= 88200 ? 512 : 256;                    // ~6 ms at 44.1 kHz
    const uint32_t hops = frames / uint32_t(hop);
    const int gap = int(0.060f * float(rate) / float(hop)) + 1;   // 60 ms
    int found = 0;
    float prev_x = 0.0f;
    float hist[8] = {};
    int hn = 0;
    float prev_db = -120.0f;
    int last = -gap;
    for (uint32_t h = 0; h < hops && found < max; h++) {
        // High-passed (first difference) energy of the hop, mono.
        double e = 0.0;
        for (int i = 0; i < hop; i++) {
            const size_t k = (size_t(h) * size_t(hop) + size_t(i)) * size_t(channels);
            float x = data[k];
            if (channels == 2) x = 0.5f * (x + data[k + 1]);
            const float d = x - prev_x;
            prev_x = x;
            e += double(d) * double(d) + 0.05 * double(x) * double(x);
        }
        const float db = 10.0f * std::log10(float(e / hop) + 1e-12f);
        const float rise = db - prev_db;
        // The recent level: a rise counts when it is clear of it and the hop is not near silence.
        float avg = 0.0f;
        for (int i = 0; i < hn; i++) avg += hist[i];
        avg = hn ? avg / float(hn) : -120.0f;
        const bool onset = rise > rise_db && db > avg + rise_db && db > -60.0f && int(h) - last >= gap;
        if (onset) {
            // Where the rise begins: back from the hop's loudest sample to the last quiet one.
            const uint32_t a = h * uint32_t(hop);
            uint32_t at = a, peak_i = a;
            float peak = 0.0f;
            for (uint32_t i = a; i < a + uint32_t(hop); i++) {
                const float v = std::fabs(data[size_t(i) * size_t(channels)]);
                if (v > peak) { peak = v; peak_i = i; }
            }
            at = peak_i;
            const uint32_t floor_i = a >= uint32_t(hop) ? a - uint32_t(hop) : 0;
            while (at > floor_i && std::fabs(data[size_t(at - 1) * size_t(channels)]) > 0.1f * peak) at--;
            if (found == 0 || at > out[found - 1]) out[found++] = at;
            last = int(h);
        }
        hist[hn < 8 ? hn : (h % 8)] = db;
        if (hn < 8) hn++;
        prev_db = db;
    }
    return found;
}

}  // namespace kern
