// KERN UI kit: drawing helpers on NanoVG. Colours, the track palette, fonts, text, and glow:
// active things get light under the shape (additive), not borders (DESIGN.md).
#pragma once
#include <cstdint>
#include "nanovg.h"
#include "ui/theme/theme.hpp"

namespace kern::ui {

// Colour as 0xRRGGBB plus alpha 0..1.
inline NVGcolor hex(uint32_t rgb, float a = 1.f) {
    return nvgRGBAf(float((rgb >> 16) & 255) / 255.f, float((rgb >> 8) & 255) / 255.f,
                    float(rgb & 255) / 255.f, a);
}
// A theme colour; `a` multiplies the token's own alpha.
inline NVGcolor hex(const Col& c, float a = 1.f) { return hex(c.rgb, c.a * a); }
inline NVGcolor with_alpha(NVGcolor c, float a) { c.a = a; return c; }
inline NVGcolor scale_alpha(NVGcolor c, float k) { c.a *= k; return c; }
NVGcolor mix(NVGcolor a, NVGcolor b, float t);
NVGcolor brighten(NVGcolor c, float k);   // k > 0 towards white, k < 0 towards black

// Sixteen track colours; palette index = TrackView::colour, the same hue as on the pads (theme
// tokens colour.track.N, defaulting to ipc/palette.hpp). No pure red (reserved for record and
// delete). The screen prints them as ID colours: chroma and lightness capped by colour.id.*
// (Graphite & Light: no cap). pad_col() is the full colour, for drawings of the pads themselves.
inline const Col& track_tok(int index) { return T.id[unsigned(index) % 16u]; }
inline uint32_t track_rgb(int index) { return track_tok(index).rgb; }
inline NVGcolor track_col(int index, float a = 1.f) { return hex(track_tok(index), a); }
inline NVGcolor pad_col(int index, float a = 1.f) { return hex(T.track[unsigned(index) % 16u], a); }

// The faces a theme picks (font.* tokens). Words: kSans / kSansSemi / kSansBold. Numerals that
// change (values, tempo, bar): kMonoBold. Fine-print digit columns (step numbers, Q1..Q8, scale
// numerals): kMono, kFineBold. Caps legends: kLegend (Gfx::label). Graphite & Light: Inter and
// JetBrains Mono; the instrument panel: Barlow Condensed TF (words, numerals) and B612 Mono (fine print).
enum Font { kSans = 0, kSansSemi, kSansBold, kMono, kMonoBold, kFineBold, kLegend, kFontCount };

// The file a theme gives face `f` (font.* tokens).
const char* font_file(const Theme& t, Font f);

struct Gfx {
    NVGcontext* vg = nullptr;
    int font[kFontCount] = {-1, -1, -1, -1, -1, -1, -1};

    // Looks for the theme's faces in `dir` (kern/ui/assets/fonts); a file used by several faces
    // (or loaded before) is loaded once. False if any is missing.
    bool load_fonts(const char* dir);

    // Text; returns the advance. align: NVG_ALIGN_* flags.
    float text(float x, float y, Font f, float size, int align, NVGcolor c, const char* s,
               const char* end = nullptr);
    float textf(float x, float y, Font f, float size, int align, NVGcolor c, const char* fmt, ...)
        __attribute__((format(printf, 8, 9)));
    float tracking(Font f);   // letter spacing of a face (type.tracking.*)
    float measure(Font f, float size, const char* s, const char* end = nullptr);
    // Text squeezed (letter spacing reduced, then size) to fit `max_w`.
    void text_fit(float x, float y, float max_w, Font f, float size, int align, NVGcolor c,
                  const char* s);

    void rrect(float x, float y, float w, float h, float r, NVGcolor fill);
    void rrect_stroke(float x, float y, float w, float h, float r, float width, NVGcolor c);
    void rect(float x, float y, float w, float h, NVGcolor fill);
    void circle(float cx, float cy, float r, NVGcolor fill);
    void line(float x0, float y0, float x1, float y1, float w, NVGcolor c);

