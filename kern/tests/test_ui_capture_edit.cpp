// CAPTURE and SAMPLE EDIT pointer routing through the normal screen command ring.
#include <cstring>

#include "core/params.hpp"
#include "core/sample_edit.hpp"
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
    const float take_y = pane.y + T.snd_head_h + 55 * u;
    v.selected_track = 5;
    tap(100, take_y);
    Command c = receive();
    UCHECK(c.type == Cmd::Resample && c.a == 1 && c.track == 5);
    tap(th::W * .41f, take_y);
    c = receive();
    UCHECK(c.type == Cmd::Resample && c.param == kResampleInstrument && c.a == 1 && c.track == 5);
    v.rs_track = 5;
    v.selected_track = 2;
    v.rs_state = 2;
    v.rs_start = kResampleBar;
    tap(100, take_y);
    c = receive();
    UCHECK(c.type == Cmd::Resample && c.a == 1 && c.track == 5);
    tap(100, take_y);
    c = receive();
    UCHECK(c.type == Cmd::Resample && c.a == 1 && c.track == 5);
    v.rs_state = 3;
    tap(100, take_y);
    empty();

    capture->visible = false;
    edit->visible = true;
    v.selected_track = v.sample_track = 0;
    v.tracks[0].machine = uint8_t(MachineId::Sampler);
    v.sample_nzones = 1;
    v.sample_zone_loaded[0] = 1;
    v.smp_frames = 44100;
    std::strcpy(v.sample_zone_name[0], "tone.wav");
    std::strcpy(v.params[2].name, "MODE");
    std::strcpy(v.params[4].name, "START");
    std::strcpy(v.params[5].name, "LENGTH");
    v.params[4].base = .25f;
    v.params[5].base = .5f;
    const float start = pane.x + 4 * u + float(kSmpWaveCols);
    const float wave_y = pane.y + 20 * u;
    const float apply_x = pane.x + 4 * u + 3.5f * kSmpWaveCols;
    const float apply_y = pane.y + 70 * u;
    const auto drag_start = [&] {
        touch.down(f, &root, 1, start, wave_y);
        touch.move(f, 1, start + 40, wave_y);
        touch.up(f, 1, start + 40, wave_y);
    };
    v.params[2].base = .5f;   // SLICE
    v.sample_trim_status = kSampleTrimSlice;
    drag_start();
    empty();
    tap(apply_x, apply_y);
    empty();
    v.params[2].base = 1.f;   // MULTI with multiple zones
    v.sample_nzones = 2;
    v.sample_trim_status = kSampleTrimZones;
    drag_start();
    empty();
    tap(apply_x, apply_y);
    empty();
    v.sample_nzones = 1;      // MULTI with one zone is safe to trim
    v.sample_trim_status = kSampleTrimReady;
    drag_start();
    c = receive();
    UCHECK(c.type == Cmd::SetParam && c.param == 4 && c.track == 0);
    c = receive();
    UCHECK(c.type == Cmd::SetParam && c.param == 5 && c.track == 0 && c.step == 1);
    tap(apply_x, apply_y);
    UCHECK(receive().type == Cmd::SampleEdit);

    touch.down(f, &root, 1, start, wave_y);
    touch.move(f, 1, start + 40, wave_y);
    v.selected_track = 1;
    touch.up(f, 1, start + 40, wave_y);
    empty();
    v.selected_track = 0;

    v.ed_op = uint8_t(SampleEditOp::Chop);
    tap(th::W * .68f, pane.y + 3 * u);
    c = receive();
    UCHECK(c.type == Cmd::SampleEdit && c.param == kEdSliceKit);
    tap(th::W * .9f, pane.y + 3 * u);
    c = receive();
    UCHECK(c.type == Cmd::SampleEdit && c.param == kEdSliceRemix);
    v.sample_busy = 1;
    tap(th::W * .9f, pane.y + 3 * u);
    empty();
    v.sample_busy = 0;
    v.ed_op = uint8_t(SampleEditOp::Normalise);
    drag_start();
    empty();
    tap(apply_x, apply_y);
    UCHECK(receive().type == Cmd::SampleEdit);
    v.sample_zone_loaded[0] = 0;
    v.smp_frames = 0;
    tap(apply_x, apply_y);
    empty();
    return uitest_result("test_ui_capture_edit");
}
