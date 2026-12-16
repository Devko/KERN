#include "ui/app/draw.hpp"
#include <cstring>
#include "ui/app/knobs.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace kern::ui {

void draw_ring(Gfx& g, float cx, float cy, float r, float width, const RingStyle& s) {
    NVGcontext* vg = g.vg;
    const float v = std::clamp(s.value, 0.f, 1.f);
    g.ring(cx, cy, r, width, 0.f, 1.f, hex(T.ring_track));
    const float from = s.bipolar ? 0.5f : 0.f;
    // The value arc carries a little light of its own; more while touched or turned.
    if (T.glow_k > 0.f) {
        nvgSave(vg);
        nvgGlobalCompositeOperation(vg, NVG_LIGHTER);
        g.ring(cx, cy, r, width * (2.5f + s.emphasis), from, v, scale_alpha(s.colour, (0.12f + 0.18f * s.emphasis) * T.glow_k));
        nvgRestore(vg);
    }
    g.ring(cx, cy, r, width, from, v, s.colour);
    // Ghost tick at the stored value when the heard value differs.
    if (std::fabs(s.base - v) > 0.01f) {
        const float a = ring_angle(std::clamp(s.base, 0.f, 1.f));
        g.line(cx + std::cos(a) * (r - width), cy + std::sin(a) * (r - width), cx + std::cos(a) * (r + width),
               cy + std::sin(a) * (r + width), T.sw2, hex(T.light, 0.45f));
    }
    // Scene marks: short ticks inside the ring in the scene colours.
    const float sv[2] = {s.scene_a, s.scene_b};
    for (int i = 0; i < 2; ++i) {
        if (sv[i] < 0) continue;
        const float a = ring_angle(std::clamp(sv[i], 0.f, 1.f));
        const float ro = r - width * .5f - 1.5f, ri = ro - 6;
        g.line(cx + std::cos(a) * ro, cy + std::sin(a) * ro, cx + std::cos(a) * ri, cy + std::sin(a) * ri, T.sw2,
               i == 0 ? hex(T.scene_a) : hex(T.scene_b));
    }
    // Knob position: a white dot with a halo in the value colour.
    const float a = ring_angle(v);
    const float dx = cx + std::cos(a) * r, dy = cy + std::sin(a) * r;
    if (!panel_look()) g.circle(dx, dy, width * .5f + 5.f, scale_alpha(s.colour, 0.22f + 0.2f * s.emphasis));
    g.circle(dx, dy, width * .5f + 1.5f, hex(T.light));
    if (s.locked) {
        // Lock: a diamond in the centre.
        const float d = r * 0.28f;
        nvgBeginPath(vg);
        nvgMoveTo(vg, cx, cy - d);
        nvgLineTo(vg, cx + d, cy);
        nvgLineTo(vg, cx, cy + d);
        nvgLineTo(vg, cx - d, cy);
        nvgClosePath(vg);
        nvgFillColor(vg, hex(T.light));
        nvgFill(vg);
        g.glow_circle(cx, cy, d, d * 2, hex(T.light, 0.25f));
    }
}

void draw_meter(Gfx& g, float x, float y, float w, float h, float level, float hold, NVGcolor c) {
    g.recess(x, y, w, h, w * .5f);
    // Display in a dB-ish scale so quiet tracks still move.
    auto map = [](float l) { return l <= 0 ? 0.f : std::clamp(1.f + std::log10(std::max(l, 1e-4f)) / 2.4f, 0.f, 1.f); };
    const float k = map(level), lh = h * k;
    if (lh > 0.5f) {
        // Hot meters give light: only sound glows.
        if (k > 0.6f) g.glow_rect(x, y + h - lh, w, lh, w * .5f, T.glow6, scale_alpha(c, 0.5f * (k - 0.6f) / 0.4f));
        NVGpaint p = panel_look() ? nvgLinearGradient(g.vg, x, y + h, x, y + h - lh, c, c)   // a flat level
                                  : nvgLinearGradient(g.vg, x, y + h, x, y + h - lh, scale_alpha(c, 0.6f), brighten(c, 0.2f));
        nvgBeginPath(g.vg);
        nvgRoundedRect(g.vg, x, y + h - lh, w, lh, w * .5f);
        nvgFillPaint(g.vg, p);
        nvgFill(g.vg);
    }
    const float hh = h * map(hold);
    if (hh > 1) g.rect(x, y + h - hh - 1, w, 2, hex(T.light, 0.8f));
}

