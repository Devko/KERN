#include "ui/kit/gfx.hpp"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace kern::ui {

NVGcolor mix(NVGcolor a, NVGcolor b, float t) {
    return nvgRGBAf(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t,
                    a.a + (b.a - a.a) * t);
}

NVGcolor brighten(NVGcolor c, float k) {
    const NVGcolor target = k >= 0 ? nvgRGBAf(1, 1, 1, c.a) : nvgRGBAf(0, 0, 0, c.a);
    return mix(c, target, k >= 0 ? k : -k);
}

const char* font_file(const Theme& t, Font f) {
    const char* files[kFontCount] = {t.font_sans, t.font_sans_semi, t.font_sans_bold, t.font_mono,
                                     t.font_mono_bold, t.font_fine_bold, t.font_legend};
    return files[f];
}

bool Gfx::load_fonts(const char* dir) {
    bool ok = true;
    for (int i = 0; i < kFontCount; ++i) {
        const char* file = font_file(T, Font(i));
        font[i] = nvgFindFont(vg, file);   // fonts are named after their file
        if (font[i] >= 0) continue;
        char path[512];
        std::snprintf(path, sizeof path, "%s/%s", dir, file);
        font[i] = nvgCreateFont(vg, file, path);
        if (font[i] < 0) ok = false;
    }
    // Glyphs a word face lacks (arrows in Barlow) come from the fine-print face.
    for (int i = 0; i < kFontCount; ++i)
        if (font[i] >= 0 && font[kMono] >= 0 && font[i] != font[kMono]) nvgAddFallbackFontId(vg, font[i], font[kMono]);
    // Missing weights fall back to whatever loaded, so a partial install still draws text.
    for (int i = 0; i < kFontCount; ++i)
        if (font[i] < 0) for (int j = 0; j < kFontCount; ++j) if (font[j] >= 0) { font[i] = font[j]; break; }
    return ok;
}

float Gfx::tracking(Font f) {
    const float t[kFontCount] = {T.track_sans, T.track_sans_semi, T.track_sans_bold, T.track_mono,
                                 T.track_mono_bold, T.track_fine_bold, T.track_legend};
    return t[f];
}

float Gfx::text(float x, float y, Font f, float size, int align, NVGcolor c, const char* s,
                const char* end) {
    nvgFontFaceId(vg, font[f]);
    nvgFontSize(vg, size);
    nvgTextLetterSpacing(vg, tracking(f));
    nvgTextAlign(vg, align);
    nvgFillColor(vg, c);
    return nvgText(vg, x, y, s, end) - x;
}

float Gfx::textf(float x, float y, Font f, float size, int align, NVGcolor c, const char* fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return text(x, y, f, size, align, c, buf);
}

float Gfx::measure(Font f, float size, const char* s, const char* end) {
    nvgFontFaceId(vg, font[f]);
    nvgFontSize(vg, size);
    nvgTextLetterSpacing(vg, tracking(f));
    return nvgTextBounds(vg, 0, 0, s, end, nullptr);
}

void Gfx::text_fit(float x, float y, float max_w, Font f, float size, int align, NVGcolor c,
                   const char* s) {
    float w = measure(f, size, s);
    if (w > max_w && w > 0) size = std::max(size * max_w / w, size * T.fit_squeeze);
    text(x, y, f, size, align, c, s);
}

void Gfx::rrect(float x, float y, float w, float h, float r, NVGcolor fill) {
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, r);
    nvgFillColor(vg, fill);
    nvgFill(vg);
}

void Gfx::rrect_stroke(float x, float y, float w, float h, float r, float width, NVGcolor c) {
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x + width * .5f, y + width * .5f, w - width, h - width, r);
    nvgStrokeWidth(vg, width);
    nvgStrokeColor(vg, c);
    nvgStroke(vg);
}

void Gfx::rect(float x, float y, float w, float h, NVGcolor fill) {
    nvgBeginPath(vg);
    nvgRect(vg, x, y, w, h);
    nvgFillColor(vg, fill);
    nvgFill(vg);
}

void Gfx::circle(float cx, float cy, float r, NVGcolor fill) {
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy, r);
    nvgFillColor(vg, fill);
    nvgFill(vg);
}

