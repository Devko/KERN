// KERN UI: PROJECTS, the project list on the card (02 §8). Shown while MENU (or LOAD) is latched on
// the panel, or from its header tab. Left: every project, newest first, as rows with the name, when
// it was saved, its tempo and a mini-preview of its sixteen pattern colours; the list scrolls with
// momentum and rubber-band edges (08 §7). Right: the selected project large, with LOAD, SAVE,
// SAVE AS (touch keyboard), NEW, DUPLICATE and DELETE (hold to confirm: the project moves to
// Trash/ on the card, never erased). A banner offers the autosave after an unclean end.
//
// Screen follows hardware: with MENU on the panel the jog's cursor (SurfaceView.proj_cursor) is the
// selection, the highlight slides to it and the list scrolls it into view.
//
// Graphite & Light (spikes/ui-look): the list is a slab with the rows on it, the selected row lifted
// and framed in white (the hand) that slides between rows; a row's sixteen patterns are small chips
// lit in their colours, dates and tempo in mono. The selected project is a slab of its own with a
// wash of its colour, its patterns as lit cells (empty ones recessed) and the actions as raised
// tiles: only DELETE is red, its hold fills red; amber means "will happen" (unsaved edits, LOAD / NEW
// asking first, the recovery banner). The name sheet floats over the page, its keys raised tiles.
// Sizes are theme tokens (tokens.def, layout.projects.*).
//
// The instrument panel (look.panel, spikes/ui-look-2/panel): a title row of ruled cells (the card,
// what the storage does, the open project); the list as a ruled table (ID mark, NAME, SAVED, BPM,
// TRACKS, the 16 patterns as tiny blocks), the selection (the jog cursor) in crop marks, OPEN a
// reversed tag, unsaved edits the amber dot; the selected project on the right: its name at 40,
// readout cells, its patterns as a ruled 8 x 2 strip, a status cell (a load waiting for the line:
// amber, "LOADS AT BAR n" and what cancels it; UNDO's way back), the actions as ruled cells (DELETE
// red, its hold fills it red). The name sheet: a ruled field, ruled suggestion cells and a ruled
// keyboard.
//
// D1 (EngineView v13): LOAD while playing waits for the launch line (proj_queued, proj_queued_name,
// proj_queued_bar); LOAD on the waiting project, or on the open one, becomes CANCEL LOAD
// (Cmd::ProjectCancel), as MENU's push does on the panel (personalities/step/menu.cpp). After a
// switch UNDO brings the previous project back (proj_undo_back, proj_back_name); while that swap
// waits, UNDO again cancels it.
#include "ipc/launch_feedback.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <strings.h>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/project_earlier.hpp"
#include "ui/app/setlist_logic.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

// Layout (tokens.def, layout.projects.*).
const float &kListW = T.proj_list_w, &kTopH = T.proj_top_h, &kRowH = T.proj_row_h, &kRowGap = T.proj_row_gap;
const float &kCell = T.proj_chip, &kCellGap = T.proj_chip_gap;       // a row's mini-preview
const float &kBigCell = T.proj_cell, &kBigGap = T.proj_cell_gap;     // the detail slab's pattern grid
const float &kBtnH = T.proj_btn_h, &kBtnGap = T.proj_btn_gap, &kBannerH = T.proj_banner_h;
constexpr float kSlabPad = 10;   // rows inside the list slab
// Behaviour (not look).
constexpr float kFriction = 4.0f;                       // 1/s: fling decay
constexpr float kHoldS = 0.9f;                          // DELETE hold to confirm
constexpr float kArmS = 3.0f;                           // LOAD / NEW over unsaved edits: tap again within
constexpr int kNameMax = kProjectNameLen - 1;

// --------------------------------------------------------------------------------------------------

constexpr const char* kKeyRows[4] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM_<"};

const char* busy_text(int b) {
    switch (b) {
    case 1: return "SAVING";
    case 2: return "LOADING";
    case 3: return "WORKING";
    default: return "";
    }
}

// "today 14:32", "yesterday 09:10", "12 Dec 14:32", "12 Dec 2025".
void when(char* out, size_t n, uint32_t t) {
    if (t == 0) { std::snprintf(out, n, "never saved"); return; }
    const time_t now = std::time(nullptr), tt = time_t(t);
    struct tm a, b;
    localtime_r(&now, &a);
    localtime_r(&tt, &b);
    const long days = long(a.tm_yday) - long(b.tm_yday) + 365L * (a.tm_year - b.tm_year);
    if (days == 0) std::strftime(out, n, "today %H:%M", &b);
    else if (days == 1) std::strftime(out, n, "yesterday %H:%M", &b);
    else if (a.tm_year == b.tm_year) std::strftime(out, n, "%e %b %H:%M", &b);
    else std::strftime(out, n, "%e %b %Y", &b);
    if (out[0] == ' ') std::memmove(out, out + 1, std::strlen(out));
}

int project_colour(const ProjectEntry& e) {
    int p = 0;
    while (p < kPatterns && !(e.used_mask & (1u << p))) ++p;
    return e.colour[p < kPatterns ? p : 0];
}

struct Button {
    Rect r;
    const char* label;
    int id;
};
enum BtnId { kLoad, kSave, kSaveAs, kDuplicate, kNew, kDemo, kEarlier, kRename, kDelete, kBtnCount };
constexpr int kBtnRows = 4;
constexpr const char* kButtonLabel[kBtnCount] = {
    "LOAD", "SAVE", "SAVE AS", "DUPLICATE", "NEW EMPTY", "LOAD DEMO", "EARLIER SAVES", "RENAME", "DELETE"
};
constexpr int kHistoryClose = -2, kHistoryRetry = -3, kOutsideHistory = -4;
constexpr int kHistoryTab = -5, kStagePrev = -6, kStageNext = -7, kStageDiscardHit = 32, kStagePage = 5;
constexpr double kEarlierWait = 2.;

}  // namespace

class ProjectsPage : public Widget {
public:
    bool hittable() const override { return true; }

    // Title row on the ground; under it two slabs: the list (rows inside, kSlabPad from the edge)
    // and the selected project.
    void layout() override {
        if (panel_look()) {
            // Ruled bands: the title row, then the list table (column legends, rows) and the detail.
            top_ = {rect.x, rect.y, rect.w, kTopH};
            lslab_ = {rect.x, top_.b(), kListW, rect.b() - top_.b()};
            list_ = {lslab_.x, lslab_.y + T.proj_head_h, lslab_.w, lslab_.h - T.proj_head_h};
            detail_ = {lslab_.r(), top_.b(), rect.r() - lslab_.r(), lslab_.h};
            layout_keys();
            return;
        }
        top_ = {rect.x + T.pad, rect.y + 4, rect.w - 2 * T.pad, kTopH};
        const float y = top_.b() + 6, b = rect.b() - 12;
        lslab_ = {rect.x + T.pad, y, kListW, b - y};
        list_ = lslab_.inset(kSlabPad);
        detail_ = {lslab_.r() + T.pad, y, rect.r() - T.pad - (lslab_.r() + T.pad), b - y};
        layout_keys();
    }

    // ---------------------------------------------------------------- update

    void update(Frame& f) override {
        const Model& m = f.m;
        const EngineView& ev = m.ev;
        const int n = has_list(m) ? ev.proj_count : 0;
        dt_ = f.dt;
        now_ = f.now;

        // A new list (saved, deleted, duplicated): rows cascade in; the selection stays on its name.
        if (has_list(m) && ev.proj_gen != gen_) {
            if (gen_ != 0) cascade_t_ = f.now;
            else cascade_t_ = f.now - 10;   // the first list just appears
            gen_ = ev.proj_gen;
            sel_ = -1;
            for (int i = 0; i < n; ++i)
                if (sel_name_[0] && std::strcmp(ev.proj[i].name, sel_name_) == 0) sel_ = i;
            if (sel_ < 0 && n > 0) select(ev, ev.proj_current != 255 ? ev.proj_current : 0);
        }
        if (sel_ >= n) select(ev, n - 1);
        // The jog's cursor is the selection while MENU is on the panel.
        if (m.sv.peek == Mode::Menu && n > 0) {
            const int c = std::min<int>(m.sv.proj_cursor, n - 1);
            if (c != hw_cursor_) {
                hw_cursor_ = c;
                select(ev, c);
                reveal(c);
            }
        } else {
            hw_cursor_ = -1;
        }
        const char* hw_history = m.sv.peek == Mode::Menu ? m.sv.project_earlier_name : "";
        if (hw_history[0] && (std::strcmp(hw_history, hw_history_) != 0 || m.sv.project_earlier_base != hw_history_base_)) {
            std::snprintf(hw_history_, sizeof hw_history_, "%s", hw_history);
            hw_history_base_ = m.sv.project_earlier_base;
            history_requested_ = f.now;
            earlier_.follow(hw_history_, hw_history_base_);
        } else if (!hw_history[0] && hw_history_[0]) {
            hw_history_[0] = 0;
            earlier_.close();
        }
        const bool showing_stage = m.sv.peek == Mode::Menu && m.sv.project_stage_active;
        if (showing_stage && (!stage_view_ || stage_cursor_ != int(m.sv.project_earlier_cursor))) {
            stage_cursor_ = m.sv.project_earlier_cursor;
            stage_page_ = stage_cursor_ / kStagePage;
        }
        stage_view_ = showing_stage;
        stage_page_ = std::min(stage_page_, stage_pages(ev) - 1);
        // A load that waited for the line and went without landing (cancelled): nothing pends.
        if (q_was_ && !ev.proj_queued && pending_[0] && std::strcmp(ev.project_name, pending_) != 0 && !ev.project_busy)
            pending_[0] = 0;
        q_was_ = ev.version >= 13 && ev.proj_queued;
        // A pending load lands: flash its row.
        if (pending_[0] && std::strcmp(ev.project_name, pending_) == 0 && !ev.project_busy) {
            pending_[0] = 0;
            land_t_ = f.now;
            land_.snap(1.06f);
            land_.set(1.f);
        }

        // Scroll: finger, fling with friction, rubber band at the ends, or a spring to a target.
        const float max = max_scroll(n);
        // The finger's velocity, per frame: the moves of one frame share f.now, so a per-move
        // dy / dt saw ~1 ms and flung ~16x too fast. A frame with no move counts as still.
        if (dragging_) {
            vel_ = 0.7f * vel_ + 0.3f * (-drag_dy_ / std::max(f.dt, 1e-3f));
            drag_dy_ = 0;
            f.keep_alive();
        }
        if (!dragging_) {
            if (std::fabs(vel_) > 4.f) {
                scroll_.snap(scroll_.x + vel_ * f.dt);
                vel_ *= std::exp(-kFriction * f.dt);
                if (scroll_.x < 0 || scroll_.x > max) vel_ *= std::exp(-18.f * f.dt);   // past an end: brake hard
                f.keep_alive();
            } else {
                vel_ = 0;
                if (scroll_.x < 0) scroll_.set(0);
                else if (scroll_.x > max) scroll_.set(max);
            }
            if (std::fabs(vel_) <= 4.f && scroll_.step(f.dt)) f.keep_alive();
        }
        sel_y_.set(float(std::max(sel_, 0)) * (kRowH + kRowGap));
        if (sel_y_.step(f.dt)) f.keep_alive();
        sel_k_.set(sel_ >= 0 ? 1.f : 0.f);
        if (sel_k_.step(f.dt)) f.keep_alive();
        banner_.set(has_list(m) && ev.recovery ? 1.f : 0.f);
        if (banner_.step(f.dt)) f.keep_alive();
        if (land_.step(f.dt)) f.keep_alive();
        detail_k_.set(1.f);
        if (detail_k_.step(f.dt)) f.keep_alive();
        sheet_.set(sheet_open_ ? 1.f : 0.f);
        if (sheet_.step(f.dt)) f.keep_alive();
        if (f.now - cascade_t_ < 1.0 || ev.project_busy || holding_ >= 0 || armed_ >= 0 || sheet_open_ ||
            pending_[0] || f.now - press_t_ < 0.4)
            f.keep_alive();
        if (armed_ >= 0 && f.now - armed_t_ > kArmS) armed_ = -1;
        if (earlier_.active() && ((!earlier_.ready(ev) && now_ - history_requested_ < kEarlierWait) ||
                                  earlier_.confirmation_visible(ev, now_)))
            f.keep_alive();
        if (pressed_ >= 0 && (sel_ != press_row_ || ev.proj_gen != press_gen_ ||
                              history_active() || inert || !enabled(m, pressed_)))
            pressed_ = holding_ = -1;
        if (offer_ >= 0 && !same_offer(ev)) offer_ = -1;
        // DELETE held long enough: it goes.
        if (holding_ == kDelete && f.now - hold_t0_ >= kHoldS) {
            holding_ = -1;
            if (sel_ >= 0 && sel_ < n) {
                f.act.cmd(Cmd::ProjectDelete, 0, 0, 0, press_row_, int32_t(press_gen_));
                gone_t_ = f.now;
                gone_row_ = sel_;
            }
        }
    }

    // ---------------------------------------------------------------- draw

    void draw(Frame& f) override {
        Gfx& g = f.g;
        const Model& m = f.m;
        const EngineView& ev = m.ev;
        const bool ok = has_list(m);
        if (panel_look()) {
            draw_top_panel(g, f, ev, ok);
            draw_list_panel(g, f, ev, ok);
            if (history_active()) draw_history(g, m);
            else draw_detail_panel(g, f, ev, ok);
            if (sheet_.x > 0.01f) draw_sheet_panel(g, f, ev);
            return;
        }
        draw_top(g, f, ev, ok);
        draw_list(g, f, ev, ok);
        if (history_active()) draw_history(g, m);
        else draw_detail(g, f, ev, ok);
        if (sheet_.x > 0.01f) draw_sheet(g, f, ev);
    }

    // ---------------------------------------------------------------- input

