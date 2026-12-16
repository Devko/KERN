// KERN UI theme: the token layer. Every colour, type size, radius, stroke, glow, spring and layout
// metric kern-ui draws with lives in one Theme (tokens.def); pages and widgets read it through `T`.
// A .theme text file (key = value) overrides tokens at start (--theme) and, on the desktop, live
// (F5 or when the file changes): see README.md here.
//
// Why a global: drawing code reads tokens on every frame from many places; one constant-initialised
// object costs nothing (a load per use) and needs no plumbing. It changes only between frames (load,
// reload), never while a frame is drawn.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <array>
#include "ipc/palette.hpp"
#include "ui/kit/anim.hpp"

namespace kern::ui {

// A theme colour: 0xRRGGBB and an alpha that multiplies whatever alpha the drawing code asks for.
struct Col {
    uint32_t rgb = 0;
    float a = 1.f;
};

// Panel size in logical px: the screen, not a style choice.
constexpr float kPanelW = 1280, kPanelH = 800;

using EaseFn = float (*)(float);

// The pads' table (ipc/palette.hpp) as theme colours: one palette index is one hue on the pads and
// on the screen unless a theme overrides colour.track.N.
constexpr std::array<Col, 16> palette_tracks() {
    std::array<Col, 16> a{};
    for (int i = 0; i < 16; ++i) {
        const auto c = kern::palette::kTrack[i];
        a[i] = Col{uint32_t(c.r) << 16 | uint32_t(c.g) << 8 | uint32_t(c.b), 1.f};
    }
    return a;
}

// A track colour as the screen prints it: the same hue, HSL saturation capped at `chroma` and
// lightness held in [lmin, lmax] (colour.id.*). Every channel keeps its place between the colour's
// min and max, so the hue is exact. No cap (1, 0, 1) returns the colour unchanged.
constexpr Col id_colour(Col c, float chroma, float lmin, float lmax) {
    if (chroma >= 1.f && lmin <= 0.f && lmax >= 1.f) return c;
    const float ch[3] = {float((c.rgb >> 16) & 255) / 255.f, float((c.rgb >> 8) & 255) / 255.f, float(c.rgb & 255) / 255.f};
    float mx = ch[0], mn = ch[0];
    for (float v : ch) { mx = v > mx ? v : mx; mn = v < mn ? v : mn; }
    const float L = (mx + mn) * .5f, d = mx - mn;
    const float k = 1.f - (2.f * L - 1.f < 0 ? 1.f - 2.f * L : 2.f * L - 1.f);
    const float S = d <= 0.f || k <= 0.f ? 0.f : d / k;
    const float s = S < chroma ? S : chroma;
    const float l = L < lmin ? lmin : L > lmax ? lmax : L;
    const float C = (1.f - (2.f * l - 1.f < 0 ? 1.f - 2.f * l : 2.f * l - 1.f)) * s, m = l - C * .5f;
    uint32_t out = 0;
    for (float v : ch) {
        const float n = m + C * (d > 0.f ? (v - mn) / d : 0.f);
        const int b = int(n * 255.f + .5f);
        out = out << 8 | uint32_t(b < 0 ? 0 : b > 255 ? 255 : b);
    }
    return Col{out, c.a};
}
constexpr std::array<Col, 16> id_colours(const std::array<Col, 16>& t, float chroma, float lmin, float lmax) {
    std::array<Col, 16> a{};
    for (int i = 0; i < 16; ++i) a[i] = id_colour(t[i], chroma, lmin, lmax);
    return a;
}

struct Theme {
#define KERN_SECTION(title)
#define KERN_COL(f, key, rgb, doc) Col f{rgb, 1.f};
#define KERN_NUM(f, key, v, doc) float f = float(v);
#define KERN_SPRING(f, key, omega, zeta, doc) SpringSpec f{float(omega), float(zeta)};
#define KERN_EASE(f, key, curve, doc) EaseFn f = ease::curve;
#define KERN_FONT(f, key, file, doc) char f[64] = file;
#include "ui/theme/tokens.def"
#undef KERN_SECTION
#undef KERN_COL
#undef KERN_NUM
#undef KERN_SPRING
#undef KERN_EASE
#undef KERN_FONT
    std::array<Col, 16> track = palette_tracks();   // colour.track.N

    // Derived (not keys): recomputed by theme_derive() after every load.
    std::array<Col, 16> id = id_colours(track, id_chroma, id_light_min, id_light_max);   // screen ID colours
    float main_y = header_h, main_h = kPanelH - header_h - strip_h;
};

// The live theme. Constant-initialised (defaults), so it is valid before main().
extern Theme g_theme;
inline const Theme& T = g_theme;

// The embedded defaults (tokens.def + the pads' palette).
const Theme& theme_defaults();
void theme_derive(Theme& t);

struct ThemeLog {
    int set = 0, unknown = 0, errors = 0;
    char first_error[160] = {};
};
// Applies `key = value` lines over `t` (which keeps the values of keys the text does not set).
// '#' starts a comment unless it begins a colour value. Unknown keys and bad values are counted
// and reported in `log`; the rest still applies. Returns true when there were no errors.
bool theme_parse(const char* text, Theme& t, ThemeLog* log = nullptr);
// theme_defaults() + the file. False (and `t` = defaults) if the file cannot be read; false too when
// a line is bad (the rest still applies). A line `base = other.theme` (path relative to this
// file's folder) applies that file first, so a theme can be written as the keys that differ from
// another (classic.theme and stage.theme on graphite-light.theme).
bool theme_load_file(const char* path, Theme& t, ThemeLog* log = nullptr);
// Writes every token with its value and doc as a .theme file (the format default.theme uses).
void theme_write(const Theme& t, std::FILE* out);
// Number of tokens (keys), tracks included.
int theme_key_count();

// Swaps in a new live theme (between frames).
inline void theme_apply(const Theme& t) { g_theme = t; theme_derive(g_theme); }

}  // namespace kern::ui