void Gfx::line(float x0, float y0, float x1, float y1, float w, NVGcolor c) {
    nvgBeginPath(vg);
    nvgMoveTo(vg, x0, y0);
    nvgLineTo(vg, x1, y1);
    nvgStrokeWidth(vg, w);
    nvgStrokeColor(vg, c);
    nvgStroke(vg);
}

void Gfx::glow_rect(float x, float y, float w, float h, float r, float spread, NVGcolor c) {
    c.a *= T.glow_k;
    if (c.a <= T.glow_cutoff) return;
    nvgSave(vg);
    nvgGlobalCompositeOperation(vg, NVG_LIGHTER);
    const NVGpaint p = nvgBoxGradient(vg, x, y, w, h, r + spread * T.glow_inner, spread * T.glow_feather, c, with_alpha(c, 0));
    nvgBeginPath(vg);
    nvgRect(vg, x - spread * T.glow_extent, y - spread * T.glow_extent, w + spread * 2.f * T.glow_extent,
            h + spread * 2.f * T.glow_extent);
    nvgFillPaint(vg, p);
    nvgFill(vg);
    nvgRestore(vg);
}

void Gfx::glow_circle(float cx, float cy, float r, float spread, NVGcolor c) {
    c.a *= T.glow_k;
    if (c.a <= T.glow_cutoff) return;
    nvgSave(vg);
    nvgGlobalCompositeOperation(vg, NVG_LIGHTER);
    const NVGpaint p = nvgRadialGradient(vg, cx, cy, r * T.glow_core, r + spread, c, with_alpha(c, 0));
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy, r + spread);
    nvgFillPaint(vg, p);
    nvgFill(vg);
    nvgRestore(vg);
}

void Gfx::light_column(float x, float y, float w, float h, NVGcolor c) {
    c.a *= T.glow_k;
    if (c.a <= T.glow_cutoff) return;
    nvgSave(vg);
    nvgGlobalCompositeOperation(vg, NVG_LIGHTER);
    const float cx = x + w * .5f;
    NVGpaint p = nvgLinearGradient(vg, x, y, cx, y, with_alpha(c, 0), c);
    nvgBeginPath(vg);
    nvgRect(vg, x, y, w * .5f, h);
    nvgFillPaint(vg, p);
    nvgFill(vg);
    p = nvgLinearGradient(vg, cx, y, x + w, y, c, with_alpha(c, 0));
    nvgBeginPath(vg);
    nvgRect(vg, cx, y, w * .5f, h);
    nvgFillPaint(vg, p);
    nvgFill(vg);
    nvgRestore(vg);
}

void Gfx::ring(float cx, float cy, float r, float width, float from01, float to01, NVGcolor c) {
    if (to01 < from01) std::swap(from01, to01);
    if (to01 - from01 < 1e-4f) return;
    nvgBeginPath(vg);
    nvgArc(vg, cx, cy, r, ring_angle(from01), ring_angle(to01), NVG_CW);
    nvgStrokeWidth(vg, width);
    nvgStrokeColor(vg, c);
    nvgLineCap(vg, NVG_ROUND);
    nvgStroke(vg);
    nvgLineCap(vg, NVG_BUTT);
}

float Gfx::label(float x, float y, float size, int align, NVGcolor c, const char* s) {
    nvgFontFaceId(vg, font[kLegend]);
    nvgFontSize(vg, size);
    nvgTextLetterSpacing(vg, size * T.track_label);
    nvgTextAlign(vg, align);
    nvgFillColor(vg, c);
    const float adv = nvgText(vg, x, y, s, nullptr) - x;
    nvgTextLetterSpacing(vg, 0);
    return adv;
}

void Gfx::ground(float w, float h) {
    rect(0, 0, w, h, hex(T.bg));
    if (T.ground_glow <= 0) return;
    const NVGpaint p = nvgRadialGradient(vg, w * .5f, -h * .1f, 0, w * .55f, hex(T.ground_hi, T.ground_glow),
                                         hex(T.ground_hi, 0));
    nvgBeginPath(vg);
    nvgRect(vg, 0, 0, w, h * .8f);
    nvgFillPaint(vg, p);
    nvgFill(vg);
}

