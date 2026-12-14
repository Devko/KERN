// KERN UI kit: the logical canvas (1280 x 800 landscape) mapped onto the physical framebuffer.
// On the Force the panel is 800 x 1280 portrait and mounted rotated (02 §7): the rotation lives in
// the transform applied to the whole frame, and touch goes through its inverse. One flag
// (--rotate 0|90|180|270) selects it, so the rotated path is tested on the desktop too.
#pragma once
#include <algorithm>

namespace kern::ui {

constexpr float kLogicalW = 1280.f, kLogicalH = 800.f;

// 2x3 affine in NanoVG's layout: x' = a*x + c*y + e, y' = b*x + d*y + f.
struct Affine {
    float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    void apply(float x, float y, float& ox, float& oy) const {
        ox = a * x + c * y + e;
        oy = b * x + d * y + f;
    }
    Affine inverse() const {
        const float det = a * d - b * c;
        const float id = det != 0 ? 1.f / det : 0.f;
        Affine r;
        r.a = d * id; r.b = -b * id; r.c = -c * id; r.d = a * id;
        r.e = -(r.a * e + r.c * f);
        r.f = -(r.b * e + r.d * f);
        return r;
    }
};

// Logical -> framebuffer pixels for a framebuffer of fb_w x fb_h and a clockwise rotation in
// degrees (0, 90, 180, 270). The logical canvas is scaled uniformly and centred.
// rotate 270 on an 800x1280 portrait panel: logical top-left lands at the panel's bottom-left,
// i.e. the image is turned 90 degrees counter-clockwise. Which way the Force needs is A31/[V:S12];
// the flag takes either.
inline Affine panel_transform(int fb_w, int fb_h, int rotate) {
    const bool quarter = rotate == 90 || rotate == 270;
    const float lw = quarter ? kLogicalH : kLogicalW;   // logical extent along framebuffer x
    const float lh = quarter ? kLogicalW : kLogicalH;
    const float s = std::min(float(fb_w) / lw, float(fb_h) / lh);
    const float ox = (float(fb_w) - lw * s) * .5f, oy = (float(fb_h) - lh * s) * .5f;
    Affine t;
    switch (rotate) {
    default:    // 0
        t = {s, 0, 0, s, ox, oy};
        break;
    case 90:    // clockwise: logical (0,0) -> fb top-right
        t = {0, s, -s, 0, ox + kLogicalH * s, oy};
        break;
    case 180:
        t = {-s, 0, 0, -s, ox + kLogicalW * s, oy + kLogicalH * s};
        break;
    case 270:   // counter-clockwise: logical (0,0) -> fb bottom-left
        t = {0, -s, s, 0, ox, oy + kLogicalW * s};
        break;
    }
    return t;
}

}  // namespace kern::ui
