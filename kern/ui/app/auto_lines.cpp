// KERN UI: the song automation lines (SQ14a, docs/concept/27-song-automation.md).
//
// The lines sit under the chain's blocks, in the table's place (the AUTOMATION tab in the legend row
// switches, PATTERNS goes back): a slot's stretch of a line is exactly as wide as its block, so a
// point reads against the slot above it. The grammar of the panel look: one ink, the line a hairline
// and its points small squares; the reversed cell is the focused line and the engaged AUTO REC key;
// amber is a hand that holds a line (BACK TO SONG gives it back); the one red is the record lamp;
// crop marks (Gfx::hand) frame the line the hand holds.
//
// Touch: a tap on empty lane adds a point there (snapped to 1/32 of a slot), a drag moves a point,
// a second tap on a point removes it. AUTO REC arms the recording of a knob moved while the chain
// plays (the engine writes the line; the screen shows it grow). CLEAR ALL asks twice.
//
// A point drag sends one kSongAutoMove on release: one undo step.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "core/song.hpp"
#include "ui/app/auto_lines.hpp"
#include "ui/app/auto_logic.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/song_return_ui.hpp"
#include "ui/app/theme.hpp"
#include "personalities/step/song_view.hpp"

namespace kern::ui {
namespace {

using namespace autoline;

inline NVGcolor ink(float a = 1.f) { return hex(T.text, a); }
inline NVGcolor ink2(float a = 1.f) { return hex(T.text2, a); }
inline NVGcolor ink3(float a = 1.f) { return hex(T.text3, a); }
inline NVGcolor ink4(float a = 1.f) { return hex(T.faint, a); }
inline NVGcolor amber() { return hex(T.queue); }
inline float U() { return T.grid_unit; }

class AutoLines : public Widget {
public:
    explicit AutoLines(const float* scroll_x) : scroll_(scroll_x) {}
    bool on() const { return on_; }
    void place(float row_x, float pitch) { row_x_ = row_x; pitch_ = pitch; }

    float head_h() const { return T.chain_legend_h; }
    float chip_h() const { return 5 * U(); }
    Rect tab() const { return {rect.r() - 160, rect.y, 160, head_h()}; }
    Rect key(int k) const {   // 0 AUTO REC, 1 CLEAR ALL, 2 BACK TO SONG
        static constexpr float x[3] = {4, 8, 12};
        static constexpr float w[3] = {4, 4, 6};
        return {rect.x + x[k] * T.grid_module * .5f, rect.y, w[k] * T.grid_module * .5f, head_h()};
    }
    Rect chip(int i) const {   // 0..7 lines, then the + cell (i == nlines)
        const float w = std::floor((rect.w - T.grid_module) / 8.f);
        return {rect.x + float(i) * w, rect.y + head_h(), i < 8 ? w : T.grid_module, chip_h()};
    }
    Rect plus(int n) const { return {rect.x + float(n) * std::floor((rect.w - T.grid_module) / 8.f), rect.y + head_h(), T.grid_module, chip_h()}; }
    Rect lane() const { return {rect.x, rect.y + head_h() + chip_h(), rect.w, rect.h - head_h() - chip_h()}; }
    Rect plot() const { const Rect l = lane(); return {l.x, l.y + 3 * U(), l.w, l.h - 5 * U()}; }
    float y_of(float v) const { const Rect p = plot(); return p.b() - v * p.h; }
    float x0() const { return row_x_ - *scroll_ * pitch_; }
    Rect picker_cell(int t) const {
        const Rect l = lane();
        const float cw = l.w / 9.f, ch = std::floor(l.h / 2.f);
        return {l.x + float(t % 9) * cw, l.y + float(t / 9) * ch, cw, ch};
    }

    bool hit_test(float x, float y) const override {
        if (!on_) return tab().contains(x, y);
        return rect.contains(x, y);
    }
    bool hittable() const override { return true; }

    static bool lines_ok(const Model& m) { return panel_look() && m.ev.version >= 59; }