void Gfx::shadow(float x, float y, float w, float h, float r, float blur, float dy, float a) {
    if (a <= T.glow_cutoff) return;
    const NVGpaint p = nvgBoxGradient(vg, x, y + dy, w, h, r + blur * .25f, blur, hex(T.shadow, a), hex(T.shadow, 0));
    nvgBeginPath(vg);
    nvgRect(vg, x - blur, y + dy - blur, w + blur * 2, h + blur * 2);
    nvgFillPaint(vg, p);
    nvgFill(vg);
}

void Gfx::sheen(float x, float y, float w, float h, float r, float a) {
    if (a <= T.glow_cutoff || panel_look()) return;
    const NVGpaint p = nvgLinearGradient(vg, x, y, x, y + std::min(h, r + 4.f), hex(T.light, a), hex(T.light, 0));
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x + .5f, y + .5f, w - 1, h - 1, r);
    nvgStrokeWidth(vg, 1);
    nvgStrokePaint(vg, p);
    nvgStroke(vg);
}

void Gfx::slab(float x, float y, float w, float h, float r, float lift) {
    if (panel_look()) {   // a flat field in a ruled frame; lift brings it towards the ink
        rrect(x, y, w, h, r, hex(T.slab_hi));
        if (lift > 0.f) rrect(x, y, w, h, r, hex(T.light, 0.06f * lift));
        if (T.slab_rule > 0.f) frame(x, y, w, h, T.rule_w, hex(T.rule, T.slab_rule));
        return;
    }
    shadow(x, y, w, h, r, T.shadow_blur, T.shadow_dy, T.shadow_a);
    shadow(x, y, w, h, r, 3, 1, T.shadow_a);
    const NVGpaint p = nvgLinearGradient(vg, x, y, x, y + h, brighten(hex(T.slab_hi), 0.06f * lift),
                                         brighten(hex(T.slab_lo), 0.04f * lift));
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, r);
    nvgFillPaint(vg, p);
    nvgFill(vg);
    sheen(x, y, w, h, r, T.sheen * (1.f + lift));
}

void Gfx::float_panel(float x, float y, float w, float h, float r) {
    if (panel_look()) {
        rrect(x, y, w, h, r, hex(T.float_hi));
        if (T.slab_rule > 0.f) frame(x, y, w, h, T.rule_w, hex(T.rule, T.slab_rule));
        return;
    }
    shadow(x, y, w, h, r, T.float_blur, T.float_dy, T.float_a);
    shadow(x, y, w, h, r, 5, 2, T.shadow_a);
    const NVGpaint p = nvgLinearGradient(vg, x, y, x, y + h, hex(T.float_hi), hex(T.float_lo));
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, r);
    nvgFillPaint(vg, p);
    nvgFill(vg);
    sheen(x, y, w, h, r, T.sheen_float);
}

void Gfx::recess(float x, float y, float w, float h, float r) {
    rrect(x, y, w, h, r, hex(T.recess));
    if (panel_look()) return;   // a printed field
    const NVGpaint p = nvgBoxGradient(vg, x, y + 2, w, h - 1, r, 4, hex(T.shadow, 0), hex(T.shadow, T.recess_shade));
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, r);
    nvgFillPaint(vg, p);
    nvgFill(vg);
    if (w > 2 * r + 2) rect(x + r, y + h - 1, w - 2 * r, 1, hex(T.light, 0.04f));
}

void Gfx::lit(float x, float y, float w, float h, float r, NVGcolor c, float k) {
    if (k <= T.glow_cutoff) return;
    if (panel_look()) { rrect(x, y, w, h, r, scale_alpha(c, k)); return; }   // a flat block
    glow_rect(x, y, w, h, r, 8, scale_alpha(c, T.lit_glow * k));
    const NVGpaint p = nvgLinearGradient(vg, x, y, x, y + h, scale_alpha(c, 0.95f * k), scale_alpha(c, 0.72f * k));
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, r);
    nvgFillPaint(vg, p);
    nvgFill(vg);
    if (w > 2 * r) rect(x + r * .6f, y + 1, w - r * 1.2f, 1, hex(T.light, T.lit_sheen * k));
}

