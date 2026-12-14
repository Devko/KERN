// KERN: MIDI learn (BACKLOG SM20; docs/concept/36-midi-learn.md): a controller's knob or fader
// (a control change from the rear MIDI In or a USB MIDI port) mapped to a knob of KERN. Pure and
// header-only, shared by the engine (engine/midi_learn.cpp), the storage thread (the map's file)
// and the tests; no allocation.
//
// A TARGET is what a panel knob does, resolved when the knob is touched in learn mode:
//   kSelParam    Q-Link param 0-23 (SOUND, FILTER, FX banks) of the track MIDI IN plays: the selected
//                track (MULTI: the channel's track), so one controller knob follows the selection
//   kTrackParam  the same param on one fixed track (a track held while the knob is touched)
//   kMaster      a MASTER knob (core/params.hpp kM*, 0-7)
//   kMaster2     a MASTER page's second bank (kM2*, 0-3: WARMTH, the kill EQ)
//   kMacro       a PERFORM macro 0-7
//   kLevel, kPan, kSend  a MIXER knob of one fixed track (send 0 A, 1 B, 2 C)
// A BINDING is one control change number on one channel, from either port, and a target. One binding
// for each controller number and one for each target: learning a target again replaces its old
// controller, learning a controller again replaces its old target. The map is the rig's (a
// controller belongs to the card, not to a song): KERN-DATA/MidiMap.txt.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../ipc/commands.hpp"

