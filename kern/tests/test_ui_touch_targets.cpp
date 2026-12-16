// The panel and the engine can both change a touch target before a finger lifts.
#include <cstring>
#include "tests/ui_check.hpp"
#include "ui/app/app.hpp"
#include "ui/app/clip_matrix.hpp"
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
    Model& m = app.model();
    auto& v = m.ev;
    v.version = kViewVersion;
    bool active = false;
    Frame f{gfx, nullptr, m, app.actions(), 5., .016f, &active};
    PointerRouter touch;
    auto down = [&](float x, float y) { touch.down(f, &root, 1, x, y); };
    auto up = [&](float x, float y) { touch.up(f, 1, x, y); };
    Command got{};
    auto pop = [&]() { return shm.ui_to_engine.pop(got); };

    // Audition on track 1. Release always belongs to that voice.
    m.engine = true;
    v.track_count = 2;
    v.tracks[0].length = v.tracks[1].length = 16;
    v.selected_track = 0;
    app.pin(Page::Step);
    app.set_roll_up(true);
    Widget* roll = make_roll(root);
    roll->rect = {0, th::kMainY, th::W, th::kMainH};
    roll->update(f);
    UCHECK(roll->hittable());
    const float ry = th::kMainY + T.stp_title_h + T.roll_ruler_h + T.roll_row_h * 1.5f;
    const float rx = T.stp_col_x + 10;
    down(10, ry);
    UCHECK(pop() && got.type == Cmd::NoteOn && got.track == 0);
    const int pitch = got.a;
    v.selected_track = 1;
    roll->update(f);
    up(10, ry);
    UCHECK(pop() && got.type == Cmd::NoteOff && got.track == 0 && got.a == pitch);
    UCHECK(!pop());
    down(10, ry);
    touch.down(f, &root, 2, 10, ry + T.roll_row_h);
    UCHECK(pop() && got.type == Cmd::NoteOn && got.track == 1);
    UCHECK(pop() && got.type == Cmd::NoteOn && got.track == 1);
    app.set_roll_up(false);
    roll->update(f);
    UCHECK(pop() && got.type == Cmd::NoteOff && got.track == 1);
    UCHECK(pop() && got.type == Cmd::NoteOff && got.track == 1);
    up(10, ry);
    touch.up(f, 2, 10, ry + T.roll_row_h);
    UCHECK(!pop());
    app.set_roll_up(true);
    roll->update(f);
    down(rx, ry);
    v.selected_track = 0;
    roll->update(f);
    up(rx, ry);
    UCHECK(!pop());
    down(rx, ry);
    v.clip_pat[0] = 3;
    up(rx, ry);   // new view arrived before next widget update
    UCHECK(!pop());
    roll->update(f);
    down(rx, ry);
    up(rx, ry);
    UCHECK(pop() && got.type == Cmd::EditNote && got.track == 0);
    roll->visible = false;

    auto* quant = make_quant_sheet(root);
    quant->rect = root.rect;
    for (float y : {300.f, 444.f}) {
        down(900, y);
        v.selected_track = 1;
        up(900, y);
        UCHECK(!pop());
        down(900, y);
        v.clip_pat[1] = 4;
        up(900, y);
        UCHECK(!pop());
        down(900, y);
        up(900, y);
        UCHECK(pop() && got.type == (y == 300 ? Cmd::Quantize : Cmd::Humanize) && got.track == 1);
        v.selected_track = 0;
        v.clip_pat[1] = 0;
    }
    quant->visible = false;

    auto* matrix = make_clip_matrix(root);
    matrix->rect = roll->rect;
    v.track_count = 16;
    v.pattern = 0;
    matrix->update(f);
    const float cx = th::W * .25f, cy = matrix->rect.y + 12*T.grid_unit;
    down(cx, cy);
    m.sv.track_bank = 1;
    up(cx, cy);
    UCHECK(!pop());
    m.sv.track_bank = 0;
    down(cx, cy);
    v.pattern = 8;
    matrix->update(f);
    up(cx, cy);
    UCHECK(!pop());
    down(cx, cy);
    up(cx, cy);
    UCHECK(pop() && got.type == Cmd::ClipLaunch && got.a == 8);
    // Holding a cell where COPY TO will appear opens the sheet. Lifting must not copy.
    const float copy_y = matrix->rect.y + 25*T.grid_unit + 2.5f*T.touch_primary;
    down(cx, copy_y);
    f.now += 1.;
    touch.tick(f);
    up(cx, copy_y);
    UCHECK(!pop());
    down(cx, copy_y);
    up(cx, copy_y);
    UCHECK(pop() && got.type == Cmd::ClipCopy);
    matrix->visible = false;

    Widget* projects = make_projects(root);
    projects->rect = {0, th::kMainY + T.menu_tabs_h, th::W, th::kMainH - T.menu_tabs_h};
    projects->layout();
    v.proj_count = 3;
    v.proj_gen = 9;
    v.proj_current = 0;
    for (int i = 0; i < 3; ++i) std::strcpy(v.proj[i].name, i == 0 ? "A" : i == 1 ? "B" : "C");
    m.sv.peek = Mode::Menu;
    m.sv.proj_cursor = 1;
    projects->update(f);
    const float dx = th::W - 40, dy = projects->rect.b() - T.proj_btn_h * .5f;
    auto hold_delete = [&] {
        f.now += 1.;
        projects->update(f);
        up(dx, dy);
    };
    down(dx, dy);
    touch.down(f, &root, 2, dx, dy);
    up(dx, dy);
    f.now += 1.;
    projects->update(f);
    touch.up(f, 2, dx, dy);
    UCHECK(!pop());
    down(dx, dy);
    m.sv.proj_cursor = 2;
    hold_delete();
    UCHECK(!pop());
    down(dx, dy);
    ++v.proj_gen;
    hold_delete();
    UCHECK(!pop());
    down(dx, dy);
    touch.move(f, 1, 100, dy);
    hold_delete();
    UCHECK(!pop());
    down(dx, dy);
    hold_delete();
    UCHECK(pop() && got.type == Cmd::ProjectDelete && got.a == 2 && got.b == 10);
    v.recovery = 1;
    for (int i = 0; i < 80; ++i) projects->update(f);
    const float by = projects->rect.y + T.proj_top_h + T.proj_head_h + 18;
    const float recover = T.proj_list_w - 3*T.grid_module, dismiss = T.proj_list_w - T.grid_module;
    for (float a : {recover, dismiss}) {
        float b = a == recover ? dismiss : recover;
        down(a, by);
        touch.move(f, 1, b, by);
        up(b, by);
        UCHECK(!pop());
        down(a, by);
        ++v.recovery_time;
        up(a, by);
        UCHECK(!pop());
        down(a, by);
        up(a, by);
        UCHECK(pop() && got.type == Cmd::ProjectRecover && got.a == int(a == recover));
    }
    projects->visible = false;

    Widget* page = make_setlist(root);
    page->rect = projects->rect;
    page->layout();
    v.setlist_count = 5;
    v.setlist_pos = v.setlist_at = 0;
    v.setlist_gen = 8;
    for (int i = 0; i < 5; ++i) std::strcpy(v.setlist_name[i], "Same");
    m.sv.menu_page = 4;
    m.sv.setlist_cursor = 1;
    page->update(f);
    const float sx = T.set_list_w + (th::W - T.set_list_w) * .25f;
    const float sy = page->rect.b() - T.set_btn_h * .5f;
    for (float y : {sy, sy - T.set_btn_h, sy - 2*T.set_btn_h}) {
        down(sx, y);
        ++m.sv.setlist_cursor;
        f.now += 1.;
        page->update(f);
        up(sx, y);
        UCHECK(!pop());
        down(sx, y);
        ++v.setlist_gen;
        f.now += 1.;
        page->update(f);
        up(sx, y);
        UCHECK(!pop());
    }
    down(sx, sy);
    touch.move(f, 1, 100, sy);
    f.now += 1.;
    page->update(f);
    up(sx, sy);
    UCHECK(!pop());
    down(sx, sy);
    f.now += 1.;
    page->update(f);
    up(sx, sy);
    UCHECK(pop() && got.type == Cmd::SetListRemove && got.a == 4);
    const float gy = sy - 2*T.set_btn_h;
    down(sx, gy);
    up(sx, gy);
    UCHECK(pop() && got.type == Cmd::SetListGo && got.a == 4 && got.b == 11);
    return uitest_result("test_ui_touch_targets");
}
