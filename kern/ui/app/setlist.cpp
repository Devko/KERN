// KERN UI: SET LIST, the gig's songs in playing order (LV23; core/setlist.hpp, KERN-DATA/setlist.txt,
// EngineView v26). Shown while MENU's SET LIST page is up on the panel (pad 5, SurfaceView menu_page
// 4), or from its cell on PROJECTS. Left: the entries as a ruled table (number, the project's ID
// mark, name, its state line, tempo): the open project's entry an OPEN tag, what NEXT opens a NEXT
// tag with the read-ahead (READY, READING, FAILED), the change waiting for the line in an amber
// frame, played entries quiet, missing ones (no folder in Projects/) faint with a MISSING tag in
// colour.setlist.missing (a quiet warning: amber means pending, vermilion record / delete). The
// selection is the jog's cursor (SurfaceView.setlist_cursor) while the panel shows the page; a tap
// on a row selects it here. Right: the selected entry (name, readouts, what happens to it), then
// NEXT at the stage floors (the song NEXT opens and when, Cmd::SetListNext), GO (this entry at the
// line, SetListGo), ADD OPEN PROJECT (SetListAppend), MOVE UP / DOWN (SetListMove) and REMOVE (hold,
// SetListRemove), and the ending this entry uses when it hands off to the next song.
//
// Instrument panel only (both looks draw it: the page came after Graphite & Light). Sizes are theme
// tokens (layout.setlist.*); the words are setlist_logic.hpp (test_ui_setlist).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "core/setlist.hpp"
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/live_row.hpp"
#include "ui/app/setlist_logic.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

constexpr float kHoldS = 0.9f;   // REMOVE: hold to confirm (as PROJECTS' DELETE)

enum BtnId { kNext, kGo, kAdd, kUp, kDown, kRemove, kEnding, kBtnCount };

int project_colour(const ProjectEntry& e) {
    int p = 0;
    while (p < kPatterns && !(e.used_mask & (1u << p))) ++p;
    return e.colour[p < kPatterns ? p : 0];
}

}  // namespace

class SetListPage : public Widget {
public:
    bool hittable() const override { return true; }

    // Title row; under it the table (column legends, rows) and the selected entry.
    void layout() override {
        top_ = {rect.x, rect.y, rect.w, T.proj_top_h};
        table_ = {rect.x, top_.b(), T.set_list_w, rect.b() - top_.b()};
        list_ = {table_.x, table_.y + T.set_head_h, table_.w, table_.h - T.set_head_h};
        detail_ = {table_.r(), top_.b(), rect.r() - table_.r(), table_.h};
        const float M = T.grid_module;
        projects_ = {rect.r() - 2 * M, top_.y, 2 * M, top_.h};
    }

    // ---------------------------------------------------------------- update

    void update(Frame& f) override {
        const Model& m = f.m;
        const EngineView& ev = m.ev;
        const int n = set_count(ev);
        // A new list (an edit, the file changed): the selection stays on its name where it can.
        if (set_published(ev) && ev.setlist_gen != gen_) {
            gen_ = ev.setlist_gen;
            if (!(sel_ >= 0 && set_is(ev, sel_, sel_name_))) {
                int k = sel_name_[0] ? set_find(ev, sel_name_) : -1;
                if (k < 0) k = std::clamp(sel_, 0, std::max(0, n - 1));
                select(ev, k);
            }
        }
        if (sel_ < 0 && n > 0) select(ev, set_valid(ev, ev.setlist_pos) ? ev.setlist_pos : set_valid(ev, ev.setlist_next) ? ev.setlist_next : 0);
        if (sel_ >= n) select(ev, n - 1);
        // The jog's cursor is the selection while the panel shows this page (MENU, pad 5).
        if (m.sv.peek == Mode::Menu && m.sv.menu_page == 4 && n > 0) {
            const int c = std::min<int>(m.sv.setlist_cursor, n - 1);
            if (c != hw_cursor_) {
                hw_cursor_ = c;
                select(ev, c);
                reveal(c);
            }
        } else {
            hw_cursor_ = -1;
        }
        // Scroll: the finger, then a spring back inside the ends.
        const float max = max_scroll(n);
        if (!dragging_) {
            if (scroll_.target < 0) scroll_.set(0);
            else if (scroll_.target > max) scroll_.set(max);
        }
        if (scroll_.step(f.dt)) f.keep_alive();
        sel_y_.set(float(std::max(sel_, 0)) * T.set_row_h);
        if (sel_y_.step(f.dt)) f.keep_alive();
        // The open entry changed (a song landed): its row flashes reversed.
        if (ev.setlist_pos != pos_seen_) {
            if (pos_seen_ != 255 || set_valid(ev, ev.setlist_pos)) land_t_ = f.now;
            pos_seen_ = ev.setlist_pos;
        }
        if (f.now - land_t_ < 0.6 || holding_ >= 0 || f.now - tap_any_ < 0.6) f.keep_alive();
        if (set_change_waits(ev)) f.keep_alive();
        if (pressed_ >= 0 && pressed_ < kBtnCount && (inert || !same_target(ev, pressed_)))
            pressed_ = holding_ = -1;
        // REMOVE held long enough: the entry goes (the engine's toast says so).
        if (holding_ == kRemove && f.now - hold_t0_ >= kHoldS) {
            holding_ = -1;
            if (set_valid(ev, sel_)) {
                f.act.cmd(Cmd::SetListRemove, 0, 0, 0, press_row_);
                tap(kRemove, f.now);
            }
        }
    }