    bool press(Frame& f, Pointer& p) override {
        if (pointer_ >= 0) return false;
        press_t_ = f.now;
        if (sheet_open_) { sheet_press(f, p); return true; }
        if (history_active()) {
            history_down_[p.id] = history_at(f.m.ev, p.x, p.y);
            history_pressed_gen_[p.id] = history_gen(f.m.ev);
            return true;
        }
        history_down_[p.id] = kOutsideHistory;
        pointer_ = p.id;
        press_row_ = sel_;
        press_gen_ = f.m.ev.proj_gen;
        if (panel_look() && set_cell().contains(p.x, p.y)) { set_down_ = true; return true; }
        if (banner_rect().contains(p.x, p.y) && banner_.x > 0.5f) {
            offer_ = f.m.ev.recovery ? offer_at(p.x, p.y) : -1;
            offer_time_ = f.m.ev.recovery_time;
            return true;
        }
        if (list_body().contains(p.x, p.y)) {
            dragging_ = true;
            vel_ = 0;
            scroll_.snap(scroll_.x);
            drag_y_ = p.y;
            drag_dy_ = 0;
            return true;
        }
        const int b = button_at(p.x, p.y);
        if (b >= 0) {
            pressed_ = enabled(f.m, b) ? b : -1;
            if (pressed_ == kDelete) {
                holding_ = kDelete;
                hold_t0_ = f.now;
            }
            return true;
        }
        pointer_ = -1;
        return false;
    }

    void drag(Frame& f, Pointer& p) override {
        if (p.id != pointer_) return;
        if (p.moved || button_at(p.x, p.y) != pressed_) holding_ = pressed_ = -1;
        if (p.moved || offer_at(p.x, p.y) != offer_) offer_ = -1;
        if (!dragging_) return;
        const float dy = p.y - drag_y_;
        drag_y_ = p.y;
        drag_dy_ += dy;   // update() turns it into velocity
        const float max = max_scroll(has_list(f.m) ? f.m.ev.proj_count : 0);
        // Past an end the list follows at a third of the finger (rubber band).
        const bool past = scroll_.x < 0 || scroll_.x > max;
        scroll_.snap(scroll_.x - dy * (past ? 0.33f : 1.f));
        f.keep_alive();
    }

    void release(Frame& f, Pointer& p) override {
        const EngineView& ev = f.m.ev;
        if (pointer_ == p.id) {
            pointer_ = -1;
            if (history_active() || sheet_open_ || inert || !visible) {
                dragging_ = set_down_ = false;
                offer_ = pressed_ = holding_ = -1;
                return;
            }
        }
        if (sheet_open_) { sheet_release(f, p); return; }
        if (history_active() || history_down_[p.id] != kOutsideHistory) {
            history_release(f, p);
            return;
        }
        if (set_down_) {   // LV23: the SET LIST cell pins that page (MENU pad 5 on the panel)
            set_down_ = false;
            if (set_cell().contains(p.x, p.y)) {
                set_tap_t_ = f.now;
                f.act.pin(Page::SetList);
            }
            return;
        }
        if (dragging_) {
            dragging_ = false;
            if (!p.moved) {
                vel_ = 0;
                const int i = row_at(p.y);
                if (i >= 0 && i < ev.proj_count) {
                    if (i == sel_ && armed_ != kLoad) {}   // a second tap on the selection: nothing
                    select(ev, i);
                    // In MENU the screen chose: hw_cursor_ keeps the jog's cursor, so the jog takes
                    // over again on its next move (not on the next frame).
                }
            } else if (std::fabs(vel_) < 60.f) {
                vel_ = 0;
            }
            return;
        }
        if (offer_ >= 0) {
            if (!p.moved && same_offer(ev) && offer_at(p.x, p.y) == offer_) {
                if (offer_) tap_t_[kBtnCount] = f.now;
                f.act.cmd(Cmd::ProjectRecover, 0, 0, 0, offer_);
            }
            offer_ = -1;
            return;
        }
        const int b = button_at(p.x, p.y);
        const int was = pressed_;
        pressed_ = -1;
        if (holding_ == kDelete) {
            holding_ = -1;
            if (b == kDelete) f.act.toast("Hold DELETE to move it to Trash");
            return;
        }
        if (b < 0 || b != was || !enabled(f.m, b) || press_gen_ != ev.proj_gen || press_row_ != sel_) return;
        tap_t_[b] = f.now;
        const int n = ev.proj_count;
        switch (b) {
        case kLoad:
            if (sel_ < 0 || sel_ >= n) break;
            if (cancels(ev)) {   // the waiting project again, or the open one: cancels (D1), no confirm
                armed_ = -1;
                f.act.cmd(Cmd::ProjectCancel);
                break;
            }
            if (ev.project_dirty && armed_ != kLoad) { arm(kLoad); break; }
            armed_ = -1;
            std::snprintf(pending_, sizeof pending_, "%s", ev.proj[sel_].name);
            f.act.cmd(Cmd::ProjectLoad, 0, 0, 0, sel_, int32_t(ev.proj_gen));
            break;
        case kNew:    // an empty project
        case kDemo:   // the demo, opened as a new project (the card's copy of it is never touched)
            if (ev.project_dirty && armed_ != b) { arm(b); break; }
            armed_ = -1;
            f.act.cmd(Cmd::ProjectNew, 0, 0, 0, b == kDemo ? 1 : 0);
            break;
        case kSave: f.act.cmd(Cmd::ProjectSave); break;
        case kSaveAs: open_sheet(ev, false); break;
        case kEarlier:
            if (sel_ >= 0 && sel_ < ev.proj_count) request_earlier(f, sel_);
            else {
                if (f.m.sv.peek != Mode::Menu) f.act.button(Control::Menu);
                else if (f.m.sv.menu_page != 0) f.act.button(Control::Pad0);
                if (!f.act.history(kHistoryStageTab, ev.project_stage.generation)) f.act.toast("History busy, try again");
            }
            break;
        case kRename:   // WG2: the selected project's folder under a new name
            if (sel_ >= 0 && sel_ < n && !queued(ev)) open_sheet(ev, true);
            else if (queued(ev)) f.act.toast("A load waits for its line: cancel it first");
            break;
        case kDuplicate:
            if (sel_ >= 0 && sel_ < n) f.act.cmd(Cmd::ProjectDuplicate, 0, 0, 0, sel_, int32_t(ev.proj_gen));
            break;
        default: break;
        }
    }

private:
    static bool has_list(const Model& m) { return m.ev.version >= 7; }

    // ---------------------------------------------------------------- geometry

    // LV23: the title row's SET LIST cell, two modules at the list's right edge (panel look).
    Rect set_cell() const { return {lslab_.r() - 2 * T.grid_module, top_.y, 2 * T.grid_module, top_.h}; }
    float banner_h() const { return kBannerH * std::clamp(banner_.x, 0.f, 1.f); }
    Rect banner_rect() const {
        if (panel_look()) return {list_.x, list_.y, list_.w, kBannerH};
        return {list_.x, list_.y, list_.w, kBannerH - 10};
    }
    // The panel: RECOVER and DISMISS are the banner's two right-hand ruled cells (two modules each).
    Rect recover_rect() const {
        const Rect b = banner_rect();
        if (panel_look()) return {b.r() - 4 * T.grid_module, b.y, 2 * T.grid_module, b.h};
        return {b.r() - 312, b.y + 10, 150, b.h - 20};
    }
    Rect dismiss_rect() const {
        const Rect b = banner_rect();
        if (panel_look()) return {b.r() - 2 * T.grid_module, b.y, 2 * T.grid_module, b.h};
        return {b.r() - 154, b.y + 10, 140, b.h - 20};
    }
    int offer_at(float x, float y) const {
        return recover_rect().contains(x, y) ? 1 : dismiss_rect().contains(x, y) ? 0 : -1;
    }
    bool same_offer(const EngineView& ev) const {
        return ev.recovery && !ev.project_busy && banner_.x > .5f &&
               ev.recovery_time == offer_time_ && ev.proj_gen == press_gen_;
    }
    Rect list_body() const { return {list_.x, list_.y + banner_h(), list_.w, list_.h - banner_h()}; }
    float max_scroll(int n) const {
        const float content = float(n) * (kRowH + kRowGap) - kRowGap;
        return std::max(0.f, content - list_body().h);
    }
    int row_at(float y) const {
        const float local = y - list_body().y + scroll_.x;
        if (local < 0) return -1;
        const int i = int(local / (kRowH + kRowGap));
        return local - float(i) * (kRowH + kRowGap) <= kRowH ? i : -1;
    }
    void reveal(int i) {
        const Rect body = list_body();
        const float top = float(i) * (kRowH + kRowGap), bot = top + kRowH;
        float t = scroll_.target;
        if (top < t + 8) t = top - 8;
        if (bot > t + body.h - 8) t = bot - body.h + 8;
        vel_ = 0;
        scroll_.set(std::max(0.f, t));
    }
    void select(const EngineView& ev, int i) {
        sel_ = i;
        if (i >= 0 && i < ev.proj_count) std::snprintf(sel_name_, sizeof sel_name_, "%s", ev.proj[i].name);
        else sel_name_[0] = 0;
        if (armed_ == kLoad) armed_ = -1;
        detail_k_.snap(0.f);
        detail_k_.set(1.f);
    }
    void arm(int b) {
        armed_ = b;
        armed_t_ = now_;
    }
    // D1: a project load waits for the launch line (EngineView v13).
    static bool queued(const EngineView& ev) { return ev.version >= 13 && ev.proj_queued; }
    static bool is_queued(const EngineView& ev, int i) {
        return queued(ev) && i >= 0 && i < ev.proj_count && std::strncmp(ev.proj[i].name, ev.proj_queued_name, kProjectNameLen) == 0;
    }
    static bool is_back(const EngineView& ev, int i) {   // what UNDO would bring back
        return ev.version >= 13 && ev.proj_undo_back && !queued(ev) && i >= 0 && i < ev.proj_count &&
               std::strncmp(ev.proj[i].name, ev.proj_back_name, kProjectNameLen) == 0;
    }
    // LOAD on the selection cancels the waiting load: it is the waiting project, or the open one.
    bool cancels(const EngineView& ev) const {
        return queued(ev) && sel_ >= 0 && sel_ < ev.proj_count && (is_queued(ev, sel_) || sel_ == ev.proj_current);
    }
    bool can_delete(const Model& m) const {
        return sel_ >= 0 && sel_ < m.ev.proj_count && sel_ != m.ev.proj_current;
    }
    bool enabled(const Model& m, int b) const {
        if (!has_list(m) || m.ev.project_busy) return false;
        const bool have = sel_ >= 0 && sel_ < m.ev.proj_count;
        switch (b) {
        case kLoad: return have && (cancels(m.ev) || !(sel_ == m.ev.proj_current && !m.ev.project_dirty));
        case kDuplicate: return have;
        case kEarlier: return have || m.ev.version >= 75;
        case kRename: return have && !queued(m.ev);
        case kDelete: return can_delete(m);
        default: return true;
        }
    }
    Rect history_back() const { return {detail_.r() - 112, detail_.y + 16, 96, 48}; }
    Rect history_retry() const { return {detail_.x + 16, detail_.y + 192, 144, 48}; }
    Rect history_row(int i) const { return {detail_.x + 16, detail_.y + 144 + float(i) * 68, detail_.w - 32, 68}; }
    Rect history_open(int i) const {
        const Rect row = history_row(i);
        return {row.r() - (stage_view_ ? 184 : 144), row.y + 8, stage_view_ ? 88.f : 144.f, 52};
    }
    Rect history_tab() const { return {detail_.r() - 152, detail_.y + 68, 136, 44}; }
    Rect stage_discard(int i) const {
        const Rect row = history_row(i);
        return {row.r() - 88, row.y + 8, 88, 52};
    }
    Rect stage_arrow(bool next) const {
        return {next ? detail_.r() - 92 : detail_.x + 16, history_row(kStagePage - 1).b() + 8, 76, 44};
    }
    bool history_active() const { return stage_view_ || earlier_.active(); }
    uint32_t history_gen(const EngineView& v) const {
        return stage_view_ ? v.project_stage.generation : v.project_earlier.generation;
    }
    int stage_pages(const EngineView& v) const {
        return std::max(1, (int(v.project_stage.count) + kStagePage - 1) / kStagePage);
    }
    int history_at(const EngineView& v, float x, float y) const {
        if (history_back().contains(x, y)) return kHistoryClose;
        if (v.version >= 75 && (!stage_view_ || v.proj_count) && history_tab().contains(x, y)) return kHistoryTab;
        if (stage_view_) {
            if (stage_page_ > 0 && stage_arrow(false).contains(x, y)) return kStagePrev;
            if (stage_page_ + 1 < stage_pages(v) && stage_arrow(true).contains(x, y)) return kStageNext;
            for (int i = 0; i < kStagePage; ++i) {
                const int row = stage_page_ * kStagePage + i;
                if (row >= v.project_stage.count) break;
                if (history_open(i).contains(x, y)) return row;
                if (stage_discard(i).contains(x, y)) return kStageDiscardHit + row;
            }
            return -1;
        }
        if (!earlier_.ready(v))
            return now_ - history_requested_ >= kEarlierWait && history_retry().contains(x, y) ? kHistoryRetry : -1;
        for (int i = 0; i < earlier_.count(v); ++i) {
            if (history_open(i).contains(x, y)) return i;
        }
        return -1;
    }
    void request_earlier(Frame& f, int project) {
        history_requested_ = f.now;
        if (f.m.sv.peek != Mode::Menu) f.act.button(Control::Menu);
        else if (f.m.sv.menu_page != 0) f.act.button(Control::Pad0);
        if (!f.act.history(uint8_t(project), f.m.ev.proj_gen)) f.act.toast("History busy, try again");
    }
    void refresh_history(Frame& f) {
        const EngineView& v = f.m.ev;
        for (int i = 0; i < v.proj_count; ++i) {
            if (std::strcmp(earlier_.name(), v.proj[i].name) != 0) continue;
            request_earlier(f, i);
            return;
        }
        close_history(f);
        f.act.toast("Project is no longer listed");
    }
    void close_history(Frame& f) {
        if (hw_history_[0] || stage_view_) f.act.button(Control::Pad0);
        earlier_.close();
    }
    void history_release(Frame& f, Pointer& p) {
        const int pressed = history_down_[p.id];
        history_down_[p.id] = kOutsideHistory;
        const EngineView& v = f.m.ev;
        if (!history_active() || p.moved || p.long_fired || pressed != history_at(v, p.x, p.y)) return;
        if (pressed == kHistoryClose) {
            close_history(f);
        } else if (pressed == kHistoryRetry && !v.project_busy) {
            refresh_history(f);
        } else if (pressed == kHistoryTab) {
            if (!f.act.history(stage_view_ ? kHistoryEarlierTab : kHistoryStageTab,
                               stage_view_ ? v.proj_gen : v.project_stage.generation))
                f.act.toast("History busy, try again");
        } else if (stage_view_ && (pressed == kStagePrev || pressed == kStageNext)) {
            stage_page_ += pressed == kStageNext ? 1 : -1;
        } else if (stage_view_ && pressed >= 0 && !v.project_busy && !v.proj_queued &&
                   history_pressed_gen_[p.id] == v.project_stage.generation) {
            const int action = pressed >= kStageDiscardHit ? kHistoryStageDiscard + pressed - kStageDiscardHit
                                                           : kHistoryStageOpen + pressed;
            if (!f.act.history(uint8_t(action), v.project_stage.generation)) f.act.toast("History busy, try again");
        } else {
            if (!stage_view_ && pressed >= 0 && pressed < earlier_.count(v) && !v.project_busy && !v.proj_queued &&
                history_pressed_gen_[p.id] == v.project_earlier.generation &&
                !f.act.history(uint8_t(kHistoryEarlierOpen + pressed), v.project_earlier.generation))
                f.act.toast("History busy, try again");
        }
    }
    void draw_history(Gfx& g, const Model& m) {
        const EngineView& v = m.ev;
        const NVGcolor ink = hex(T.text), secondary = hex(T.text2), quiet = hex(T.text3);
        if (panel_look()) {
            g.rect(detail_.x, detail_.y, detail_.w, detail_.h, hex(T.bg));
            g.vrule(detail_.x, detail_.y, detail_.h);
        } else {
            g.slab(detail_.x, detail_.y, detail_.w, detail_.h, T.r16);
        }
        const auto key = [&](Rect r, const char* text, NVGcolor c, bool pending = false) {
            g.ruled_cell(r.x, r.y, r.w, r.h);
            if (pending) g.pending(r.x + 1, r.y + 1, r.w - 2, r.h - 2);
            g.text_cap(r.cx(), r.y + (r.h - T.fs16 * T.cap_h) * .5f, kSansBold, T.fs16, NVG_ALIGN_CENTER, c, text);
        };
        const Rect back = history_back();
        const float x = detail_.x + 16;
        key(back, "BACK", ink);
        g.text_fit(x, back.cy(), back.x - x - 12, kSansBold, T.fs24, kLM, ink, stage_view_ ? "STAGE EDITS" : "EARLIER SAVES");
        const bool tab = v.version >= 75 && (!stage_view_ || v.proj_count);
        if (tab) key(history_tab(), stage_view_ ? "EARLIER SAVES" : "STAGE EDITS", ink);
        if (stage_view_) {
            const bool blocked = v.project_busy || v.proj_queued;
            g.legend(x, detail_.y + 123, blocked ? "CANCEL LOAD OR WAIT FOR STORAGE" : "RESTORES AN UNSAVED COPY",
                     blocked ? hex(T.queue) : secondary);
            if (!v.project_stage.count) g.legend(x, detail_.y + 164, "NO STAGE EDITS", secondary);
            for (int i = 0; i < kStagePage; ++i) {
                const int n = stage_page_ * kStagePage + i;
                if (n >= v.project_stage.count) break;
                const auto& save = v.project_stage.entry[n];
                const Rect row = history_row(i), open = history_open(i);
                char date[32];
                earlier_date(date, sizeof date, save.modified);
                g.hrule(row.x, row.y, row.w, hex(T.rule_faint));
                g.text_fit(row.x, row.y + 23, open.x - row.x - 8, kSansBold, T.fs16, kLM, ink, save.name);
                g.text_fit(row.x, row.y + 45, open.x - row.x - 8, kMono, T.fs13, kLM, secondary, date);
                const bool selected = m.sv.project_earlier_cursor == n;
                const bool opening = selected && m.sv.project_earlier_confirm;
                const bool discarding = selected && m.sv.project_stage_discard_armed;
                key(open, opening ? "CONFIRM" : "RESTORE",
                    blocked ? quiet : opening ? hex(T.queue) : ink, opening && !blocked);
                key(stage_discard(i), discarding ? "CONFIRM" : "DISCARD", blocked ? quiet : hex(T.rec), discarding && !blocked);
            }
            if (stage_page_ > 0) key(stage_arrow(false), "PREV", ink);
            if (stage_page_ + 1 < stage_pages(v)) key(stage_arrow(true), "NEXT", ink);
            return;
        }
        g.text_fit(x, detail_.y + 94, (tab ? history_tab().x - x - 8 : detail_.w - 32),
                   kSansBold, T.fs34, kLM, ink, earlier_.name());
        const bool ready = earlier_.ready(v);
        const int n = earlier_.count(v);
        if (!ready) {
            const bool waiting = now_ - history_requested_ < kEarlierWait;
            g.legend(x, detail_.y + 150, waiting ? "CHECKING SAVES" : "COULDN'T READ EARLIER SAVES", secondary);
            if (!waiting) key(history_retry(), "TRY AGAIN", v.project_busy ? quiet : ink);
            return;
        }
        if (!n) {
            g.legend(x, detail_.y + 150, "NO EARLIER SAVES", secondary);
            return;
        }
        const bool blocked = v.project_busy || v.proj_queued;
        if (v.proj_queued) g.legend(x, detail_.y + 123, "CANCEL THE WAITING LOAD TO OPEN", hex(T.queue));
        else if (v.project_dirty) g.legend(x, detail_.y + 123, "UNSAVED EDITS: ASKS FIRST", hex(T.queue));
        else g.legend(x, detail_.y + 123, "OPENS AS UNSAVED", secondary);
        for (int i = 0; i < n; ++i) {
            const Rect row = history_row(i), open = history_open(i);
            char date[32], size[24];
            g.hrule(row.x, row.y, row.w, hex(T.rule_faint));
            const auto& save = v.project_earlier.entry[i];
            earlier_date(date, sizeof date, save.modified);
            earlier_size(size, sizeof size, save.bytes);
            g.textf(row.x, row.cy(), kMono, T.fs15, kLM, quiet, "%02d", i + 1);
            g.text_fit(row.x + 34, row.y + 24, open.x - row.x - 42, kMono, T.fs16, kLM, ink, date);
            char summary[56], pat[8];
            const auto& cue = v.project_earlier.cue[i];
            if (cue.bpm > 0) {
                pattern_label(pat, sizeof pat, cue.pattern);
                std::snprintf(summary, sizeof summary, "%.1f BPM / %s / %s", double(cue.bpm), pat, size);
            }
            g.text_fit(row.x + 34, row.y + 45, open.x - row.x - 42, kMono, T.fs13, kLM, secondary,
                       cue.bpm > 0 ? summary : size);
            const bool selected = hw_history_[0] && m.sv.project_earlier_cursor == i;
            if (selected) g.hand(row.x + 1, row.y + 1, row.w - 2, row.h - 2, 1.f, 0.f, T.hand_arm, ink);
            const bool confirming = earlier_.confirming(v, i, now_) || (selected && m.sv.project_earlier_confirm);
            key(open, confirming ? "CONFIRM" : "OPEN SAVE",
                blocked ? quiet : confirming ? hex(T.queue) : ink, confirming && !blocked);
        }
    }
    Rect button_rect(int b) const {
        const bool last = b >= kEarlier;
        const int row = last ? kBtnRows - 1 : b / 2, col = last ? b - kEarlier : b % 2, cols = last ? 3 : 2;
        if (panel_look()) {
            // The bottom band has three actions. The other rows keep two.
            const Rect area{detail_.x, detail_.b() - kBtnRows * kBtnH, detail_.w, kBtnRows * kBtnH};
            return area.row(row, kBtnRows).col(col, cols);
        }
        const Rect area{detail_.x + 20, detail_.b() - 20 - kBtnRows * kBtnH - (kBtnRows - 1) * kBtnGap, detail_.w - 40,
                        kBtnRows * kBtnH + (kBtnRows - 1) * kBtnGap};
        return area.row(row, kBtnRows, kBtnGap).col(col, cols, kBtnGap);
    }
    int button_at(float x, float y) const {
        for (int b = 0; b < kBtnCount; ++b)
            if (button_rect(b).contains(x, y)) return b;
        return -1;
    }

