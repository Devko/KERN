#include "tests/ui_check.hpp"
#include "ui/app/app.hpp"
#include "ui/app/project_earlier.hpp"
#include "ui/app/theme.hpp"

using namespace kern;
using namespace kern::ui;

static void touch_earlier_saves() {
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
    Widget* projects = make_projects(root);
    projects->rect = {0, th::kMainY + T.menu_tabs_h, th::W, th::kMainH - T.menu_tabs_h};
    projects->layout();
    Model& m = app.model();
    m.ev.version = kViewVersion;
    m.ev.proj_count = 1;
    m.ev.proj_gen = 9;
    m.ev.proj_current = 0;
    m.ev.project_dirty = 1;
    std::strcpy(m.ev.proj[0].name, "First");
    bool active = false;
    Frame f{gfx, nullptr, m, app.actions(), 5., .016f, &active};
    projects->update(f);
    PointerRouter touch;
    const auto tap = [&](float x, float y) {
        touch.down(f, &root, 1, x, y);
        touch.up(f, 1, x, y);
    };
    tap(T.proj_list_w + (th::W - T.proj_list_w) * .25f, projects->rect.b() - T.proj_btn_h * .5f);
    Command received{};
    ControlEvent touch_open{};
    // The KERN logo pins PROJECTS without entering MENU. Acquire the panel first.
    UCHECK(shm.ui_controls.pop(touch_open) && touch_open.control == Control::Menu && touch_open.kind == EventKind::Press);
    UCHECK(shm.ui_controls.pop(touch_open) && touch_open.control == Control::Menu && touch_open.kind == EventKind::Release);
    UCHECK(shm.ui_controls.pop(touch_open) && touch_open.kind == EventKind::Position && touch_open.pad_ == 0 && touch_open.value == 9);
    UCHECK(!shm.ui_to_engine.pop(received));
    m.sv.peek = Mode::Menu;
    std::strcpy(m.sv.project_earlier_name, "First");
    m.ev.project_earlier.generation = 1;
    m.ev.project_earlier.count = 1;
    std::strcpy(m.ev.project_earlier.name, "First");
    m.ev.project_earlier.entry[0] = {1740000000, 512};
    projects->update(f);
    const float open_x = th::W - 88;
    const float open_y = projects->rect.y + T.proj_top_h + 178;
    tap(open_x, open_y);
    UCHECK(!shm.ui_to_engine.pop(received));
    tap(open_x, open_y);
    for (int i = 0; i < 2; ++i)
        UCHECK(shm.ui_controls.pop(touch_open) && touch_open.control == Control::ScreenHistory &&
               touch_open.pad_ == 128 && touch_open.value == 1);
    UCHECK(!shm.ui_to_engine.pop(received));

    const float top = projects->rect.y + T.proj_top_h;
    tap(th::W - 84, top + 90);
    UCHECK(shm.ui_controls.pop(touch_open) && touch_open.pad_ == kHistoryStageTab);
    m.sv.project_stage_active = 1;
    m.ev.project_stage.generation = 41;
    m.ev.project_stage.count = 6;
    projects->update(f);
    tap(th::W - 156, top + 178);
    UCHECK(shm.ui_controls.pop(touch_open) && touch_open.pad_ == kHistoryStageOpen && touch_open.value == 41);
    touch.down(f, &root, 1, th::W - 60, top + 178);
    ++m.ev.project_stage.generation;
    touch.up(f, 1, th::W - 60, top + 178);
    UCHECK(!shm.ui_controls.pop(touch_open)); // stale discard press cannot select the replacement row
    tap(th::W - 60, top + 178);
    UCHECK(shm.ui_controls.pop(touch_open) && touch_open.pad_ == kHistoryStageDiscard && touch_open.value == 42);
    tap(th::W - 54, top + 514);
    tap(th::W - 156, top + 178);
    UCHECK(shm.ui_controls.pop(touch_open) && touch_open.pad_ == kHistoryStageOpen + 5);
    UCHECK(!shm.ui_to_engine.pop(received));
}

int main() {
    EngineView ev{};
    ev.proj_count = 2;
    ev.proj_gen = 10;
    std::strcpy(ev.proj[0].name, "First");
    std::strcpy(ev.proj[1].name, "Earlier versions");
    char target[48];
    std::strcpy(ev.project_name, "First");
    project_target(target, sizeof target, ev, 1, false);
    UCHECK(!std::strcmp(target, "OPEN / First"));
    project_target(target, sizeof target, ev, 1, true);
    UCHECK(!std::strcmp(target, "ON CARD / Earlier versions"));
    project_target(target, sizeof target, ev, -1, true);
    UCHECK(!target[0]);
    ev.project_name[0] = 0;
    project_target(target, sizeof target, ev, -1, false);
    UCHECK(!std::strcmp(target, "OPEN / UNTITLED"));
    ev.project_earlier.generation = 21;
    ev.project_earlier.count = 2;
    std::strcpy(ev.project_earlier.name, ev.proj[1].name);
    EarlierSaves browser;
    const Command list = browser.request(ev, 1);
    UCHECK(list.type == Cmd::ProjectEarlier && list.a == 1 && list.b == 10);
    UCHECK(browser.active() && !browser.ready(ev));
    ev.project_earlier.generation = 22;
    std::strcpy(ev.project_earlier.name, ev.proj[0].name);
    UCHECK(!browser.ready(ev));
    std::strcpy(ev.project_earlier.name, ev.proj[1].name);
    UCHECK(browser.ready(ev) && browser.count(ev) == 2);
    ev.project_earlier.entry[0] = {1740000000, 1572864};
    ev.project_earlier.entry[1] = {1739900000, 1920};
    char size[24];
    earlier_size(size, sizeof size, ev.project_earlier.entry[0].bytes);
    UCHECK(!std::strcmp(size, "1.5 MiB"));
    earlier_size(size, sizeof size, ev.project_earlier.entry[1].bytes);
    UCHECK(!std::strcmp(size, "1.9 KiB"));
    char date[32];
    earlier_date(date, sizeof date, ev.project_earlier.entry[0].modified);
    UCHECK(std::strstr(date, "2025-02-") && std::strchr(date, ':') != std::strrchr(date, ':'));
    ev.project_dirty = 1;
    Command copy{};
    UCHECK(!browser.open_save(ev, 1, 21, 1., copy));   // stale press
    UCHECK(!browser.open_save(ev, 2, 22, 1., copy));   // missing row
    UCHECK(!browser.open_save(ev, 1, 22, 1., copy) && browser.confirming(ev, 1, 1.));
    UCHECK(!browser.confirming(ev, 0, 1.));
    ev.project_earlier.generation = 23;                  // another save refreshed the visible list
    UCHECK(!browser.confirming(ev, 1, 2.));
    UCHECK(!browser.open_save(ev, 1, 23, 2., copy));
    UCHECK(!browser.confirming(ev, 1, 5.1));
    UCHECK(!browser.open_save(ev, 1, 23, 5.1, copy));
    ev.proj_queued = 2;
    UCHECK(!browser.open_save(ev, 1, 23, 5.2, copy));
    ev.proj_queued = 0;
    UCHECK(browser.open_save(ev, 1, 23, 5.3, copy));
    UCHECK(copy.type == Cmd::ProjectEarlierOpen && copy.a == 1 && copy.b == 23);
    browser.close();
    UCHECK(!browser.active() && !browser.ready(ev));
    touch_earlier_saves();
    return uitest_result("test_ui_projects");
}