    int target_of_line(const EngineView& v, int k) const { return v.auto_target[k] ? v.auto_target[k] - 1 : -1; }
    int nlines(const EngineView& v) const {
        int n = 0;
        for (int k = 0; k < kAutoViewLines; ++k) if (v.auto_target[k]) ++n;
        return n;
    }
    // The used lines in the order of the view.
    int nth_line(const EngineView& v, int i) const {
        for (int k = 0; k < kAutoViewLines; ++k) if (v.auto_target[k] && i-- == 0) return k;
        return -1;
    }

    void update(Frame& f) override {
        const Model& m = f.m;
        if (!lines_ok(m)) { on_ = false; return; }
        const EngineView& v = m.ev;
        // The focus: a target; the first line when none is picked or the picked one is gone and empty.
        if (sel_ < 0 || (line_of(v, sel_) < 0 && !picked_)) {
            const int k = nth_line(v, 0);
            sel_ = k >= 0 ? target_of_line(v, k) : 0;
        }
        if (on_ && (v.song_flags & (kSongFlagAutoRec | kSongFlagAutoArmed))) f.keep_alive();
        if (on_ && v.playing) f.keep_alive();
        if (clear_t_ > 0 && f.now - clear_t_ > 2.0) clear_t_ = 0;
        if (drag_ >= 0) f.keep_alive();
    }

    // The playhead in slot units; -1 when the chain is not playing.
    float playhead(const Model& m) const {
        const EngineView& v = m.ev;
        if (!v.playing || !v.chain_on || v.chain_pos == 255 || v.chain_pos >= v.chain_len) return -1.f;
        int play = 1, of = 1;
        song_view::slot_play(v, play, of);
        const int L = std::max(1, m.cycle_len());
        const float cyc = float(m.cycle_pos() / double(L));
        return float(v.chain_pos) + (float(play - 1) + cyc) / float(of);
    }

    void draw(Frame& f) override {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        if (!lines_ok(m)) return;
        const EngineView& v = m.ev;
        const float u = U();
        if (!on_) {   // only the tab
            const Rect t = tab();
            g.rect(t.x, t.y, t.w, t.h, hex(T.bg));
            g.ruled_cell(t.x, t.y, t.w, t.h);
            const bool any = nlines(v) > 0;
            g.legend(t.cx(), t.cy() - T.fs_legend * T.cap_h * .5f, "AUTOMATION", any ? ink2() : ink3(), NVG_ALIGN_CENTER);
            if (any) g.rect(t.r() - 2 * u, t.cy() - u * .25f, u * .5f, u * .5f, ink3());
            return;
        }
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg));
        draw_head(f);
        draw_chips(f);
        draw_lane(f);
        (void)vg;
    }

    void draw_head(Frame& f) {
        Gfx& g = f.g;
        const EngineView& v = f.m.ev;
        const float u = U();
        const float ly = rect.y + u + 2;
        g.hrule(rect.x, rect.y, rect.w);
        g.legend(rect.x + 2 * u, ly, "AUTOMATION", ink2());
        // AUTO REC: the reversed cell while armed, the lamp red while a move is written.
        const bool armed = (v.song_flags & kSongFlagAutoArmed) != 0, rec = (v.song_flags & kSongFlagAutoRec) != 0;
        const Rect r = key(0);
        g.ruled_cell(r.x, r.y, r.w, r.h);
        if (armed || rec) g.pending(r.x + 1, r.y + 1, r.w - 1, r.h - 1);
        g.rec_lamp(r.x + 2 * u, r.cy(), rec, armed || rec ? 1.f : .5f);
        g.legend(r.x + 4 * u, r.cy() - T.fs_legend * T.cap_h * .5f, "AUTO REC", armed || rec ? ink() : ink2());
        // CLEAR ALL: two taps.
        const Rect c = key(1);
        g.ruled_cell(c.x, c.y, c.w, c.h);
        if (clear_t_ > 0) {
            g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
            g.legend(c.cx(), c.cy() - T.fs_legend * T.cap_h * .5f, "SURE?", Gfx::rev_ink(ink(), 1.f), NVG_ALIGN_CENTER);
        } else {
            g.legend(c.cx(), c.cy() - T.fs_legend * T.cap_h * .5f, "CLEAR ALL", nlines(v) ? ink2() : ink4(), NVG_ALIGN_CENTER);
        }
        // The automation tab keeps the same return action as the CHAIN and PERFORM summaries.
        const Rect b = key(2);
        const bool wait = song_return::waiting(v);
        g.ruled_cell(b.x, b.y, b.w, b.h);
        if (wait) g.pending(b.x + 1, b.y + 1, b.w - 1, b.h - 1);
        g.legend(b.cx(), b.cy() - T.fs_legend * T.cap_h * .5f, wait ? "CANCEL RETURN" : "BACK TO SONG",
                 song_return::available(v) ? ink() : ink4(), NVG_ALIGN_CENTER);
        g.legend(key(2).r() + 2 * u, ly, "TAP: POINT  \xC2\xB7  DRAG: MOVE  \xC2\xB7  TAP A POINT: REMOVE", ink3());
        // The tab: back to the patterns.
        const Rect t = tab();
        g.ruled_cell(t.x, t.y, t.w, t.h);
        g.legend(t.cx(), t.cy() - T.fs_legend * T.cap_h * .5f, "PATTERNS", ink2(), NVG_ALIGN_CENTER);
        g.hrule(rect.x, rect.y + head_h() - 1, rect.w);
    }

