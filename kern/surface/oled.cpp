// KERN: OLED drawing (see oled.hpp).
#include "oled.hpp"
#include "fonts/font_large.hpp"
#include "fonts/font_small.hpp"

namespace kern {

namespace fonts {
const BitmapFont& small = kSmall;
const BitmapFont& large = kLarge;
}

void Oled::fill(int x, int y, int w, int h, bool on) {
    for (int j = y; j < y + h; ++j)
        for (int i = x; i < x + w; ++i) px(i, j, on);
}

void Oled::rect(int x, int y, int w, int h, bool on) {
    if (w <= 0 || h <= 0) return;
    hline(x, y, w, on);
    hline(x, y + h - 1, w, on);
    vline(x, y, h, on);
    vline(x + w - 1, y, h, on);
}

void Oled::invert(int x, int y, int w, int h) {
    for (int j = y; j < y + h; ++j)
        for (int i = x; i < x + w; ++i) {
            if (unsigned(i) >= unsigned(kOledW) || unsigned(j) >= unsigned(kOledH)) continue;
            const bool cur = s_.oled[n_][j][i >> 3] & (0x80u >> (i & 7));
            px(i, j, !cur);
        }
}

int Oled::text(const BitmapFont& f, int x, int y, const char* s, bool on, int max_chars, int spacing) {
    s_.oled_dirty |= 1u << n_;
    for (int k = 0; s && s[k] && k < max_chars; ++k) {
        unsigned c = uint8_t(s[k]);
        if (c < 32 || c > 126) c = '?';
        const uint8_t* g = f.rows + (c - 32) * f.h;
        for (int j = 0; j < f.h; ++j)
            for (int i = 0; i < f.w; ++i)
                if (g[j] & (0x80u >> i)) px(x + i, y + j, on);
        x += f.w + spacing;
    }
    return x;
}

bool Oled::get(int x, int y) const {
    if (unsigned(x) >= unsigned(kOledW) || unsigned(y) >= unsigned(kOledH)) return false;
    return s_.oled[n_][y][x >> 3] & (0x80u >> (x & 7));
}

void Oled::dotted_hline(int x, int y, int w, int period, bool on) {
    if (period < 1) period = 1;
    mark_dirty();
    for (int i = 0; i < w; i += period) px(x + i, y, on);
}

void Oled::dither(int x, int y, int w, int h) {
    mark_dirty();
    for (int j = y; j < y + h; ++j)
        for (int i = x; i < x + w; ++i) px(i, j, ((i + j) & 1) == 0);
}

int Oled::chip(const BitmapFont& f, int x, int y, const char* s, int pad, int max_chars) {
    const int w = text_width(f, s, max_chars) + 2 * pad;
    fill(x, y - 1, w, f.h + 1);
    text(f, x + pad, y, s, false, max_chars);
    return x + w;
}

int Oled::text_width(const BitmapFont& f, const char* s, int max_chars, int spacing) {
    int n = 0;
    while (s && s[n] && n < max_chars) ++n;
    return n ? n * (f.w + spacing) - spacing : 0;
}

}  // namespace kern
