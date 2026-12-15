// KERN UI: FIND (WM6, personalities/step/find.hpp): "where is X?". Shown while MENU's FIND page is up
// on the panel (row 8 pad, SurfaceView menu_page 5). The screen and the panel are one control, as on
// SETTINGS: the category and the pointer are the panel's (SurfaceView find_cat / find_cursor), and a
// touch is the panel's own pad press (a category: its row 8 pad; a function: its pad in rows 2-3,
// once to point, again to go there).
//
// Left: the eight categories as a ruled column. Right: the category's functions in three columns of
// eight (pads 9-16, 17-24, 25-32), each its name and its path as printed on the panel; the pointer's row
// filled, a function with a place to go marked "GO". Instrument panel only (both looks draw it);
// sizes from the SETTINGS page's tokens.
#include <algorithm>
#include <cstdio>
#include "personalities/step/find.hpp"
#include "personalities/step/menu_pads.hpp"
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

namespace fd = kern::step::find;
namespace mp = kern::step::mpads;

bool shown_on_panel(const SurfaceView& sv) { return sv.peek == Mode::Menu && sv.menu_page == mp::kPageFind; }

}  // namespace

class FindPage : public Widget {
public:
    bool hittable() const override { return true; }

    void layout() override {
        const float M = T.grid_module;
        top_ = {rect.x, rect.y, rect.w, T.proj_top_h};
        cats_ = {rect.x, top_.b(), 3 * M, rect.b() - top_.b()};
        table_ = {cats_.r(), top_.b(), rect.r() - cats_.r(), rect.b() - top_.b()};
        cat_h_ = std::min(T.set_btn_h, cats_.h / float(fd::kCats));
        row_h_ = table_.h / 8.f;
    }

    void draw(Frame& f) override {
        Gfx& g = f.g;
        const SurfaceView& sv = f.m.sv;
        const float U = T.grid_unit;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3);
        const int cat = sv.find_cat < fd::kCats ? sv.find_cat : 0;
        // The band: what the page is, how it is driven.
        const float in = 2 * U, ly = top_.y + U + 2, vy = top_.y + 3 * U + 2;
        g.hrule(top_.x, top_.b(), top_.w);
        g.vrule(cats_.r(), top_.y, top_.h);
        g.legend(top_.x + in, ly, "MENU");
        g.text_cap(top_.x + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink, "FIND");
        const float dx = cats_.r() + in;
        g.legend(dx, ly, "WHERE EACH FUNCTION IS, AS PRINTED ON THE PANEL");
        g.text_fit(dx, vy + T.fs17 * T.cap_h, top_.r() - dx - in, kSansSemi, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2,
                   "ROW 8 CATEGORIES \xC2\xB7 PADS 9-32 FUNCTIONS \xC2\xB7 AGAIN OR PUSH: GO THERE");
        // The categories.
        g.vrule(cats_.r(), cats_.y, cats_.h);
        for (int c = 0; c < fd::kCats; ++c) {
            const Rect r{cats_.x, cats_.y + float(c) * cat_h_, cats_.w, cat_h_};
            const bool sel = c == cat;
            if (sel) g.rect(r.x, r.y + 1, r.w, r.h - 1, hex(T.field));
            if (pressed_ == 100 + c) g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 1.f, -U * .5f, 2 * U, hex(T.light));
            char n[8];
            std::snprintf(n, sizeof n, "%d", mp::kFindCatPad0 + c + 1);
            g.legend(r.x + 2 * U, r.y + U + 2, n, ink3);
            g.text_cap(r.x + 5 * U, r.y + U + 2, sel ? kSansBold : kSansSemi, T.fs20, NVG_ALIGN_LEFT, sel ? ink : ink2, fd::kCatName[c]);
            g.hrule(r.x, r.b(), r.w, hex(T.rule_faint));
        }
        // The functions: three columns of eight.
        const int n = fd::find_count(cat);
        for (int i = 0; i < fd::kMaxItems; ++i) {
            const Rect r = cell(i);
            if (i % 8 == 0 && i) g.vrule(r.x, table_.y, table_.h, hex(T.rule_faint));
            g.hrule(r.x, r.b(), r.w, hex(T.rule_faint));
            fd::Item it;
            if (i >= n || !fd::find_item(f.m.ev, cat, i, it)) continue;
            const bool cur = shown_on_panel(sv) && i == sv.find_cursor;
            if (cur) g.rect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, hex(T.field));
            if (pressed_ == i) g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 1.f, -U * .5f, 2 * U, hex(T.light));
            char pad[8];
            std::snprintf(pad, sizeof pad, "%d", mp::kFindItemPad0 + i + 1);
            g.legend(r.x + 2 * U, r.y + U + 2, pad, ink3);
            g.text_cap(r.x + 5 * U, r.y + U + 2, cur ? kSansBold : kSansSemi, T.fs17, NVG_ALIGN_LEFT, cur ? ink : ink2, it.name);
            g.text_fit(r.x + 5 * U, r.y + r.h - U - 2, r.w - 12 * U, kSansSemi, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       cur ? ink : ink2, it.path);
            if (it.go != fd::kNoGo) g.legend(r.r() - 2 * U, r.y + U + 2, cur ? "PUSH: GO" : "GO", cur ? ink : ink3, NVG_ALIGN_RIGHT);
        }
    }

    bool press(Frame& f, Pointer& p) override {
        if (!shown_on_panel(f.m.sv) || f.m.ev.version < 44) return false;   // only while the panel shows it
        pressed_ = hit(p.x, p.y);
        return pressed_ >= 0;
    }

    void release(Frame& f, Pointer& p) override {
        const int was = pressed_;
        pressed_ = -1;
        if (was < 0 || hit(p.x, p.y) != was) return;
        const int pad = was >= 100 ? mp::kFindCatPad0 + (was - 100) : mp::kFindItemPad0 + was;
        f.act.pad_down(pad);   // the panel's own press: point, or go when pointed already
        f.act.pad_up(pad);
    }

private:
    Rect cell(int i) const {
        const float w = table_.w / float(fd::kMaxItems / 8);
        return {table_.x + float(i / 8) * w, table_.y + float(i % 8) * row_h_, w, row_h_};
    }
    int hit(float x, float y) const {
        if (cats_.contains(x, y)) {
            const int c = int((y - cats_.y) / cat_h_);
            return c >= 0 && c < fd::kCats ? 100 + c : -1;
        }
        for (int i = 0; i < fd::kMaxItems; ++i)
            if (cell(i).contains(x, y)) return i;
        return -1;
    }

    Rect top_, cats_, table_;
    float cat_h_ = 1, row_h_ = 1;
    int pressed_ = -1;
};

Widget* make_find(Widget& parent) { return parent.add<FindPage>(); }

}  // namespace kern::ui
