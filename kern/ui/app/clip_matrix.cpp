// KERN UI: the clip matrix (CL3, docs/concept/30-clip-launch.md): PERFORM's lanes give way to a table
// of the project's clips while CLIP is the mode. Rows are eight patterns (one letter, A1-A8), columns
// the eight tracks of the track bank; a cell is one track's clip in one pattern, the thing a held
// track select + pattern pad launches on the panel.
//
// The grammar of the panel look: a clip with steps is a flat block in the track's ID colour, an empty
// one a faint dot; the clip a track plays is the reversed cell, with the bars left to its follow
// action as a numeral; a launch waiting for the line is an amber frame; a stopped track hatches its
// column; the follow action sits in the cell's fine print (NXT 4: next, after four bars). The row
// label shows the pattern's name and colour, the pattern the transport plays carries a play mark
// and the pattern waiting for the bar line an amber one.
//
// Touch: a cell launches its clip at the launch line (SHIFT held on the panel: now), again to cancel
// a queued launch; a long press opens the follow sheet (ACTION and AFTER for that clip); a column
// head stops the track at the line. The letter arrows page A..P. The head row's LANES / CLIPS tab
// switches the view; outside CLIP the CLIPS tab presses CLIP.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include "core/follow.hpp"
#include "ui/app/clip_matrix.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

inline NVGcolor ink(float a = 1.f) { return hex(T.text, a); }
inline NVGcolor ink2(float a = 1.f) { return hex(T.text2, a); }
inline NVGcolor ink3(float a = 1.f) { return hex(T.text3, a); }
inline NVGcolor ink4(float a = 1.f) { return hex(T.faint, a); }
inline NVGcolor amber() { return hex(T.queue); }

constexpr int kRowsPer = 8;

class ClipMatrix : public Widget {
public:
    bool hittable() const override { return true; }

    static float U() { return T.grid_unit; }
    float label_w() const { return 9 * U(); }
    float head_h() const { return 4 * U(); }                 // LANES / CLIPS, the letter pager, the legend
    float col_h() const { return 6 * U(); }                  // the column heads (the track, STOP)
    float row_h() const { return std::floor((rect.h - head_h() - col_h()) / float(kRowsPer)); }
    float col_w() const { return std::floor((rect.w - label_w()) / 8.f); }
    Rect head() const { return {rect.x, rect.y, rect.w, head_h()}; }
    Rect tab_lanes() const { return {rect.r() - 2 * T.touch_primary - 2 * U(), rect.y, T.touch_primary, head_h()}; }
    Rect pager(int k) const {   // 0 back, 1 forward
        const float x0 = rect.x + label_w();
        return {x0 + float(k) * (T.touch_min + 2 * U()) + (k ? 2 * U() : 0.f), rect.y, T.touch_min, head_h()};
    }
    Rect col_head(int c) const { return {rect.x + label_w() + float(c) * col_w(), rect.y + head_h(), col_w(), col_h()}; }
    Rect cell(int r, int c) const {
        return {rect.x + label_w() + float(c) * col_w(), rect.y + head_h() + col_h() + float(r) * row_h(), col_w(), row_h()};
    }
    Rect label(int r) const { return {rect.x, rect.y + head_h() + col_h() + float(r) * row_h(), label_w(), row_h()}; }
    int pattern_of(int r) const { return letter_ * kRowsPer + r; }
    int track_of(const Model& m, int c) const { return m.bank_first_track() + c; }

    // The sheet's cells: ACTION (0..5) in the first row, AFTER (0..5) in the second, CLOSE.
    Rect sheet() const { return {rect.x + 2 * U(), rect.y + head_h() + 2 * U(), rect.w - 4 * U(), rect.h - head_h() - 4 * U()}; }
    Rect sheet_cell(int row, int i) const {
        const Rect s = sheet();
        const float w = (s.w - 4 * U()) / float(kFollowActions), y = s.y + 9 * U() + float(row) * (T.touch_primary + 5 * U());
        return {s.x + 2 * U() + float(i) * w, y, w - U(), T.touch_primary};
    }
    // CL12: the third row, COPY TO THE NEXT SLOT (0) and CLEAR (1, asks twice).
    Rect sheet_act(int i) const {
        const Rect s = sheet();
        const float w = (s.w - 4 * U()) / 2.f, y = s.y + 9 * U() + 2.f * (T.touch_primary + 5 * U());
        return {s.x + 2 * U() + float(i) * w, y, w - U(), T.touch_primary};
    }
    Rect sheet_close() const { const Rect s = sheet(); return {s.r() - 2 * U() - 2 * T.touch_primary, s.y + U(), 2 * T.touch_primary, T.touch_min}; }

