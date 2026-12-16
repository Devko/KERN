// KERN UI: the status chips' row (status_chips.hpp): over the main area's top right, right to left.
// No touch: a finger goes to the page under it.
#include <algorithm>
#include <cmath>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/status_chips.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

class StatusChips : public Widget {
public:
    void update(Frame& f) override {
        const Model& m = f.m;
        // The export worker: a finish is shown for a few seconds.
        const uint8_t st = m.engine && m.ev.version >= 51 ? m.ev.ex_state : 0;
        if (st != last_state_) {
            if (last_state_ == 1 && st >= 2) { ex_.state = st; ex_t_ = f.now; ex_.since = 0.f; }
            last_state_ = st;
        }
        if (ex_.since >= 0.f) {
            ex_.since = float(f.now - ex_t_);
            if (ex_.since >= kExportShowFailed) ex_.since = -1.f;
            else f.keep_alive();
        }
        // The engine reacts to single peaks. A recommendation needs sustained
        // load so a scheduler hiccup cannot cover the controls for seconds.
        const float load = m.online ? std::clamp(m.ev.cpu_load, 0.f, 1.f) : 0.f;
        average_ += (load - average_) * std::clamp(float(f.dt) * 5.f, 0.f, .25f);
        n_ = m.engine ? status_chips(m.ev, f.act.app().page() == Page::Mixer, ex_, chips_,
                                      average_ >= .80f, m.sv.peek == Mode::Menu) : 0;
        if (n_) f.keep_alive();   // the amber ones pulse, the CLIP chip flashes
    }

    void draw(Frame& f) override {
        if (!n_) return;
        Gfx& g = f.g;
        const float U = T.grid_unit, h = T.status_chip_h;
        const double now = f.now;
        float x = rect.r() - T.status_chip_gap, y = rect.y + T.status_chip_gap;
        for (int i = 0; i < n_; ++i) {
            const Chip& c = chips_[i];
            const float w = g.measure(kSansBold, T.fs11, c.text) + 3 * U;
            if (x - w < rect.x + rect.w * .5f && x < rect.r() - T.status_chip_gap - 1) {   // a second row
                x = rect.r() - T.status_chip_gap;
                y += h + T.status_chip_gap * .5f;
            }
            x -= w;
            if (c.tone == ChipTone::Clip) {   // LV42: red, flashing between a filled and a framed chip
                const bool lit = std::fmod(now * T.clip_flash_hz, 1.0) < 0.5;
                g.rect(x, y, w, h, lit ? hex(T.clip) : hex(T.bg));
                g.frame(x, y, w, h, T.rule_w, hex(T.clip));
                g.text(x + w * .5f, y + h * .5f + .5f, kSansBold, T.fs11, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, lit ? hex(T.ink) : hex(T.clip), c.text);
                x -= T.status_chip_gap;
                continue;
            }
            const bool on = c.tone == ChipTone::On;
            const NVGcolor line = hex(c.tone == ChipTone::Alert ? T.rec : c.tone == ChipTone::Pending ? T.queue : T.rule);
            g.rect(x, y, w, h, hex(T.bg));
            if (on) g.reversed(x, y, w, h);
            g.frame(x, y, w, h, T.rule_w, line);
            const float pulse = c.tone == ChipTone::Pending ? 0.6f + 0.4f * float(0.5 + 0.5 * std::sin(now * 5.0)) : 1.f;
            const NVGcolor tc = on ? hex(T.ink) : c.tone == ChipTone::Alert ? hex(T.rec) : c.tone == ChipTone::Pending ? hex(T.queue, pulse) : hex(T.text2);
            g.text(x + w * .5f, y + h * .5f + .5f, kSansBold, T.fs11, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, tc, c.text);
            if (c.run >= 0.f) g.rect(x + 1, y + h - 3, (w - 2) * std::clamp(c.run, 0.f, 1.f), 2, hex(T.queue));
            x -= T.status_chip_gap;
        }
    }

private:
    float average_ = 0.f;
    Chip chips_[kMaxChips];
    int n_ = 0;
    ExportMemo ex_;
    uint8_t last_state_ = 0;
    double ex_t_ = 0;
};

}  // namespace

Widget* make_status_chips(Widget& parent) { return parent.add<StatusChips>(); }

}  // namespace kern::ui
