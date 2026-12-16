#include "tests/ui_check.hpp"
#include "ui/app/app.hpp"
#include "ui/app/theme.hpp"
using namespace kern;
using namespace kern::ui;

int main() {
    theme_apply(theme_defaults());
    static ShmLayout shm{};
    Link link;
    link.attach_local(&shm);
    Gfx gfx;
    App app(gfx, link, false);
    Widget root;
    root.rect = {0, 0, th::W, th::H};
    auto* sheet = make_quant_sheet(root);
    sheet->rect = root.rect;
    Model& m = app.model();
    m.ev.track_count = 8;
    m.ev.selected_track = 4;
    m.sv.held_steps_track = 4;
    m.sv.held_steps64 = (1ull << 63) | (1ull << 32) | 2;
    bool active = false;
    Frame f{gfx, nullptr, m, app.actions(), 5., .016f, &active};
    PointerRouter touch;
    auto tap = [&](float x, float y) {
        touch.down(f, &root, 1, x, y);
        touch.up(f, 1, x, y);
    };
    Command c{};
    tap(780, 232);  // CREATE
    tap(640, 300);  // next source
    tap(880, 300);  // groove strength
    tap(400, 372);
    UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::MusicCreate && c.track == 4 &&
           c.param == kMusicGroove && c.a == 1 && c.step == 25);
    tap(640, 372);
    UCHECK(shm.ui_to_engine.pop(c) && c.param == kMusicBass && c.a == 1);
    tap(880, 372);
    UCHECK(shm.ui_to_engine.pop(c) && c.param == kMusicPhrase);
    tap(880, 444);
    UCHECK(shm.ui_to_engine.pop(c) && c.param == kMusicVary && c.a == 2 && c.b == 65536 && c.f == 32768 && c.step == 3);
    tap(400, 516);
    UCHECK(shm.ui_to_engine.pop(c) && c.param == kMusicBefore);
    tap(640, 516);
    UCHECK(shm.ui_to_engine.pop(c) && c.param == kMusicAfter);
    tap(880, 516);
    UCHECK(shm.ui_to_engine.pop(c) && c.param == kMusicCopyGroove && c.track == 4);
    tap(400, 372);
    UCHECK(shm.ui_to_engine.pop(c) && c.param == kMusicGroove && c.a == 255);
    touch.down(f, &root, 1, 400, 372);
    m.ev.selected_track = 3;
    touch.up(f, 1, 400, 372);
    UCHECK(!shm.ui_to_engine.pop(c));
    tap(780, 232);  // return to QUANTIZE
    tap(910, 315);
    UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Quantize);
    return uitest_result("test_ui_create");
}