void Gfx::hot(float x, float y, float w, float h, float r, NVGcolor c, float k) {
    if (k <= T.glow_cutoff) return;
    if (panel_look()) { rrect(x, y, w, h, r, mix(c, hex(T.light, c.a), k)); return; }   // to an ink block
    glow_rect(x, y, w, h, r, 10, scale_alpha(c, T.hot_glow * k));
    glow_rect(x, y, w, h, r, 26, scale_alpha(c, 0.47f * T.hot_glow * k));
    const NVGpaint p = nvgLinearGradient(vg, x, y, x, y + h * .75f, mix(c, hex(T.light), 0.95f * k), c);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, r);
    nvgFillPaint(vg, p);
    nvgFill(vg);
}

void Gfx::beam(float cx, float y, float h, float k) {
    if (k <= T.glow_cutoff) return;
    if (panel_look()) { rect(snap(cx - T.beam_core * .5f), y, T.beam_core, h, hex(T.light, k)); return; }   // an ink line
    light_column(cx - T.beam_w * .5f, y, T.beam_w, h, hex(T.light, T.beam_halo * k));
    const float m = h * .3f;
    NVGpaint p = nvgLinearGradient(vg, cx, y, cx, y + m, hex(T.light, 0), hex(T.light, 0.9f * k));
    nvgBeginPath(vg);
    nvgRect(vg, cx - 1, y, 2, m);
    nvgFillPaint(vg, p);
    nvgFill(vg);
    rect(cx - 1, y + m, 2, h - 2 * m, hex(T.light, 0.9f * k));
    p = nvgLinearGradient(vg, cx, y + h - m, cx, y + h, hex(T.light, 0.9f * k), hex(T.light, 0));
    nvgBeginPath(vg);
    nvgRect(vg, cx - 1, y + h - m, 2, m);
    nvgFillPaint(vg, p);
    nvgFill(vg);
}

// ---------------------------------------------------------------- the instrument panel

float Gfx::snap(float v) { return std::floor(v + .5f); }

void Gfx::hrule(float x, float y, float w) { hrule(x, y, w, hex(T.rule)); }
void Gfx::hrule(float x, float y, float w, NVGcolor c, float width) {
    const float t = width > 0 ? width : T.rule_w;
    rect(snap(x), snap(y), snap(x + w) - snap(x), t, c);
}
void Gfx::vrule(float x, float y, float h) { vrule(x, y, h, hex(T.rule)); }
void Gfx::vrule(float x, float y, float h, NVGcolor c, float width) {
    const float t = width > 0 ? width : T.rule_w;
    rect(snap(x), snap(y), t, snap(y + h) - snap(y), c);
}

void Gfx::frame(float x, float y, float w, float h, float width, NVGcolor c) {
    const float x0 = snap(x), y0 = snap(y), x1 = snap(x + w), y1 = snap(y + h);
    if (x1 - x0 <= 2 * width || y1 - y0 <= 2 * width) { rect(x0, y0, x1 - x0, y1 - y0, c); return; }
    nvgBeginPath(vg);
    nvgRect(vg, x0, y0, x1 - x0, width);
    nvgRect(vg, x0, y1 - width, x1 - x0, width);
    nvgRect(vg, x0, y0 + width, width, y1 - y0 - 2 * width);
    nvgRect(vg, x1 - width, y0 + width, width, y1 - y0 - 2 * width);
    nvgFillColor(vg, c);
    nvgFill(vg);
}

void Gfx::ruled_cell(float x, float y, float w, float h, uint8_t edges) {
    ruled_cell(x, y, w, h, edges, hex(T.rule), hex(T.bg, 0));
}
void Gfx::ruled_cell(float x, float y, float w, float h, uint8_t edges, NVGcolor rule, NVGcolor fill) {
    if (fill.a > 0) rect(snap(x), snap(y), snap(x + w) - snap(x), snap(y + h) - snap(y), fill);
    const float t = T.rule_w;
    nvgBeginPath(vg);
    const float x0 = snap(x), y0 = snap(y), x1 = snap(x + w), y1 = snap(y + h);
    if (edges & kEdgeT) nvgRect(vg, x0, y0, x1 - x0, t);
    if (edges & kEdgeB) nvgRect(vg, x0, y1 - t, x1 - x0, t);
    if (edges & kEdgeL) nvgRect(vg, x0, y0, t, y1 - y0);
    if (edges & kEdgeR) nvgRect(vg, x1 - t, y0, t, y1 - y0);
    nvgFillColor(vg, rule);
    nvgFill(vg);
}