    void update(Frame& f) override {
        const Model& m = f.m;
        if (open_ && st_track_ >= m.ev.track_count) { open_ = false; clear_armed_ = false; }
        const int pl = pattern_letter(m.ev.pattern);
        if (pl != seen_letter_ || letter_ < 0) { letter_ = pl; seen_letter_ = pl; }
        for (int t = 0; t < 8; ++t) {
            const int tr = track_of(m, t);
            const uint8_t q = tr < kMaxTracks ? m.ev.clip_queued[tr] : kClipOwn;
            if (q != kClipOwn) f.keep_alive();
        }
        if (open_) f.keep_alive();
        else if (m.ev.playing) f.keep_alive();   // the play marks pulse with the beat
    }

    static const char* follow_short(int a) {
        static constexpr const char* k[kFollowActions] = {"", "NXT", "PRV", "RND", "1ST", "STP"};
        return a >= 0 && a < kFollowActions ? k[a] : "";
    }

    void draw(Frame& f) override {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const EngineView& v = m.ev;
        const float u = U();
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg));
        // The head row: the legend, the letter pager, the view tab.
        g.legend(rect.x + 2 * u, rect.y + u + 2, "CLIPS", ink2());
        for (int k = 0; k < 2; ++k) {
            const Rect r = pager(k);
            const bool ok = k ? letter_ < kPatternSlots / kRowsPer - 1 : letter_ > 0;
            const float hw = u * .5f;
            nvgBeginPath(vg);
            nvgMoveTo(vg, r.cx() - hw * (k ? -1 : 1), r.cy() - hw);
            nvgLineTo(vg, r.cx() - hw * (k ? -1 : 1), r.cy() + hw);
            nvgLineTo(vg, r.cx() + hw * (k ? -1 : 1), r.cy());
            nvgClosePath(vg);
            nvgFillColor(vg, ok ? ink2() : ink4());
            nvgFill(vg);
        }
        {
            char lt[16];
            std::snprintf(lt, sizeof lt, "%c1-%c8", 'A' + letter_, 'A' + letter_);
            const Rect a = pager(0), b = pager(1);
            g.text_cap((a.r() + b.x) * .5f, rect.y + (head_h() - T.fs15 * T.cap_h) * .5f, kSansBold, T.fs15, NVG_ALIGN_CENTER, ink(), lt);
        }
        g.legend(rect.x + 30 * u, rect.y + u + 2, "TAP: LAUNCH AT THE LINE  \xC2\xB7  HOLD: FOLLOW ACTION  \xC2\xB7  HEAD: STOP", ink3());
        {
            const Rect r = tab_lanes();
            g.ruled_cell(r.x, r.y, r.w, r.h);
            g.legend(r.cx(), r.cy() - T.fs_legend * T.cap_h * .5f, "LANES", ink2(), NVG_ALIGN_CENTER);
        }
        g.hrule(rect.x, rect.y + head_h() - 1, rect.w);
        // Column heads: the track's ID numeral and name; STOP marks a stopped track.
        for (int c = 0; c < 8; ++c) {
            const int t = track_of(m, c);
            const Rect h = col_head(c);
            g.vrule(h.x, h.y, h.h, hex(T.rule_faint));
            if (t >= v.track_count || t >= kMaxTracks) continue;
            const TrackView& tv = v.tracks[t];
            const bool stopped = v.clip_pat[t] == kClipStopped;
            const bool sel = t == v.selected_track;
            char id[8];
            std::snprintf(id, sizeof id, "%02d", t + 1);
            if (stopped) g.reversed(h.x + 1, h.y, h.w - 1, h.h - 1);
            const NVGcolor tc = stopped ? hex(T.ink) : track_col(tv.colour);
            g.text_cap(h.x + u + 2, h.y + u + 2, kMono, T.fs11, NVG_ALIGN_LEFT, tc, id);
            g.text_fit(h.x + 4 * u, h.y + u - 1 + T.fs20 * T.cap_h + 2, h.w - 5 * u, kSansBold, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       stopped ? hex(T.ink) : ink(), tv.name);
            g.legend(h.x + u + 2, h.b() - 3 * u, stopped ? "STOPPED" : "STOP", stopped ? hex(T.ink) : ink3());
            if (sel && !stopped) g.hand(h.x + 1, h.y + 1, h.w - 2, h.h - 2, 1.f, 0, T.hand_arm, hex(T.light));
        }
        g.hrule(rect.x, rect.y + head_h() + col_h(), rect.w);
        // Rows: the pattern's label and the clips.
        const int cur = v.pattern, nxt = m.next_pattern();
        const float beat = decay(m.beat_phase() * 60.f / std::max(20.f, v.bpm), T.pulse_beat);
        for (int r = 0; r < kRowsPer; ++r) {
            const int p = pattern_of(r);
            const Rect lr = label(r);
            g.hrule(rect.x, lr.y, rect.w, hex(T.rule_faint));
            char lb[8];
            pattern_label(lb, sizeof lb, p);
            const bool playing = p == cur, queued = p == nxt;
            g.rect(lr.x + u, lr.y + 2 * u, u * .5f, lr.h - 4 * u, pattern_col(m, p));
            g.text_cap(lr.x + 3 * u, lr.y + u + 2, kMono, T.fs11, NVG_ALIGN_LEFT, playing ? ink() : ink3(), lb);
            if (v.pattern_used[p >> 6] >> (p & 63) & 1u || playing) {
                g.text_fit(lr.x + 3 * u, lr.b() - u - 2, lr.w - 4 * u, kSansBold, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                           playing ? ink() : ink2(), m.pattern_name(p));
            }
            if (playing && v.playing) {   // the transport's pattern: a small play mark
                nvgBeginPath(vg);
                nvgMoveTo(vg, lr.r() - 2 * u, lr.y + u + 2);
                nvgLineTo(vg, lr.r() - 2 * u, lr.y + 3 * u);
                nvgLineTo(vg, lr.r() - u, lr.y + 2 * u + 1);
                nvgClosePath(vg);
                nvgFillColor(vg, ink());
                nvgFill(vg);
            } else if (queued) {
                g.text_cap(lr.r() - u, lr.y + u + 2, kMono, T.fs9, NVG_ALIGN_RIGHT, amber(), "NEXT");
            }
            for (int c = 0; c < 8; ++c) {
                const int t = track_of(m, c);
                const Rect cr = cell(r, c);
                g.vrule(cr.x, cr.y, cr.h, hex(T.rule_faint));
                if (t >= v.track_count || t >= kMaxTracks) continue;
                const TrackView& tv = v.tracks[t];
                const bool used = v.clip_used_all[t][p >> 6] >> (p & 63) & 1u;
                const uint8_t ref = v.clip_pat[t], q = v.clip_queued[t];
                const bool stopped = ref == kClipStopped;
                const bool plays = !stopped && (ref == kClipOwn ? p == cur : p == ref);
                const bool waits = q == p || (q == kClipStopped && false);
                const uint8_t fol = v.clip_follow_all[t][p];
                const int act = follow_action(fol);
                if (stopped) g.hatch(cr.x + 1, cr.y + 1, cr.w - 1, cr.h - 1, ink4(.5f));
                const NVGcolor tc = track_col(tv.colour);
                if (plays) {
                    g.reversed(cr.x + 1, cr.y + 1, cr.w - 1, cr.h - 1);
                } else if (used) {
                    g.rect(cr.x + u, cr.y + u, cr.w - 2 * u, cr.h - 2 * u, scale_alpha(tc, stopped ? .12f : .22f));
                    g.rect(cr.x + u, cr.y + u, u * .5f, cr.h - 2 * u, scale_alpha(tc, stopped ? .4f : 1.f));
                } else {
                    g.rect(Gfx::snap(cr.cx()) - 1, Gfx::snap(cr.cy()) - 1, 3, 3, ink4());
                }
                if (waits) g.pending(cr.x + 2, cr.y + 2, cr.w - 3, cr.h - 3, .55f + .45f * beat);
                if (held_ == r * 8 + c) g.hand(cr.x + 1, cr.y + 1, cr.w - 2, cr.h - 2, 1.f, -2, T.hand_arm, hex(T.light));
                const NVGcolor fi = plays ? hex(T.ink) : waits ? amber() : used ? ink2() : ink4();
                if (act != kFollowOff && (used || plays)) {
                    char fb[16];
                    std::snprintf(fb, sizeof fb, "%s %d", follow_short(act), follow_bars(fol));
                    g.text_cap(cr.r() - u, cr.b() - 2 * u - 2, kMono, T.fs9, NVG_ALIGN_RIGHT, fi, fb);
                }
                if (plays && v.clip_bars_left[t] > 0 && act != kFollowOff) {   // the countdown to the follow action
                    char nb[8];
                    std::snprintf(nb, sizeof nb, "%d", v.clip_bars_left[t]);
                    g.text_cap(cr.x + 2 * u, cr.y + u + 2, kSansBold, T.fs20, NVG_ALIGN_LEFT, hex(T.ink), nb);
                } else if (plays) {
                    g.text_cap(cr.x + 2 * u, cr.y + u + 2, kMono, T.fs11, NVG_ALIGN_LEFT, hex(T.ink), v.playing ? "PLAY" : "READY");
                } else if (waits) {
                    g.text_cap(cr.x + 2 * u, cr.y + u + 2, kMono, T.fs11, NVG_ALIGN_LEFT, amber(), "NEXT");
                }
            }
        }
        g.hrule(rect.x, rect.b() - 1, rect.w);
        g.vrule(rect.x + label_w(), rect.y + head_h(), rect.h - head_h(), hex(T.rule));
        if (open_) draw_sheet(f);
    }

    void draw_sheet(Frame& f) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float u = U();
        const Rect s = sheet();
        g.rect(rect.x, rect.y + head_h(), rect.w, rect.h - head_h(), hex(T.bg, .9f));
        g.rect(s.x, s.y, s.w, s.h, hex(T.bg));
        g.frame(s.x, s.y, s.w, s.h, T.rule_w, hex(T.rule));
        if (st_track_ >= kMaxTracks) return;
        const TrackView& tv = m.ev.tracks[st_track_];
        char lb[8], title[64];
        pattern_label(lb, sizeof lb, st_pat_);
        std::snprintf(title, sizeof title, "%02d %s  \xC2\xB7  %s %s", st_track_ + 1, tv.name, lb, m.pattern_name(st_pat_));
        g.text_cap(s.x + 2 * u, s.y + 2 * u, kSansBold, T.fs22, NVG_ALIGN_LEFT, ink(), title);
        g.legend(s.x + 2 * u, s.y + 6 * u, "FOLLOW ACTION: WHAT THIS TRACK PLAYS WHEN THE CLIP HAS RUN ITS BARS", ink3());
        const uint8_t fol = m.ev.clip_follow_all[st_track_][st_pat_];
        const int act = follow_action(fol), bi = follow_bars_index(fol);
        for (int i = 0; i < kFollowActions; ++i) {
            const Rect c = sheet_cell(0, i);
            const bool on = i == act;
            if (on) g.reversed(c.x, c.y, c.w, c.h); else g.ruled_cell(c.x, c.y, c.w, c.h);
            g.text_cap(c.cx(), c.cy() - T.fs20 * T.cap_h * .5f, kSansBold, T.fs20, NVG_ALIGN_CENTER, on ? hex(T.ink) : ink(), i == 0 ? "OFF" : follow_name(i));
        }
        g.legend(s.x + 2 * u, sheet_cell(1, 0).y - 3 * u, "AFTER", act == kFollowOff ? ink4() : ink3());
        for (int i = 0; i < kFollowBarsN; ++i) {
            const Rect c = sheet_cell(1, i);
            const bool on = act != kFollowOff && i == bi;
            if (on) g.reversed(c.x, c.y, c.w, c.h); else g.ruled_cell(c.x, c.y, c.w, c.h);
            char nb[16];
            std::snprintf(nb, sizeof nb, "%d BAR%s", kFollowBars[i], kFollowBars[i] == 1 ? "" : "S");
            g.text_cap(c.cx(), c.cy() - T.fs20 * T.cap_h * .5f, kSansBold, T.fs20, NVG_ALIGN_CENTER, on ? hex(T.ink) : act == kFollowOff ? ink4() : ink(), nb);
        }
        for (int i = 0; i < 2; ++i) {   // CL12: COPY TO the next slot, CLEAR
            const Rect c = sheet_act(i);
            const bool can = i == 1 || st_pat_ + 1 < kPatternSlots;
            char nb[40], lb2[8];
            if (i == 0) {
                pattern_label(lb2, sizeof lb2, std::min(st_pat_ + 1, kPatternSlots - 1));
                std::snprintf(nb, sizeof nb, "COPY TO %s", lb2);
            } else {
                std::snprintf(nb, sizeof nb, "%s", clear_armed_ ? "TAP AGAIN TO CLEAR" : "CLEAR CLIP");
            }
            if (i == 1 && clear_armed_) g.reversed(c.x, c.y, c.w, c.h); else g.ruled_cell(c.x, c.y, c.w, c.h);
            g.text_cap(c.cx(), c.cy() - T.fs20 * T.cap_h * .5f, kSansBold, T.fs20, NVG_ALIGN_CENTER,
                       i == 1 && clear_armed_ ? hex(T.ink) : can ? ink() : ink4(), nb);
        }
        const Rect cl = sheet_close();
        g.ruled_cell(cl.x, cl.y, cl.w, cl.h);
        g.legend(cl.cx(), cl.cy() - T.fs_legend * T.cap_h * .5f, "DONE", ink2(), NVG_ALIGN_CENTER);
        const char* hint = act == kFollowOff ? "OFF: THE CLIP LOOPS UNTIL SOMETHING ELSE LAUNCHES"
                           : act == kFollowStop ? "STOP: THE TRACK FALLS SILENT AFTER THE BARS" : "THE NEXT CLIP IS CHOSEN FROM THE CLIPS WITH STEPS IN THIS BANK";
        g.legend(s.x + 2 * u, s.b() - 3 * u, hint, ink3());
    }

    int cell_at(float x, float y) const {
        for (int r = 0; r < kRowsPer; ++r)
            for (int c = 0; c < 8; ++c)
                if (cell(r, c).contains(x, y)) return r * 8 + c;
        return -1;
    }
    int head_at(float x, float y) const {
        for (int c = 0; c < 8; ++c) if (col_head(c).contains(x, y)) return c;
        return -1;
    }

    bool press(Frame& f, Pointer& p) override {
        down_[p.id] = {open_, f.m.bank_first_track(), letter_, st_track_, st_pat_};
        if (open_) { held_ = -1; return true; }
        held_ = cell_at(p.x, p.y);
        return held_ >= 0 || head_at(p.x, p.y) >= 0 || tab_lanes().contains(p.x, p.y) || pager(0).contains(p.x, p.y) || pager(1).contains(p.x, p.y);
    }
    void release(Frame& f, Pointer& p) override {
        const Model& m = f.m;
        const int was = cell_at(p.x0, p.y0);
        const Target start = down_[p.id];
        held_ = -1;
        if (p.moved || inert || !visible || start.sheet != open_) return;
        if (open_) {
            if (start.track != st_track_ || start.pattern != st_pat_ || st_track_ >= m.ev.track_count) return;
            const auto tapped = [&](Rect r) { return r.contains(p.x0, p.y0) && r.contains(p.x, p.y); };
            if (sheet_close().contains(p.x, p.y) || !sheet().contains(p.x, p.y)) { open_ = false; clear_armed_ = false; return; }
            if (tapped(sheet_act(0))) {   // CL12: this track's clip to the next pattern slot
                clear_armed_ = false;
                if (st_pat_ + 1 < kPatternSlots) f.act.cmd(Cmd::ClipCopy, uint8_t(st_track_), 0, -1, st_pat_, st_pat_ + 1);
                return;
            }
            if (tapped(sheet_act(1))) {
                if (clear_armed_) f.act.cmd(Cmd::ClipClear, uint8_t(st_track_), 0, 0, st_pat_);
                clear_armed_ = !clear_armed_;
                return;
            }
            clear_armed_ = false;
            for (int i = 0; i < kFollowActions; ++i)
                if (tapped(sheet_cell(0, i))) f.act.cmd(Cmd::FollowSet, uint8_t(st_track_), 0, 0, st_pat_, i);
            for (int i = 0; i < kFollowBarsN; ++i)
                if (tapped(sheet_cell(1, i))) f.act.cmd(Cmd::FollowSet, uint8_t(st_track_), 0, 1, st_pat_, i);
            return;
        }
        if (p.long_fired || start.bank != m.bank_first_track() || start.letter != letter_) return;
        if (tab_lanes().contains(p.x, p.y)) { lanes_ = true; return; }
        for (int k = 0; k < 2; ++k)
            if (pager(k).contains(p.x, p.y)) { letter_ = std::clamp(letter_ + (k ? 1 : -1), 0, kPatternSlots / kRowsPer - 1); return; }
        if (const int c = head_at(p.x, p.y); c >= 0 && c == head_at(p.x0, p.y0)) {
            const int t = track_of(m, c);
            if (t < m.ev.track_count) f.act.cmd(Cmd::ClipLaunch, uint8_t(t), 0, 0, -1, 0);
            return;
        }
        if (was >= 0 && cell_at(p.x, p.y) == was) {
            const int t = track_of(m, was % 8), pat = pattern_of(was / 8);
            if (t < m.ev.track_count) f.act.cmd(Cmd::ClipLaunch, uint8_t(t), 0, 0, pat, m.sv.shift ? 1 : 0);
        }
    }
    void long_press(Frame& f, Pointer& p) override {
        const Target& start = down_[p.id];
        if (open_ || start.sheet || inert || !visible || start.bank != f.m.bank_first_track() || start.letter != letter_) return;
        const int i = cell_at(p.x, p.y);
        if (i < 0 || cell_at(p.x0, p.y0) != i) return;
        const int t = track_of(f.m, i % 8);
        if (t >= f.m.ev.track_count) return;
        st_track_ = t;
        st_pat_ = pattern_of(i / 8);
        clear_armed_ = false;
        open_ = true;
    }

    // The view switch (Perform reads and clears these).
    bool lanes_wanted() const { return lanes_; }
    void clear_lanes() { lanes_ = false; }
    bool lanes_ = false;