    // A sparkline of a line over the whole chain, in `r` (the chip's lower part).
    void spark(Gfx& g, const EngineView& v, int k, const Rect& r, NVGcolor c) {
        const int n = v.auto_n[k], len = std::max(1, int(v.chain_len));
        if (n < 1) return;
        const AutoPointView* pt = v.auto_pt[k];
        const int cols = std::max(2, int(r.w));
        float py = 0;
        for (int i = 0; i < cols; ++i) {
            const int kk = int(float(i) / float(cols - 1) * float(len * kPos - 1));
            const float y = line_at(pt, n, kk);
            if (y < 0) { py = -1; continue; }
            const float yy = r.b() - y * r.h;
            g.rect(r.x + float(i), std::min(yy, py >= 0 ? r.b() - py * r.h : yy), 1.f, std::max(1.f, py >= 0 ? std::fabs(yy - (r.b() - py * r.h)) : 1.f), c);
            py = y;
        }
    }

    void draw_chips(Frame& f) {
        Gfx& g = f.g;
        const EngineView& v = f.m.ev;
        const float u = U();
        const int n = nlines(v);
        g.hrule(rect.x, rect.y + head_h() + chip_h() - 1, rect.w);
        for (int i = 0; i < 8; ++i) {
            const Rect c = chip(i);
            g.vrule(c.x, c.y, c.h, hex(T.rule_faint));
            const int k = i < n ? nth_line(v, i) : -1;
            // The picked target without points yet takes the next chip.
            const bool pend = k < 0 && i == n && sel_ >= 0 && line_of(v, sel_) < 0 && picked_;
            if (k < 0 && !pend) continue;
            const int tg = k >= 0 ? target_of_line(v, k) : sel_;
            const bool focus = tg == sel_;
            const bool held = (v.auto_held >> tg) & 1u;
            char nm[24];
            target_name(tg, nm, sizeof nm);
            if (focus) g.reversed(c.x + 1, c.y, c.w - 1, c.h - 1);
            const NVGcolor tc = Gfx::rev_ink(ink(), focus ? 1.f : 0.f), t3 = Gfx::rev_ink(ink3(), focus ? 1.f : 0.f);
            g.text_cap(c.x + 2 * u, c.y + u + 2, kSansBold, T.fs13, NVG_ALIGN_LEFT, tc, nm);
            if (k >= 0) {
                char cnt[16];
                std::snprintf(cnt, sizeof cnt, "%d", v.auto_n[k]);
                g.text_cap(c.r() - 2 * u, c.y + u + 2, kMono, T.fs11, NVG_ALIGN_RIGHT, t3, cnt);
                spark(g, v, k, {c.x + 2 * u, c.y + 3 * u, c.w - 4 * u, u * 1.5f}, tc);
            } else {
                g.text_cap(c.x + 2 * u, c.y + 3 * u, kMono, T.fs11, NVG_ALIGN_LEFT, t3, "NO POINTS");
            }
            if (held) g.hand(c.x + 1, c.y + 1, c.w - 1, c.h - 1, 1.f, -u, T.hand_arm, amber());
        }
        // The + cell.
        const Rect p = plus(8);   // after the eighth chip: the lane picker's key sits at the row's end
        g.vrule(p.x, p.y, p.h, hex(T.rule_faint));
        g.ruled_cell(p.x, p.y, p.w, p.h, 0);
        g.legend(p.cx(), p.cy() - T.fs_legend * T.cap_h * .5f, picker_ ? "CLOSE" : "+ LINE", n >= kAutoViewLines ? ink4() : ink2(), NVG_ALIGN_CENTER);
    }

