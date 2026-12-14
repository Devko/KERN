// KERN UI: the MENU page tabs (menu_tabs.hpp, UI36). A row over the top of the main area, shown
// while PROJECTS, SET LIST, SETTINGS or FIND is up (the pages start below it): four tabs, each its
// name and the pad that opens it on the panel, the page up reversed with a heavy bar; right of
// them a line saying that the pads do the same. A tap is the panel's pad press (Local::MenuPage),
// so the screen and the panel stay one control; on the current tab it does nothing (a second press
// of FIND's row 8 pad would reset its category). Over PROJECTS pinned from the KERN mark, while the
// panel is not on MENU, a tap on another tab presses MENU first.
#include <algorithm>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/menu_tabs.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

class MenuTabsRow : public Widget {
public:
    bool hittable() const override { return true; }
    bool hit_test(float x, float y) const override { return up_ && rect.contains(x, y); }

    float tab_w() const { return 3 * T.grid_module; }   // the first four modules' worth of the row

    void update(Frame& f) override {
        up_ = is_menu_page(f.act.app().page());
        a_.set(up_ ? 1.f : 0.f);
        if (a_.step(f.dt)) f.keep_alive();
    }

    void draw(Frame& f) override {
        if (a_.x < 0.01f) return;
        Gfx& g = f.g;
        NVGcontext* vg = g.vg;
        const SurfaceView& sv = f.m.sv;
        const float U = T.grid_unit, w = tab_w();
        const int cur = menu_tab_of(sv);
        nvgSave(vg);
        nvgGlobalAlpha(vg, std::min(a_.x, 1.f));
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg));
        for (int i = 0; i < kMenuTabs; ++i) {
            const MenuTab& t = menu_tabs()[i];
            const float x = rect.x + w * float(i);
            const bool on = i == cur;
            if (on || pressed_ == i) g.rect(x, rect.y, w, rect.h - 1, hex(T.field));
            if (pressed_ == i) g.hand(x + 1, rect.y + 1, w - 2, rect.h - 3, 1.f, -U * .5f, 2 * U, hex(T.light));
            const float cy = rect.y + (rect.h - T.fs20 * T.cap_h) * .5f;
            g.text_cap(x + 2 * U, cy, on ? kSansBold : kSansSemi, T.fs20, NVG_ALIGN_LEFT, on ? hex(T.text) : hex(T.text2), t.name);
            g.text_cap(x + w - 2 * U, rect.y + (rect.h - T.fs_legend * T.cap_h) * .5f, kSansSemi, T.fs_legend, NVG_ALIGN_RIGHT,
                       on ? hex(T.text2) : hex(T.text3), t.pad);
            if (i) g.vrule(x, rect.y + U, rect.h - 2 * U, hex(T.rule_faint));
            if (on) g.rect(Gfx::snap(x + U * 1.5f), rect.b() - 1 - T.rule_heavy, w - 3 * U, T.rule_heavy + 1, hex(T.text));
        }
        const float hx = rect.x + w * float(kMenuTabs) + 2 * U;
        g.vrule(hx - 2 * U, rect.y + U, rect.h - 2 * U, hex(T.rule_faint));
        g.text_fit(hx, rect.y + (rect.h - T.fs_legend * T.cap_h) * .5f + T.fs_legend * T.cap_h, rect.r() - hx - 2 * U, kSansSemi,
                   T.fs_legend, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text3), "TAP A PAGE, OR PRESS ITS PAD ON THE PANEL");
        g.hrule(rect.x, rect.b() - 1, rect.w);
        nvgRestore(vg);
    }

    bool press(Frame&, Pointer& p) override {
        pressed_ = tab_at(p.x);
        return pressed_ >= 0;
    }
    void drag(Frame&, Pointer& p) override {
        if (p.moved) pressed_ = -1;
    }
    void release(Frame& f, Pointer& p) override {
        const int i = pressed_;
        pressed_ = -1;
        if (p.moved || i < 0 || i != tab_at(p.x) || i == menu_tab_of(f.m.sv)) return;
        if (f.m.sv.peek != Mode::Menu) f.act.button(Control::Menu);   // the page is pinned: bring the panel to MENU first
        f.act.app().open_local(Local::MenuPage, menu_tabs()[i].open_pad);
    }

private:
    int tab_at(float x) const {
        const int i = int((x - rect.x) / tab_w());
        return x >= rect.x && i >= 0 && i < kMenuTabs ? i : -1;
    }
    bool up_ = false;
    Spring a_{0, T.sp_ui};
    int pressed_ = -1;
};

}  // namespace

Widget* make_menu_tabs(Widget& parent) { return parent.add<MenuTabsRow>(); }

}  // namespace kern::ui
