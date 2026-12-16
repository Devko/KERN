// PERFORM's XY layout editor, exercised through the real pointer router and IPC ring.
#include <cmath>
#include <cstring>

#include "tests/ui_check.hpp"
#include "ui/app/app.hpp"
#include "ui/app/theme.hpp"

using namespace kern;
using namespace kern::ui;

int main() {
    Theme panel = theme_defaults();
    panel.look_panel = 1.f;
    theme_apply(panel);
    static ShmLayout shm{};
    Link link;
    link.attach_local(&shm);
    Gfx gfx;
    App app(gfx, link, false);
    Widget root;
    root.rect = {0, 0, th::W, th::H};
    Widget* perform = make_perform(root);
    perform->rect = {0, th::kMainY, th::W, th::kMainH};
    perform->layout();
    Model& m = app.model();
    m.ev.version = kViewVersion;
    m.ev.track_count = 8;
    m.sv.peek = m.sv.mode = Mode::XyFx;
    bool alive = false;
    Frame f{gfx, nullptr, m, app.actions(), 5., .016f, &alive};
    for (int i = 0; i < 32; ++i) perform->update(f);

    PointerRouter touch;
    auto tap = [&](float x, float y) {
        touch.down(f, &root, 1, x, y);
        touch.up(f, 1, x, y);
    };
    auto receive = [&] {
        Command c{};
        UCHECK(shm.ui_to_engine.pop(c));
        return c;
    };
    auto empty = [&] {
        Command c{};
        UCHECK(!shm.ui_to_engine.pop(c));
    };
    const Rect pane{T.pp_col_x, th::kMainY + T.pp_now_h, th::W - T.pp_col_x,
                    th::kMainH - T.pp_now_h - T.pp_foot_h};
    const Rect slots{pane.x + 16, pane.y + 42, pane.w - 32, 36};
    const Rect learn{slots.x, pane.y + 82, slots.w, 36};
    const Rect axes{slots.x, pane.y + 122, slots.w, 36};
    const Rect grid{slots.x, pane.y + 164, slots.w, pane.h - 180};
    const Rect target_slider{slots.x, pane.y + 198, slots.w, 48};
    const Rect details{slots.x, pane.b() - 52, slots.w, 36};
    const float options_x = pane.r() - 56, options_y = pane.y + 20;

    tap(pane.cx(), pane.cy());
    Command c = receive();
    UCHECK(c.type == Cmd::XyFx && c.a == 1);
    c = receive();
    UCHECK(c.type == Cmd::XyFx && c.a == 0);
    tap(options_x, options_y);
    empty();
    tap(learn.col(0, 3, 4).cx(), learn.cy());
    empty();   // the built-in layout is read-only

    tap(slots.col(2, 4, 4).cx(), slots.cy());
    c = receive();
    UCHECK(c.type == Cmd::XyLayout && c.param == 0 && c.a == 2);
    m.ev.xy_slot = 2;
    std::strcpy(m.ev.xy_name, "CUSTOM 2");
    tap(learn.col(1, 3, 4).cx(), learn.cy());
    c = receive();
    UCHECK(c.type == Cmd::XyLayout && c.param == 1 && c.a == 2);
    m.ev.xy_learning = 2;
    tap(learn.col(1, 3, 4).cx(), learn.cy());
    c = receive();
    UCHECK(c.type == Cmd::XyLayout && c.param == 1 && c.a == 0);
    tap(learn.col(2, 3, 4).cx(), learn.cy());
    c = receive();
    UCHECK(c.type == Cmd::XyLayout && c.param == 1 && c.a == 3);
    m.ev.xy_learning = 0;
    tap(learn.col(2, 3, 4).cx(), learn.cy());
    c = receive();
    UCHECK(c.type == Cmd::XyLayout && c.param == 2 && c.a == 1);

    // Both axes reach their eighth independent target, and target edits carry the slot seen on-screen.
    for (int axis = 0; axis < 2; ++axis) {
        tap(axes.col(axis, 2, 4).cx(), axes.cy());
        auto& target = m.ev.xy_target[axis][7];
        target.on = 1;
        target.mode = uint8_t(axis);
        std::strcpy(target.label, "T01 CUTOFF");
        const Rect hit = grid.row(3, 4, 4).col(1, 2, 4);
        tap(hit.cx(), hit.cy());
        tap(details.col(0, 3, 4).cx(), details.cy());
        c = receive();
        UCHECK(c.type == Cmd::XyLayout && c.param == 3 && c.track == axis && c.step == 7 && c.b == 2);
        tap(details.col(1, 3, 4).cx(), details.cy());
        c = receive();
        UCHECK(c.type == Cmd::XyLayout && c.param == 4 && c.track == axis && c.step == 7 && c.b == 2);
        tap(target_slider.cx(), target_slider.cy());
        c = receive();
        UCHECK(c.type == Cmd::XyLayout && c.param == 5 && c.track == axis && c.step == 7 && c.b == 2);
        UCHECK(std::abs(c.f - (axis == 0 ? .5f : 0.f)) < 1e-5f);
        const float curve = details.col(0, 3, 4).cx();
        touch.down(f, &root, 1, curve, details.cy());
        ++target.param;   // automation or another device replaced the target during the touch
        touch.up(f, 1, curve, details.cy());
        empty();
        tap(details.col(2, 3, 4).cx(), details.cy());
        c = receive();
        UCHECK(c.type == Cmd::XyLayout && c.param == 6 && c.track == axis && c.step == 7 && c.b == 2);
    }
    tap(options_x, options_y);   // close; the stage pad takes over again
    empty();
    tap(pane.cx(), pane.cy());
    UCHECK(receive().type == Cmd::XyFx && receive().type == Cmd::XyFx);
    return uitest_result("test_ui_xy_layout");
}