    // ---------------------------------------------------------------- drawing pieces

    static constexpr int kLM = NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, kCM = NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                         kRM = NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE;

    // Width of a caps label (Gfx::label tracks it by type.tracking.label).
    static float label_w(Gfx& g, float size, const char* s) {
        return g.measure(kSansSemi, size, s) + size * T.track_label * float(std::strlen(s));
    }
    // A small separator dot between values on a line; returns the x after it.
    static float sep(Gfx& g, float x, float y) {
        g.circle(x + 8, y, 1.5f, hex(T.faint));
        return x + 17;
    }
    // A number in mono and its unit as a caps label ("124 BPM"); returns the x after it.
    static float value(Gfx& g, float x, float y, float size, const char* num, const char* unit, NVGcolor nc) {
        x += g.text(x, y, kMonoBold, size, kLM, nc, num) + 4;
        return x + g.label(x, y + .5f, T.fs10, kLM, hex(T.text3), unit);
    }
    // A pattern chip of a row's preview: Gfx::lit without the light under it (there are dozens).
    static void chip(Gfx& g, float x, float y, float s, NVGcolor c, float k) {
        NVGcontext* vg = g.vg;
        const NVGpaint p = nvgLinearGradient(vg, x, y, x, y + s, scale_alpha(c, 0.95f * k), scale_alpha(c, 0.72f * k));
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, s, s, T.r3);
        nvgFillPaint(vg, p);
        nvgFill(vg);
        g.rect(x + 2, y + 1, s - 4, 1, hex(T.light, T.lit_sheen * k));
    }
    // OPEN: a bright neutral badge; with unsaved edits an amber outline and dot (will happen).
    static float open_badge(Gfx& g, float x, float y, bool dirty) {
        const float w = label_w(g, T.fs10, "OPEN") + (dirty ? 26 : 14), h = 18;
        if (dirty) {
            g.glow_rect(x, y - h / 2, w, h, T.r5, T.glow6, hex(T.queue, 0.22f));
            g.rrect_stroke(x + .5f, y - h / 2 + .5f, w - 1, h - 1, T.r5, T.sw1, hex(T.queue, 0.9f));
            g.circle(x + 9, y, 3, hex(T.queue));
            g.label(x + 17, y + .5f, T.fs10, kLM, hex(T.queue), "OPEN");
        } else {
            g.rrect(x, y - h / 2, w, h, T.r5, hex(T.invert));
            g.label(x + 7, y + .5f, T.fs10, kLM, hex(T.ink), "OPEN");
        }
        return w;
    }

    void draw_top(Gfx& g, Frame& f, const EngineView& ev, bool ok) {
        const Rect r = top_;
        const float cy = r.cy();
        g.text(r.x + 4, cy, kSansBold, T.fs22, kLM, hex(T.text), "PROJECTS");
        float x = r.x + 4 + g.measure(kSansBold, T.fs22, "PROJECTS") + 18;
        if (ok) {
            char n[16];
            std::snprintf(n, sizeof n, "%d", int(ev.proj_total));
            x = value(g, x, cy + 1, T.fs15, n, "ON THE CARD", hex(T.text2));
            if (ev.proj_total > ev.proj_count) g.label(x + 12, cy + 1.5f, T.fs10, kLM, hex(T.faint), "NEWEST 48 SHOWN");
        } else {
            g.label(x, cy + 1.5f, T.fs11, kLM, hex(T.text3), "ENGINE HAS NO PROJECT LIST");
        }
        // Busy: a turning arc and what is happening, at the right end of the list.
        if (ok && ev.project_busy) {
            const float cx = lslab_.r() - 14 - label_w(g, T.fs11, busy_text(ev.project_busy)) - 26;
            const float a0 = float(std::fmod(f.now * 5.0, 6.2831853));
            nvgBeginPath(f.vg);
            nvgArc(f.vg, cx, cy, 8, a0, a0 + 4.2f, NVG_CW);
            nvgStrokeWidth(f.vg, T.sw2_5);
            nvgStrokeColor(f.vg, hex(T.text2));
            nvgStroke(f.vg);
            g.label(cx + 17, cy + .5f, T.fs11, kLM, hex(T.text2), busy_text(ev.project_busy));
        }
        // The open project, right-aligned over the detail slab: name, then saved or unsaved.
        const float rx = detail_.r() - 4;
        const char* name = ok && ev.project_name[0] ? ev.project_name : "UNTITLED";
        const bool dirty = ok && ev.project_dirty;
        const float sy = cy + 12;
        if (dirty) {
            const float sw = label_w(g, T.fs11, "UNSAVED EDITS");
            g.label(rx, sy, T.fs11, kRM, hex(T.queue), "UNSAVED EDITS");
            const float pulse = 0.6f + 0.4f * float(std::sin(f.now * 4.0));
            g.glow_circle(rx - sw - 10, sy, 3.5f, T.glow10, hex(T.queue, 0.5f * pulse));
            g.circle(rx - sw - 10, sy, 3.5f, hex(T.queue));
            f.keep_alive();
        } else if (ok && ev.project_saved_time) {
            char w[32];
            when(w, sizeof w, ev.project_saved_time);
            g.text(rx, sy, kMono, T.fs12, kRM, hex(T.text2), w);
            g.label(rx - g.measure(kMono, T.fs12, w) - 7, sy, T.fs10, kRM, hex(T.text3), "SAVED");
        } else {
            g.label(rx, sy, T.fs10, kRM, hex(T.text3), "OPEN");
        }
        g.text_fit(rx, cy - 9, 380, kSansSemi, T.fs20, kRM, hex(T.text), name);
    }

    void draw_list(Gfx& g, Frame& f, const EngineView& ev, bool ok) {
        NVGcontext* vg = f.vg;
        g.slab(lslab_.x, lslab_.y, lslab_.w, lslab_.h, T.r14);
        // Recovery banner: amber (it will happen if you say so), slides in above the rows.
        if (banner_.x > 0.01f) {
            const float k = std::clamp(banner_.x, 0.f, 1.f);
            const Rect b = banner_rect();
            nvgSave(vg);
            nvgGlobalAlpha(vg, k);
            nvgTranslate(vg, 0, -(1.f - k) * 20.f);
            g.glow_rect(b.x, b.y, b.w, b.h, T.r12, T.glow16, hex(T.queue, 0.16f));
            g.rrect(b.x, b.y, b.w, b.h, T.r12, mix(hex(T.slab_hi), hex(T.queue), 0.10f));
            g.rrect_stroke(b.x + .75f, b.y + .75f, b.w - 1.5f, b.h - 1.5f, T.r12, T.sw1_5, hex(T.queue, 0.75f));
            char w[32];
            when(w, sizeof w, ev.recovery_time);
            g.label(b.x + 20, b.y + 21, T.fs12, kLM, hex(T.queue), "THE LAST SESSION DID NOT END CLEANLY");
            float x = b.x + 20 + g.text(b.x + 20, b.y + 43, kSans, T.fs14, kLM, hex(T.text2), "Autosave of ");
            x += g.text(x, b.y + 43, kSansSemi, T.fs14, kLM, hex(T.text),
                        ev.project_name[0] ? ev.project_name : "an untitled project");
            x += g.text(x, b.y + 43, kSans, T.fs14, kLM, hex(T.text2), " from ");
            g.text(x, b.y + 43, kMono, T.fs14, kLM, hex(T.text2), w);
            const Rect rr = recover_rect(), dr = dismiss_rect();
            const float hit = decay(float(f.now - tap_t_[kBtnCount]), T.pulse_tap);
            g.glow_rect(rr.x, rr.y, rr.w, rr.h, T.r10, T.glow14, hex(T.queue, 0.3f + 0.3f * hit));
            g.lit(rr.x, rr.y, rr.w, rr.h, T.r10, hex(T.queue));
            if (hit > 0.01f) g.rrect(rr.x, rr.y, rr.w, rr.h, T.r10, hex(T.light, 0.25f * hit));
            g.label(rr.cx(), rr.cy() + .5f, T.fs13, kCM, hex(T.ink), "RECOVER");
            g.slab(dr.x, dr.y, dr.w, dr.h, T.r10, 0.6f);
            g.label(dr.cx(), dr.cy() + .5f, T.fs13, kCM, hex(T.text), "DISMISS");
            nvgRestore(vg);
        }
        const Rect body = list_body();
        if (!ok || ev.proj_count == 0) {
            g.recess(body.x, body.y, body.w, body.h, T.r12);
            g.text(body.cx(), body.cy() - 14, kSansSemi, T.fs22, kCM, hex(T.text2), "No projects on the card yet");
            g.text(body.cx(), body.cy() + 16, kSans, T.fs14, kCM, hex(T.text3),
                   "SAVE AS names this one   \xC2\xB7   SHIFT + SAVE on the panel saves it as PROJECT 01");
            return;
        }
        nvgSave(vg);
        nvgIntersectScissor(vg, lslab_.x, body.y, lslab_.w, body.h);
        const float y0 = body.y - scroll_.x;
        const int first = std::max(0, int(scroll_.x / (kRowH + kRowGap)) - 1);
        int last = first;
        // Cascade: rows slide in from the right, one after the other, when the list changes.
        auto enter = [&](int i, float& e) {
            const float t = std::clamp(float(f.now - cascade_t_ - 0.03 * double(i - first)) / 0.28f, 0.f, 1.f);
            e = ease::out_cubic(t);
            nvgSave(vg);
            nvgGlobalAlpha(vg, e);
            nvgTranslate(vg, (1.f - e) * 40.f, 0);
        };
        // Rows at rest: shallow wells in the slab.
        for (int i = first; i < ev.proj_count; ++i) {
            const float y = y0 + float(i) * (kRowH + kRowGap);
            if (y > body.b()) break;
            last = i;
            float e;
            enter(i, e);
            g.rrect(body.x, y, body.w, kRowH, T.r12, hex(T.recess, 0.5f));
            g.rect(body.x + 14, y + kRowH - 1, body.w - 28, 1, hex(T.light, 0.03f));
            nvgRestore(vg);
        }
        // The selection: a lifted row framed in white (the hand), sliding between rows.
        if (sel_ >= 0 && sel_ < ev.proj_count) {
            const NVGcolor hc = track_col(project_colour(ev.proj[sel_]));
            const float sy = y0 + sel_y_.x;
            const float k = std::clamp(sel_k_.x, 0.f, 1.f);
            const float lk = sel_ == pending_row(ev) ? 0.6f + 0.4f * float(std::sin(f.now * 9.0)) : 1.f;
            g.glow_rect(body.x, sy, body.w, kRowH, T.r12, T.glow14, hex(T.light, 0.13f * k * lk));
            g.slab(body.x, sy, body.w, kRowH, T.r12, 1.f);
            g.rrect(body.x, sy, body.w, kRowH, T.r12, scale_alpha(hc, 0.06f));
            g.rrect_stroke(body.x + .75f, sy + .75f, body.w - 1.5f, kRowH - 1.5f, T.r12, T.sw1_5,
                           hex(T.light, (0.35f + 0.55f * lk) * k));
        }
        for (int i = first; i <= last; ++i) {
            float e;
            enter(i, e);
            draw_row(g, f, ev, i, {body.x, y0 + float(i) * (kRowH + kRowGap), body.w, kRowH});
            nvgRestore(vg);
        }
        // Edge shades: content continues (in the slab's colour at that height).
        const float max = max_scroll(ev.proj_count);
        if (scroll_.x > 1) shade(vg, body.x, body.y, body.w, 28, true, slab_at(body.y));
        if (scroll_.x < max - 1) shade(vg, body.x, body.b() - 28, body.w, 28, false, slab_at(body.b()));
        nvgRestore(vg);
        // Scroll position: a thin thumb in the slab's right margin while there is more than fits.
        if (max > 0) {
            const float frac = body.h / (body.h + max);
            const float th_h = std::max(40.f, body.h * frac);
            const float pos = std::clamp(scroll_.x / max, 0.f, 1.f);
            g.rrect(lslab_.r() - 7, body.y + pos * (body.h - th_h), 3, th_h, T.r1_5, hex(T.text3, 0.6f));
        }
    }

    NVGcolor slab_at(float y) const {
        return mix(hex(T.slab_hi), hex(T.slab_lo), std::clamp((y - lslab_.y) / lslab_.h, 0.f, 1.f));
    }

    int pending_row(const EngineView& ev) const {
        if (!pending_[0]) return -1;
        for (int i = 0; i < ev.proj_count; ++i)
            if (std::strcmp(ev.proj[i].name, pending_) == 0) return i;
        return -1;
    }

    void draw_row(Gfx& g, Frame& f, const EngineView& ev, int i, Rect r) {
        const ProjectEntry& e = ev.proj[i];
        const bool sel = i == sel_, open = i == ev.proj_current;
        const NVGcolor hc = track_col(project_colour(e));
        const bool landed = open && f.now - land_t_ < 0.6;
        float s = 1.f;
        if (landed) s = land_.x;
        NVGcontext* vg = f.vg;
        nvgSave(vg);
        nvgTranslate(vg, r.cx(), r.cy());
        nvgScale(vg, s, s);
        nvgTranslate(vg, -r.cx(), -r.cy());
        // The colour bar: the project's identity, like a pattern's on the pads; lit when selected or open.
        if (sel || open) g.lit(r.x + 12, r.y + 14, 5, r.h - 28, T.r2, hc, sel ? 1.f : 0.75f);
        else g.rrect(r.x + 12, r.y + 14, 5, r.h - 28, T.r2, scale_alpha(hc, 0.5f));
        // Name and the line under it: when, tempo and tracks in mono.
        const float tx = r.x + 32;
        const float name_w = r.w - 32 - 200;
        g.text_fit(tx, r.y + 28, name_w, kSansSemi, T.fs24, kLM, sel ? hex(T.text) : mix(hex(T.text2), hex(T.text), 0.6f),
                   e.name);
        const float my = r.y + 56;
        float mx = tx;
        if (open) mx += open_badge(g, mx, my, ev.project_dirty) + 10;
        char w[32];
        when(w, sizeof w, e.modified);
        mx += g.text(mx, my, kMono, T.fs14, kLM, hex(T.text2), w);
        if (e.flags & kProjBroken) {
            mx = sep(g, mx, my);
            g.label(mx, my + .5f, T.fs11, kLM, hex(T.warn), "CHECKS EARLIER SAVES");
        } else {
            char n[16];
            std::snprintf(n, sizeof n, "%.0f", double(e.bpm));
            mx = value(g, sep(g, mx, my), my, T.fs14, n, "BPM", hex(sel ? T.text : T.text2));
            std::snprintf(n, sizeof n, "%d", int(e.track_count));
            value(g, sep(g, mx, my), my, T.fs14, n, "TRACKS", hex(T.text2));
        }
        // Mini-preview: the sixteen patterns as two rows of eight, A over B, lit in their colours.
        const float gx = r.r() - 20 - (8 * kCell + 7 * kCellGap), gy = r.cy() - kCell - kCellGap / 2;
        for (int p = 0; p < kPatterns; ++p) {
            const float cx = gx + float(p % 8) * (kCell + kCellGap), cy = gy + float(p / 8) * (kCell + kCellGap);
            if (e.used_mask & (1u << p)) chip(g, cx, cy, kCell, track_col(e.colour[p]), sel ? 1.f : 0.8f);
            else g.rrect(cx, cy, kCell, kCell, T.r3, hex(T.recess));
        }
        // Being deleted: the row fills red as the hold runs.
        if (sel && holding_ == kDelete) {
            const float k = std::clamp(float(f.now - hold_t0_) / kHoldS, 0.f, 1.f);
            g.rrect(r.x, r.y, r.w * k, r.h, T.r12, hex(T.rec, 0.16f));
        }
        nvgRestore(vg);
    }

    void draw_detail(Gfx& g, Frame& f, const EngineView& ev, bool ok) {
        NVGcontext* vg = f.vg;
        const Rect d = detail_;
        g.slab(d.x, d.y, d.w, d.h, T.r14);
        const bool have = ok && sel_ >= 0 && sel_ < ev.proj_count;
        const ProjectEntry* e = have ? &ev.proj[sel_] : nullptr;
        const NVGcolor hc = e ? track_col(project_colour(*e)) : hex(T.text3);
        // A wash of the project's colour from the top (like the NOW card on PERFORM).
        if (e) {
            NVGpaint wash = nvgLinearGradient(vg, d.x, d.y, d.x, d.y + 170, scale_alpha(hc, 0.16f), scale_alpha(hc, 0.0f));
            nvgBeginPath(vg);
            nvgRoundedRect(vg, d.x, d.y, d.w, 170, T.r14);
            nvgFillPaint(vg, wash);
            nvgFill(vg);
        }
        const float k = std::clamp(detail_k_.x, 0.f, 1.f);
        nvgSave(vg);
        nvgGlobalAlpha(vg, 0.35f + 0.65f * k);
        nvgTranslate(vg, (1.f - k) * 14.f, 0);
        const float x = d.x + 24;
        // The header and the pattern grid share what the tiles leave; a shorter page squeezes the header.
        const float q = std::clamp((button_rect(0).y - d.y - 2 * kBigCell - kBigGap - 24) / 182.f, 0.7f, 1.f);
        auto Y = [&](float off) { return d.y + off * q; };
        if (e) {
            const bool open = sel_ == ev.proj_current;
            if (open) {
                const float bw = open_badge(g, x, Y(32), ev.project_dirty);
                if (ev.project_dirty) g.label(x + bw + 10, Y(32.5f), T.fs11, kLM, hex(T.queue), "UNSAVED EDITS");
            } else {
                g.label(x, Y(32.5f), T.fs11, kLM, hex(T.text2), "SELECTED ON CARD");
            }
            g.text_fit(x, Y(74), d.w - 48, kSansBold, T.fs34, kLM, hex(T.text), e->name);
            g.lit(x, Y(100), 64, 4, T.r2, hc);
            int used = 0;
            for (int p = 0; p < kPatterns; ++p) used += (e->used_mask >> p) & 1;
            char n[16];
            std::snprintf(n, sizeof n, "%.0f", double(e->bpm));
            float mx = value(g, x, Y(130), T.fs15, n, "BPM", hex(T.text));
            std::snprintf(n, sizeof n, "%d", int(e->track_count));
            mx = value(g, sep(g, mx, Y(130)), Y(130), T.fs15, n, "TRACKS", hex(T.text));
            std::snprintf(n, sizeof n, "%d/16", used);
            value(g, sep(g, mx, Y(130)), Y(130), T.fs15, n, "PATTERNS", hex(T.text));
            char w[32];
            when(w, sizeof w, e->modified);
            mx = x + g.label(x, Y(155), T.fs10, kLM, hex(T.text3), "SAVED") + 6;
            mx += g.text(mx, Y(154.5f), kMono, T.fs13, kLM, hex(T.text2), w);
            if (e->flags & kProjHasBak) g.label(sep(g, mx, Y(154.5f)), Y(155), T.fs10, kLM, hex(T.text3), "PREVIOUS VERSION KEPT");
            // The patterns large: A1..B8, the used ones lit in their colours, the empty ones recessed.
            const float gx = x, gy = Y(182);
            for (int p = 0; p < kPatterns; ++p) {
                const float cx = gx + float(p % 8) * (kBigCell + kBigGap), cy = gy + float(p / 8) * (kBigCell + kBigGap);
                const bool on = e->used_mask & (1u << p);
                if (on) g.lit(cx, cy, kBigCell, kBigCell, T.r8, track_col(e->colour[p]));
                else g.recess(cx, cy, kBigCell, kBigCell, T.r8);
                char lbl[4];
                pattern_label(lbl, sizeof lbl, p);
                g.text(cx + kBigCell / 2, cy + kBigCell / 2, kMonoBold, T.fs12, kCM, on ? hex(T.ink, 0.6f) : hex(T.faint), lbl);
            }
        } else {
            g.text(x, Y(66), kSansSemi, T.fs24, kLM, hex(T.text2), ok ? "Nothing selected" : "No project list");
            g.text(x, Y(100), kSans, T.fs14, kLM, hex(T.text3), "MENU on the panel: the jog browses, push loads");
        }
        nvgRestore(vg);
        // The actions: raised tiles. LOAD carries the project's colour; only DELETE is red.
        const bool dirty = ok && ev.project_dirty;
        for (int b = 0; b < kBtnCount; ++b) {
            const Rect r = button_rect(b);
            const bool en = enabled(f.m, b), armed = armed_ == b;
            const float hit = std::min(1.f, decay(float(f.now - tap_t_[b]), T.pulse_tap) + (pressed_ == b ? 0.6f : 0.f));
            const char* label = kButtonLabel[b];
            const char* sub = nullptr;
            NVGcolor fg = hex(en ? T.text : T.faint), sc = hex(T.text3);
            nvgSave(vg);
            const float s = 1.f - 0.03f * hit;
            nvgTranslate(vg, r.cx(), r.cy());
            nvgScale(vg, s, s);
            nvgTranslate(vg, -r.cx(), -r.cy());
            if (!en) {
                g.recess(r.x, r.y, r.w, r.h, T.r12);
            } else if (armed) {
                // LOAD / NEW over unsaved edits: amber, tap again to drop them.
                g.glow_rect(r.x, r.y, r.w, r.h, T.r12, T.glow16, hex(T.queue, 0.3f));
                g.slab(r.x, r.y, r.w, r.h, T.r12, 1.f);
                g.rrect(r.x, r.y, r.w, r.h, T.r12, hex(T.queue, 0.10f));
                g.rrect_stroke(r.x + 1, r.y + 1, r.w - 2, r.h - 2, T.r12, T.sw2, hex(T.queue));
                label = "TAP: DROP EDITS";
                fg = hex(T.queue);
            } else if (b == kLoad) {
                g.slab(r.x, r.y, r.w, r.h, T.r12, 1.f);
                g.rrect(r.x, r.y, r.w, r.h, T.r12, scale_alpha(hc, 0.12f));
                g.lit(r.x + 18, r.b() - 10, r.w - 36, 3, T.r1_5, hc);
            } else {
                g.slab(r.x, r.y, r.w, r.h, T.r12, 0.4f);
            }
            if (hit > 0.01f && en) g.rrect(r.x, r.y, r.w, r.h, T.r12, hex(T.light, 0.08f * hit));   // the hand
            if (en && !armed) {
                if (b == kLoad && dirty) { sub = "UNSAVED EDITS: ASKS FIRST"; sc = hex(T.queue, 0.85f); }
                if (b == kSave && dirty) sc = hex(T.queue);
                if (b == kDelete) { fg = hex(T.rec); sub = "HOLD: TO TRASH"; }
                if (b == kDemo) sub = "OPENS AS A NEW PROJECT";
            }
            // DELETE: the hold fills the tile from the left, red, then it goes.
            if (b == kDelete && holding_ == kDelete) {
                const float hk = std::clamp(float(f.now - hold_t0_) / kHoldS, 0.f, 1.f);
                g.glow_rect(r.x, r.y, r.w * hk, r.h, T.r12, T.glow16, hex(T.rec, 0.35f * hk));
                nvgSave(vg);
                nvgIntersectScissor(vg, r.x, r.y, r.w * hk, r.h);
                g.lit(r.x, r.y, r.w, r.h, T.r12, hex(T.rec));
                nvgRestore(vg);
                label = "HOLD...";
                sub = nullptr;
                fg = hk > 0.5f ? hex(T.light) : hex(T.rec);
            }
            char target[48];
            const bool show_target = ok && (b == kSave || b == kDuplicate);
            if (show_target) {
                project_target(target, sizeof target, ev, sel_, b == kDuplicate);
                if (target[0]) sub = target;
                if (en && !(b == kSave && dirty)) sc = hex(T.text2);
            }
            g.label(r.cx(), r.cy() + (sub ? -7.f : .5f), T.fs15, kCM, fg, label);
            if (show_target && sub) g.text_fit(r.cx(), r.cy() + 15, r.w - 20, kSansSemi, T.fs13, kCM, sc, sub);
            else if (sub) g.label(r.cx(), r.cy() + 15, T.fs10, kCM, sc, sub);
            nvgRestore(vg);
        }
    }

    static void shade(NVGcontext* vg, float x, float y, float w, float h, bool top, NVGcolor c) {
        const NVGcolor a = with_alpha(c, 0.95f), b = with_alpha(c, 0.f);
        NVGpaint p = nvgLinearGradient(vg, x, y, x, y + h, top ? a : b, top ? b : a);
        nvgBeginPath(vg);
        nvgRect(vg, x - 12, y, w + 24, h);
        nvgFillPaint(vg, p);
        nvgFill(vg);
    }
    // ---------------------------------------------------------------- SAVE AS: the name sheet

    struct Key {
        Rect r;
        char c;
    };

    void layout_keys() {
        nkeys_ = 0;
        if (panel_look()) { layout_keys_panel(); return; }
        const float kw = T.sheet_key_w, kh = T.sheet_key_h, gap = T.sheet_key_gap;   // the pattern sheet's keys
        const float total_w = 10 * kw + 9 * gap;
        const float x0 = rect.x + (rect.w - total_w) / 2;
        const float y0 = rect.b() - 18 - 4 * kh - 3 * gap;
        for (int row = 0; row < 4; ++row) {
            const char* s = kKeyRows[row];
            const int n = int(std::strlen(s));
            float x = x0;
            for (int i = 0; i < n; ++i) {
                float w = kw;
                if (s[i] == '_') w = kw * 2 + gap;   // row 4: 7 letters + SPACE (2) + DEL = 10 keys wide
                keys_[nkeys_++] = Key{{x, y0 + float(row) * (kh + gap), w, kh}, s[i]};
                x += w + gap;
            }
        }
        field_ = {x0, rect.y + 70, total_w - 2 * (150 + gap), 86};
        cancel_ = {field_.r() + gap, field_.y, 150, field_.h};
        done_ = {cancel_.r() + gap, field_.y, 150, field_.h};
        sugg_y_ = field_.b() + 28;
    }

    // Names one tap away: the open project's next number, today's date, the next PROJECT nn.
    void make_suggestions(const EngineView& ev) {
        nsugg_ = 0;
        auto taken = [&](const char* n) {
            for (int i = 0; i < ev.proj_count; ++i)
                if (strcasecmp(ev.proj[i].name, n) == 0) return true;
            return false;
        };
        auto add = [&](const char* n) {
            if (n[0] && std::strlen(n) < size_t(kProjectNameLen) && !taken(n) && nsugg_ < 3)
                std::snprintf(sugg_[nsugg_++], kProjectNameLen, "%.23s", n);
        };
        char base[kProjectNameLen], cand[kProjectNameLen + 8];
        std::snprintf(base, sizeof base, "%s", ev.project_name);
        int bl = int(std::strlen(base));
        while (bl > 0 && base[bl - 1] >= '0' && base[bl - 1] <= '9') --bl;   // "SET 3" -> "SET "
        if (bl > 0 && bl < int(std::strlen(base)) && base[bl - 1] == ' ') base[bl - 1] = 0;
        if (base[0]) {
            for (int k = 2; k < 100; ++k) {
                std::snprintf(cand, sizeof cand, "%.18s %d", base, k);
                if (!taken(cand)) { add(cand); break; }
            }
        }
        const time_t now = std::time(nullptr);
        struct tm tmv;
        localtime_r(&now, &tmv);
        std::strftime(cand, sizeof cand, "SET %d-%m", &tmv);
        add(cand);
        for (int k = 1; k < 100; ++k) {
            std::snprintf(cand, sizeof cand, "PROJECT %02d", k);
            if (!taken(cand)) { add(cand); break; }
        }
    }
    Rect sugg_rect(Gfx* g, int i) const {
        (void)g;
        if (panel_look()) {   // ruled cells side by side, 7 units tall
            float x = field_.x;
            for (int j = 0; j < i; ++j) x += sugg_w_[j];
            return {x, sugg_y_, sugg_w_[i], 7 * T.grid_unit};
        }
        float x = field_.x;
        for (int j = 0; j < i; ++j) x += sugg_w_[j] + 12;
        return {x, sugg_y_, sugg_w_[i], 64};
    }

    void open_sheet(const EngineView& ev, bool rename) {
        sheet_open_ = true;
        rename_ = rename && sel_ >= 0 && sel_ < ev.proj_count;
        rename_gen_ = ev.proj_gen;
        rename_idx_ = rename_ ? sel_ : -1;
        // Start from the open project's name (SAVE AS usually makes a variant of it), or the selected one's (RENAME).
        std::snprintf(name_, sizeof name_, "%s", rename_ ? ev.proj[sel_].name : ev.project_name);
        len_ = int(std::strlen(name_));
        for (char& c : name_) c = (c >= 'a' && c <= 'z') ? char(c - 32) : c;
        if (rename_) nsugg_ = 0;
        else make_suggestions(ev);
        sheet_.snap(0);
        sheet_.set(1);
    }

    // SAVE AS: the name is another project's. RENAME: another project's, or the project's own name as it is (a change
    // of case alone is a rename).
    bool name_exists(const EngineView& ev) const {
        for (int i = 0; i < ev.proj_count; ++i)
            if (strcasecmp(ev.proj[i].name, name_) == 0)
                return !rename_ || i != rename_idx_ || std::strcmp(ev.proj[i].name, name_) == 0;
        return false;
    }
    bool name_ok() const { return len_ > 0 && name_[0] != ' ' && name_[len_ - 1] != ' '; }

    void sheet_press(Frame& f, Pointer& p) {
        for (int i = 0; i < nsugg_; ++i)
            if (sugg_rect(nullptr, i).contains(p.x, p.y)) {
                std::snprintf(name_, sizeof name_, "%s", sugg_[i]);
                len_ = int(std::strlen(name_));
                sugg_t_[i] = f.now;
                pop_.snap(1.15f);
                pop_.set(1.f);
                return;
            }
        key_down_ = -1;
        for (int i = 0; i < nkeys_; ++i)
            if (keys_[i].r.contains(p.x, p.y)) key_down_ = i;
        if (key_down_ >= 0) {
            key_t_[key_down_] = f.now;
            const char c = keys_[key_down_].c;
            if (c == '<') { if (len_ > 0) name_[--len_] = 0; }
            else if (len_ < kNameMax) {
                name_[len_++] = c == '_' ? ' ' : c;
                name_[len_] = 0;
                pop_.snap(1.4f);
                pop_.set(1.f);
            }
        }
    }

    void sheet_release(Frame& f, Pointer& p) {
        if (cancel_.contains(p.x, p.y)) { sheet_open_ = false; return; }
        if (done_.contains(p.x, p.y) && name_ok() && !name_exists(f.m.ev)) {
            // The name travels in three 8-byte chunks (Cmd::ProjectName), then SAVE AS takes it.
            char buf[kProjectNameLen] = {};
            std::memcpy(buf, name_, size_t(len_));
            for (int k = 0; k < 3; ++k) {
                Command c{};
                c.type = Cmd::ProjectName;
                c.a = int16_t(k);
                std::memcpy(&c.b, buf + 8 * k, 4);
                std::memcpy(&c.f, buf + 8 * k + 4, 4);
                f.act.send(c);
            }
            if (rename_) f.act.cmd(Cmd::ProjectRename, 0, 0, 0, rename_idx_, int32_t(rename_gen_));
            else f.act.cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0);
            std::snprintf(sel_name_, sizeof sel_name_, "%s", name_);   // select it when the list arrives
            sheet_open_ = false;
        }
    }

    void draw_sheet(Gfx& g, Frame& f, const EngineView& ev) {
        NVGcontext* vg = f.vg;
        const float k = std::clamp(sheet_.x, 0.f, 1.05f);
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.shadow, 0.6f * std::min(k, 1.f)));
        nvgSave(vg);
        nvgTranslate(vg, 0, (1.f - k) * rect.h);
        // A floating sheet over the page; the field recessed, the keys raised tiles.
        g.float_panel(rect.x, rect.y + 8, rect.w, rect.h, T.r24);
        g.rrect(rect.cx() - 30, rect.y + 18, 60, 4, T.r2, hex(T.faint));
        g.label(field_.x, rect.y + 48, T.fs11, kLM, hex(T.text3), rename_ ? "RENAME  \xC2\xB7  THE PROJECT FOLDER ON THE CARD" : "SAVE AS  \xC2\xB7  A NEW PROJECT FOLDER ON THE CARD");
        const bool exists = name_exists(ev);
        if (exists) g.glow_rect(field_.x, field_.y, field_.w, field_.h, T.r14, T.glow14, hex(T.queue, 0.25f));
        g.recess(field_.x, field_.y, field_.w, field_.h, T.r14);
        if (exists) g.rrect_stroke(field_.x + 1, field_.y + 1, field_.w - 2, field_.h - 2, T.r14, T.sw2, hex(T.queue, 0.85f));
        const float tx = field_.x + 24, ty = field_.cy();
        const float fs = T.fs44;
        if (len_) {
            const float before = len_ > 1 ? g.measure(kMonoBold, fs, name_, name_ + len_ - 1) : 0.f;
            g.text(tx, ty, kMonoBold, fs, kLM, hex(T.text), name_, name_ + len_ - 1);
            nvgSave(vg);
            nvgTranslate(vg, tx + before, ty);
            nvgScale(vg, pop_.x, pop_.x);
            g.text(0, 0, kMonoBold, fs, kLM, hex(T.text), name_ + len_ - 1, name_ + len_);
            nvgRestore(vg);
        } else {
            g.text(tx, ty, kMonoBold, fs, kLM, hex(T.faint), "NAME");
        }
        if (pop_.step(f.dt)) f.keep_alive();
        const float tw = len_ ? g.measure(kMonoBold, fs, name_) : 0.f;
        if (std::fmod(f.now, 1.0) < 0.6 && len_ < kNameMax) g.rect(tx + tw + 4, field_.y + 20, 3, field_.h - 40, hex(T.light));
        g.textf(field_.r() - 16, field_.y + 17, kMonoBold, T.fs13, kRM, hex(T.text3), "%d/%d", len_, kNameMax);
        if (exists) g.label(field_.r() - 16, field_.b() - 17, T.fs11, kRM, hex(T.queue), "EXISTS");
        g.slab(cancel_.x, cancel_.y, cancel_.w, cancel_.h, T.r14, 0.4f);
        g.label(cancel_.cx(), cancel_.cy() + .5f, T.fs15, kCM, hex(T.text), "CANCEL");
        const bool can = name_ok() && !exists;
        if (can) {
            g.glow_rect(done_.x, done_.y, done_.w, done_.h, T.r14, T.glow16, hex(T.light, 0.16f));
            g.lit(done_.x, done_.y, done_.w, done_.h, T.r14, hex(T.invert));
        } else {
            g.recess(done_.x, done_.y, done_.w, done_.h, T.r14);
        }
        g.label(done_.cx(), done_.cy() + .5f, T.fs15, kCM, can ? hex(T.ink) : hex(T.faint), rename_ ? "RENAME" : "SAVE");
        // Suggestions: raised chips between the field and the keys.
        if (nsugg_) g.label(field_.x, sugg_y_ - 13, T.fs11, kLM, hex(T.text3), "SUGGESTED");
        for (int i = 0; i < nsugg_; ++i) {
            sugg_w_[i] = g.measure(kMonoBold, T.fs20, sugg_[i]) + 44;
            const Rect r = sugg_rect(&g, i);
            const float hit = decay(float(f.now - sugg_t_[i]), T.pulse_tap);
            g.slab(r.x, r.y, r.w, r.h, r.h / 2, 0.3f + 0.7f * hit);
            if (hit > 0.01f) g.rrect(r.x, r.y, r.w, r.h, r.h / 2, hex(T.light, 0.2f * hit));
            g.text(r.cx(), r.cy(), kMonoBold, T.fs20, kCM, mix(hex(T.text2), hex(T.text), hit), sugg_[i]);
            if (hit > 0.01f) f.keep_alive();
        }
        for (int i = 0; i < nkeys_; ++i) {
            const Key& key = keys_[i];
            const float hit = decay(float(f.now - key_t_[i]), T.pulse_key);
            const bool wide = key.c == '_' || key.c == '<';
            const float s = 1.f - 0.05f * hit;
            nvgSave(vg);
            nvgTranslate(vg, key.r.cx(), key.r.cy());
            nvgScale(vg, s, s);
            nvgTranslate(vg, -key.r.cx(), -key.r.cy());
            g.slab(key.r.x, key.r.y, key.r.w, key.r.h, T.r10, wide ? 0.f : 0.3f);
            if (hit > 0.01f) g.rrect(key.r.x, key.r.y, key.r.w, key.r.h, T.r10, hex(T.light, 0.25f * hit));   // the hand
            const char* lbl = key.c == '_' ? "SPACE" : key.c == '<' ? "DEL" : nullptr;
            char one[2] = {key.c, 0};
            if (lbl) g.label(key.r.cx(), key.r.cy() + .5f, T.fs13, kCM, hex(T.text2), lbl);
            else g.text(key.r.cx(), key.r.cy(), kMonoBold, T.fs26, kCM, hex(T.text), one);
            nvgRestore(vg);
            if (hit > 0.01f) f.keep_alive();
        }
        nvgRestore(vg);
    }

    // ================================================================ the instrument panel

    // List columns (x offsets from the list's left edge, on the 8 px unit): ID mark, NAME, SAVED,
    // BPM (right-aligned), TRACKS (right-aligned), PATTERNS (2 x 8 tiny blocks).
    struct Cols {
        float id, name, saved, bpm, tracks, pats, end;
    };
    Cols cols() const {
        const float U = T.grid_unit, x = lslab_.x;
        return {x + 2 * U, x + 4 * U, x + 44 * U, x + 62 * U, x + 72 * U, x + 80 * U, lslab_.r()};
    }

    // The title row: ruled cells on the module, legends on unit 10 px, readings on 26 px.
    void draw_top_panel(Gfx& g, Frame& f, const EngineView& ev, bool ok) {
        const float U = T.grid_unit, M = T.grid_module;
        const float x0 = top_.x, y0 = top_.y, h = top_.h, ly = y0 + U + 2, vy = y0 + 3 * U + 2, in = 2 * U;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), amber = hex(T.queue);
        const float c1 = x0 + 3 * M, c2 = lslab_.r();
        g.vrule(c1, y0, h);
        g.vrule(c2, y0, h);
        g.hrule(x0, y0 + h, top_.w);
        // The card: how many projects.
        g.legend(x0 + in, ly, "PROJECTS");
        char s[64];
        if (ok) {
            std::snprintf(s, sizeof s, "%d", int(ev.proj_total));
            const float adv = g.text_cap(x0 + in, vy, kMonoBold, T.fs20, NVG_ALIGN_LEFT, ink, s);
            g.text_cap(x0 + in + adv + U * .5f, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink2, "ON THE CARD");
        } else {
            g.text_cap(x0 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink3, "NO LIST");
        }
        // What the storage does (the header's BEAT cell's four squares stepping), or the list's limit.
        if (ok && ev.project_busy) {
            g.legend(c1 + in, ly, "CARD");
            const float adv = g.text_cap(c1 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink, busy_text(ev.project_busy));
            const int step = int(f.now * 6.0) % 4;
            for (int i = 0; i < 4; ++i)
                g.rect(c1 + in + adv + 2 * U + float(i) * 2 * U, vy + 2, U + U * .5f, U + U * .5f, hex(i == step ? T.text : T.field));
        } else if (ok && ev.proj_total > ev.proj_count) {
            g.legend(c1 + in, ly, "LIST");
            std::snprintf(s, sizeof s, "NEWEST %d OF %d SHOWN", int(ev.proj_count), int(ev.proj_total));
            g.text_cap(c1 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink2, s);
        }
        // LV23: SET LIST, the set's size and where it is; a tap opens that page.
        {
            const Rect sc = set_cell();
            const float hit = decay(float(f.now - set_tap_t_), T.pulse_tap);
            g.vrule(sc.x, y0, h);
            if (set_down_) g.hand(sc.x + 1, y0 + 1, sc.w - 2, h - 2, 1.f, -U * .5f, 2 * U, hex(T.light));
            if (hit > 0.01f) g.reversed(sc.x + 1, y0 + 1, sc.w - 1, h - 1, 0.25f * hit);
            char tagb[32];
            g.legend(sc.x + in, ly, "SET LIST");
            if (set_tag(ev, tagb, sizeof tagb)) g.text_fit(sc.x + in, vy + T.fs20 * T.cap_h, sc.w - 2 * in, kSansSemi, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, tagb);
            else g.text_cap(sc.x + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink3, set_published(ev) ? "EMPTY" : "â");
        }
        // The open project: name; saved when, or the amber dot and UNSAVED EDITS.
        const char* name = ok && ev.project_name[0] ? ev.project_name : "UNTITLED";
        const bool dirty = ok && ev.project_dirty;
        float lx = c2 + in + g.legend(c2 + in, ly, "OPEN");
        if (dirty) {
            g.rect(lx + U, ly, U * .75f, U * .75f, amber);
            g.legend(lx + 2 * U + U * .25f, ly, "UNSAVED EDITS", amber);
        } else if (ok && ev.project_saved_time) {
            char w[40] = "\xC2\xB7 SAVED ";
            when(w + std::strlen(w), sizeof w - std::strlen(w), ev.project_saved_time);
            for (char* p = w; *p; ++p) *p = char(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
            g.legend(lx + U, ly, w, ink3);
        }
        g.text_fit(c2 + in, vy + T.fs20 * T.cap_h, rect.r() - c2 - 2 * in, kSansSemi, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, name);
    }

    // A row's state line (under the name): what is special about this project now, in its colour.
    struct RowState {
        const char* text = nullptr;
        NVGcolor c{};
        bool frame = false;   // amber pending frame round the row
    };
    RowState row_state(const EngineView& ev, int i, char* buf, size_t n) const {
        RowState r;
        const ProjectEntry& e = ev.proj[i];
        if (is_queued(ev, i)) {
            r.frame = true;
            r.c = hex(T.queue);
            const unsigned bar = unsigned(ev.proj_queued_bar) + 1;
            if (ev.version >= 85 && ev.proj_queued >= 2 && !ev.proj_queued_back) launch_feedback(ev, buf, n);
            else if (ev.proj_queued_back) std::snprintf(buf, n, "COMES BACK AT BAR %u", bar);
            else if (ev.proj_queued == 1) std::snprintf(buf, n, "READING \xC2\xB7 LOADS AT ABOUT BAR %u", bar);
            else if (ev.proj_queued == 3) std::snprintf(buf, n, "LOADING");
            else std::snprintf(buf, n, "LOADS AT BAR %u", bar);
            r.text = buf;
        } else if (is_back(ev, i)) {
            r.c = hex(T.text2);
            r.text = "UNDO BRINGS IT BACK";
        } else if (e.flags & kProjBroken) {
            r.c = hex(T.warn);
            r.text = "CHECKS EARLIER SAVES";
        }
        return r;
    }

    void draw_list_panel(Gfx& g, Frame& f, const EngineView& ev, bool ok) {
        NVGcontext* vg = f.vg;
        const float U = T.grid_unit;
        const Cols c = cols();
        const NVGcolor ink3 = hex(T.text3);
        // Column legends and the table's rules.
        const float hy = lslab_.y + (T.proj_head_h - T.fs_legend * T.cap_h) * .5f;
        g.legend(c.name, hy, "NAME");
        g.legend(c.saved, hy, "SAVED");
        g.legend(c.tracks - 2 * U, hy, "BPM", ink3, NVG_ALIGN_RIGHT);
        g.legend(c.pats - 2 * U, hy, "TRACKS", ink3, NVG_ALIGN_RIGHT);
        g.legend(c.pats + 2 * U, hy, "PATTERNS");
        g.hrule(lslab_.x, list_.y, lslab_.w);
        for (const float x : {c.saved - 2 * U, c.bpm, c.tracks, c.pats}) g.vrule(x, lslab_.y, lslab_.h, hex(T.rule_faint));
        // Recovery banner: amber (it will happen if you say so) over the rows; RECOVER and DISMISS
        // its right-hand cells.
        if (banner_.x > 0.01f) {
            const float k = std::clamp(banner_.x, 0.f, 1.f);
            const Rect b = banner_rect();
            nvgSave(vg);
            nvgGlobalAlpha(vg, k);
            g.rect(b.x, b.y, b.w, b.h, hex(T.bg));
            g.pending(b.x + 1, b.y + 1, b.w - 1, b.h - 1);
            char w[32];
            when(w, sizeof w, ev.recovery_time);
            g.legend(b.x + 2 * U, b.y + 2 * U, "THE LAST SESSION DID NOT END CLEANLY", hex(T.queue));
            char line[96];
            std::snprintf(line, sizeof line, "Autosave of %s from %s", ev.project_name[0] ? ev.project_name : "an untitled project", w);
            g.text_fit(b.x + 2 * U, b.y + 5 * U + T.fs17 * T.cap_h, recover_rect().x - b.x - 4 * U, kSansSemi, T.fs17,
                       NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), line);
            const Rect rr = recover_rect(), dr = dismiss_rect();
            const float hit = decay(float(f.now - tap_t_[kBtnCount]), T.pulse_tap);
            g.vrule(rr.x, rr.y + 2, rr.h - 4, hex(T.queue));
            g.vrule(dr.x, dr.y + 2, dr.h - 4, hex(T.queue));
            if (hit > 0.01f) g.reversed(rr.x + 1, rr.y + 2, rr.w - 1, rr.h - 4, hit);
            g.text_cap(rr.cx(), rr.y + (rr.h - T.fs17 * T.cap_h) * .5f, kSansBold, T.fs17, NVG_ALIGN_CENTER,
                       Gfx::rev_ink(hex(T.queue), hit), "RECOVER");
            g.text_cap(dr.cx(), dr.y + (dr.h - T.fs17 * T.cap_h) * .5f, kSansSemi, T.fs17, NVG_ALIGN_CENTER, hex(T.text), "DISMISS");
            nvgRestore(vg);
        }
        const Rect body = list_body();
        if (!ok || ev.proj_count == 0) {
            g.text_cap(body.x + 4 * U, body.y + 5 * U, kSansBold, T.fs30, NVG_ALIGN_LEFT, hex(T.text2),
                       ok ? "NO PROJECTS ON THE CARD YET" : "NO PROJECT LIST");
            g.text_cap(body.x + 4 * U, body.y + 11 * U, kSansSemi, T.fs17, NVG_ALIGN_LEFT, ink3,
                       "SAVE AS names this one  \xC2\xB7  SHIFT + SAVE on the panel saves it as PROJECT 01");
            return;
        }
        nvgSave(vg);
        nvgIntersectScissor(vg, lslab_.x, body.y, lslab_.w, body.h);
        const float pitch = kRowH + kRowGap, y0 = body.y - scroll_.x;
        const int first = std::max(0, int(scroll_.x / pitch) - 1);
        // The selection (the jog's cursor, or a tap): a printed field under the row.
        const bool have = sel_ >= 0 && sel_ < ev.proj_count;
        const float sk = std::clamp(sel_k_.x, 0.f, 1.f), sy = y0 + sel_y_.x;
        if (have) g.rect(lslab_.x, sy + 1, lslab_.w, kRowH - 1, hex(T.field, sk));
        for (int i = first; i < ev.proj_count; ++i) {
            const float y = y0 + float(i) * pitch;
            if (y > body.b()) break;
            // Cascade: rows come in from the right, one after the other, when the list changes.
            const float t = std::clamp(float(f.now - cascade_t_ - 0.03 * double(i - first)) / 0.28f, 0.f, 1.f), e = ease::out_cubic(t);
            nvgSave(vg);
            nvgGlobalAlpha(vg, e);
            nvgTranslate(vg, (1.f - e) * 5 * U, 0);
            draw_row_panel(g, f, ev, i, {lslab_.x, y, lslab_.w, kRowH});
            nvgRestore(vg);
            g.hrule(lslab_.x, y + kRowH, lslab_.w, hex(T.rule_faint));
        }
        // The hand: crop marks round the selected row, sliding with it.
        if (have) g.hand(lslab_.x + 1, sy + 1, lslab_.w - 2, kRowH - 1, sk, -1.f, 2 * U, hex(T.light));
        nvgRestore(vg);
        // Scroll position: a 2 px thumb on the table's right rule while there is more than fits.
        const float max = max_scroll(ev.proj_count);
        if (max > 0) {
            const float frac = body.h / (body.h + max), th_h = std::max(5 * U, body.h * frac);
            const float pos = std::clamp(scroll_.x / max, 0.f, 1.f);
            g.rect(lslab_.r() - T.rule_heavy - 1, body.y + pos * (body.h - th_h), T.rule_heavy, th_h, hex(T.text3));
        }
    }

    void draw_row_panel(Gfx& g, Frame& f, const EngineView& ev, int i, Rect r) {
        const float U = T.grid_unit;
        const Cols c = cols();
        const ProjectEntry& e = ev.proj[i];
        const bool sel = i == sel_, open = i == ev.proj_current;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2);
        // A load that just landed: the row flashes reversed (decays).
        if (open && f.now - land_t_ < 0.6) g.reversed(r.x + 1, r.y + 1, r.w - 2, r.h - 1, 0.25f * decay(float(f.now - land_t_), T.pulse_tap));
        char buf[64];
        const RowState st = row_state(ev, i, buf, sizeof buf);
        if (st.frame) g.pending(r.x + 1, r.y + 1, r.w - 2, r.h - 1);
        const float ny = r.y + 3 * U - 2, sy = r.y + 7 * U - 2;   // name and state-line cap tops
        // ID mark, name, the state line.
        g.rect(c.id - U * .5f, ny + 2, U, U, track_col(project_colour(e)));
        g.text_fit(c.name, ny + T.fs24 * T.cap_h, c.saved - 3 * U - c.name, sel ? kSansBold : kSansSemi, T.fs24,
                   NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, sel || open ? ink : mix(ink2, ink, 0.5f), e.name);
        float sx = c.name;
        if (open) {
            // OPEN: engaged = a reversed tag; unsaved edits the amber dot and words after it.
            const float tw = g.measure(kLegend, T.fs_legend, "OPEN") + 2 * U, th = 2 * U;
            g.reversed(sx, sy - (th - T.fs_legend * T.cap_h) * .5f, tw, th);
            g.legend(sx + U, sy, "OPEN", hex(T.ink));
            sx += tw + U;
            if (ev.project_dirty) {
                g.rect(sx, sy + 1, U * .75f, U * .75f, hex(T.queue));
                sx += U * 1.5f + g.legend(sx + U * 1.5f, sy, "UNSAVED EDITS", hex(T.queue)) + 2 * U;
            }
        }
        if (st.text) g.legend(sx, sy, st.text, st.c);
        // SAVED, BPM, TRACKS on the name's line.
        char w[32];
        when(w, sizeof w, e.modified);
        for (char* p = w; *p; ++p) *p = char(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
        g.text_cap(c.saved, ny + 3, kSansSemi, T.fs17, NVG_ALIGN_LEFT, ink2, w);
        if (!(e.flags & kProjBroken)) {
            char n[16];
            std::snprintf(n, sizeof n, "%.0f", double(e.bpm));
            g.text_cap(c.tracks - 2 * U, ny, kMonoBold, T.fs24, NVG_ALIGN_RIGHT, sel ? ink : ink2, n);
            std::snprintf(n, sizeof n, "%d", int(e.track_count));
            g.text_cap(c.pats - 2 * U, ny, kMonoBold, T.fs24, NVG_ALIGN_RIGHT, ink2, n);
        }
        // The sixteen patterns: two rows of eight tiny blocks, A over B, in their ID colours.
        const float gx = c.pats + 2 * U, gy = ny;
        NVGcontext* vg = g.vg;
        nvgBeginPath(vg);
        for (int p = 0; p < kPatterns; ++p)
            if (!(e.used_mask & (1u << p))) nvgRect(vg, gx + float(p % 8) * (kCell + kCellGap), gy + float(p / 8) * (kCell + kCellGap), kCell, kCell);
        nvgFillColor(vg, hex(T.field));
        nvgFill(vg);
        for (int p = 0; p < kPatterns; ++p)
            if (e.used_mask & (1u << p))
                g.rect(gx + float(p % 8) * (kCell + kCellGap), gy + float(p / 8) * (kCell + kCellGap), kCell, kCell, track_col(e.colour[p]));
        // Being deleted: a red rule along the row's foot grows as the hold runs.
        if (sel && holding_ == kDelete) {
            const float k = std::clamp(float(f.now - hold_t0_) / kHoldS, 0.f, 1.f);
            g.rect(r.x, r.b() - T.rule_heavy - 1, r.w * k, T.rule_heavy + 1, hex(T.rec));
        }
    }

    // The selected project: name, readouts, its patterns, the status cell, the actions.
    void draw_detail_panel(Gfx& g, Frame& f, const EngineView& ev, bool ok) {
        NVGcontext* vg = f.vg;
        const float U = T.grid_unit;
        const Rect d = detail_;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), amber = hex(T.queue);
        const bool have = ok && sel_ >= 0 && sel_ < ev.proj_count;
        const ProjectEntry* e = have ? &ev.proj[sel_] : nullptr;
        const float x = d.x + 2 * U, ny = d.y + T.proj_detail_name;
        const float ry = ny, rh = 7 * U, gy = ry + rh, gh = 2 * 5 * U + 3 * U, sty = gy + gh;
        const Rect btns = {d.x, button_rect(0).y, d.w, d.b() - button_rect(0).y};
        g.hrule(d.x, ry, d.w);
        g.hrule(d.x, gy, d.w);
        g.hrule(d.x, sty, d.w);
        g.hrule(d.x, btns.y, d.w);
        const float k = std::clamp(detail_k_.x, 0.f, 1.f);
        nvgSave(vg);
        nvgGlobalAlpha(vg, 0.35f + 0.65f * k);
        if (e) {
            const bool open = sel_ == ev.proj_current;
            // Legend line: OPEN (reversed tag, the amber dot and UNSAVED EDITS) or SELECTED ON CARD.
            const float ly = d.y + U + 2;
            if (open) {
                const float tw = g.measure(kLegend, T.fs_legend, "OPEN") + 2 * U, th = 2 * U;
                g.reversed(x, ly - (th - T.fs_legend * T.cap_h) * .5f, tw, th);
                g.legend(x + U, ly, "OPEN", hex(T.ink));
                if (ev.project_dirty) {
                    g.rect(x + tw + U, ly + 1, U * .75f, U * .75f, amber);
                    g.legend(x + tw + 2.5f * U, ly, "UNSAVED EDITS", amber);
                }
            } else {
                g.legend(x, ly, "SELECTED ON CARD", hex(T.text2));
            }
            g.rect(d.r() - 3 * U, ly, U, U, track_col(project_colour(*e)));
            g.text_fit(x, d.y + 4 * U + T.fs40 * T.cap_h, d.w - 4 * U, kSansBold, T.fs40, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, e->name);
            // Readouts: BPM, TRACKS, PATTERNS, SAVED as ruled cells.
            int used = 0;
            for (int p = 0; p < kPatterns; ++p) used += (e->used_mask >> p) & 1;
            const float cx[5] = {d.x, d.x + 12 * U, d.x + 24 * U, d.x + 36 * U, d.r()};
            for (int i = 1; i < 4; ++i) g.vrule(cx[i], ry, rh, hex(T.rule_faint));
            char n[32];
            const float cl = ry + U + 2, cv = ry + 3 * U + 2;
            g.legend(cx[0] + 2 * U, cl, "BPM");
            std::snprintf(n, sizeof n, "%.0f", double(e->bpm));
            g.text_cap(cx[0] + 2 * U, cv, kMonoBold, T.fs22, NVG_ALIGN_LEFT, ink, n);
            g.legend(cx[1] + 2 * U, cl, "TRACKS");
            std::snprintf(n, sizeof n, "%d", int(e->track_count));
            g.text_cap(cx[1] + 2 * U, cv, kMonoBold, T.fs22, NVG_ALIGN_LEFT, ink, n);
            g.legend(cx[2] + 2 * U, cl, "PATTERNS");
            std::snprintf(n, sizeof n, "%d", used);
            const float adv = g.text_cap(cx[2] + 2 * U, cv, kMonoBold, T.fs22, NVG_ALIGN_LEFT, ink, n);
            g.text_cap(cx[2] + 2 * U + adv + 2, cv, kMonoBold, T.fs22, NVG_ALIGN_LEFT, ink3, "/16");
            g.legend(cx[3] + 2 * U, cl, "SAVED");
            when(n, sizeof n, e->modified);
            for (char* p = n; *p; ++p) *p = char(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
            g.text_fit(cx[3] + 2 * U, cv + T.fs17 * T.cap_h, cx[4] - cx[3] - 3 * U, kSansSemi, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2, n);
            // The patterns: a ruled 8 x 2 strip, A over B, used ones as blocks in their ID colours.
            const float pw = (d.w - 4 * U) / 8, ph = 5 * U, px = d.x + 2 * U, py = gy + 2 * U;
            for (int p = 0; p < kPatterns; ++p) {
                const float cx0 = px + float(p % 8) * pw, cy0 = py + float(p / 8) * ph;
                const bool on = e->used_mask & (1u << p);
                if (on) g.rect(cx0 + 1, cy0 + 1, pw - 1, ph - 1, track_col(e->colour[p]));
                char lbl[4];
                pattern_label(lbl, sizeof lbl, p);
                g.text_cap(cx0 + U, cy0 + U, kMono, T.fs11, NVG_ALIGN_LEFT, on ? hex(T.ink) : hex(T.faint), lbl);
            }
            g.frame(px, py, 8 * pw + 1, 2 * ph + 1, T.rule_w, hex(T.rule_faint));
            for (int c = 1; c < 8; ++c) g.vrule(px + float(c) * pw, py, 2 * ph, hex(T.rule_faint));
            g.hrule(px, py + ph, 8 * pw, hex(T.rule_faint));
            draw_status_panel(g, f, ev, {d.x, sty, d.w, btns.y - sty});
        } else {
            g.text_cap(x, d.y + 3 * U, kSansBold, T.fs30, NVG_ALIGN_LEFT, ink2, ok ? "NOTHING SELECTED" : "NO PROJECT LIST");
            g.text_cap(x, d.y + 9 * U, kSansSemi, T.fs17, NVG_ALIGN_LEFT, ink3, "MENU on the panel: the jog browses, push loads");
        }
        nvgRestore(vg);
        draw_buttons_panel(g, f, ev, ok);
    }

    // The status cell: a load waiting for the line (amber, and what cancels it, as bound on the
    // panel: personalities/step/menu.cpp, engine.cpp UNDO), UNDO's way back, the file's state.
    void draw_status_panel(Gfx& g, Frame& f, const EngineView& ev, Rect r) {
        const float U = T.grid_unit;
        const NVGcolor amber = hex(T.queue), ink = hex(T.text), ink3 = hex(T.text3);
        const ProjectEntry& e = ev.proj[sel_];
        const bool open = sel_ == ev.proj_current, menu = f.m.sv.peek == Mode::Menu, mine = is_queued(ev, sel_);
        const float ly = r.y + U + 2, ty = r.y + 3 * U + 4, x = r.x + 2 * U, w = r.w - 4 * U;
        // legend: what it is and how to undo it; line: the fact, at 20.
        char a[80], b[80];
        a[0] = b[0] = 0;
        NVGcolor lc = ink3, c = ink;
        const unsigned bar = unsigned(ev.proj_queued_bar) + 1;
        if (queued(ev) && (mine || open)) {
            lc = c = amber;
            g.pending(r.x + 1, r.y + 1, r.w - 1, r.h - 1);
            const char* who = ev.proj_queued_name[0] ? ev.proj_queued_name : "THE NEW PROJECT";
            if (ev.proj_queued_back) {
                // UNDO's swap back waits for the line: UNDO again cancels it (from state 2 on).
                std::snprintf(a, sizeof a, "%s", ev.proj_queued >= 2 ? "UNDO AGAIN CANCELS \xC2\xB7 SO DOES CANCEL LOAD" : "CANCEL LOAD CANCELS");
                if (mine) std::snprintf(b, sizeof b, "COMES BACK AT BAR %u", bar);
                else std::snprintf(b, sizeof b, "%s COMES BACK AT BAR %u", who, bar);
            } else {
                // MENU's push cancels with the jog on the waiting project or the open one (menu.cpp);
                // entering MENU puts the jog on the open one.
                const int cur = f.m.sv.proj_cursor;
                const bool on = cur == ev.proj_current || is_queued(ev, cur);
                std::snprintf(a, sizeof a, "%s \xC2\xB7 SO DOES CANCEL LOAD",
                              !menu ? "MENU, THEN PUSH CANCELS" : on ? "PUSH CANCELS" : "PUSH ON IT CANCELS");
                const char* when_s = ev.proj_queued == 3 ? "LOADING NOW" : ev.proj_queued == 1 ? "LOADS AT ABOUT BAR" : "LOADS AT BAR";
                char when[24];
                if (ev.proj_queued >= 2 && launch_feedback(ev, when, sizeof when))
                    std::snprintf(b, sizeof b, "%s%s%s", mine ? "" : who, mine ? "" : " ", when);
                else if (ev.proj_queued == 3) std::snprintf(b, sizeof b, "%s%s%s", mine ? "" : who, mine ? "" : " ", when_s);
                else std::snprintf(b, sizeof b, "%s%s%s %u", mine ? "" : who, mine ? "" : " ", when_s, bar);
            }
        } else if (ev.version >= 13 && ev.proj_undo_back && !queued(ev) && (is_back(ev, sel_) || open)) {
            std::snprintf(a, sizeof a, "%s", "AFTER THE SWITCH, BEFORE ANY EDIT");
            if (is_back(ev, sel_)) std::snprintf(b, sizeof b, "UNDO BRINGS IT BACK AS IT WAS");
            else std::snprintf(b, sizeof b, "UNDO BRINGS BACK %s", ev.proj_back_name);
            c = hex(T.text2);
        } else if (e.flags & kProjBroken) {
            lc = c = hex(T.warn);
            std::snprintf(a, sizeof a, "UNREADABLE");
            std::snprintf(b, sizeof b, "CHECKS EARLIER SAVES");
        } else if (e.flags & kProjHasBak) {
            std::snprintf(a, sizeof a, "FILE");
            std::snprintf(b, sizeof b, "PREVIOUS VERSION KEPT");
            c = hex(T.text2);
        }
        if (a[0]) g.legend(x, ly, a, lc);
        if (b[0]) g.text_fit(x, ty + T.fs20 * T.cap_h, w, kSansBold, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, c, b);
    }

    // The actions are ruled cells. A tap flashes the
    // cell reversed. LOAD / NEW / DEMO over unsaved edits: an amber frame, "tap again"; DELETE red,
    // its hold fills it red from the left.
    void draw_buttons_panel(Gfx& g, Frame& f, const EngineView& ev, bool ok) {
        const float U = T.grid_unit;
        const bool dirty = ok && ev.project_dirty;
        for (int b = 0; b < kBtnCount; ++b) {
            const Rect r = button_rect(b);
            if ((b < kEarlier && b % 2 == 1) || b > kEarlier) g.vrule(r.x, r.y, r.h);
            if (b >= 2) g.hrule(r.x, r.y, r.w);
            const bool en = enabled(f.m, b), armed = armed_ == b, cancel = b == kLoad && cancels(ev);
            const char* label = cancel ? "CANCEL LOAD" : kButtonLabel[b];
            const char* sub = nullptr;
            char subbuf[48];
            NVGcolor fg = hex(en ? T.text : T.faint), sc = hex(T.text3);
            Font font = b == kLoad ? kSansBold : kSansSemi;
            if (en && armed) {
                g.pending(r.x + 1, r.y + 1, r.w - 1, r.h - 1);
                label = "TAP AGAIN: DROP EDITS";
                fg = hex(T.queue);
            } else if (en) {
                if (cancel) {
                    fg = hex(T.queue);
                    g.pending(r.x + 1, r.y + 1, r.w - 1, r.h - 1);
                    sub = "THE WAITING LOAD";
                    sc = hex(T.queue);
                } else if (b == kLoad && dirty) {
                    sub = "UNSAVED EDITS: ASKS FIRST";
                    sc = hex(T.queue);
                } else if (b == kLoad && f.m.ev.playing && ev.version >= 9 && ev.launch_quantize) {
                    std::snprintf(subbuf, sizeof subbuf, "AT THE NEXT LINE \xC2\xB7 %s", launch_quantize_name(ev.launch_quantize));
                    sub = subbuf;
                }
                if (b == kSave && dirty) sc = hex(T.queue);
                if (b == kDelete) { fg = hex(T.rec); sub = "HOLD: MOVES IT TO TRASH"; }
                if (b == kDemo) sub = "OPENS AS A NEW PROJECT";
            }
            // The hand: crop marks while the finger is on the cell; a tap flashes it reversed.
            const float tap = decay(float(f.now - tap_t_[b]), T.pulse_tap);
            if (en && tap > 0.01f) g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1, 0.25f * tap);
            if (en && (pressed_ == b || tap > 0.01f)) g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, std::max(pressed_ == b ? 1.f : 0.f, tap), -U * .5f, 2 * U, hex(T.light));
            float fill = 0;
            if (b == kDelete && holding_ == kDelete) {
                fill = std::clamp(float(f.now - hold_t0_) / kHoldS, 0.f, 1.f);
                g.rect(r.x + 1, r.y + 1, (r.w - 1) * fill, r.h - 1, hex(T.rec));
                label = "HOLD\xE2\x80\xA6";
                sub = nullptr;
                fg = fill > 0.5f ? hex(T.ink) : hex(T.rec);
            }
            const bool show_target = ok && (b == kSave || b == kDuplicate);
            if (show_target) {
                project_target(subbuf, sizeof subbuf, ev, sel_, b == kDuplicate);
                if (subbuf[0]) sub = subbuf;
                if (en && !(b == kSave && dirty)) sc = hex(T.text2);
            }
            const float cap = T.fs20 * T.cap_h, sub_cap = T.fs_legend * T.cap_h;
            const float ty = sub ? r.y + (r.h - cap - U - sub_cap) * .5f : r.y + (r.h - cap) * .5f;
            g.text_cap(r.x + 2 * U, ty, font, T.fs20, NVG_ALIGN_LEFT, fg, label);
            if (b == kLoad && en && !cancel && !armed && sel_ >= 0 && sel_ < ev.proj_count)
                g.rect(r.r() - 3 * U, r.y + 2 * U, U, U, track_col(project_colour(ev.proj[sel_])));
            if (show_target && sub)
                g.text_fit(r.x + 2 * U, ty + cap + U + sub_cap, r.w - 4 * U, kSansSemi, T.fs13,
                           NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, sc, sub);
            else if (sub) g.legend(r.x + 2 * U, ty + cap + U, sub, sc);
        }
    }

    // ---------------------------------------------------------------- the name sheet (panel)

    void layout_keys_panel() {
        const float U = T.grid_unit, kw = T.sheet_key_w + T.sheet_key_gap, kh = T.sheet_key_h;
        const float total_w = 10 * kw, x0 = rect.x + std::floor((rect.w - total_w) * .5f / U) * U;
        const float y0 = rect.b() - 2 * U - 4 * kh;
        for (int row = 0; row < 4; ++row) {
            const char* s = kKeyRows[row];
            const int n = int(std::strlen(s));
            float x = x0;
            for (int i = 0; i < n; ++i) {
                const float w = s[i] == '_' ? 2 * kw : kw;
                keys_[nkeys_++] = Key{{x, y0 + float(row) * kh, w, kh}, s[i]};
                x += w;
            }
        }
        const float bw = 2 * T.grid_module;
        field_ = {x0, rect.y + 6 * U, total_w - 2 * bw, 11 * U};
        cancel_ = {field_.r(), field_.y, bw, field_.h};
        done_ = {cancel_.r(), field_.y, bw, field_.h};
        sugg_y_ = field_.b() + 4 * U;
    }

    void draw_sheet_panel(Gfx& g, Frame& f, const EngineView& ev) {
        NVGcontext* vg = f.vg;
        const float U = T.grid_unit;
        const float k = std::clamp(sheet_.x, 0.f, 1.05f);
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg, 0.85f * std::min(k, 1.f)));
        nvgSave(vg);
        nvgTranslate(vg, 0, (1.f - k) * rect.h);
        // The sheet: the ground over the whole page, ruled at its top.
        g.rect(rect.x, rect.y, rect.w, rect.h + 4 * U, hex(T.bg));
        g.hrule(rect.x, rect.y, rect.w, hex(T.rule), T.rule_heavy);
        g.legend(field_.x, rect.y + 3 * U, rename_ ? "RENAME  \xC2\xB7  THE PROJECT FOLDER ON THE CARD" : "SAVE AS  \xC2\xB7  A NEW PROJECT FOLDER ON THE CARD");
        const bool exists = name_exists(ev);
        // The field: a ruled cell; the name at 44 in the panel's numerals face, the cursor an ink bar.
        g.frame(field_.x, field_.y, field_.w + 1, field_.h + 1, exists ? T.rule_heavy : T.rule_w, exists ? hex(T.text) : hex(T.rule));
        const float tx = field_.x + 3 * U, base = field_.y + (field_.h + T.fs44 * T.cap_h) * .5f;
        const float fs = T.fs44;
        if (len_) {
            const float before = len_ > 1 ? g.measure(kMonoBold, fs, name_, name_ + len_ - 1) : 0.f;
            g.text(tx, base, kMonoBold, fs, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), name_, name_ + len_ - 1);
            nvgSave(vg);
            nvgTranslate(vg, tx + before, base);
            nvgScale(vg, pop_.x, pop_.x);
            g.text(0, 0, kMonoBold, fs, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), name_ + len_ - 1, name_ + len_);
            nvgRestore(vg);
        } else {
            g.text(tx, base, kMonoBold, fs, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.faint), "NAME");
        }
        if (pop_.step(f.dt)) f.keep_alive();
        const float tw = len_ ? g.measure(kMonoBold, fs, name_) : 0.f;
        if (std::fmod(f.now, 1.0) < 0.6 && len_ < kNameMax) g.rect(Gfx::snap(tx + tw + 4), field_.y + 2 * U, T.rule_heavy + 1, field_.h - 4 * U, hex(T.light));
        char cnt[16];
        std::snprintf(cnt, sizeof cnt, "%d/%d", len_, kNameMax);
        g.text_cap(field_.r() - 2 * U, field_.y + 2 * U, kMono, T.fs11, NVG_ALIGN_RIGHT, hex(T.text3), cnt);
        if (exists) g.legend(field_.r() - 2 * U, field_.b() - 3 * U, "EXISTS ON THE CARD", hex(T.text), NVG_ALIGN_RIGHT);
        // CANCEL and SAVE: ruled cells; SAVE reversed when the name can be saved.
        g.frame(cancel_.x, cancel_.y, cancel_.w + 1, cancel_.h + 1, T.rule_w, hex(T.rule));
        g.frame(done_.x, done_.y, done_.w + 1, done_.h + 1, T.rule_w, hex(T.rule));
        const bool can = name_ok() && !exists;
        if (can) g.reversed(done_.x + 1, done_.y + 1, done_.w - 1, done_.h - 1);
        const float bc = (cancel_.h - T.fs20 * T.cap_h) * .5f;
        g.text_cap(cancel_.cx(), cancel_.y + bc, kSansSemi, T.fs20, NVG_ALIGN_CENTER, hex(T.text), "CANCEL");
        g.text_cap(done_.cx(), done_.y + bc, kSansBold, T.fs20, NVG_ALIGN_CENTER, can ? hex(T.ink) : hex(T.faint), rename_ ? "RENAME" : "SAVE");
        // Suggestions: ruled cells in a row.
        if (nsugg_) g.legend(field_.x, sugg_y_ - 2 * U - 2, "SUGGESTED");
        for (int i = 0; i < nsugg_; ++i) {
            sugg_w_[i] = std::ceil((g.measure(kMonoBold, T.fs20, sugg_[i]) + 6 * U) / U) * U;
            const Rect r = sugg_rect(&g, i);
            const float hit = decay(float(f.now - sugg_t_[i]), T.pulse_tap);
            g.frame(r.x, r.y, r.w + 1, r.h + 1, T.rule_w, hex(T.rule));
            if (hit > 0.01f) { g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1, hit); f.keep_alive(); }
            g.text_cap(r.x + 3 * U, r.y + (r.h - T.fs20 * T.cap_h) * .5f, kMonoBold, T.fs20, NVG_ALIGN_LEFT,
                       Gfx::rev_ink(hex(T.text2), hit), sugg_[i]);
        }
        // The keyboard: one ruled table, a key flashes reversed when struck.
        if (nkeys_) {
            const Rect k0 = keys_[0].r, kl = keys_[nkeys_ - 1].r;
            g.frame(k0.x, k0.y, kl.r() - k0.x + 1, kl.b() - k0.y + 1, T.rule_w, hex(T.rule));
        }
        for (int i = 0; i < nkeys_; ++i) {
            const Key& key = keys_[i];
            const float hit = decay(float(f.now - key_t_[i]), T.pulse_key);
            if (key.r.x > keys_[0].r.x) g.vrule(key.r.x, key.r.y, key.r.h);
            if (key.r.y > keys_[0].r.y) g.hrule(key.r.x, key.r.y, key.r.w);
            if (hit > 0.01f) { g.reversed(key.r.x + 1, key.r.y + 1, key.r.w - 1, key.r.h - 1, hit); f.keep_alive(); }
            const char* lbl = key.c == '_' ? "SPACE" : key.c == '<' ? "DEL" : nullptr;
            char one[2] = {key.c, 0};
            if (lbl) g.text_cap(key.r.cx(), key.r.y + (key.r.h - T.fs17 * T.cap_h) * .5f, kSansSemi, T.fs17, NVG_ALIGN_CENTER,
                                Gfx::rev_ink(hex(T.text2), hit), lbl);
            else g.text_cap(key.r.cx(), key.r.y + (key.r.h - T.fs30 * T.cap_h) * .5f, kMonoBold, T.fs30, NVG_ALIGN_CENTER,
                            Gfx::rev_ink(hex(T.text), hit), one);
        }
        nvgRestore(vg);
    }


    Rect top_, lslab_, list_, detail_;
    bool q_was_ = false, set_down_ = false;
    double set_tap_t_ = -10;
    float dt_ = 0;
    double now_ = 0;
    uint32_t gen_ = 0;
    int sel_ = -1, hw_cursor_ = -1;
    char sel_name_[kProjectNameLen] = {};
    char pending_[kProjectNameLen] = {};
    Spring scroll_{0, T.sp_ui};
    float vel_ = 0;
    bool dragging_ = false;
    float drag_y_ = 0, drag_dy_ = 0;   // drag_dy_: finger travel since the last update()
    double press_t_ = -10;
    Spring sel_y_{0, T.sp_panel}, sel_k_{0, T.sp_ui}, banner_{0, T.sp_sheet}, land_{1, T.sp_land}, detail_k_{1, T.sp_ui};
    double cascade_t_ = -10, land_t_ = -10, gone_t_ = -10;
    int gone_row_ = -1;
    int pointer_ = -1, press_row_ = -1, offer_ = -1;
    uint32_t press_gen_ = 0, offer_time_ = 0;
    int pressed_ = -1, holding_ = -1, armed_ = -1;
    double hold_t0_ = 0, armed_t_ = 0;
    double tap_t_[kBtnCount + 1] = {-10, -10, -10, -10, -10, -10, -10, -10, -10, -10};
    EarlierSaves earlier_;
    bool stage_view_ = false;
    int stage_page_ = 0, stage_cursor_ = -1;
    char hw_history_[kProjectNameLen]{};
    uint32_t hw_history_base_ = 0;
    double history_requested_ = -10;
    PerPointer<int> history_down_{kOutsideHistory};
    PerPointer<uint32_t> history_pressed_gen_;
    // name sheet
    bool sheet_open_ = false, rename_ = false;   // the sheet renames the selected project (WG2) instead of SAVE AS
    int rename_idx_ = -1;
    uint32_t rename_gen_ = 0;
    Spring sheet_{0, T.sp_sheet}, pop_{1, T.sp_pop};
    char name_[kProjectNameLen] = {};
    int len_ = 0;
    Key keys_[48];
    int nkeys_ = 0, key_down_ = -1;
    double key_t_[48] = {};
    Rect field_, cancel_, done_;
    char sugg_[3][kProjectNameLen] = {};
    float sugg_w_[3] = {};
    double sugg_t_[3] = {-10, -10, -10};
    int nsugg_ = 0;
    float sugg_y_ = 0;
};

Widget* make_projects(Widget& parent) { return parent.add<ProjectsPage>(); }

}  // namespace kern::ui
