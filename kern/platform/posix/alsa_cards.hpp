// KERN platform: what ALSA's /proc/asound says about the sound cards (BACKLOG SM15, docs/concept/38 §3).
// Used to find a USB audio interface on the Force's host ports for AudioDevice's "usb" card choice, and
// by spikes/usb/usb-probe.sh's twin in the log. Header only; `proc` is a parameter so the host test
// reads a fake /proc/asound.
//
// /proc/asound/cards lists "<n> [<id>   ]: <driver> - <name>"; a USB card also has cardN/usbid, and
// its cardN/stream0 file lists "Playback:" and "Capture:" with each altset's Format, Channels, Rates
// (snd-usb-audio, which the Force's kernel has built in [V:S12 "Kernel config"]). Untested on the
// Force with an interface plugged in (A115).
#pragma once
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace kern::plat {

struct AlsaCardInfo {
    int index = -1;
    std::string id;
    bool usb = false;
    bool playback = false;       // a "Playback:" section in stream0
    bool capture = false;
    bool rate_44100 = false;     // some playback altset offers 44100 Hz
    int play_channels = 0;       // most channels any playback altset offers
    bool s32 = false, s24_3 = false, s16 = false;   // formats seen in the playback sections
};

namespace alsa_cards_detail {

inline std::string slurp(const std::string& path) {
    std::string s;
    if (FILE* f = std::fopen(path.c_str(), "r")) {
        char b[512];
        size_t n;
        while ((n = std::fread(b, 1, sizeof b, f)) > 0) s.append(b, n);
        std::fclose(f);
    }
    return s;
}

// "44100, 48000" and "44100 - 192000" (a continuous range) both: does the line offer `rate`?
inline bool rates_offer(const char* line, int rate) {
    const char* p = line;
    while (*p) {
        while (*p && (*p < '0' || *p > '9')) ++p;
        if (!*p) break;
        char* e;
        const long v = std::strtol(p, &e, 10);
        const char* q = e;
        while (*q == ' ') ++q;
        if (*q == '-') {   // a range: v - w
            ++q;
            const long w = std::strtol(q, &e, 10);
            if (rate >= v && rate <= w) return true;
            p = e;
            continue;
        }
        if (v == rate) return true;
        p = e;
    }
    return false;
}

}  // namespace alsa_cards_detail

// Reads one stream file's playback and capture sections into `c`.
inline void alsa_parse_stream(const std::string& text, AlsaCardInfo& c) {
    bool in_play = false;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos) e = text.size();
        const std::string line = text.substr(pos, e - pos);
        pos = e + 1;
        if (line.compare(0, 9, "Playback:") == 0) { in_play = true; c.playback = true; continue; }
        if (line.compare(0, 8, "Capture:") == 0) { in_play = false; c.capture = true; continue; }
        if (!in_play) continue;
        const size_t k = line.find_first_not_of(' ');
        if (k == std::string::npos) continue;
        const char* s = line.c_str() + k;
        if (std::strncmp(s, "Format:", 7) == 0) {
            if (std::strstr(s, "S32_LE")) c.s32 = true;
            if (std::strstr(s, "S24_3LE")) c.s24_3 = true;
            if (std::strstr(s, "S16_LE")) c.s16 = true;
        } else if (std::strncmp(s, "Channels:", 9) == 0) {
            const int n = std::atoi(s + 9);
            if (n > c.play_channels) c.play_channels = n;
        } else if (std::strncmp(s, "Rates:", 6) == 0) {
            if (alsa_cards_detail::rates_offer(s + 6, 44100)) c.rate_44100 = true;
        }
    }
}

inline std::vector<AlsaCardInfo> alsa_list_cards(const std::string& proc = "/proc/asound") {
    std::vector<AlsaCardInfo> v;
    const std::string text = alsa_cards_detail::slurp(proc + "/cards");
    size_t pos = 0;
    while (pos < text.size()) {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos) e = text.size();
        const std::string line = text.substr(pos, e - pos);
        pos = e + 1;
        int n = -1;
        char id[40] = {};
        if (std::sscanf(line.c_str(), " %d [%39[^] ]", &n, id) != 2 || n < 0) continue;
        AlsaCardInfo c;
        c.index = n;
        c.id = id;
        const std::string dir = proc + "/card" + std::to_string(n);
        c.usb = ::access((dir + "/usbid").c_str(), F_OK) == 0;
        if (c.usb) {
            // stream0, stream1, ...: an interface may split its altsets over several files
            for (int s = 0; s < 4; ++s) {
                const std::string t = alsa_cards_detail::slurp(dir + "/stream" + std::to_string(s));
                if (t.empty()) break;
                alsa_parse_stream(t, c);
            }
        }
        v.push_back(c);
    }
    return v;
}

// The first USB card that can play at 44.1 kHz, never the panel's (`panel_id`: "Force" or
// KERN_SURFACE_CARD, the same match as usb_midi.cpp). Empty id when there is none.
inline std::string alsa_pick_usb_playback(const std::vector<AlsaCardInfo>& cards, const char* panel_id) {
    for (const AlsaCardInfo& c : cards)
        if (c.usb && c.playback && c.rate_44100 && c.id.find(panel_id) == std::string::npos) return c.id;
    return "";
}

}  // namespace kern::plat
