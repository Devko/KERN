// Panel rotation: the whole frame transform for 0/90/180/270 and its inverse for touch.
#include "tests/ui_check.hpp"
#include "ui/kit/xform.hpp"

using namespace kern::ui;

static void maps(const Affine& t, float lx, float ly, float fx, float fy) {
    float x, y;
    t.apply(lx, ly, x, y);
    UNEAR(x, fx, 1e-3);
    UNEAR(y, fy, 1e-3);
}

int main() {
    // Landscape, no rotation, 1:1.
    Affine t = panel_transform(1280, 800, 0);
    maps(t, 0, 0, 0, 0);
    maps(t, 1280, 800, 1280, 800);
    // HiDPI window 2560x1600: scale 2.
    t = panel_transform(2560, 1600, 0);
    maps(t, 640, 400, 1280, 800);
    // Letterboxed: 1280x1000 keeps 1280x800 centred.
    t = panel_transform(1280, 1000, 0);
    maps(t, 0, 0, 0, 100);
    // The Force: portrait 800x1280 panel, rotate 270: logical top-left at the panel's bottom-left,
    // logical top-right at the panel's top-left.
    t = panel_transform(800, 1280, 270);
    maps(t, 0, 0, 0, 1280);
    maps(t, 1280, 0, 0, 0);
    maps(t, 1280, 800, 800, 0);
    maps(t, 0, 800, 800, 1280);
    // rotate 90: the other way round.
    t = panel_transform(800, 1280, 90);
    maps(t, 0, 0, 800, 0);
    maps(t, 1280, 800, 0, 1280);
    // 180.
    t = panel_transform(1280, 800, 180);
    maps(t, 0, 0, 1280, 800);
    // Inverse round trip (touch): every rotation, a few points.
    const int rots[4] = {0, 90, 180, 270};
    for (int r : rots) {
        const bool q = r == 90 || r == 270;
        const Affine f = panel_transform(q ? 800 : 1280, q ? 1280 : 800, r), inv = f.inverse();
        const float pts[4][2] = {{0, 0}, {1280, 800}, {100, 700}, {640.5f, 13.25f}};
        for (auto& p : pts) {
            float x, y, lx, ly;
            f.apply(p[0], p[1], x, y);
            inv.apply(x, y, lx, ly);
            UNEAR(lx, p[0], 1e-3);
            UNEAR(ly, p[1], 1e-3);
        }
    }
    return uitest_result("test_ui_xform");
}
