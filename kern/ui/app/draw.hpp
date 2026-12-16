// KERN UI: drawing pieces shared by several pages.
#pragma once
#include <cstdio>
#include <cstring>
#include "ui/data/model.hpp"
#include "ui/kit/gfx.hpp"

namespace kern::ui {

struct RingStyle {
    float value = 0, base = 0;
    bool bipolar = false, locked = false;
    float scene_a = -1, scene_b = -1;   // marks; < 0 = none
    NVGcolor colour{};
    float emphasis = 0;                 // 0..1: touched, glows
};

// A parameter ring: track, value arc (from the centre when bipolar), the stored value as a ghost
// tick when what is heard differs (scene morph, lock, modulation), scene A/B marks and a lock mark.
void draw_ring(Gfx& g, float cx, float cy, float r, float width, const RingStyle& s);

// Vertical meter with peak hold.
void draw_meter(Gfx& g, float x, float y, float w, float h, float level, float hold, NVGcolor c);

// Small rounded badge with a letter (M, S).
void draw_badge(Gfx& g, float x, float y, float w, float h, const char* label, bool on, NVGcolor on_col,
                float k = 1.f);

// Pattern identity (EngineView v5): the slot label ("A1".."B8") and the pattern's palette colour.
inline void pattern_label(char* out, std::size_t n, int p) { std::snprintf(out, n, "%c%d", 'A' + p / 8, p % 8 + 1); }
inline NVGcolor pattern_col(const Model& m, int p, float a = 1.f) { return track_col(m.pattern_colour(p), a); }

// The largest size up to `size` at which `s` fits `w` px.
inline float fit_size(Gfx& g, Font f, float size, float w, const char* s, float min_size = -1.f) {
    if (min_size < 0) min_size = T.fit_min;
    const float tw = g.measure(f, size, s);
    return tw > w ? (size * w / tw > min_size ? size * w / tw : min_size) : size;
}

// MIDI note name, C4 = 60 (the screen's convention).
inline void note_name(char* out, std::size_t n, int note) {
    static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    std::snprintf(out, n, "%s%d", names[((note % 12) + 12) % 12], note / 12 - 1);
}

// ARP of the selected track (EngineView v6): a keyboard strip of two octaves from the C at or below
// the lowest held note, the held notes lit in the track colour, the note the arp played last white
// and glowing (`flash` 0..1, its decay). Width ~ 14 white keys.
void draw_arp_keys(Gfx& g, float x, float y, float w, float h, const Model& m, NVGcolor tc, float flash);
// "ARP" chip, mode, rate, octaves and the keys, in one row of height h; returns the width used.
float draw_arp_row(Gfx& g, float x, float y, float h, const Model& m, NVGcolor tc, float flash, float scale = 1.f);

// Live recording (EngineView v8; 03 §3, 08 §4). Red (T.rec) is its one colour.
inline bool rec_live(const Model& m) { return m.ev.version >= 8 && m.ev.rec_mode != 0; }
inline bool rec_target(const Model& m, int t) { return rec_live(m) && m.ev.rec_track == t; }

// The step last written flashes red-hot on every write (rec_seq changes), decaying with
// motion.rec_flash. update() once per frame; k() is the flash 0..1.
struct RecFlash {
    uint32_t seq = 0;
    double t = -100;
    bool seen = false;
    void update(const Model& m, double now) {
        if (seen && m.ev.rec_seq != seq && rec_live(m)) t = now;
        seq = m.ev.rec_seq;
        seen = true;
    }
    float k(double now) const { return decay(float(now - t), T.rec_flash); }
};

// A step written in this pass: a red line at mark_y under (or over) the cell x, y, w, h; `flash`
// 0..1 lights the cell red-hot (the write just happened).
void draw_rec_step(Gfx& g, float x, float y, float w, float h, float r, float mark_y, float flash);

// REC (motion recording) or ERASE (its locks erased as the playhead passes) on a Q-Link cell x, y,
// w, h: a red ring round the cell and a tag centred on (tag_cx, tag_y).
void draw_rec_motion(Gfx& g, float x, float y, float w, float h, float r, float tag_cx, float tag_y, bool erase);
// LV34: a knob whose motion lane has recorded moves: MOTION in small caps, right-aligned at rx with
// its cap top at y (the instrument panel's cells, under the Q-number); `ink` brighter while a move
// plays.
void draw_motion_mark(Gfx& g, float rx, float y, NVGcolor ink);

// The header badge that stands in for the mode chip while recording: REPLACE and the steps left,
// OVERDUB, COUNT-IN or ERASE, with the record quantize and the notes written in this pass.
// x, cy: left edge and centre line; returns false (draws nothing) when not recording.
bool draw_rec_badge(Gfx& g, const Model& m, float x, float cy);
// The badge's words: what REC does (ERASE, COUNT-IN, REPLACE, OVERDUB, REC), its count, the second
// line (record quantize, or the notes erased) and the notes written in this pass. False when not
// recording (or counting in).
struct RecBadgeText {
    char what[24] = {}, num[8] = {}, sub[40] = {}, notes[12] = {};
    bool erase = false, erased = false, count_in = false;
};
bool rec_badge_text(const Model& m, RecBadgeText& out);
// A multi-track erase cannot be represented by one destination lane.
inline int record_lane(const EngineView& v) {
    if (!v.track_count) return -1;
    if (v.rec_erase_count && !v.count_in_left && v.rec_erase_tracks) {
        if (v.rec_erase_tracks & (v.rec_erase_tracks - 1)) return -1;
        const int track = __builtin_ctzll(v.rec_erase_tracks);
        return track < v.track_count ? track : -1;
    }
    return v.rec_track < v.track_count && v.rec_track < kMaxTracks ? v.rec_track : -1;
}

// A value's text split into the number and its unit ("91Hz" -> "91" + "Hz", "2 ST" -> "2" + "ST");
// text that does not start with a number ("LP24", "-inf", "L20") or has no unit stays whole.
inline void value_unit(const char* s, char* num, std::size_t nn, char* unit, std::size_t un) {
    std::size_t i = 0;
    if (s[i] == '-' || s[i] == '+') ++i;
    bool digit = false;
    while ((s[i] >= '0' && s[i] <= '9') || s[i] == '.' || s[i] == '/') { digit |= s[i] >= '0' && s[i] <= '9'; ++i; }
    std::size_t u = i;
    while (s[u] == ' ') ++u;
    const bool has_unit = digit && s[u] && ((s[u] >= 'A' && s[u] <= 'Z') || (s[u] >= 'a' && s[u] <= 'z') || s[u] == '%');
    std::snprintf(num, nn, "%.*s", int(has_unit ? i : std::strlen(s)), s);
    std::snprintf(unit, un, "%s", has_unit ? s + u : "");
}

inline const Col& kQueueRgb = T.queue;   // queued = amber, everywhere

}  // namespace kern::ui