void draw_badge(Gfx& g, float x, float y, float w, float h, const char* label, bool on, NVGcolor on_col, float k) {
    if (on) {
        g.glow_rect(x, y, w, h, T.r8, T.glow10, scale_alpha(on_col, 0.35f * k));
        g.rrect(x, y, w, h, T.r8, mix(hex(T.raised), on_col, k));
        g.sheen(x, y, w, h, T.r8, 0.25f * k);
        g.text(x + w / 2, y + h / 2 + 1, kSansBold, T.fs13, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
               mix(hex(T.text), hex(T.ink), k), label);
    } else {
        g.rrect(x, y, w, h, T.r8, hex(T.badge_off));
        g.text(x + w / 2, y + h / 2 + 1, kSansBold, T.fs13, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.badge_off_text), label);
    }
}

void draw_rec_step(Gfx& g, float x, float y, float w, float h, float r, float mark_y, float flash) {
    const NVGcolor rc = hex(T.rec);
    if (flash > T.glow_cutoff) g.hot(x, y, w, h, r, scale_alpha(rc, std::min(1.f, flash * 4.f)), flash);
    const float in = std::min(w * 0.18f, T.r4);
    g.glow_rect(x + in, mark_y, w - 2 * in, 2, T.r1_5, T.glow6, scale_alpha(rc, 0.45f + 0.5f * flash));
    g.rrect(x + in, mark_y, w - 2 * in, 2, T.r1_5, mix(rc, hex(T.light), 0.6f * flash));
}

void draw_rec_motion(Gfx& g, float x, float y, float w, float h, float r, float tag_cx, float tag_y, bool erase) {
    const NVGcolor rc = hex(T.rec);
    const char* tag = erase ? "ERASE" : "REC";
    g.glow_rect(x, y, w, h, r, T.glow12, scale_alpha(rc, erase ? 0.18f : 0.3f));
    g.rrect_stroke(x + .75f, y + .75f, w - 1.5f, h - 1.5f, r, T.sw1_5, scale_alpha(rc, erase ? 0.6f : 0.9f));
    nvgFontFaceId(g.vg, g.font[kSansBold]);
    nvgFontSize(g.vg, T.fs10);
    nvgTextLetterSpacing(g.vg, T.fs10 * T.track_label);
    const float tw = nvgTextBounds(g.vg, 0, 0, tag, nullptr, nullptr) + (erase ? 12 : 22), th = 17;
    nvgTextLetterSpacing(g.vg, 0);
    const float tx = tag_cx - tw / 2, ty = tag_y - th / 2;
    if (erase) {   // erasing takes away: an outline, no fill
        g.rrect(tx, ty, tw, th, T.r8, hex(T.rec_badge));
        g.rrect_stroke(tx + .5f, ty + .5f, tw - 1, th - 1, T.r8, T.sw1, rc);
        g.label(tx + 6, tag_y + .5f, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, brighten(rc, 0.25f), tag);
    } else {       // recording: the red tile with a white dot, like the REC key lit
        g.glow_rect(tx, ty, tw, th, T.r8, T.glow8, scale_alpha(rc, 0.5f));
        g.rrect(tx, ty, tw, th, T.r8, rc);
        g.circle(tx + 8, tag_y, 2.5f, hex(T.light));
        g.label(tx + 14, tag_y + .5f, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.light), tag);
    }
}

void draw_motion_mark(Gfx& g, float rx, float y, NVGcolor ink) {
    g.text_cap(rx, y, kSansSemi, T.fs11, NVG_ALIGN_RIGHT, ink, "MOTION");
}

