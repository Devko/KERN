// KERN: drawing on the Q-Link OLEDs (128x32, 1 bit) inside SurfaceOut. Runs on the surface thread:
// no allocation. Fonts are X11 misc-fixed (public domain), generated into surface/fonts/.
//
// Owner: surface agent.
#pragma once
#include <cstdint>
#include "../ipc/surface_out.hpp"

namespace kern {

struct BitmapFont {
    uint8_t w, h;              // cell size; glyphs 32..126, h bytes each, MSB = left pixel
    const uint8_t* rows;
};

namespace fonts {
extern const BitmapFont& small;   // 5x7
extern const BitmapFont& large;   // 6x13 bold
}

// A drawing target: one OLED of a SurfaceOut. Every call marks the display dirty.
class Oled {
public:
    Oled(SurfaceOut& s, int n) : s_(s), n_(n) {}
    void clear() { oled_clear(s_, n_); }
    void px(int x, int y, bool on = true) { oled_px(s_, n_, x, y, on); }
    void fill(int x, int y, int w, int h, bool on = true);
    void rect(int x, int y, int w, int h, bool on = true);   // outline
    void invert(int x, int y, int w, int h);
    void hline(int x, int y, int w, bool on = true) { fill(x, y, w, 1, on); }
    void vline(int x, int y, int h, bool on = true) { fill(x, y, 1, h, on); }
    // Draws text with its top-left at (x, y); `on` = pixel colour of the glyphs. Returns the end x.
    // `spacing`: extra columns between glyphs (the 6x13 bold glyphs touch without one).
    int text(const BitmapFont& f, int x, int y, const char* s, bool on = true, int max_chars = 64, int spacing = 0);
    static int text_width(const BitmapFont& f, const char* s, int max_chars = 64, int spacing = 0);
    // Additive primitives (oled_pages.cpp). get: a pixel's state, false outside the display.
    bool get(int x, int y) const;
    // Every `period`-th pixel of a row, starting at x: a quiet rail.
    void dotted_hline(int x, int y, int w, int period = 2, bool on = true);
    // A 50 % checkerboard over the area (pixels where (x + y) is even set, the others cleared): "grey".
    void dither(int x, int y, int w, int h);
    // Text in a filled box (glyphs cleared), `pad` px around the glyphs left and right, 1 px above
    // and below the font cell's ink rows. Returns the box's end x.
    int chip(const BitmapFont& f, int x, int y, const char* s, int pad = 2, int max_chars = 64);
    void mark_dirty() { s_.oled_dirty |= 1u << n_; }

private:
    SurfaceOut& s_;
    int n_;
};

}  // namespace kern
