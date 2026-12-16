#include "tests/ui_check.hpp"
#include "ui/app/app.hpp"
#include "ui/app/theme.hpp"
#include "core/sample_edit.hpp"
#include "core/params.hpp"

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
    Widget* sheet = make_sample_edit(root);
    sheet->rect = {0, th::kMainY, th::W, th::kMainH};
    sheet->layout();
    Model& m = app.model();
    auto& v = m.ev;
    v.version = kViewVersion;
    v.track_count = 1;
    v.selected_track = v.sample_track = 0;
    v.tracks[0].machine = uint8_t(MachineId::Sampler);
    v.sample_nzones = v.sample_zone_loaded[0] = 1;
    v.smp_frames = 48000;
    v.sample_trim_status = kSampleTrimReady;
    bool active = false;
    Frame f{gfx, nullptr, m, app.actions(), 5., .016f, &active};
    PointerRouter touch;
    Command c{};
    auto tap = [&](float x, float row) {
        const float y = th::kMainY + T.grid_unit * row;
        touch.down(f, &root, 1, x, y);
        touch.up(f, 1, x, y);
        return shm.ui_to_engine.pop(c) && c.type == Cmd::SampleEdit;
    };
    v.ed_op = uint8_t(SampleEditOp::Chop);
    UCHECK(tap(740, 72) && c.param == kEdPreview);
    v.ed_points = 1;
    v.ed_token = 15;
    UCHECK(tap(640, 20) && c.param == kEdListen && c.b == 15 && c.f == .5f);
    touch.down(f, &root, 1, 640, th::kMainY + T.grid_unit * 20);
    ++v.ed_token;
    touch.up(f, 1, 640, th::kMainY + T.grid_unit * 20);
    UCHECK(!shm.ui_to_engine.pop(c));
    --v.ed_token;
    v.ed_points = 0;
    v.ed_op = uint8_t(SampleEditOp::Trim);
    UCHECK(tap(150, 62) && c.param == kEdPreview);
    v.ed_loop_end = 32000;
    UCHECK(tap(540, 62) && c.param == kEdUseLoop && c.b == 15);
    v.ed_loop_end = 0;
    v.ed_op = uint8_t(SampleEditOp::Bpm);
    v.ed_beats = 4;
    UCHECK(!tap(150, 62));
    v.tracks[0].machine = uint8_t(MachineId::Loop);
    UCHECK(tap(150, 62) && c.param == kEdUseBpm && c.b == 15);
    v.sample_busy = 1;
    UCHECK(!tap(150, 62));
    return uitest_result("test_ui_sample_proposals");
}