bool rec_badge_text(const Model& m, RecBadgeText& o) {
    const EngineView& ev = m.ev;
    o = RecBadgeText{};
    if (!rec_live(m) && !ev.count_in_left) return false;
    o.count_in = ev.count_in_left != 0;
    o.erase = !o.count_in && ev.rec_erase_count != 0;
    if (o.erase) std::snprintf(o.what, sizeof o.what, "ERASE");
    else if (ev.count_in_left) { std::snprintf(o.what, sizeof o.what, "COUNT-IN"); std::snprintf(o.num, sizeof o.num, "%d", int(ev.count_in_left)); }
    else if (ev.rec_mode == 1 && ev.rec_replace_left) { std::snprintf(o.what, sizeof o.what, "REPLACE"); std::snprintf(o.num, sizeof o.num, "%d", int(ev.rec_replace_left)); }
    else if (ev.rec_mode == 2) std::snprintf(o.what, sizeof o.what, "OVERDUB");
    else std::snprintf(o.what, sizeof o.what, "REC");
    int target = ev.rec_track < ev.track_count ? ev.rec_track : 0;
    if (o.erase) {
        o.erased = true;
        const uint64_t tracks = ev.version >= 73 ? ev.rec_erase_tracks : 0;
        const int track_count = std::min(int(ev.track_count), kMaxTracks);
        if (tracks && (tracks & (tracks - 1))) {
            int n = std::snprintf(o.sub, sizeof o.sub, "TRACKS");
            for (int t = 0; t < track_count && n + 4 < int(sizeof o.sub); ++t) {
                if ((tracks >> t) & 1u) n += std::snprintf(o.sub + n, sizeof o.sub - std::size_t(n), " %02d", t + 1);
            }
            return true;
        }
        for (int t = 0; t < track_count; ++t) {
            if ((tracks >> t) & 1u) { target = t; break; }
        }
        int n = 0;
        for (int i = 0; i < ev.rec_erase_count && i < 8 && n < 30; ++i) {
            char nn[8];
            if (ev.rec_erase_notes[i] == 255) std::snprintf(nn, sizeof nn, "ALL");
            else note_name(nn, sizeof nn, ev.rec_erase_notes[i]);
            n += std::snprintf(o.sub + n, sizeof o.sub - std::size_t(n), "%s%s", i ? " " : "", nn);
        }
    } else {
        std::snprintf(o.sub, sizeof o.sub, "%s", rec_quantize_name(ev.rec_quantize));
        if (ev.rec_pass_notes) std::snprintf(o.notes, sizeof o.notes, "+%d", int(ev.rec_pass_notes));
    }
    if (o.erase && (ev.rec_erase_count > 8 || std::strlen(o.sub) > 12))
        std::snprintf(o.sub, sizeof o.sub, "%d NOTES", int(ev.rec_erase_count));
    // Keep the edited destination visible when the screen shows another track.
    char detail[sizeof o.sub];
    std::memcpy(detail, o.sub, sizeof detail);
    std::snprintf(o.sub, sizeof o.sub, "%.12s > %02d %.12s", detail, target + 1, ev.tracks[target].name);
    return true;
}

bool draw_rec_badge(Gfx& g, const Model& m, float x, float cy) {
    const EngineView& ev = m.ev;
    RecBadgeText rt;
    if (!rec_badge_text(m, rt)) return false;
    const NVGcolor rc = hex(T.rec);
    const float beat_s = 60.f / std::max(20.f, ev.bpm);
    const float pulse = ev.playing ? decay(m.beat_phase() * beat_s, T.pulse_header) : 0.5f;
    const char* what = rt.what;
    const char* num = rt.num;
    const char* sub = rt.sub;
    const char* notes = rt.notes;
    const float lw = g.measure(kSansBold, T.fs12, what) + T.fs12 * T.track_label * float(std::strlen(what));
    const float nw = num[0] ? g.measure(kMonoBold, T.fs13, num) + 6 : 0;
    const float w = std::max(104.f, 22 + lw + nw + 10), h = 40, y = cy - h / 2;
    g.glow_rect(x, y, w, h, T.r12, T.glow12, scale_alpha(rc, 0.2f + 0.25f * pulse));
    NVGpaint p = nvgLinearGradient(g.vg, 0, y, 0, y + h, brighten(hex(T.rec_badge), 0.12f), hex(T.rec_badge));
    nvgBeginPath(g.vg);
    nvgRoundedRect(g.vg, x, y, w, h, T.r12);
    nvgFillPaint(g.vg, p);
    nvgFill(g.vg);
    g.sheen(x, y, w, h, T.r12, T.sheen_float);
    g.rrect_stroke(x + .5f, y + .5f, w - 1, h - 1, T.r12, T.sw1, scale_alpha(rc, 0.45f + 0.45f * pulse));
    // The record dot, pulsing on the beat; then what REC does, big, and the countdown.
    const float l1 = cy - 7, l2 = cy + 9;
    g.glow_circle(x + 12, l1, 4, T.glow8, scale_alpha(rc, 0.5f + 0.5f * pulse));
    g.circle(x + 12, l1, 4, mix(rc, hex(T.light), 0.25f * pulse));
    g.label(x + 22, l1 + .5f, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), what);
    if (num[0]) g.text(x + 22 + lw + 6, l1 + 1, kMonoBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.light), num);
    if (rt.erased) {
        g.text(x + 22, l2, kMonoBold, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, brighten(rc, 0.3f), sub);
    } else {
        const float qx = x + 22 + g.label(x + 22, l2, T.fs9, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "Q") + 4;
        g.text(qx, l2 + .5f, kMonoBold, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), sub);
        if (notes[0])
            g.text(x + w - 10, l2 + .5f, kMonoBold, T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, brighten(rc, 0.3f), notes);
    }
    return true;
}