    void draw_lane(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const EngineView& v = m.ev;
        const float u = U();
        const Rect l = lane(), pl = plot();
        if (picker_) {
            for (int t = 0; t < kTargets; ++t) {
                const Rect c = picker_cell(t);
                g.ruled_cell(c.x, c.y, c.w, c.h);
                char nm[24];
                target_name(t, nm, sizeof nm);
                const bool used = line_of(v, t) >= 0;
                g.text_cap(c.x + 2 * u, c.y + 2 * u, kSansBold, T.fs15, NVG_ALIGN_LEFT, used ? ink3() : ink(), nm);
                g.legend(c.x + 2 * u, c.y + 5 * u, t < 8 ? "MACRO" : "MASTER", ink3());
                if (used) g.rect(c.r() - 3 * u, c.y + 2 * u, u * .5f, u * .5f, ink3());
            }
            g.legend(l.x + 2 * u, l.b() - 3 * u, "PICK THE KNOB THE LINE MOVES", ink3());
            return;
        }
        // Slot columns: number, pattern letter, the pattern's colour; the rules are the blocks' own.
        const int len = std::min<int>(v.chain_len, kChainLen);
        const float xs = x0();
        const int k = line_of(v, sel_);
        nvgSave(vg);
        nvgScissor(vg, l.x, l.y, l.w, l.h);
        for (int i = 0; i < len; ++i) {
            const float bx = xs + float(i) * pitch_;
            if (bx + pitch_ < l.x || bx > l.r()) continue;
            g.vrule(bx, l.y, l.h, hex(T.rule_faint));
            char nb[16], lb[16];
            std::snprintf(nb, sizeof nb, "%02d", i + 1);
            const int p = pattern_slot(v.chain[i]);
            pattern_label(lb, sizeof lb, p);
            const bool cur = v.playing && v.chain_pos == i;
            g.text_cap(bx + 2 * u, l.y + u, kMono, T.fs11, NVG_ALIGN_LEFT, cur ? ink() : ink3(), nb);
            g.text_cap(bx + 6 * u, l.y + u, kMono, T.fs11, NVG_ALIGN_LEFT, ink2(), lb);
            g.rect(bx + pitch_ - 3 * u, l.y + u, u, u, pattern_col(m, p, 1.f));
            // Quarter marks: where a point snaps.
            for (int q = 1; q < 4; ++q) g.rect(Gfx::snap(bx + pitch_ * float(q) / 4.f), pl.b(), T.rule_w, u * (q == 2 ? 1.f : .5f), ink4());
        }
        // The value grid: 0 / 50 / 100 %.
        for (const float vv : {0.f, .5f, 1.f}) {
            g.hrule(l.x, Gfx::snap(y_of(vv)), l.w, hex(T.rule_faint));
            char s[8];
            std::snprintf(s, sizeof s, "%d", int(vv * 100));
            g.text(l.x + 2, y_of(vv) - 2, kMono, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_BOTTOM, ink4(), s);
        }
        g.hrule(l.x, l.b() - 1, l.w, hex(T.rule));
        if (len < 1) {
            g.legend(l.x + 2 * u, l.cy(), "NO SONG: BUILD A CHAIN FIRST", ink3());
            nvgRestore(vg);
            return;
        }
        const bool held = (v.auto_held >> sel_) & 1u;
        const NVGcolor lc = held ? amber() : ink();
        if (k >= 0 && v.auto_n[k] > 0) {
            const AutoPointView* pt = v.auto_pt[k];
            const int n = v.auto_n[k];
            // The polyline: straight between points, the last value held to the chain's end.
            float lx = 0, ly = 0;
            bool have = false;
            auto seg = [&](float x1, float y1) {
                if (have) g.line(lx, ly, x1, y1, T.rule_w * 2, lc);
                lx = x1; ly = y1; have = true;
            };
            for (int i = 0; i < n; ++i) {
                float px = x_of(key_of(pt[i]), xs, pitch_), py = y_of(value_of(pt[i]));
                if (i == drag_) { px = x_of(drag_key_, xs, pitch_); py = y_of(drag_v_); }
                seg(px, py);
            }
            const float ex = x_of(len * kPos, xs, pitch_);
            if (ex > lx) g.line(lx, ly, ex, ly, T.rule_w, ink3());   // held to the end
            // The points: small squares; the one touched reversed.
            for (int i = 0; i < n; ++i) {
                float px = x_of(key_of(pt[i]), xs, pitch_), py = y_of(value_of(pt[i]));
                if (i == drag_) { px = x_of(drag_key_, xs, pitch_); py = y_of(drag_v_); }
                const float s = i == drag_ ? 2.5f * u : 1.5f * u;
                g.rect(px - s * .5f, py - s * .5f, s, s, i == drag_ ? amber() : lc);
            }
            if (drag_ >= 0) {
                char s[24];
                std::snprintf(s, sizeof s, "%d%%", int(drag_v_ * 100.f + .5f));
                g.text(x_of(drag_key_, xs, pitch_) + 2 * u, y_of(drag_v_) - 2 * u, kMono, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_BOTTOM, amber(), s);
            }
        } else {
            char nm[24], s[64];
            target_name(sel_, nm, sizeof nm);
            std::snprintf(s, sizeof s, "TAP TO PUT THE FIRST POINT OF %s", nm);
            g.legend(l.x + 12 * u, l.cy() - u, s, ink3());
        }
        // The playhead.
        const float ph = playhead(m);
        if (ph >= 0.f) {
            const float x = Gfx::snap(x_of(int(ph * float(kPos)), xs, pitch_));
            g.rect(x, l.y, T.rule_w * 2, l.h, ink());
        }
        if (held) {
            g.hand(l.x + 1, l.y + 1, l.w - 1, l.h - 1, 1.f, -u, T.hand_arm, amber());
            g.legend(l.r() - 3 * u, l.b() - 3 * u, "THE HAND HOLDS THIS LINE \xC2\xB7 BACK TO SONG GIVES IT BACK", amber(), NVG_ALIGN_RIGHT);
        }
        nvgRestore(vg);
    }

