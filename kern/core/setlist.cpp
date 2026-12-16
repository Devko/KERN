#include "setlist.hpp"

#include <cstring>
#include <strings.h>

#include "projfile.hpp"   // project_name_valid

namespace kern {

namespace {

bool blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f'; }

void put_name(char* dst, const char* src, size_t n) {   // bounded, cut at a UTF-8 boundary
    if (n > size_t(kProjectNameLen - 1)) {
        n = size_t(kProjectNameLen - 1);
        while (n > 0 && (uint8_t(src[n]) & 0xC0) == 0x80) n--;   // src[n] continues a character
        while (n > 0 && blank(src[n - 1])) n--;
    }
    std::memcpy(dst, src, n);
    std::memset(dst + n, 0, size_t(kProjectNameLen) - n);
}

SetEnding parse_ending(const char* type, const char* end) {
    while (type != end && blank(*type)) ++type;
    const char* bars = type;
    while (bars != end && *bars != '\t') ++bars;
    const char* type_end = bars;
    while (type_end != type && blank(type_end[-1])) --type_end;
    if (type_end - type != 4) return {};
    if (strncasecmp(type, "RING", 4) == 0) return {kSetEndRing, 0};
    if (strncasecmp(type, "FADE", 4) != 0) return {};
    while (bars != end && blank(*bars)) ++bars;
    return setlist_ending(kSetEndFade, end - bars == 1 ? *bars - '0' : 1);
}

}  // namespace

SetEnding setlist_ending(int mode, int bars) {
    if (mode == kSetEndFade) return {kSetEndFade, uint8_t(bars == 4 || bars == 2 ? bars : 1)};
    if (mode == kSetEndRing) return {kSetEndRing, 0};
    return {};
}

int setlist_parse(const char* text, size_t n, SetList& out, int* dropped) {
    out = SetList{};
    int extra = 0;
    size_t i = 0;
    n = strnlen(text, n);   // a NUL ends the text (a file cut short on the card may end in zeros)
    if (n >= 3 && uint8_t(text[0]) == 0xEF && uint8_t(text[1]) == 0xBB && uint8_t(text[2]) == 0xBF) i = 3;
    while (i < n) {
        size_t end = i;
        while (end < n && text[end] != '\n') end++;
        size_t a = i, b = end;
        while (a < b && blank(text[a])) a++;
        while (b > a && blank(text[b - 1])) b--;
        if (b > a && text[a] != '#') {
            if (out.count < kSetListMax) {
                size_t tab = a;
                while (tab < b && text[tab] != '\t') ++tab;
                size_t name_end = tab;
                while (name_end > a && blank(text[name_end - 1])) --name_end;
                put_name(out.name[out.count], text + a, name_end - a);
                if (tab < b) out.ending[out.count] = parse_ending(text + tab + 1, text + b);
                ++out.count;
            } else extra++;
        }
        i = end + 1;
    }
    if (dropped) *dropped = extra;
    return out.count;
}

size_t setlist_write(const SetList& s, char* out, size_t cap) {
    static constexpr const char kHead[] =
        "# KERN set list: one project name per line, in playing order.\n"
        "# Blank lines and lines starting with # are ignored.\n";
    size_t n = sizeof kHead - 1;
    if (cap < n + 1) return 0;
    std::memcpy(out, kHead, n);
    for (int i = 0; i < s.count && i < kSetListMax; i++) {
        const size_t len = strnlen(s.name[i], size_t(kProjectNameLen - 1));
        const SetEnding ending = setlist_ending(s.ending[i].mode, s.ending[i].bars);
        const char* tail = ending.mode == kSetEndRing ? "\tRING" : ending.mode == kSetEndFade ? "\tFADE\t" : "";
        const size_t tail_len = std::strlen(tail);
        if (n + len + tail_len + (ending.mode == kSetEndFade ? 1 : 0) + 2 > cap) return 0;
        std::memcpy(out + n, s.name[i], len);
        n += len;
        std::memcpy(out + n, tail, tail_len);
        n += tail_len;
        if (ending.mode == kSetEndFade) out[n++] = char('0' + ending.bars);
        out[n++] = '\n';
    }
    out[n] = 0;
    return n;
}

bool setlist_append(SetList& s, const char* name) {
    if (s.count >= kSetListMax || !project_name_valid(name)) return false;
    s.ending[s.count] = {};
    put_name(s.name[s.count++], name, std::strlen(name));
    return true;
}

bool setlist_remove(SetList& s, int i, int* pos, uint64_t* bits) {
    if (i < 0 || i >= s.count) return false;
    if (bits) {
        const uint64_t low = i > 0 ? *bits & ((uint64_t(1) << i) - 1) : 0;
        const uint64_t high = i < 63 ? (*bits >> (i + 1)) << i : 0;
        *bits = low | high;
    }
    std::memmove(s.name[i], s.name[i + 1], size_t(s.count - i - 1) * kProjectNameLen);
    std::memmove(s.ending + i, s.ending + i + 1, size_t(s.count - i - 1) * sizeof(SetEnding));
    s.count--;
    std::memset(s.name[s.count], 0, kProjectNameLen);
    s.ending[s.count] = {};
    if (pos && *pos >= i) *pos -= 1;   // before it: one up; itself: the one before (-1 none)
    if (pos && *pos >= s.count) *pos = s.count - 1;
    return true;
}

bool setlist_move(SetList& s, int from, int to, int* pos, uint64_t* bits) {
    if (from < 0 || from >= s.count || to < 0 || to >= s.count) return false;
    if (from == to) return true;
    if (bits) {   // the same move on the bits: take `from` out, put it in at `to`
        const uint64_t b = (*bits >> from) & 1u;
        uint64_t m = *bits;
        const uint64_t low = from > 0 ? m & ((uint64_t(1) << from) - 1) : 0;
        const uint64_t high = from < 63 ? (m >> (from + 1)) << from : 0;
        m = low | high;   // without `from`
        const uint64_t below = to > 0 ? m & ((uint64_t(1) << to) - 1) : 0;
        const uint64_t above = to < 63 ? (m >> to) << (to + 1) : 0;
        *bits = below | (b << to) | above;
    }
    char keep[kProjectNameLen];
    std::memcpy(keep, s.name[from], sizeof keep);
    const SetEnding ending = s.ending[from];
    if (from < to) {
        std::memmove(s.name[from], s.name[from + 1], size_t(to - from) * kProjectNameLen);
        std::memmove(s.ending + from, s.ending + from + 1, size_t(to - from) * sizeof(SetEnding));
    } else {
        std::memmove(s.name[to + 1], s.name[to], size_t(from - to) * kProjectNameLen);
        std::memmove(s.ending + to + 1, s.ending + to, size_t(from - to) * sizeof(SetEnding));
    }
    std::memcpy(s.name[to], keep, sizeof keep);
    s.ending[to] = ending;
    if (pos && *pos >= 0) {
        int& p = *pos;
        if (p == from) p = to;
        else if (from < p && p <= to) p--;
        else if (to <= p && p < from) p++;
    }
    return true;
}

void setlist_clear(SetList& s, int* pos) {
    s = SetList{};
    if (pos) *pos = -1;
}

int setlist_find(const SetList& s, const char* name, int from) {
    if (name == nullptr || name[0] == 0 || s.count == 0) return -1;
    if (from < 0 || from >= s.count) from = 0;
    for (int k = 0; k < s.count; k++) {
        const int i = (from + k) % s.count;
        if (strncasecmp(s.name[i], name, kProjectNameLen) == 0) return i;
    }
    return -1;
}

}  // namespace kern