    // Additive light around a rounded rectangle: `spread` px of falloff, `c` premultiplied by
    // intensity in its alpha. Cheap: one quad with a box gradient.
    void glow_rect(float x, float y, float w, float h, float r, float spread, NVGcolor c);
    void glow_circle(float cx, float cy, float r, float spread, NVGcolor c);
    // A soft vertical light column (the playhead).
    void light_column(float x, float y, float w, float h, NVGcolor c);

    // Ring gauge: an arc of `sweep` radians starting at 225 degrees (7:30 o'clock), clockwise.
    void ring(float cx, float cy, float r, float width, float from01, float to01, NVGcolor c);

    // Graphite & Light (spikes/ui-look): surfaces separate by elevation, light only where sound is.
    // Every parameter comes from the theme (tokens.def "elevation and light").
    // Caps label: SemiBold, tracked by type.tracking.label of its size.
    float label(float x, float y, float size, int align, NVGcolor c, const char* s);
    // The screen background: colour.bg with a soft light from the top centre.
    void ground(float w, float h);
    // Soft dark shadow under a rounded rect: `blur` px falloff, offset `dy`, darkness `a`.
    void shadow(float x, float y, float w, float h, float r, float blur, float dy, float a);
    // A raised panel: shadow, slab gradient, top sheen. lift 0..1 brightens it (selected, touched).
    void slab(float x, float y, float w, float h, float r, float lift = 0.f);
    // A floating card (menus, knob card, held-step card): deeper shadow, lighter face.
    void float_panel(float x, float y, float w, float h, float r);
    // A recessed slot: colour.recess, inner shadow at the top, faint light on the lower edge.
    void recess(float x, float y, float w, float h, float r);
    // A thin light along the top inner edge of a rounded rect.
    void sheen(float x, float y, float w, float h, float r, float a);
    // A lit cell in c at strength k: gradient body, top highlight, a little light under it.
    void lit(float x, float y, float w, float h, float r, NVGcolor c, float k = 1.f);
    // A trig: white-hot core fading into c, strong light around; k = flash 0..1.
    void hot(float x, float y, float w, float h, float r, NVGcolor c, float k);
    // The playhead: a 2 px core with a soft halo centred on cx, fading at both ends.
    void beam(float cx, float y, float h, float k = 1.f);
    // With look.panel the helpers above draw flat (spikes/ui-look-2/panel): ground and recess are
    // flat colours, slab a flat colour.slab_hi field in a colour.rule frame, float_panel the same on
    // colour.float_hi, lit a flat block of c at alpha k, hot a flat block mixing c to colour.light
    // (the ink) by k, beam a light.beam_core wide ink line; shadow, sheen and every glow draw
    // nothing (their strengths are 0 there and light.glow scales all glows).