namespace kern::midi_learn {

enum Kind : uint8_t {
    kNone = 0, kSelParam, kTrackParam, kMaster, kMaster2, kMacro, kLevel, kPan, kSend, kKinds
};

struct Target {
    uint8_t kind = kNone;
    uint8_t id = 0;      // param, master, macro or send
    uint8_t track = 0;   // kTrackParam, kLevel, kPan, kSend
};

constexpr int kMapMax = 64;
constexpr int kParams = 24;            // Q-Link params a controller can turn: SOUND, FILTER, FX (not TRIG's fields)
constexpr int kMasters = 8, kMasters2 = 4, kSends = 3;
constexpr int kTextMax = 4096;         // the file at most (64 lines of about 40 bytes, with room)

// Cmd::MidiLearn a =
constexpr int kOpOff = 0, kOpOn = 1;   // MIDI LEARN in SETTINGS
constexpr int kOpPick = 2;             // a touched knob: track = Target.track, step = id, param = kind
constexpr int kOpUnbind = 3;           // as kOpPick: that knob loses its controller (DELETE + touch)
constexpr int kOpClear = 4;            // every binding (CLEAR MAP)
constexpr int kStateOff = 0, kStateWaitKnob = 1, kStateWaitCc = 2;   // EngineView.learn_state

constexpr bool valid(const Target& t, int track_count = kMaxTracks) {
    switch (t.kind) {
    case kSelParam: return t.id < kParams;
    case kTrackParam: return t.id < kParams && t.track < track_count;
    case kMaster: return t.id < kMasters;
    case kMaster2: return t.id < kMasters2;
    case kMacro: return t.id < kMacros;
    case kLevel: case kPan: return t.track < track_count;
    case kSend: return t.id < kSends && t.track < track_count;
    default: return false;
    }
}
constexpr bool same(const Target& a, const Target& b) {
    return a.kind == b.kind && a.id == b.id && a.track == b.track;
}

struct Entry {
    uint8_t ch;      // 0-15
    uint8_t cc;      // 0-119 (120-127 are channel mode messages: never bound)
    Target t;
    uint8_t pad_;
};
struct Map {
    uint16_t n = 0;
    Entry e[kMapMax] = {};
};

// Channel mode messages (All Sound Off, Reset All Controllers, Local, All Notes Off ...) are not
// knobs: they keep their meaning.
constexpr bool bindable(int cc) { return cc >= 0 && cc < 120; }

inline int find(const Map& m, int ch, int cc) {
    for (int i = 0; i < m.n; ++i)
        if (m.e[i].ch == ch && m.e[i].cc == cc) return i;
    return -1;
}
inline int find_target(const Map& m, const Target& t) {
    for (int i = 0; i < m.n; ++i)
        if (same(m.e[i].t, t)) return i;
    return -1;
}
inline void erase_at(Map& m, int i) {
    for (int k = i + 1; k < m.n; ++k) m.e[k - 1] = m.e[k];
    --m.n;
}
// The controller `cc` on `ch` now turns `t`. The target's old controller and the controller's old
// target are dropped. False: the map is full (nothing changed) or an argument is out of range.
inline bool bind(Map& m, int ch, int cc, const Target& t) {
    if (ch < 0 || ch > 15 || !bindable(cc) || !valid(t)) return false;
    const int a = find_target(m, t), b = find(m, ch, cc);
    if (a < 0 && b < 0 && m.n >= kMapMax) return false;
    if (a >= 0) erase_at(m, a);
    if (b >= 0) {
        const int again = find(m, ch, cc);   // the index moved when a came out first, or a was b
        if (again >= 0) erase_at(m, again);
    }
    m.e[m.n++] = Entry{uint8_t(ch), uint8_t(cc), t, 0};
    return true;
}
// The target loses its controller; the number of bindings removed (0 or 1).
inline int unbind(Map& m, const Target& t) {
    const int i = find_target(m, t);
    if (i < 0) return 0;
    erase_at(m, i);
    return 1;
}

// ---- the file: text, by key, one binding a line, tracks counted from 1 ----
//   # KERN MIDI map: controller -> knob
//   CC 1 74 SELPARAM 3
//   CC 1 21 MASTER 1
//   CC 2 7 LEVEL 0 5          (the last number: the track, 1-64)
//   CC 1 1 MACRO 0
namespace detail {
constexpr const char* kKey[kKinds] = {"", "SELPARAM", "TRACKPARAM", "MASTER", "MASTER2", "MACRO", "LEVEL", "PAN", "SEND"};
inline bool has_track(int kind) { return kind == kTrackParam || kind == kLevel || kind == kPan || kind == kSend; }
inline bool has_id(int kind) { return kind != kLevel && kind != kPan; }
}  // namespace detail

// Parses `text` into `m` (cleared first); a line this build cannot place is dropped.
inline void parse(Map& m, const char* text, size_t n) {
    m = Map{};
    size_t i = 0;
    while (i < n) {
        char line[96];
        size_t k = 0;
        while (i < n && text[i] != '\n') {
            if (k + 1 < sizeof line) line[k++] = text[i];
            ++i;
        }
        ++i;
        line[k] = 0;
        char key[16] = {};
        int ch = 0, cc = 0, a = 0, b = 0;
        char what[16] = {};
        const int got = std::sscanf(line, "%15s %d %d %15s %d %d", key, &ch, &cc, what, &a, &b);
        if (got < 4 || std::strcmp(key, "CC") != 0) continue;
        int kind = kNone;
        for (int j = 1; j < kKinds; ++j)
            if (!std::strcmp(what, detail::kKey[j])) kind = j;
        if (kind == kNone) continue;
        Target t{};
        t.kind = uint8_t(kind);
        int rest = got - 4;   // the numbers after the name
        if (detail::has_id(kind)) {
            if (rest < 1) continue;
            t.id = uint8_t(a < 0 || a > 255 ? 255 : a);
            --rest;
            if (detail::has_track(kind)) {
                if (rest < 1 || b < 1 || b > kMaxTracks) continue;
                t.track = uint8_t(b - 1);
            }
        } else {   // LEVEL, PAN: the track is the one number
            if (rest < 1 || a < 1 || a > kMaxTracks) continue;
            t.track = uint8_t(a - 1);
        }
        bind(m, ch - 1, cc, t);
    }
}

// The file's text; the length, 0 when it does not fit `cap`.
inline size_t write(const Map& m, char* buf, size_t cap) {
    static constexpr char kHead[] = "# KERN MIDI map: controller -> knob (docs/concept/36-midi-learn.md)\n";
    size_t n = sizeof kHead - 1;
    if (cap < n) return 0;
    std::memcpy(buf, kHead, n);
    for (int i = 0; i < m.n; ++i) {
        const Entry& e = m.e[i];
        if (e.t.kind >= kKinds || e.t.kind == kNone) continue;
        const char* k = detail::kKey[e.t.kind];
        char line[64];
        int w;
        if (!detail::has_id(e.t.kind)) w = std::snprintf(line, sizeof line, "CC %d %d %s %d\n", e.ch + 1, e.cc, k, e.t.track + 1);
        else if (detail::has_track(e.t.kind))
            w = std::snprintf(line, sizeof line, "CC %d %d %s %d %d\n", e.ch + 1, e.cc, k, e.t.id, e.t.track + 1);
        else w = std::snprintf(line, sizeof line, "CC %d %d %s %d\n", e.ch + 1, e.cc, k, e.t.id);
        if (w < 0 || n + size_t(w) > cap) return 0;
        std::memcpy(buf + n, line, size_t(w));
        n += size_t(w);
    }
    return n;
}

}  // namespace kern::midi_learn