void Gfx::reversed(float x, float y, float w, float h, float k) {
    if (k <= T.glow_cutoff) return;
    rect(snap(x), snap(y), snap(x + w) - snap(x), snap(y + h) - snap(y), hex(T.invert, k));
}

void Gfx::hand(float x, float y, float w, float h, float k) { hand(x, y, w, h, k, T.hand_off, T.hand_arm, hex(T.light)); }
void Gfx::hand(float x, float y, float w, float h, float k, float o, float a, NVGcolor c) {
    if (k <= T.glow_cutoff) return;
    const float t = T.rule_heavy;
    const float x0 = snap(x - o), y0 = snap(y - o), x1 = snap(x + w + o), y1 = snap(y + h + o);
    nvgBeginPath(vg);
    nvgRect(vg, x0, y0, a, t);          nvgRect(vg, x0, y0, t, a);            // top left
    nvgRect(vg, x1 - a, y0, a, t);      nvgRect(vg, x1 - t, y0, t, a);        // top right
    nvgRect(vg, x0, y1 - t, a, t);      nvgRect(vg, x0, y1 - a, t, a);        // bottom left
    nvgRect(vg, x1 - a, y1 - t, a, t);  nvgRect(vg, x1 - t, y1 - a, t, a);    // bottom right
    nvgFillColor(vg, scale_alpha(c, k));
    nvgFill(vg);
}

void Gfx::pending(float x, float y, float w, float h, float k) {
    if (k <= T.glow_cutoff) return;
    const float i = T.pend_inset;
    frame(x + i, y + i, w - 2 * i, h - 2 * i, T.rule_heavy, hex(T.queue, k));
}

void Gfx::rec_lamp(float cx, float cy, bool recording, float k) {
    if (k <= T.glow_cutoff) return;
    const float r = T.lamp_r;
    if (recording) { circle(cx, cy, r, hex(T.rec, k)); return; }
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy, r - T.rule_heavy * .5f);
    nvgStrokeWidth(vg, T.rule_heavy);
    nvgStrokeColor(vg, hex(T.rec, k));
    nvgStroke(vg);
}

void Gfx::reg_cross(float x, float y) { reg_cross(x, y, T.reg_arm, hex(T.text3)); }
void Gfx::reg_cross(float x, float y, float a, NVGcolor c) {
    const float t = T.rule_w, x0 = snap(x), y0 = snap(y);
    nvgBeginPath(vg);
    nvgRect(vg, x0 - a, y0, 2 * a + t, t);
    nvgRect(vg, x0, y0 - a, t, a);
    nvgRect(vg, x0, y0 + t, t, a);
    nvgFillColor(vg, c);
    nvgFill(vg);
}

void Gfx::hatch(float x, float y, float w, float h, NVGcolor c) {
    // GLES2 repeats only power-of-two textures (a 5 x 5 tile draws a flat tint on the Force), so the
    // tile is 8 x 8 and the period the divisor of 8 nearest layout.hatch.gap (5 -> 4).
    constexpr int kTile = 8;
    const float gap = T.hatch_gap;
    const int n = gap < 3.f ? 2 : gap < 6.f ? 4 : 8;
    if (hatch_img < 0 || hatch_made != float(n)) {
        // "/" lines: full ink where x + y = n - 1 (mod n), a quarter on either side.
        unsigned char px[kTile * kTile * 4];
        for (int yy = 0; yy < kTile; ++yy)
            for (int xx = 0; xx < kTile; ++xx) {
                const int d = (xx + yy + 1) % n;
                const unsigned char a = d == 0 ? 255 : (d == 1 || d == n - 1) ? 64 : 0;
                unsigned char* p = &px[(yy * kTile + xx) * 4];
                p[0] = p[1] = p[2] = 255;
                p[3] = a;
            }
        if (hatch_img >= 0) nvgDeleteImage(vg, hatch_img);
        hatch_img = nvgCreateImageRGBA(vg, kTile, kTile, NVG_IMAGE_REPEATX | NVG_IMAGE_REPEATY | NVG_IMAGE_NEAREST, px);
        hatch_made = float(n);
        if (hatch_img < 0) return;
    }
    NVGpaint p = nvgImagePattern(vg, 0, 0, float(kTile), float(kTile), 0, hatch_img, 1.f);
    p.innerColor = c;   // the GL backend tints image paints by innerColor
    nvgBeginPath(vg);
    nvgRect(vg, x, y, w, h);
    nvgFillPaint(vg, p);
    nvgFill(vg);
}