    // ---- The instrument panel (look.panel; spikes/ui-look-2/panel/README.md). Every mark is a
    // pixel-snapped rect: 1 px rules stay crisp. Colours default to the theme's tiers.
    // Horizontal / vertical hairline (stroke.rule), colour.rule unless c is given.
    void hrule(float x, float y, float w);
    void hrule(float x, float y, float w, NVGcolor c, float width = -1.f);
    void vrule(float x, float y, float h);
    void vrule(float x, float y, float h, NVGcolor c, float width = -1.f);
    // A rect outline of `width` px drawn inside x, y, w, h (four rects, no anti-aliased stroke).
    void frame(float x, float y, float w, float h, float width, NVGcolor c);
    // A ruled cell: 1 px rules on the edges named (kEdge*), optional flat fill (fill.a == 0: none).
    enum Edge : uint8_t { kEdgeL = 1, kEdgeT = 2, kEdgeR = 4, kEdgeB = 8, kEdgeAll = 15 };
    void ruled_cell(float x, float y, float w, float h, uint8_t edges = kEdgeAll);
    void ruled_cell(float x, float y, float w, float h, uint8_t edges, NVGcolor rule, NVGcolor fill);
    // Engaged (mute on, NOW pattern, transport running, the touched Q-Link): an ink block
    // (colour.invert) at strength k; set the type on it in rev_ink(normal, k) (to colour.ink).
    void reversed(float x, float y, float w, float h, float k = 1.f);
    static NVGcolor rev_ink(NVGcolor normal, float k) { return mix(normal, hex(T.ink, normal.a), k); }
    // The hand (held step, touched Q-Link, a dragging finger): four crop marks round x, y, w, h,
    // layout.hand.offset outside (negative: inside), arms layout.hand.arm, stroke.rule_heavy thick.
    void hand(float x, float y, float w, float h, float k = 1.f);
    void hand(float x, float y, float w, float h, float k, float offset, float arm, NVGcolor c);
    // Queued / pending (a queued pattern, a pending mute or solo, waiting for the launch line):
    // an amber (colour.queue) stroke.rule_heavy frame, layout.pending.inset inside the cell. Never a fill.
    void pending(float x, float y, float w, float h, float k = 1.f);
    // Record: the one red circle. Hollow ring while armed, filled while recording; layout.lamp_r.
    void rec_lamp(float cx, float cy, bool recording, float k = 1.f);
    // Registration cross at a grid intersection (a 1 px cross, layout.reg_arm arms, colour.text3).
    void reg_cross(float x, float y);
    void reg_cross(float x, float y, float arm, NVGcolor c);
    // Diagonal hatch in c over x, y, w, h (probability < 100 %, partial): an image pattern of an
    // 8 x 8 tile (power of two: GLES2 repeats no other), lines 2, 4 or 8 px apart, the divisor of 8
    // nearest layout.hatch.gap; made once.
    void hatch(float x, float y, float w, float h, NVGcolor c);
    // Engraved linear scale on baseline y from x to x + w: minor ticks every 1 / `divs`, majors every
    // `major` divisions (rising from the baseline), a run from the origin (0, or the centre when
    // bipolar) to the value and a needle; the unlocked base value as a hollow mark under the baseline;
    // scene A / B as short ticks under it with their letter.
    struct Scale {
        float value = 0;              // 0..1: the needle
        float base = -1;              // 0..1: the stored value when what is heard differs (lock, scene); < 0 none
        bool bipolar = false;         // run from the centre
        float scene_a = -1, scene_b = -1;
        float needle = -1;            // needle height px (< 0: layout.scale.needle)
        int divs = 10, major = 5;     // 10 minor divisions, a major at 0 / 50 / 100
        NVGcolor ink{};               // run and needle (a == 0: colour.text)
        NVGcolor dim{};               // baseline and ticks (a == 0: colour.text3)
    };
    void scale(float x, float y, float w, const Scale& s);
    // Text set by its cap top (grid lines are cap tops in the panel's layouts): y is where the
    // capitals start; uses type.cap_h. align: NVG_ALIGN_LEFT / CENTER / RIGHT.
    float text_cap(float x, float y, Font f, float size, int halign, NVGcolor c, const char* s);
    // A legend: the engraved caps name of a cell (kLegend, type.size.legend, colour.text3 unless c),
    // set by its cap top. Returns the advance.
    float legend(float x, float y, const char* s);
    float legend(float x, float y, const char* s, NVGcolor c, int halign = NVG_ALIGN_LEFT);
    // Snaps a coordinate to the pixel grid (1 px rules sit on whole pixels at scale 1).
    static float snap(float v);

    int hatch_img = -1;      // the hatch tile (made on first use, per NanoVG context)
    float hatch_made = 0;    // the line period it was made for
};

// The look in force: true for the instrument panel (look.panel), false for Graphite & Light.
inline bool panel_look() { return T.look_panel >= 0.5f; }

constexpr float kRingStart = 0.75f * 3.14159265f;           // 135 deg in NanoVG (y down): 7:30
constexpr float kRingSweep = 1.5f * 3.14159265f;            // 270 deg
inline float ring_angle(float v01) { return kRingStart + kRingSweep * v01; }

}  // namespace kern::ui