    // ---------------------------------------------------------------- draw

    void draw(Frame& f) override {
        Gfx& g = f.g;
        const EngineView& ev = f.m.ev;
        draw_top(g, f, ev);
        draw_table(g, f, ev);
        draw_detail(g, f, ev);
    }

    // ---------------------------------------------------------------- input

    bool press(Frame& f, Pointer& p) override {
        if (pointer_ >= 0) return false;
        pointer_ = p.id;
        if (projects_.contains(p.x, p.y)) { pressed_ = kBtnCount; return true; }
        if (list_.contains(p.x, p.y)) {
            dragging_ = true;
            scroll_.snap(scroll_.x);
            drag_y_ = p.y;
            return true;
        }
        const int b = button_at(p.x, p.y);
        if (b >= 0) {
            pressed_ = enabled(f.m.ev, b) ? b : -1;
            press_gen_ = b == kAdd ? f.m.ev.proj_gen : f.m.ev.setlist_gen;
            press_row_ = b == kAdd ? f.m.ev.proj_current : sel_;
            if (pressed_ == kRemove) {
                holding_ = kRemove;
                hold_t0_ = f.now;
            }
            return true;
        }
        pointer_ = -1;
        return false;
    }

    void drag(Frame& f, Pointer& p) override {
        if (pointer_ != p.id) return;
        if (pressed_ != kBtnCount && (p.moved || button_at(p.x, p.y) != pressed_))
            pressed_ = holding_ = -1;
        if (!dragging_) return;
        const float dy = p.y - drag_y_;
        drag_y_ = p.y;
        const float max = max_scroll(set_count(f.m.ev));
        const bool past = scroll_.x < 0 || scroll_.x > max;   // past an end the list follows at a third
        scroll_.snap(scroll_.x - dy * (past ? 0.33f : 1.f));
        f.keep_alive();
    }

    void release(Frame& f, Pointer& p) override {
        if (p.id != pointer_) return;
        pointer_ = -1;
        if (inert || !visible) {
            pressed_ = holding_ = -1;
            dragging_ = false;
            return;
        }
        const EngineView& ev = f.m.ev;
        if (dragging_) {
            dragging_ = false;
            if (!p.moved) {
                const int i = row_at(p.y);
                if (set_valid(ev, i)) select(ev, i);   // the jog takes over again on its next move
            }
            return;
        }
        const int b = button_at(p.x, p.y), was = pressed_;
        pressed_ = -1;
        if (was == kBtnCount) {
            if (projects_.contains(p.x, p.y)) {
                tap(kBtnCount, f.now);
                f.act.pin(Page::Projects);
            }
            return;
        }
        if (holding_ == kRemove) {
            holding_ = -1;
            if (b == kRemove) f.act.toast("Hold REMOVE to take it out of the set");
            return;
        }
        if (b < 0 || b != was || !same_target(ev, b)) return;
        if (b == kEnding && p.long_fired) return;
        tap(b, f.now);
        switch (b) {
        case kNext: f.act.cmd(Cmd::SetListNext); break;   // again while a change waits: cancels
        case kGo: f.act.cmd(Cmd::SetListGo, 0, 0, 0, sel_, int32_t(ev.setlist_gen)); break;
        case kAdd: f.act.cmd(Cmd::SetListAppend, 0, 0, 0, ev.proj_current, int32_t(ev.proj_gen)); break;
        case kEnding: {
            const int current = setlist_ending_choice(ev.setlist_end[sel_], ev.setlist_end_bars[sel_]);
            const SetEnding ending = kSetEndingChoices[(current + 1) % kSetEndingChoiceCount];
            f.act.cmd(Cmd::SetListEnd, 0, ending.bars, ending.mode, sel_, int32_t(press_gen_));
            break;
        }
        case kUp:
        case kDown: {
            const int to = sel_ + (b == kUp ? -1 : 1);
            f.act.cmd(Cmd::SetListMove, 0, 0, 0, sel_, to);
            sel_ = to;   // the selection moves with the entry (its name is kept)
            reveal(to);
            break;
        }
        default: break;
        }
    }

private:
    // ---------------------------------------------------------------- state

    bool same_target(const EngineView& ev, int b) const {
        if (!enabled(ev, b)) return false;
        if (b == kAdd) return press_gen_ == ev.proj_gen && press_row_ == ev.proj_current;
        return press_gen_ == ev.setlist_gen && (b == kNext || press_row_ == sel_);
    }