void Gfx::scale(float x, float y, float w, const Scale& s) {
    const NVGcolor ink = s.ink.a > 0 ? s.ink : hex(T.text), dim = s.dim.a > 0 ? s.dim : hex(T.text3);
    const float x0 = snap(x), y0 = snap(y), t = T.rule_w;
    const int divs = std::max(1, s.divs), maj = std::max(1, s.major);
    // Baseline and ticks: one path.
    nvgBeginPath(vg);
    nvgRect(vg, x0, y0, snap(x + w) - x0 + t, t);
    for (int i = 0; i <= divs; ++i) {
        const float tx = snap(x + w * float(i) / float(divs));
        const float th = i % maj == 0 ? T.scale_major : T.scale_minor;
        nvgRect(vg, tx, y0 - th, t, th);
    }
    nvgFillColor(vg, dim);
    nvgFill(vg);
    // Scene marks under the baseline, with their letter.
    const float sv[2] = {s.scene_a, s.scene_b};
    for (int i = 0; i < 2; ++i) {
        if (sv[i] < 0) continue;
        const float sx = snap(x + w * std::clamp(sv[i], 0.f, 1.f));
        rect(sx, y0 + t, t, T.scale_major, dim);
        text(sx + 3, y0 + t + 1, kMono, T.fs9, NVG_ALIGN_LEFT | NVG_ALIGN_TOP, dim, i == 0 ? "A" : "B");
    }
    // The base value: a hollow mark hanging under the baseline.
    if (s.base >= 0) {
        const float bx = x + w * std::clamp(s.base, 0.f, 1.f), b = T.scale_base, top = y0 + t + 2;
        nvgBeginPath(vg);
        nvgMoveTo(vg, bx, top);
        nvgLineTo(vg, bx + b, top + b * 1.5f);
        nvgLineTo(vg, bx - b, top + b * 1.5f);
        nvgClosePath(vg);
        nvgStrokeWidth(vg, t);
        nvgStrokeColor(vg, ink);
        nvgStroke(vg);
    }
    // Run from the origin to the value, then the needle.
    const float v = std::clamp(s.value, 0.f, 1.f), org = s.bipolar ? .5f : 0.f;
    const float ra = snap(x + w * std::min(org, v)), rb = snap(x + w * std::max(org, v));
    const float run = T.scale_run, nw = T.scale_needle_w, nh = s.needle >= 0 ? s.needle : T.scale_needle;
    const float nx = snap(x + w * v - nw * .5f + .01f);
    nvgBeginPath(vg);
    nvgRect(vg, ra, y0 - std::floor((run - t) * .5f), std::max(t * 2, rb - ra), run);
    nvgRect(vg, nx, y0 - nh, nw, nh + std::ceil(run * .5f) + t);
    nvgFillColor(vg, ink);
    nvgFill(vg);
}

float Gfx::text_cap(float x, float y, Font f, float size, int halign, NVGcolor c, const char* s) {
    return text(x, y + size * T.cap_h, f, size, halign | NVG_ALIGN_BASELINE, c, s);
}

float Gfx::legend(float x, float y, const char* s) { return legend(x, y, s, hex(T.text3)); }
float Gfx::legend(float x, float y, const char* s, NVGcolor c, int halign) {
    return label(x, y + T.fs_legend * T.cap_h, T.fs_legend, halign | NVG_ALIGN_BASELINE, c, s);
}

}  // namespace kern::ui
