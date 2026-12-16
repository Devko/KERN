// Real pointer routing and IPC commands for the mixer's right pane.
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
    Widget* mixer = make_mixer(root);
    mixer->rect = {0, th::kMainY, th::W, th::kMainH};
    mixer->layout();
    Model& m = app.model();
    m.ev.version = kViewVersion;
    m.ev.track_count = 8;
    m.ev.mix_ref_valid = 1;
    bool alive = false;
    Frame f{gfx, nullptr, m, app.actions(), 5., .016f, &alive};
    PointerRouter touch;
    const auto show = [&](Mode mode, int subpage, int knobs = 0) {
        m.sv.peek = m.sv.mode = mode;
        m.sv.mixer_page = uint8_t(subpage);
        m.sv.knob_page = uint8_t(knobs);
        mixer->update(f);
    };
    const auto tap = [&](float x, float y) {
        touch.down(f, &root, 1, x, y);
        touch.up(f, 1, x, y);
    };
    const auto refs = [&](int expect = -1) {
        int n = 0;
        Command received{};
        while (shm.ui_to_engine.pop(received)) {
            if (received.type != Cmd::MixReference) continue;
            if (expect >= 0) UCHECK(received.a == expect);
            ++n;
        }
        return n;
    };
    constexpr float head_x = 1000, button_x = 1100, recall_all = 330, close = 450;
    const float head = th::kMainY + 24;
    for (int knobs : {0, 11}) {
        show(Mode::Master, 0, knobs);
        tap(head_x, head);
        tap(button_x, recall_all);
        UCHECK(refs() == 0);
    }
    show(Mode::Mixer, 6);
    tap(head_x, head);
    tap(button_x, recall_all);
    UCHECK(refs() == 0);
    show(Mode::Mixer, 0);
    tap(head_x, head);
    tap(button_x, recall_all);
    UCHECK(refs(2) == 1);
    show(Mode::Master, 0);
    tap(button_x, recall_all);
    UCHECK(refs() == 0);
    show(Mode::Mixer, 0);
    tap(button_x, recall_all);
    UCHECK(refs() == 0);
    tap(head_x, head);
    touch.down(f, &root, 1, button_x, recall_all);
    touch.up(f, 1, button_x, close);
    UCHECK(refs() == 0);
    tap(button_x, recall_all);
    UCHECK(refs(2) == 1);
    return uitest_result("test_ui_mixer_monitor");
}