    void select(const EngineView& ev, int i) {
        sel_ = i;
        if (set_valid(ev, i)) std::snprintf(sel_name_, sizeof sel_name_, "%.*s", kProjectNameLen - 1, ev.setlist_name[i]);
        else sel_name_[0] = 0;
    }
    void tap(int b, double now) {
        tap_t_[b] = now;
        tap_any_ = now;
    }
    float max_scroll(int n) const { return std::max(0.f, float(n) * T.set_row_h - list_.h); }
    int row_at(float y) const {
        const float local = y - list_.y + scroll_.x;
        return local < 0 ? -1 : int(local / T.set_row_h);
    }
    void reveal(int i) {
        const float top = float(i) * T.set_row_h, bot = top + T.set_row_h, pad = T.grid_unit;
        float t = scroll_.target;
        if (top < t + pad) t = top - pad;
        if (bot > t + list_.h - pad) t = bot - list_.h + pad;
        scroll_.set(std::max(0.f, t));
    }

    // What each action does now; false: greyed.
    bool enabled(const EngineView& ev, int b) const {
        if (!set_published(ev)) return false;
        const bool have = set_valid(ev, sel_), waits = ev.version >= 13 && ev.proj_queued;
        switch (b) {
        case kNext: return waits || set_valid(ev, ev.setlist_next);
        case kGo:
            if (!have || set_missing(ev, sel_)) return false;
            if (waits) return true;   // the waiting entry again cancels, another takes its place
            return sel_ != ev.setlist_pos;
        case kAdd: return ev.version >= 7 && ev.proj_current < ev.proj_count && set_count(ev) < kSetListMax;
        case kUp: return have && sel_ > 0;
        case kDown: return have && sel_ + 1 < set_count(ev);
        case kRemove: return have;
        case kEnding: return have && ev.version >= 74;
        default: return false;
        }
    }

    // ---------------------------------------------------------------- geometry

    // NEXT across the top of the actions, followed by three pairs of cells.
    Rect button_rect(int b) const {
        const float bh = T.set_btn_h, nh = T.set_next_h;
        const float y_rm = detail_.b() - bh, y_ud = y_rm - bh, y_ga = y_ud - bh, y_nx = y_ga - nh;
        const float x = detail_.x, w = detail_.w, half = std::floor(w * .5f);
        switch (b) {
        case kNext: return {x, y_nx, w, nh};
        case kGo: return {x, y_ga, half, bh};
        case kAdd: return {x + half, y_ga, w - half, bh};
        case kUp: return {x, y_ud, half, bh};
        case kDown: return {x + half, y_ud, w - half, bh};
        case kRemove: return {x, y_rm, half, bh};
        case kEnding: return {x + half, y_rm, w - half, bh};
        default: return {};
        }
    }
    int button_at(float x, float y) const {
        for (int b = 0; b < kBtnCount; ++b)
            if (button_rect(b).contains(x, y)) return b;
        return -1;
    }

    // ---------------------------------------------------------------- drawing pieces

    // When a song asked for now opens: at the launch line while playing with a grid, else at once.
    static void when_text(const EngineView& ev, char* out, std::size_t n) {
        if (ev.playing && ev.version >= 9 && ev.launch_quantize)
            std::snprintf(out, n, "AT THE LINE (%s)", launch_quantize_name(ev.launch_quantize));
        else std::snprintf(out, n, "AT ONCE");
    }

    // A tag on a state line: reversed (OPEN), or hollow in its colour (NEXT, MISSING). Returns the
    // x after it.
    static float tag(Gfx& g, float x, float y, const char* s, NVGcolor c, bool reverse) {
        const float U = T.grid_unit, tw = g.measure(kLegend, T.fs_legend, s) + 2 * U, th = 2 * U;
        const float ty = y - (th - T.fs_legend * T.cap_h) * .5f;
        if (reverse) {
            g.reversed(x, ty, tw, th);
            g.legend(x + U, y, s, hex(T.ink));
        } else {
            g.frame(x, ty, tw, th, T.rule_w, c);
            g.legend(x + U, y, s, c);
        }
        return x + tw + U;
    }