private:
    // Opening the follow sheet changes what is under the finger. Only a fresh press may act there.
    struct Target { bool sheet; int bank, letter, track, pattern; };
    PerPointer<Target> down_;
    int letter_ = -1, seen_letter_ = -1, held_ = -1, st_track_ = 0, st_pat_ = 0;
    bool open_ = false, clear_armed_ = false;
};

// The tab on the lanes' head row: CLIP pressed from the screen.
class ClipsTab : public Widget {
public:
    bool hittable() const override { return true; }
    void draw(Frame& f) override {
        Gfx& g = f.g;
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg));
        g.ruled_cell(rect.x, rect.y, rect.w, rect.h);
        g.legend(rect.cx(), rect.cy() - T.fs_legend * T.cap_h * .5f, "CLIPS", down_ ? ink() : ink2(), NVG_ALIGN_CENTER);
    }
    bool press(Frame&, Pointer&) override { down_ = true; return true; }
    void release(Frame& f, Pointer& p) override {
        down_ = false;
        if (!p.moved && rect.contains(p.x, p.y)) f.act.button(Control::Clip);
    }
private:
    bool down_ = false;
};

}  // namespace

Widget* make_clips_tab(Widget& parent) { return parent.add<ClipsTab>(); }
Widget* make_clip_matrix(Widget& parent) { return parent.add<ClipMatrix>(); }
bool clip_matrix_wants_lanes(Widget* w) { return w && static_cast<ClipMatrix*>(w)->lanes_wanted(); }
void clip_matrix_clear_lanes(Widget* w) { if (w) static_cast<ClipMatrix*>(w)->clear_lanes(); }

}  // namespace kern::ui
