// KERN STEP: MENU's FIND page (WM6; the table: find.hpp). Row 8 = the eight categories, on every
// MENU page but SETTINGS (its pads are its own): a press opens FIND on that category. Rows 2-3 =
// the category's functions: a press points at one (the OLEDs and the screen show its path), the same
// pad again, or the jog's push, goes there: the mode the function lives in, MASTER's knob bank for a
// MASTER knob. A function with no place to go (a held combination, a screen gesture) stays on FIND.
// The jog moves the pointer. OLEDs: the category's functions eight at a time around the pointer, the
// pointer inverted, the path on the foot line.
#include <cstdio>
#include <cmath>
#include "../../ipc/palette.hpp"
#include "find.hpp"
#include "menu_pads.hpp"
#include "oled_pages.hpp"
#include "step_map.hpp"

namespace kern::step {

namespace {
using palette::Rgb8;
Rgb light(Rgb8 c, float level) {   // menu.cpp's curve
    if (level <= 0.f) return Rgb{0, 0, 0};
    if (level > 1.f) level = 1.f;
    const float k = 0.06f + 0.94f * std::pow(level, 2.2f);
    const Rgb8 t = palette::pad_tint(c);
    auto ch = [k](uint8_t v) { const float o = float(v) * k + 0.5f; return uint8_t(o > 255.f ? 255.f : o); };
    return Rgb{ch(t.r), ch(t.g), ch(t.b)};
}
constexpr Rgb8 kFindHue{120, 200, 255};
}  // namespace

void StepMap::find_pad(int n, uint64_t now) {
    if (n >= mpads::kFindCatPad0) {   // a category
        const int cat = n - mpads::kFindCatPad0;
        if (cat >= find::kCats) return;
        if (menu_page_ != mpads::kPageFind || cat != find_cat_) find_cursor_ = 0;
        menu_page_ = mpads::kPageFind;
        find_cat_ = cat;
        proj_armed_ = 0;
        return;
    }
    const int i = n - mpads::kFindItemPad0;
    if (i < 0 || i >= find::find_count(find_cat_)) return;
    if (i == find_cursor_) {
        find_go(i, now);
        return;
    }
    find_cursor_ = i;
}

void StepMap::find_go(int i, uint64_t now) {
    find::Item it;
    if (!find::find_item(view_, find_cat_, i, it)) return;
    flash(mpads::kFindItemPad0 + i, 2, now);
    if (it.go == find::kNoGo) return;   // a held combination or a screen gesture: FIND shows the path
    if (it.bank >= 0) { master_bank_ = it.bank; ret_bank_ = -1; }
    set_mode_now(Mode(it.go));
}

void StepMap::render_find_pads(Rgb* px, uint64_t now) {
    (void)now;
    const bool on = menu_page_ == mpads::kPageFind;
    for (int c = 0; c < find::kCats; ++c)
        px[mpads::kFindCatPad0 + c] = light(kFindHue, on && c == find_cat_ ? 1.f : 0.3f);
    if (!on) return;
    for (int i = 0; i < 48; ++i) px[mpads::kFindItemPad0 + i] = Rgb{0, 0, 0};
    const int n = find::find_count(find_cat_);
    for (int i = 0; i < n; ++i) {
        find::Item it;
        find::find_item(view_, find_cat_, i, it);
        const float level = i == find_cursor_ ? 1.f : it.go == find::kNoGo ? 0.12f : 0.35f;
        px[mpads::kFindItemPad0 + i] = light(kFindHue, level);
    }
}

void StepMap::render_find_oled(int k, SurfaceOut& out, uint64_t now) {
    (void)now;
    Oled o(out, k);
    const int n = find::find_count(find_cat_);
    if (find_cursor_ >= n) find_cursor_ = n > 0 ? n - 1 : 0;
    const int i = (find_cursor_ / 8) * 8 + k;
    find::Item it;
    if (!find::find_item(view_, find_cat_, i, it)) {
        o.clear();
        return;
    }
    char tag[24];
    std::snprintf(tag, sizeof tag, "FIND %s", find::kCatName[find_cat_ & 7]);
    OledCard c;
    c.bar = OledBar::None;
    c.name = it.name;
    c.value = i == find_cursor_ ? (it.go == find::kNoGo ? "" : "PUSH: GO") : "";
    c.tag = tag;
    c.foot = it.path;
    c.inverse = i == find_cursor_;
    draw_card(o, c);
}

}  // namespace kern::step