    // The title row: the set and its size, the open project's place, PROJECTS (a tap: that page).
    void draw_top(Gfx& g, Frame& f, const EngineView& ev) {
        const float U = T.grid_unit, M = T.grid_module;
        const float x0 = top_.x, y0 = top_.y, h = top_.h, ly = y0 + U + 2, vy = y0 + 3 * U + 2, in = 2 * U;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3);
        const float c1 = x0 + 3 * M;
        g.vrule(c1, y0, h);
        g.vrule(table_.r(), y0, h);
        g.vrule(projects_.x, y0, h);
        g.hrule(x0, y0 + h, top_.w);
        char s[96];
        g.legend(x0 + in, ly, "SET LIST");
        if (!set_published(ev)) {
            g.text_cap(x0 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink3, "NOT PUBLISHED");
        } else if (set_on(ev)) {
            std::snprintf(s, sizeof s, "%d", set_count(ev));
            const float adv = g.text_cap(x0 + in, vy, kMonoBold, T.fs20, NVG_ALIGN_LEFT, ink, s);
            g.text_cap(x0 + in + adv + U * .5f, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink2, set_count(ev) == 1 ? "SONG" : "SONGS");
        } else {
            g.text_cap(x0 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink3, "EMPTY");
        }
        // The open project and where the set is (NEXT goes on from the set's position).
        char caps[kProjectNameLen + 1];
        set_caps(ev.version >= 7 ? ev.project_name : "", caps, sizeof caps);
        char tagb[32] = "";
        const bool where = set_tag(ev, tagb, sizeof tagb);
        float lx = c1 + in + g.legend(c1 + in, ly, "OPEN");
        if (where) g.legend(lx + U, ly, tagb, ink3);
        if (set_on(ev) && !set_valid(ev, ev.setlist_pos)) {
            std::snprintf(s, sizeof s, "%s \xC2\xB7 NOT IN THE SET", caps);
            g.text_fit(c1 + in, vy + T.fs20 * T.cap_h, table_.r() - c1 - 2 * in, kSansSemi, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2, s);
        } else {
            g.text_fit(c1 + in, vy + T.fs20 * T.cap_h, table_.r() - c1 - 2 * in, kSansSemi, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, caps);
        }
        // How the set is played from the panel, beside the detail's title.
        const float dx = table_.r() + in;
        g.legend(dx, ly, "ON THE PANEL: MENU, PAD 5");
        g.text_fit(dx, vy + T.fs17 * T.cap_h, projects_.x - dx - in, kSansSemi, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2,
                   "JOG \xC2\xB7 PUSH = GO \xC2\xB7 Q1 = ENDING");
        // PROJECTS: the list of the card (a tap pins that page).
        const float hit = decay(float(f.now - tap_t_[kBtnCount]), T.pulse_tap);
        if (pressed_ == kBtnCount) g.hand(projects_.x + 1, y0 + 1, projects_.w - 2, h - 2, 1.f, -U * .5f, 2 * U, hex(T.light));
        if (hit > 0.01f) g.reversed(projects_.x + 1, y0 + 1, projects_.w - 1, h - 1, 0.25f * hit);
        g.legend(projects_.x + in, ly, "OPEN");
        g.text_cap(projects_.x + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink, "PROJECTS");
    }

    // The table: column legends, the rows (scrolled), the selection in crop marks.
    void draw_table(Gfx& g, Frame& f, const EngineView& ev) {
        NVGcontext* vg = f.vg;
        const float U = T.grid_unit, rh = T.set_row_h;
        const float cn = table_.x + 5 * U, cname = table_.x + 9 * U, cbpm = table_.r() - 2 * U;
        const NVGcolor ink2 = hex(T.text2), ink3 = hex(T.text3);
        const float hy = table_.y + (T.set_head_h - T.fs_legend * T.cap_h) * .5f;
        g.legend(cn, hy, "#", ink3, NVG_ALIGN_RIGHT);
        g.legend(cname, hy, "SONG");
        g.legend(cbpm, hy, ev.version >= 74 ? "BPM / ENDING" : "BPM", ink3, NVG_ALIGN_RIGHT);
        g.hrule(table_.x, list_.y, table_.w);
        const int n = set_count(ev);
        if (n > 0) g.vrule(table_.r() - 10 * U, table_.y, table_.h, hex(T.rule_faint));
        if (n == 0) {
            g.text_cap(list_.x + 4 * U, list_.y + 5 * U, kSansBold, T.fs30, NVG_ALIGN_LEFT, ink2,
                       set_published(ev) ? "THE SET IS EMPTY" : "THIS ENGINE HAS NO SET LIST");
            if (set_published(ev)) {
                g.text_cap(list_.x + 4 * U, list_.y + 11 * U, kSansSemi, T.fs17, NVG_ALIGN_LEFT, ink3,
                           "ADD OPEN PROJECT adds the open one  \xC2\xB7  on the panel: MENU, COPY + a project pad");
                g.text_cap(list_.x + 4 * U, list_.y + 15 * U, kSansSemi, T.fs17, NVG_ALIGN_LEFT, ink3,
                           "or KERN-DATA/setlist.txt on a computer: one project name a line, in playing order");
            }
            return;
        }
        nvgSave(vg);
        nvgIntersectScissor(vg, table_.x, list_.y, table_.w, list_.h);
        const float y0 = list_.y - scroll_.x;
        const bool have = set_valid(ev, sel_);
        const float sy = y0 + sel_y_.x;
        if (have) g.rect(table_.x, sy + 1, table_.w, rh - 1, hex(T.field));
        const int first = std::max(0, int(scroll_.x / rh) - 1);
        for (int i = first; i < n; ++i) {
            const float y = y0 + float(i) * rh;
            if (y > list_.b()) break;
            draw_row(g, f, ev, i, {table_.x, y, table_.w, rh});
            g.hrule(table_.x, y + rh, table_.w, hex(T.rule_faint));
        }
        if (have) g.hand(table_.x + 1, sy + 1, table_.w - 2, rh - 1, 1.f, -1.f, 2 * U, hex(T.light));
        nvgRestore(vg);
        const float max = max_scroll(n);
        if (max > 0) {   // a 2 px thumb on the table's right rule while there is more than fits
            const float frac = list_.h / (list_.h + max), th_h = std::max(5 * U, list_.h * frac);
            const float pos = std::clamp(scroll_.x / max, 0.f, 1.f);
            g.rect(table_.r() - T.rule_heavy - 1, list_.y + pos * (list_.h - th_h), T.rule_heavy, th_h, hex(T.text3));
        }
    }

    void draw_row(Gfx& g, Frame& f, const EngineView& ev, int i, Rect r) {
        const float U = T.grid_unit;
        const float cn = r.x + 5 * U, cid = r.x + 7 * U, cname = r.x + 9 * U, cbpm = r.r() - 2 * U;
        const uint8_t fl = set_row_flags(ev, i);
        const bool open = fl & kSetOpen, missing = fl & kSetMissing, played = fl & kSetPlayed, sel = i == sel_;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), faint = hex(T.faint), amber = hex(T.queue);
        // A song that just opened: its row flashes reversed (decays).
        if (open && f.now - land_t_ < 0.6) g.reversed(r.x + 1, r.y + 1, r.w - 2, r.h - 1, 0.25f * decay(float(f.now - land_t_), T.pulse_tap));
        if (fl & kSetWaiting) g.pending(r.x + 1, r.y + 1, r.w - 2, r.h - 1);
        const float ny = r.y + 2 * U - 2, sy = r.y + 5 * U + 2;   // name and state-line cap tops
        char s[64];
        std::snprintf(s, sizeof s, "%02d", i + 1);
        g.text_cap(cn, ny + 2, kMonoBold, T.fs20, NVG_ALIGN_RIGHT, missing || played ? faint : open ? ink : ink3, s);
        const int pj = set_project(ev, i);
        if (pj >= 0) g.rect(cid - U * .5f, ny + 2, U, U, track_col(project_colour(ev.proj[pj])));
        else g.frame(cid - U * .5f, ny + 2, U, U, T.rule_w, faint);
        char caps[kProjectNameLen + 1];
        set_caps(ev.setlist_name[i], caps, sizeof caps);
        const NVGcolor nc = missing ? faint : played ? ink3 : (sel || open) ? ink : mix(ink2, ink, 0.5f);
        g.text_fit(cname, ny + T.fs24 * T.cap_h, cbpm - 10 * U - cname, sel || open ? kSansBold : kSansSemi, T.fs24,
                   NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, nc, caps);
        // The state line: tags, then what it means now.
        float x = cname;
        if (open) x = tag(g, x, sy, "OPEN", ink, true);
        if (missing) x = tag(g, x, sy, "MISSING", hex(T.set_missing), false);
        else if ((fl & kSetNext) && !(fl & kSetWaiting)) x = tag(g, x, sy, "NEXT", ink2, false);
        char buf[64];
        const char* st = set_row_text(ev, i, buf, sizeof buf);
        // Beside the NEXT tag only the read-ahead ("READY"); the tag says NEXT.
        if (st && (fl & kSetNext) && !(fl & (kSetWaiting | kSetMissing))) {
            const SetPreload p = set_preload(ev);
            st = p == SetPreload::Failed ? "READ AHEAD FAILED: NEXT READS IT FIRST" : p == SetPreload::None ? nullptr : set_preload_word(p);
        }
        if (st) g.legend(x, sy, st, (fl & kSetWaiting) ? amber : ink3);
        else if (played) g.legend(x, sy, "PLAYED", faint);
        if (ev.version >= 74) {
            const int ending = setlist_ending_choice(ev.setlist_end[i], ev.setlist_end_bars[i]);
            g.legend(cbpm, sy, kSetEndingLabels[ending], missing ? faint : ink3, NVG_ALIGN_RIGHT);
        }
        // Its tempo, from the card's list.
        if (pj >= 0 && !(ev.proj[pj].flags & kProjBroken)) {
            std::snprintf(s, sizeof s, "%.0f", double(ev.proj[pj].bpm));
            g.text_cap(cbpm, ny, kMonoBold, T.fs24, NVG_ALIGN_RIGHT, missing || played ? ink3 : sel ? ink : ink2, s);
        }
        // Being removed: a red rule along the row's foot grows as the hold runs.
        if (sel && holding_ == kRemove) {
            const float k = std::clamp(float(f.now - hold_t0_) / kHoldS, 0.f, 1.f);
            g.rect(r.x, r.b() - T.rule_heavy - 1, r.w * k, T.rule_heavy + 1, hex(T.rec));
        }
    }

    // The selected entry: legend, name, readouts, what happens to it; then the actions.
    void draw_detail(Gfx& g, Frame& f, const EngineView& ev) {
        const float U = T.grid_unit;
        const Rect d = detail_;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3);
        const float x = d.x + 2 * U, ry = d.y + T.proj_detail_name, rh = 7 * U, sty = ry + rh;
        const float acts = button_rect(kNext).y;
        g.hrule(d.x, acts, d.w);
        if (set_valid(ev, sel_)) {
            g.hrule(d.x, ry, d.w);
            g.hrule(d.x, sty, d.w);
            const uint8_t fl = set_row_flags(ev, sel_);
            const float ly = d.y + U + 2;
            char s[96], caps[kProjectNameLen + 1];
            std::snprintf(s, sizeof s, "#%d OF %d", sel_ + 1, set_count(ev));
            float lx = x + g.legend(x, ly, s) + U;
            if (fl & kSetOpen) tag(g, lx, ly, "OPEN", ink, true);
            const int pj = set_project(ev, sel_);
            if (pj >= 0) g.rect(d.r() - 3 * U, ly, U, U, track_col(project_colour(ev.proj[pj])));
            set_caps(ev.setlist_name[sel_], caps, sizeof caps);
            g.text_fit(x, d.y + 4 * U + T.fs40 * T.cap_h, d.w - 4 * U, kSansBold, T.fs40, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       (fl & kSetMissing) ? ink3 : ink, caps);
            // Readouts from the card's list: BPM, TRACKS, PATTERNS.
            const float cx[4] = {d.x, d.x + 12 * U, d.x + 24 * U, d.x + 36 * U};
            for (int k = 1; k < 4; ++k) g.vrule(cx[k], ry, rh, hex(T.rule_faint));
            const float cl = ry + U + 2, cv = ry + 3 * U + 2;
            g.legend(cx[0] + 2 * U, cl, "BPM");
            g.legend(cx[1] + 2 * U, cl, "TRACKS");
            g.legend(cx[2] + 2 * U, cl, "PATTERNS");
            g.legend(cx[3] + 2 * U, cl, "IN THE SET");
            if (pj >= 0 && !(ev.proj[pj].flags & kProjBroken)) {
                const ProjectEntry& e = ev.proj[pj];
                int used = 0;
                for (int p = 0; p < kPatterns; ++p) used += (e.used_mask >> p) & 1;
                std::snprintf(s, sizeof s, "%.0f", double(e.bpm));
                g.text_cap(cx[0] + 2 * U, cv, kMonoBold, T.fs22, NVG_ALIGN_LEFT, ink, s);
                std::snprintf(s, sizeof s, "%d", int(e.track_count));
                g.text_cap(cx[1] + 2 * U, cv, kMonoBold, T.fs22, NVG_ALIGN_LEFT, ink, s);
                std::snprintf(s, sizeof s, "%d", used);
                g.text_cap(cx[2] + 2 * U, cv, kMonoBold, T.fs22, NVG_ALIGN_LEFT, ink, s);
            } else {
                g.text_cap(cx[0] + 2 * U, cv + 2, kSansSemi, T.fs17, NVG_ALIGN_LEFT, ink3,
                           (fl & kSetMissing) ? "NOT ON THE CARD" : "NOT IN THE NEWEST 48");
            }
            int times = 0;
            for (int k = 0; k < set_count(ev); ++k) times += set_is(ev, k, ev.setlist_name[sel_]) ? 1 : 0;
            std::snprintf(s, sizeof s, "%dx", times);
            g.text_cap(cx[3] + 2 * U, cv, kMonoBold, T.fs22, NVG_ALIGN_LEFT, times > 1 ? ink : ink3, s);
            draw_status(g, ev, fl, {d.x, sty, d.w, acts - sty});
        } else {
            const bool none = !set_on(ev);
            g.text_cap(x, d.y + 3 * U, kSansBold, T.fs30, NVG_ALIGN_LEFT, ink2, none ? "NO SONGS YET" : "NOTHING SELECTED");
            g.text_cap(x, d.y + 9 * U, kSansSemi, T.fs17, NVG_ALIGN_LEFT, ink3,
                       none ? "ADD OPEN PROJECT starts the set with the open one" : "MENU, pad 5 on the panel: the jog browses");
        }
        draw_next(g, f, ev);
        draw_buttons(g, f, ev);
    }

    // What happens to the selected entry: waiting for the line (amber, and what cancels it), what
    // NEXT does with it, missing, open.
    void draw_status(Gfx& g, const EngineView& ev, uint8_t fl, Rect r) {
        const float U = T.grid_unit;
        const float ly = r.y + U + 2, ty = r.y + 3 * U + 4, x = r.x + 2 * U, w = r.w - 4 * U;
        char a[96] = "", b[96] = "";
        NVGcolor lc = hex(T.text3), c = hex(T.text);
        if (fl & kSetWaiting) {   // amber type; the NEXT cell below carries the frame
            lc = c = hex(T.queue);
            std::snprintf(a, sizeof a, "GO AGAIN CANCELS \xC2\xB7 SO DOES SHIFT + MENU");
            set_row_text(ev, sel_, b, sizeof b);
        } else if (fl & kSetMissing) {
            c = hex(T.set_missing);
            std::snprintf(a, sizeof a, "NO FOLDER IN PROJECTS/ OF THAT NAME");
            std::snprintf(b, sizeof b, "MISSING \xC2\xB7 NEXT SKIPS IT");
        } else if (fl & kSetOpen) {
            std::snprintf(a, sizeof a, "THE SET'S POSITION");
            std::snprintf(b, sizeof b, "OPEN NOW");
        } else if (fl & kSetNext) {
            const SetPreload p = set_preload(ev);
            std::snprintf(a, sizeof a, "%s", p == SetPreload::Ready     ? "READ AHEAD: OPENS AT THE LINE WITHOUT A CARD READ"
                                             : p == SetPreload::Reading ? "BEING READ AHEAD WHILE THIS SONG PLAYS"
                                             : p == SetPreload::Failed  ? "THE READ AHEAD FAILED: NEXT READS IT FIRST"
                                                                        : "WHAT NEXT OPENS");
            std::snprintf(b, sizeof b, "NEXT%s%s", p != SetPreload::None ? " \xC2\xB7 " : "", set_preload_word(p));
        } else if (fl & kSetPlayed) {
            std::snprintf(a, sizeof a, "BEFORE THE SET'S POSITION");
            std::snprintf(b, sizeof b, "PLAYED");
            c = hex(T.text2);
        } else {
            std::snprintf(a, sizeof a, "LATER IN THE SET");
            std::snprintf(b, sizeof b, "GO OPENS IT AT THE LINE");
            c = hex(T.text2);
        }
        if (a[0]) g.legend(x, ly, a, lc);
        if (b[0]) g.text_fit(x, ty + T.fs20 * T.cap_h, w, kSansBold, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, c, b);
    }

    // NEXT: the song SHIFT + MENU opens and when, at the stage floors (a live decision): the legend
    // line at type.size.live, the name at type.size.next. While a change waits: CANCEL, amber.
    void draw_next(Gfx& g, Frame& f, const EngineView& ev) {
        const float U = T.grid_unit;
        const Rect r = button_rect(kNext);
        const bool en = enabled(ev, kNext), waits = ev.version >= 13 && ev.proj_queued;
        const NVGcolor amber = hex(T.queue), ink = hex(T.text), ink3 = hex(T.text3), faint = hex(T.faint);
        const float tap_k = decay(float(f.now - tap_t_[kNext]), T.pulse_tap);
        if (en && tap_k > 0.01f) g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1, 0.25f * tap_k);
        if (en && (pressed_ == kNext || tap_k > 0.01f))
            g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, std::max(pressed_ == kNext ? 1.f : 0.f, tap_k), -U * .5f, 2 * U, hex(T.light));
        char leg[96], name[kProjectNameLen + 1];
        const float x = r.x + 2 * U, w = r.w - 4 * U, leg_y = r.y + 2 * U, name_y = r.y + 6 * U;
        if (waits) {
            g.pending(r.x + 1, r.y + 1, r.w - 1, r.h - 1);
            if (!set_next_legend(ev, leg, sizeof leg))
                std::snprintf(leg, sizeof leg, "%s \xC2\xB7 AT BAR %u", ev.proj_queued_back ? "BACK TO" : "NEXT PROJECT",
                              unsigned(ev.proj_queued_bar) + 1);
            live_text(g, x, leg_y, w, kSansSemi, T.fs_live, T.live_min_text, NVG_ALIGN_LEFT, amber, leg);
            set_caps(ev.proj_queued_name, name, sizeof name);
            live_text(g, x - 2, name_y, w - 18 * U, kSansBold, T.fs_next, T.live_min, NVG_ALIGN_LEFT, amber, name);
            g.text_cap(r.r() - 2 * U, name_y + (T.fs_next - T.fs20) * T.cap_h * .5f, kSansBold, T.fs20, NVG_ALIGN_RIGHT, amber, "CANCEL");
            g.legend(r.r() - 2 * U, r.b() - 2 * U - T.fs_legend * T.cap_h, "SHIFT + MENU AGAIN", amber, NVG_ALIGN_RIGHT);
            return;
        }
        if (!set_valid(ev, ev.setlist_next)) {
            g.legend(x, leg_y + (T.fs_live - T.fs_legend) * T.cap_h, set_on(ev) ? "NEXT  \xE2\x80\x94  END OF THE SET" : "NEXT  \xE2\x80\x94", faint);
            return;
        }
        const SetPreload p = set_preload(ev);
        char when[48];
        when_text(ev, when, sizeof when);
        std::snprintf(leg, sizeof leg, "NEXT SONG %d/%d%s%s \xC2\xB7 %s", int(ev.setlist_next) + 1, set_count(ev),
                      p != SetPreload::None ? " \xC2\xB7 " : "", set_preload_word(p), when);
        live_text(g, x, leg_y, w, kSansSemi, T.fs_live, T.live_min_text, NVG_ALIGN_LEFT, ink, leg);
        set_caps(ev.setlist_name[ev.setlist_next], name, sizeof name);
        live_text(g, x - 2, name_y, w - 18 * U, kSansBold, T.fs_next, T.live_min, NVG_ALIGN_LEFT, ink, name);
        g.text_cap(r.r() - 2 * U, name_y + (T.fs_next - T.fs20) * T.cap_h * .5f, kSansBold, T.fs20, NVG_ALIGN_RIGHT, en ? ink : faint, "NEXT");
        g.legend(r.r() - 2 * U, r.b() - 2 * U - T.fs_legend * T.cap_h, "OR SHIFT + MENU", ink3, NVG_ALIGN_RIGHT);
    }

    // Ruled action cells; a tap flashes the cell reversed,
    // the finger on it is the hand; REMOVE vermilion, its hold fills it from the left.
    void draw_buttons(Gfx& g, Frame& f, const EngineView& ev) {
        const float U = T.grid_unit;
        const bool waits = ev.version >= 13 && ev.proj_queued;
        const int waiting = set_waiting(ev);
        for (int b = kGo; b < kBtnCount; ++b) {
            const Rect r = button_rect(b);
            g.hrule(r.x, r.y, r.w);
            if (b == kAdd || b == kDown || b == kEnding) g.vrule(r.x, r.y, r.h);
            const bool en = enabled(ev, b);
            const char* label = "";
            const char* sub = nullptr;
            char subbuf[64];
            NVGcolor fg = hex(en ? T.text : T.faint), sc = hex(T.text3);
            switch (b) {
            case kGo:
                if (waits && sel_ == waiting) {
                    label = "CANCEL";
                    sub = "THE WAITING SONG";
                    if (en) fg = sc = hex(T.queue);   // amber type; the NEXT cell carries the frame
                } else {
                    label = "GO";
                    if (!set_valid(ev, sel_)) sub = nullptr;
                    else if (set_missing(ev, sel_)) sub = "MISSING";
                    else if (!waits && sel_ == ev.setlist_pos) sub = "OPEN NOW";
                    else if (waits) sub = "IN PLACE OF THE WAITING ONE";
                    else {
                        char when[48];
                        when_text(ev, when, sizeof when);
                        std::snprintf(subbuf, sizeof subbuf, "THIS SONG %s", when);
                        sub = subbuf;
                    }
                }
                break;
            case kAdd: {
                label = "ADD OPEN PROJECT";
                const int k = ev.version >= 7 ? set_find(ev, ev.project_name) : -1;
                if (en && k >= 0) std::snprintf(subbuf, sizeof subbuf, "IT IS #%d \xC2\xB7 ADDS IT AGAIN", k + 1);
                else std::snprintf(subbuf, sizeof subbuf, "AS #%d, AT THE END", set_count(ev) + 1);
                sub = en ? subbuf : set_count(ev) >= kSetListMax ? "THE SET IS FULL" : nullptr;
                break;
            }
            case kUp: label = "MOVE UP"; break;
            case kDown: label = "MOVE DOWN"; break;
            case kRemove:
                label = "REMOVE";
                sub = "HOLD TO REMOVE FROM SET";
                if (en) fg = hex(T.rec);
                break;
            case kEnding:
                label = en ? kSetEndingLabels[setlist_ending_choice(ev.setlist_end[sel_], ev.setlist_end_bars[sel_])] : "ENDING";
                sub = en ? "SONG ENDING \xC2\xB7 TAP TO CHANGE" : nullptr;
                break;
            default: break;
            }
            const float tap_k = decay(float(f.now - tap_t_[b]), T.pulse_tap);
            if (en && tap_k > 0.01f) g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1, 0.25f * tap_k);
            if (en && (pressed_ == b || tap_k > 0.01f))
                g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, std::max(pressed_ == b ? 1.f : 0.f, tap_k), -U * .5f, 2 * U, hex(T.light));
            if (b == kRemove && holding_ == kRemove) {
                const float fill = std::clamp(float(f.now - hold_t0_) / kHoldS, 0.f, 1.f);
                g.rect(r.x + 1, r.y + 1, (r.w - 1) * fill, r.h - 1, hex(T.rec));
                label = "HOLD\xE2\x80\xA6";
                sub = nullptr;
                fg = fill > 0.5f ? hex(T.ink) : hex(T.rec);
            }
            const float cap = T.fs20 * T.cap_h, sub_cap = T.fs_legend * T.cap_h;
            const float ty = sub ? r.y + (r.h - cap - U - sub_cap) * .5f : r.y + (r.h - cap) * .5f;
            g.text_cap(r.x + 2 * U, ty, b == kGo ? kSansBold : kSansSemi, T.fs20, NVG_ALIGN_LEFT, fg, label);
            if (sub) g.legend(r.x + 2 * U, ty + cap + U, sub, sc);
        }
    }

    Rect top_, table_, list_, detail_, projects_;
    uint32_t gen_ = 0;
    int sel_ = -1, hw_cursor_ = -1;
    char sel_name_[kProjectNameLen] = {};
    uint8_t pos_seen_ = 255;
    Spring scroll_{0, T.sp_ui};
    Spring sel_y_{0, T.sp_panel};
    bool dragging_ = false;
    float drag_y_ = 0;
    int pressed_ = -1, holding_ = -1;
    int pointer_ = -1, press_row_ = -1;
    uint32_t press_gen_ = 0;
    double hold_t0_ = 0, land_t_ = -10, tap_any_ = -10;
    double tap_t_[kBtnCount + 1] = {-10, -10, -10, -10, -10, -10, -10, -10};
};

Widget* make_setlist(Widget& parent) { return parent.add<SetListPage>(); }

}  // namespace kern::ui
