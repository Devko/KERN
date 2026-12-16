// CAPTURE and FX A/B pointer routing through the normal screen command ring.
#include <cstring>

#include "core/params.hpp"
#include "core/sample_edit.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/app.hpp"
#include "ui/app/theme.hpp"
#include "ui/app/fx_view.hpp"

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
    const Rect pane{0, th::kMainY, th::W, th::kMainH};
    Widget* capture = make_capture_view(root);
    capture->rect = pane;
    Widget* edit = make_sample_edit(root);
    edit->rect = pane;
    edit->visible = false;
    Model& m = app.model();
    EngineView& v = m.ev;
    v.version = kViewVersion;
    v.track_count = 8;
    bool alive = false;
    Frame f{gfx, nullptr, m, app.actions(), 5., .016f, &alive};
    PointerRouter touch;
    const auto tap = [&](float x, float y) {
        touch.down(f, &root, 1, x, y);
        touch.up(f, 1, x, y);
    };
    const auto receive = [&] {
        Command c{};
        UCHECK(shm.ui_to_engine.pop(c));
        return c;
    };
    const auto empty = [&] {
        Command c{};
        UCHECK(!shm.ui_to_engine.pop(c));
    };

    const float u = T.grid_unit;
    const float dest_y = pane.y + T.snd_head_h + 63 * u;
    tap(100, dest_y);
    auto c = receive();
    UCHECK(c.type == Cmd::ResampleSet && c.param == kResampleDestination && c.a == 1);
    v.rs_file_only = 1;
    tap(100, dest_y);
    c = receive();
    UCHECK(c.type == Cmd::ResampleSet && c.param == kResampleDestination && c.a == 0);
    v.rs_state = 1;
    tap(100, dest_y);
    empty();
    capture->visible = false;
    Widget* fx = make_fx_sheet(root);
    open_fx_sheet_widget(fx, 2);
    touch.down(f, &root, 1, th::W - T.ovp_margin - 3 * T.grid_module, pane.y + u + .5f * T.touch_min);
    c = receive();
    UCHECK(c.type == Cmd::FxListen && c.param == 2 && c.a == 1);
    touch.up(f, 1, 4, pane.y + 200);
    c = receive();
    UCHECK(c.type == Cmd::FxListen && c.param == 2 && c.a == 0);
    empty();
    return uitest_result("test_ui_capture_listen");
}