    // ---- touch ----
    int chip_at(float x, float y, const EngineView& v) const {
        const int n = nlines(v);
        for (int i = 0; i < n; ++i) if (chip(i).contains(x, y)) return target_of_line(v, nth_line(v, i));
        if (picked_ && line_of(v, sel_) < 0 && chip(n).contains(x, y)) return sel_;
        return -1;
    }
    int point_at(const Model& m, float x, float y) const {
        const int k = line_of(m.ev, sel_);
        if (k < 0) return -1;
        return nearest(m.ev.auto_pt[k], m.ev.auto_n[k], x, y, x0(), pitch_, [this](float v) { return y_of(v); }, std::max(T.touch_min * .5f, 3 * U()));
    }

    bool press(Frame& f, Pointer& p) override {
        const Model& m = f.m;
        press_ = Press::None;
        if (!on_) { press_ = Press::Tab; return tab().contains(p.x, p.y); }
        if (tab().contains(p.x, p.y)) { press_ = Press::Tab; return true; }
        for (int i = 0; i < 3; ++i) if (key(i).contains(p.x, p.y)) { press_ = Press::Key; key_i_ = i; return true; }
        if (plus(8).contains(p.x, p.y)) { press_ = Press::Plus; return true; }
        if (picker_) { press_ = Press::Pick; return lane().contains(p.x, p.y); }
        if (chip_at(p.x, p.y, m.ev) >= 0) { press_ = Press::Chip; return true; }
        if (plot().contains(p.x, p.y)) {
            press_ = Press::Lane;
            drag_ = point_at(m, p.x, p.y);
            if (drag_ >= 0) {
                const AutoPointView& pt = m.ev.auto_pt[line_of(m.ev, sel_)][drag_];
                drag_key0_ = drag_key_ = key_of(pt);
                drag_v_ = value_of(pt);
            }
            return true;
        }
        return lane().contains(p.x, p.y);
    }
    void drag(Frame& f, Pointer& p) override {
        if (press_ != Press::Lane || drag_ < 0) return;
        const EngineView& v = f.m.ev;
        const int len = std::max(1, int(v.chain_len));
        drag_key_ = key_at(p.x, x0(), pitch_, len);
        const Rect pl = plot();
        drag_v_ = std::clamp((pl.b() - p.y) / pl.h, 0.f, 1.f);
    }
    void release(Frame& f, Pointer& p) override {
        const Model& m = f.m;
        const EngineView& v = m.ev;
        const Press what = press_;
        press_ = Press::None;
        const int dragged = drag_;
        drag_ = -1;
        if (what == Press::Lane) {
            const int len = std::max(1, int(v.chain_len));
            if (dragged >= 0 && p.moved) {
                // Moved: one command, one undo step (the old key out, the new point in).
                f.act.cmd(Cmd::Song, sel_, drag_key0_ / kPos, kSongAutoMove, drag_key0_ % kPos, drag_key_, drag_v_);
                return;
            }
            if (p.moved) return;
            if (dragged >= 0) {
                // A second tap on a point removes it; the first selects (no command).
                const AutoPointView& pt = v.auto_pt[line_of(v, sel_)][dragged];
                const int kk = key_of(pt);
                if (f.now - tap_t_ < 0.5 && tap_key_ == kk && tap_target_ == sel_) {
                    f.act.cmd(Cmd::Song, 0, 0, kSongAutoRemove, sel_, kk);
                    tap_t_ = 0;
                } else {
                    tap_t_ = f.now; tap_key_ = kk; tap_target_ = sel_;
                }
                return;
            }
            const Rect pl = plot();
            const int kk = key_at(p.x, x0(), pitch_, len);
            if (kk < 0) return;
            picked_ = false;
            f.act.cmd(Cmd::Song, 0, 0, kSongAutoPoint, sel_, kk, std::clamp((pl.b() - p.y) / pl.h, 0.f, 1.f));
            return;
        }
        if (p.moved) return;
        if (what == Press::Tab) {
            if (tab().contains(p.x, p.y)) { on_ = !on_; picker_ = false; }
        } else if (what == Press::Key) {
            if (!key(key_i_).contains(p.x, p.y)) return;
            if (key_i_ == 0) f.act.cmd(Cmd::Song, 0, 0, kSongAutoRec, 2);
            else if (key_i_ == 1) {
                if (nlines(v) == 0) return;
                if (clear_t_ > 0) { f.act.cmd(Cmd::Song, 0, 0, kSongAutoClear, -1, -1); clear_t_ = 0; picked_ = false; }
                else clear_t_ = f.now;
            } else song_return::tap(f);
        } else if (what == Press::Plus) {
            if (plus(8).contains(p.x, p.y)) picker_ = !picker_ && nlines(v) < kAutoViewLines;
        } else if (what == Press::Pick) {
            for (int t = 0; t < kTargets; ++t)
                if (picker_cell(t).contains(p.x, p.y)) { sel_ = t; picked_ = line_of(v, t) < 0; picker_ = false; return; }
            picker_ = false;
        } else if (what == Press::Chip) {
            const int t = chip_at(p.x, p.y, v);
            if (t >= 0) { sel_ = t; picked_ = line_of(v, t) < 0; }
        }
    }

private:
    enum class Press { None, Tab, Key, Plus, Pick, Chip, Lane };
    const float* scroll_;
    float row_x_ = 0, pitch_ = 160;
    bool on_ = false, picker_ = false, picked_ = false;
    int sel_ = -1;
    Press press_ = Press::None;
    int key_i_ = 0;
    int drag_ = -1, drag_key_ = 0, drag_key0_ = 0;
    float drag_v_ = 0;
    double tap_t_ = 0, clear_t_ = 0;
    int tap_key_ = -1, tap_target_ = -1;
};

}  // namespace

Widget* make_auto_lines(Widget& parent, const float* scroll_x) { return parent.add<AutoLines>(scroll_x); }
void auto_lines_place(Widget* w, float row_x, float pitch) { if (w) static_cast<AutoLines*>(w)->place(row_x, pitch); }
bool auto_lines_on(Widget* w) { return w && static_cast<AutoLines*>(w)->on(); }

}  // namespace kern::ui