void draw_arp_keys(Gfx& g, float x, float y, float w, float h, const Model& m, NVGcolor tc, float flash) {
    const EngineView& ev = m.ev;
    NVGcontext* vg = g.vg;
    int lo = 127;
    for (int i = 0; i < ev.arp_held_count && i < 16; ++i) lo = std::min(lo, int(ev.arp_notes[i]));
    if (lo == 127) lo = 60;
    const int base = (lo / 12) * 12;
    auto held = [&](int n) {
        for (int i = 0; i < ev.arp_held_count && i < 16; ++i) if (ev.arp_notes[i] == n) return true;
        return false;
    };
    static constexpr int kWhite[7] = {0, 2, 4, 5, 7, 9, 11};
    static constexpr int kBlackAfter[5] = {0, 1, 3, 4, 5};   // white index a black key follows
    static constexpr int kBlack[5] = {1, 3, 6, 8, 10};
    const float ww = w / 14.f;
    const int last = flash > 0.01f ? int(ev.arp_last_note) : -1;
    g.rrect(x - 2, y - 2, w + 4, h + 4, T.r4, hex(T.ink));
    // Keys batched into one path per state (white / held / black / held black): 28 keys, 4 draws.
    float lx = -1, ly = 0, lw = 0, lh = 0;
    for (int pass = 0; pass < 4; ++pass) {
        const bool black = pass >= 2, want_held = pass & 1;
        nvgBeginPath(vg);
        for (int o = 0; o < 2; ++o)
            for (int i = 0; i < (black ? 5 : 7); ++i) {
                const int n = base + o * 12 + (black ? kBlack[i] : kWhite[i]);
                if (held(n) != want_held) continue;
                const float kx = black ? x + float(o * 7 + kBlackAfter[i] + 1) * ww - ww * 0.32f : x + float(o * 7 + i) * ww;
                const float kw = black ? ww * 0.62f : ww - 1, kh = black ? h * 0.6f : h;
                if (n == last) { lx = kx; ly = y; lw = kw; lh = kh; }
                nvgRoundedRect(vg, kx, y, kw, kh, black ? 1.5f : 2.f);
            }
        nvgFillColor(vg, black ? (want_held ? brighten(tc, -0.2f) : hex(T.key_black)) : (want_held ? tc : hex(T.key_white)));
        nvgFill(vg);
    }
    if (lx >= 0) {   // the note the arp just played
        g.glow_rect(lx, ly, lw, lh, T.r2, T.glow8, scale_alpha(tc, 0.8f * flash));
        g.rrect(lx, ly, lw, lh, T.r2, mix(tc, hex(T.light), flash));
    }
}

float draw_arp_row(Gfx& g, float x, float y, float h, const Model& m, NVGcolor tc, float flash, float sc) {
    const EngineView& ev = m.ev;
    const float cy = y + h / 2;
    float cx = x;
    const float cw = g.measure(kSansBold, 13 * sc, "ARP") + 18 * sc;
    g.glow_rect(cx, cy - 11 * sc, cw, 22 * sc, 11 * sc, T.glow8, scale_alpha(tc, 0.3f + 0.4f * flash));
    g.rrect(cx, cy - 11 * sc, cw, 22 * sc, 11 * sc, tc);
    g.text(cx + cw / 2, cy + 0.5f, kSansBold, 13 * sc, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.ink), "ARP");
    cx += cw + 10 * sc;
    char t[48];
    std::snprintf(t, sizeof t, "%s \xC2\xB7 %s \xC2\xB7 %d OCT", arp_mode_name(ev.arp_mode), arp_rate_name(ev.arp_rate),
                  std::max(1, int(ev.arp_octaves)));
    cx += g.text(cx, cy + 1, kMonoBold, 15 * sc, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), t) + 6 * sc;
    if (ev.arp_latch) {
        g.text(cx, cy + 1, kSansBold, 11 * sc, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.warn), "LATCH");
        cx += g.measure(kSansBold, 11 * sc, "LATCH") + 6 * sc;
    }
    cx += 6 * sc;
    const float kw = 140 * sc, kh = std::min(h - 4, 30 * sc);
    draw_arp_keys(g, cx, cy - kh / 2, kw, kh, m, tc, flash);
    return cx + kw - x;
}

}  // namespace kern::ui
