// KERN UI: the browser sheet (docs/concept/14-machines.md §7: one browser, three levels, category,
// machine, preset; 13-presets.md §5-6; 15-sampler.md SP7: a SAMPLES level for sample machines). Up
// while EngineView.preset_browsing (v18) says the browser is open on preset_track: SHIFT + LOAD on the
// panel, a tap on SOUND's machine button, preset row or SAMPLES key. The panel keeps working under it:
// the jog scrolls and loads presets, jog push or LOAD keeps, a mode button cancels, the Q-Links keep
// editing the sound; the engine's toasts name every load, assign and refusal.
//
// The sheet covers the main area (the header and the Q-Link strip stay): a title row of ruled cells
// (the track, the machine, the preset or the sample folder, its place in the list or the zones, what
// the card does), then:
//   - the category tabs (14 §7 "tabs"): ALL and the engine's machine categories with their counts,
//     the open one reversed, a square on the track's machine's;
//   - the machine column (3 modules): the category's machines from the catalogue (name, short name,
//     tags), the track's machine reversed. A tap changes the machine at once (SetMachine; UNDO takes
//     it back) and the browser stays open on the new machine's presets (PresetBrowse a = 1 again);
//   - the third column (10 modules), for a sample machine under PRESETS / SAMPLES:
//       PRESETS: the machine's preset categories as a two-column grid of ruled cells (ALL first) and
//       the list: ruled rows (number, name, category, USER for a user preset), the track's preset
//       reversed with MODIFIED when the sound no longer is the preset (the D4 grammar); a load fills
//       its row from the left; the list scrolls by drag with a fling and follows the jog;
//       SAMPLES (EngineView v25): the folder row (TOP, UP, the path), the folder's entries (folders
//       first: a tap opens one; a file: a tap picks it, crop marks, and auditions it (v31: a
//       second tap on the one heard stops it; its key column says loading / sounding), the
//       track's zones (name, keys, velocities, root; a file missing on the card in the warn ink;
//       a tap picks the zone TO ZONE fills, the last row adds one);
//   - the actions (3 modules): KEEP (reversed: it commits), CANCEL (back to the sound as it was),
//     then PRESETS: the user preset's SAVE, RENAME and DELETE (vermilion, two taps, D2); SAMPLES:
//     ASSIGN TO TRACK, TO ZONE n and CLEAR (vermilion, two taps; UNDO takes each back); and the
//     plate of what the panel does meanwhile. Leaving the sample level stops an audition.
// LV27 (v22): while the transport runs and the track is heard the jog moves a cursor without loading;
// the cursor's row, when it is not the loaded one, is framed amber (PUSH LOADS), KEEP and the plate
// say that the push loads. A row tap loads at once as before.
// SAVE and RENAME open a name entry over the columns (the pattern sheet's ruled key grid), DONE stages
// the name (PresetName) and sends PresetSave a = 0 / PresetRename. Logic in preset_sheet.hpp (presets)
// and browser.hpp (machines, samples).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ui/app/app.hpp"
#include "ui/app/browser.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/machines.hpp"
#include "ui/app/preset_sheet.hpp"
#include "ui/app/theme.hpp"
#include "ui/app/expansion_panel.hpp"

namespace kern::ui {
namespace {

using psheet::Act;
using mbrowse::SAct;
using mbrowse::View;
constexpr int kActs = int(Act::kCount);
constexpr float kFriction = 4.0f;   // 1/s: fling decay (behaviour, as PROJECTS' list)
constexpr double kReopenS = 1.0;    // s: the sheet stays up while a machine change reopens the browse
constexpr const char* kKeyRows[4] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM_<"};
constexpr int kLM = NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE;

void caps(const char* s, char* out, std::size_t n) {
    std::size_t i = 0;
    for (; s[i] && i + 1 < n; ++i) out[i] = psheet::upper(s[i]);
    out[i] = 0;
}

// A list that scrolls by drag, flings on release and rubber-bands at its ends (rows of one height in
// a body view_h tall); the machine column, the preset list, the files and the zones each have one.
struct ListScroll {
    Spring s{0, T.sp_ui};
    float vel = 0, drag_y = 0;
    double drag_t = 0;
    bool dragging = false;
    float x() const { return s.x; }
    void snap_to(float v) { vel = 0; s.snap(v); }
    // Shows row r whole (psheet::reveal); at once (snap) or by the spring.
    void reveal(int r, int rows, float rh, float vh, bool snap) {
        const float t = psheet::reveal(s.target, r, rows, rh, vh, rh * .5f);
        vel = 0;
        if (snap) s.snap(t);
        else s.set(t);
    }
    void press(float y, double now) {
        dragging = true;
        vel = 0;
        s.snap(s.x);
        drag_y = y;
        drag_t = now;
    }
    void drag(float y, double now, int rows, float rh, float vh) {
        const float dy = y - drag_y;
        const float dt = float(std::max(1e-3, now - drag_t));
        drag_y = y;
        drag_t = now;
        const float max = psheet::max_scroll(rows, rh, vh);
        const bool past = s.x < 0 || s.x > max;   // past an end: a third of the finger
        s.snap(s.x - dy * (past ? 0.33f : 1.f));
        vel = 0.7f * vel + 0.3f * (-dy / dt);
    }
    void release(bool moved) {
        dragging = false;
        if (!moved || std::fabs(vel) < 60.f) vel = 0;
    }
    // One frame of fling or spring; true while it moves.
    bool step(float dt, int rows, float rh, float vh) {
        if (dragging) return false;
        const float max = psheet::max_scroll(rows, rh, vh);
        if (std::fabs(vel) > 4.f) {
            s.snap(s.x + vel * dt);
            vel *= std::exp(-kFriction * dt);
            if (s.x < 0 || s.x > max) vel *= std::exp(-18.f * dt);   // past an end: brake hard
            return true;
        }
        vel = 0;
        if (s.x < 0) s.set(0);
        else if (s.x > max) s.set(max);
        return s.step(dt);
    }
};

enum ListId { kListMach = 0, kListPresets, kListFiles, kListZones, kListHits, kLists };

}  // namespace

class PresetSheet : public Widget {
public:
    bool hittable() const override { return visible && k_.x > 0.5f; }

    void layout() override {
        const float U = T.grid_unit;
        title_ = {rect.x, rect.y, rect.w, T.psh_title_h};
        act_ = {rect.r() - T.psh_act_w, title_.b(), T.psh_act_w, rect.b() - title_.b()};
        tabs_ = {rect.x, title_.b(), act_.x - rect.x, T.brw_tab_h};
        mach_ = {rect.x, tabs_.b(), T.brw_mach_w, rect.b() - tabs_.b()};
        l3_ = {mach_.r(), tabs_.b(), act_.x - mach_.r(), rect.b() - tabs_.b()};
        place_columns();
        // The name entry: legend, field with CANCEL and DONE, then ten columns of keys.
        // The field and its buttons span the key grid, so the right edges line up.
        const float by = title_.b();
        const float bw = T.sheetp_btn_w, kw = T.sheetp_key_w, kh = T.sheetp_key_h;
        const float x0 = std::round((rect.w - 10 * kw) / 2 / U) * U + rect.x;
        done_ = {x0 + 10 * kw - bw, by + 4 * U, bw, 10 * U};
        cancel_ = {done_.x - bw, done_.y, bw, done_.h};
        field_ = {x0, done_.y, cancel_.x - x0, done_.h};
        const float ky = field_.b() + 3 * U;
        nkeys_ = 0;
        for (int r = 0; r < 4; ++r) {
            float x = x0;
            for (int i = 0; kKeyRows[r][i] && nkeys_ < kMaxKeys; ++i) {
                const char c = kKeyRows[r][i];
                const float w = c == '_' ? 2 * kw : kw;
                keys_[nkeys_] = Key{{x, ky + float(r) * kh, w, kh}, c};
                key_t_[nkeys_++] = -10;
                x += w;
            }
        }
    }

    // The third column's parts, under PRESETS / SAMPLES for a sample machine.
    void place_columns() {
        const float sw = sampler_ ? T.brw_view_h : 0.f, y = l3_.y + sw, h = l3_.b() - y;
        sw_ = {l3_.x, l3_.y, l3_.w, sw};
        cat_ = {l3_.x, y, T.psh_cat_w, h};
        list_ = {cat_.r(), y, l3_.r() - cat_.r(), h};
        files_ = {l3_.x, y, T.brw_files_w, h};
        zones_ = {files_.r(), y, l3_.r() - files_.r(), h};
    }

    // ---------------------------------------------------------------- update

    ExpansionPanel xp_;
    bool xp_tab_ = false;

    void update(Frame& f) override {
        const EngineView& ev = f.m.ev;
        now_ = f.now;
        track_ = std::min<int>(ev.preset_track, kMaxTracks - 1);
        const int mach = ev.tracks[track_].machine;
        const bool eng_open = f.m.engine && psheet::open(ev);
        // A machine tap: SetMachine ends the engine's browse and PresetBrowse a = 1 opens it again on
        // the new machine; the sheet stays up (and keeps its state) over any publish in between.
        if (hold_until_ > 0 && ((eng_open && mach == want_machine_) || f.now > hold_until_ || !f.m.engine)) hold_until_ = 0;
        const bool op = eng_open || hold_until_ > 0;
        if (op && !was_open_) {
            // Opened: CANCEL brings back the sound as it was; its name, when this UI saw it open.
            before_known_ = seen_;
            std::snprintf(before_, sizeof before_, "%.*s", int(psheet::kNameMax), ev.preset_name);
            before_machine_ = mach;
            filter_ = psheet::kAll;
            naming_ = 0;
            del_.clear();
            clr_.clear();
            reveal_ = snap_ = true;
            last_cur_ = -2;
            for (ListScroll& l : scroll_) l.snap_to(0);
            tab_ = mbrowse::open_category(mach);
            query_[0] = 0;
            mreveal_ = true;
            view_ = mbrowse::open_view(mach, mbrowse::open_request());
            pick_.clear();
            zone_t_ = -1;
            asked_read_ = false;
            last_dir_gen_ = 0;
            last_mach_ = mach;
        }
        mbrowse::open_request() = -1;
        if (!op && was_open_) {
            preview_raw_down_ = preview_keep_down_ = false;
            naming_ = 0;
            del_.clear();
            clr_.clear();
            pressed_ = cat_down_ = row_down_ = tab_down_ = sw_down_ = crumb_down_ = -1;
            drag_list_ = -1;
            for (ListScroll& l : scroll_) l.dragging = false;
        }
        xp_tab_ = mach == int(MachineId::Sampler) || mach == int(MachineId::Rack);
        xp_.update(f, op && xp_tab_ && track_ == ev.selected_track, track_);
        if (!op) leave_level(f, false);   // closed (KEEP, CANCEL, a mode button): an audition stops
        was_open_ = op;
        open_ = op;
        seen_ = f.m.engine && psheet::has_view(ev);
        k_.set(op ? 1.f : 0.f);
        if (k_.step(f.dt)) f.keep_alive();
        visible = op || k_.x > 0.005f;
        if (!visible) return;

        lists_ = mbrowse::lists_of(ev);
        refresh_search(ev);
        // The track's machine changed (a tap here, UNDO, the panel): its tab, its view, its row lands.
        if (mach != last_mach_) {
            tab_ = mbrowse::follow_tab(tab_, mach, lists_, mrows_, nmach_);
            view_ = mbrowse::open_view(mach, -1);
            filter_ = psheet::kAll;
            mland_t_ = f.now;
            mreveal_ = reveal_ = snap_ = true;
            scroll_[kListPresets].snap_to(0);
            last_mach_ = mach;
        }
        const bool sampler = mbrowse::takes_samples(mach);
        if (sampler != sampler_) { sampler_ = sampler; place_columns(); }
        // The panel (WM8, browse_samples.cpp): its LEFT / RIGHT switch the level here too, and its
        // jog's entry is the pick (in crop marks, the list scrolled to it). Edges only, so a tap here
        // still decides between the panel's moves.
        if (ev.version >= 43) {
            const SurfaceView& sv = f.m.sv;
            if (sv.browse_samples != panel_level_) {
                panel_level_ = sv.browse_samples;
                if (sampler) view_ = panel_level_ ? View::Samples : View::Presets;
            }
            if (sv.sample_cursor != panel_cursor_) {
                panel_cursor_ = sv.sample_cursor;
                if (panel_level_ && mbrowse::sample_valid(ev, panel_cursor_)) {
                    pick_.set(ev, panel_cursor_);
                    scroll_[kListFiles].reveal(panel_cursor_, file_rows(ev), T.brw_file_h, body(kListFiles).h, false);
                }
            }
        }
        if (!sampler_) view_ = View::Presets;

        // The machine column; the search's results.
        fill_column();
        if (scroll_[kListHits].step(f.dt, nhits_, T.psh_row_h, body(kListHits).h)) f.keep_alive();
        {
            const float rh = T.brw_mach_h, vh = body(kListMach).h;
            if (mreveal_ && !scroll_[kListMach].dragging) {
                int r = -1;
                for (int i = 0; i < nmach_; ++i) if (mrows_[i] == mach) r = i;
                scroll_[kListMach].reveal(r, nmach_, rh, vh, true);
                mreveal_ = false;
            }
            if (scroll_[kListMach].step(f.dt, nmach_, rh, vh)) f.keep_alive();
        }

        // A load (the jog, a tap, - / +): its row fills from the left. The first view only adopts.
        if (seq_seen_ && ev.preset_seq != seq_) land_t_ = f.now;
        seq_ = ev.preset_seq;
        seq_seen_ = psheet::has_view(ev);
        // The track's preset moved, or the jog's cursor (LV27: while the track is heard the jog
        // only moves the cursor): the filter follows it, the list shows it, an arm on another goes.
        const int cur = psheet::cursor(ev);
        if (cur != last_cur_ || ev.preset_gen != last_gen_) {
            filter_ = psheet::follow_filter(ev, filter_, cur);
            reveal_ = true;
            last_cur_ = cur;
            last_gen_ = ev.preset_gen;
        }
        if (filter_ >= psheet::ncat(ev)) filter_ = psheet::kAll;
        nrows_ = psheet::filter_rows(ev, filter_, rows_, kPresetListMax);
        {
            ListScroll& ls = scroll_[kListPresets];
            const float rh = T.psh_row_h, vh = body(kListPresets).h;
            if (reveal_ && !ls.dragging) {
                ls.reveal(psheet::row_of(rows_, nrows_, cur), nrows_, rh, vh, snap_);
                reveal_ = snap_ = false;
            }
            if (ls.step(f.dt, nrows_, rh, vh)) f.keep_alive();
        }

        // Samples: the folder is read again each time SAMPLES comes up (files copied onto the card
        // since show without a restart); a new folder starts at its top.
        const bool smp_view = op && view_ == View::Samples && mbrowse::has_samples_view(ev);
        if (smp_view && !asked_read_ && !xp_.open()) {
            f.act.send(mbrowse::browse_cmd(ev, 0));
            asked_read_ = true;
        }
        if (!smp_view) asked_read_ = false;
        if (std::strncmp(dir_, ev.sample_dir, sizeof dir_) != 0) {
            std::memcpy(dir_, ev.sample_dir, sizeof dir_);
            dir_[sizeof dir_ - 1] = 0;
            scroll_[kListFiles].snap_to(0);
        }
        last_dir_gen_ = ev.sample_gen;
        entry_ = pick_.resolve(ev);
        nzones_ = mbrowse::zones(ev, track_);
        if (!mbrowse::zone_target_ok(ev, track_, zone_t_)) zone_t_ = -1;
        if (scroll_[kListFiles].step(f.dt, file_rows(ev), T.brw_file_h, body(kListFiles).h)) f.keep_alive();
        if (scroll_[kListZones].step(f.dt, zone_rows(), T.brw_file_h, body(kListZones).h)) f.keep_alive();

        if (!del_.armed(ev, f.now)) del_.clear();
        if (!clr_.armed(ev, track_, f.now)) clr_.clear();
        if (fdel_entry_ >= 0 && !file_armed(ev, f.now)) fdel_entry_ = -1;
        // Off the sample level (PRESETS, a machine without samples): an audition stops.
        leave_level(f, op && view_ == View::Samples);
        if (pop_.step(f.dt)) f.keep_alive();
        if (f.now - land_t_ < 0.5 || f.now - mland_t_ < 0.5 || del_.index >= 0 || clr_.track >= 0 || fdel_entry_ >= 0 || naming_ ||
            psheet::reading(ev) || ev.preset_busy || pressed_ >= 0 || f.now - tap_any_ < 0.5 || hold_until_ > 0 ||
            (view_ == View::Samples && (ev.sample_busy || !mbrowse::list_read(ev))))
            f.keep_alive();
    }

    // ---------------------------------------------------------------- draw

    void draw(Frame& f) override {
        if (!visible) return;
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const EngineView& ev = f.m.ev;
        const float k = std::clamp(k_.x, 0.f, 1.05f);
        nvgSave(vg);
        nvgScissor(vg, rect.x, rect.y, rect.w, rect.h);
        nvgTranslate(vg, 0, Gfx::snap((1.f - k) * rect.h));
        g.rect(rect.x, rect.y, rect.w, rect.h + 2 * T.grid_unit, hex(T.bg));
        draw_title(g, f, ev);
        if (xp_.open()) xp_.draw(f);
        else if (naming_) {
            draw_naming(g, f, ev);
        } else {
            draw_tabs(g, f);
            draw_machines(g, f, ev);
            if (searching()) {
                draw_hits(g, f, ev);   // the results take the third column (14 §7)
            } else if (view_ == View::Presets) {
                if (sampler_) draw_switch(g, ev);
                draw_categories(g, f, ev);
                draw_list(g, f, ev);
            } else {
                draw_switch(g, ev);
                draw_files(g, f, ev);
                draw_zones(g, f, ev);
            }
            draw_actions(g, f, ev);
        }
        nvgRestore(vg);
    }

    // ---------------------------------------------------------------- input

    bool press(Frame& f, Pointer& p) override {
        const EngineView& ev = f.m.ev;
        if (!open_) return false;
        if (xp_.open()) { xp_.press(f, p); return true; }
        if (naming_) {
            for (int i = 0; i < nkeys_; ++i)
                if (keys_[i].r.contains(p.x, p.y)) { type(f, i); return true; }
            pressed_ = done_.contains(p.x, p.y) ? kDone : cancel_.contains(p.x, p.y) ? kCancelName : -1;
            return true;   // the sheet swallows the rest
        }
        if (view_ == View::Presets && preview_rect(0).contains(p.x, p.y)) {
            preview_raw_down_ = true;
            f.act.cmd(Cmd::PresetPreview, ev.preset_track, 0, 0, 0, 1);
            return true;
        }
        if (view_ == View::Presets && preview_rect(1).contains(p.x, p.y)) {
            preview_keep_down_ = psheet::match_keep_enabled(ev);
            return true;
        }
        for (int l = 0; l < kLists; ++l) {
            if (!list_shown(l) || !body(l).contains(p.x, p.y)) continue;
            drag_list_ = l;
            scroll_[l].press(p.y, f.now);
            row_down_ = psheet::row_at(p.y - body(l).y, scroll_[l].x(), row_h(l), rows(ev, l));
            return true;
        }
        tab_down_ = tab_at(p.x, p.y);
        if (tab_down_ >= 0) return true;
        sw_down_ = switch_at(p.x, p.y);
        if (sw_down_ >= 0) return true;
        crumb_down_ = view_ == View::Samples && !searching() ? crumb_key_at(p.x, p.y) : -1;
        if (crumb_down_ >= 0) return true;
        cat_down_ = view_ == View::Presets && !searching() ? cat_at(ev, p.x, p.y) : -1;
        if (cat_down_ >= 0) return true;
        pressed_ = act_at(p.x, p.y);
        return true;
    }

    void drag(Frame& f, Pointer& p) override {
        if (xp_.open()) { xp_.drag(f, p); return; }
        if (drag_list_ < 0) return;
        if (p.moved) row_down_ = -1;
        const int l = drag_list_;
        scroll_[l].drag(p.y, f.now, rows(f.m.ev, l), row_h(l), body(l).h);
        f.keep_alive();
    }

    void release(Frame& f, Pointer& p) override {
        const EngineView& ev = f.m.ev;
        if (xp_.open()) {
            xp_.release(f, p);
            if (!xp_.open()) { view_ = View::Samples; asked_read_ = true; pick_.clear(); }
            return;
        }
        if (preview_raw_down_) {
            preview_raw_down_ = false;
            f.act.cmd(Cmd::PresetPreview, ev.preset_track, 0, 0, 0, 0);
            return;
        }
        if (preview_keep_down_) {
            preview_keep_down_ = false;
            if (preview_rect(1).contains(p.x, p.y) && psheet::match_keep_enabled(ev))
                f.act.cmd(Cmd::PresetPreview, ev.preset_track, 0, 0, 1);
            return;
        }
        const int was = pressed_, cat = cat_down_, row = row_down_, tab = tab_down_, sw = sw_down_, crumb = crumb_down_;
        pressed_ = cat_down_ = row_down_ = tab_down_ = sw_down_ = crumb_down_ = -1;
        if (naming_) {
            if (was == kDone && done_.contains(p.x, p.y)) commit_name(f);
            else if (was == kCancelName && cancel_.contains(p.x, p.y)) naming_ = 0;
            return;
        }
        if (drag_list_ >= 0) {
            const int l = drag_list_;
            drag_list_ = -1;
            scroll_[l].release(p.moved);
            if (p.moved || row < 0) return;
            tap_row(f, l, row, p.x);
            return;
        }
        if (tab >= 0) {
            if (tab_at(p.x, p.y) != tab) return;
            tab_t_ = f.now;
            tap_tab_ = tab;
            tap_any_ = f.now;
            if (mbrowse::tab_of_cell(tab) == mbrowse::kSearch) {   // the keys, the query so far
                stop_audition(f);
                begin_naming(3, query_, -1, 0);
                return;
            }
            tab_ = mbrowse::tab_of_cell(tab);
            fill_column();
            int r = -1;
            for (int i = 0; i < nmach_; ++i) if (mrows_[i] == ev.tracks[track_].machine) r = i;
            scroll_[kListMach].snap_to(0);
            if (r >= 0) scroll_[kListMach].reveal(r, nmach_, T.brw_mach_h, body(kListMach).h, true);
            return;
        }
        if (sw >= 0) {
            if (switch_at(p.x, p.y) != sw) return;
            view_ = sw ? View::Samples : View::Presets;
            if (sw == 2) {
                stop_audition(f);
                xp_.begin(f, track_, {rect.x, title_.b(), rect.w, rect.b() - title_.b()});
                return;
            }
            tap_any_ = f.now;
            if (view_ == View::Presets) reveal_ = snap_ = true;
            return;
        }
        if (crumb >= 0) {
            if (crumb_key_at(p.x, p.y) != crumb || mbrowse::depth(ev.sample_dir) == 0) return;
            stop_audition(f);
            f.act.send(mbrowse::browse_cmd(ev, crumb == 0 ? 3 : 2));
            crumb_t_[crumb] = f.now;
            tap_any_ = f.now;
            pick_.clear();
            return;
        }
        if (cat >= 0) {
            if (cat_at(ev, p.x, p.y) != cat) return;
            filter_ = psheet::cell_filter(cat);
            cat_t_ = f.now;
            tap_cat_ = cat;
            tap_any_ = f.now;
            nrows_ = psheet::filter_rows(ev, filter_, rows_, kPresetListMax);
            const int r = psheet::row_of(rows_, nrows_, psheet::current(ev));
            scroll_[kListPresets].snap_to(0);
            if (r >= 0) scroll_[kListPresets].reveal(r, nrows_, T.psh_row_h, body(kListPresets).h, true);
            return;
        }
        if (was < 0 || act_at(p.x, p.y) != was) return;
        if (was >= kActs && view_ == View::Samples) { file_action(f, was - kActs); return; }
        if (was >= 2 && view_ == View::Samples) { sample_action(f, SAct(was - 2)); return; }
        const Act a = Act(was);
        if (!psheet::enabled(ev, a)) {
            if (const char* why = psheet::why_not(ev, a)) f.act.toast(why);
            return;
        }
        tap_t_[was] = f.now;
        tap_any_ = f.now;
        const int cur = psheet::current(ev);
        switch (a) {
        case Act::Keep: f.act.cmd(Cmd::PresetBrowse, ev.preset_track, 0, 0, 0); break;
        case Act::Cancel: f.act.cmd(Cmd::PresetBrowse, ev.preset_track, 0, 0, -1); break;
        case Act::Save: {
            char suggest[kPresetNameLen + 1];
            psheet::next_free_name(ev, ev.preset_name, suggest, sizeof suggest);
            begin_naming(1, suggest, -1, 0);
            break;
        }
        case Act::Rename: {
            char nm[kPresetNameLen + 1] = {};
            std::memcpy(nm, ev.preset[cur].name, kPresetNameLen);
            begin_naming(2, nm, cur, ev.preset_gen);
            break;
        }
        case Act::Delete:
            if (del_.tap(ev, f.now)) f.act.cmd(Cmd::PresetDelete, 0, 0, 0, cur, int(int32_t(ev.preset_gen)));
            break;
        default: break;
        }
    }

private:
    struct Key {
        Rect r;
        char c;
    };
    static constexpr int kMaxKeys = 48;
    static constexpr int kDone = 100, kCancelName = 101;

    // A tap on a row of list l (not a drag), at x.
    void tap_row(Frame& f, int l, int row, float x) {
        const EngineView& ev = f.m.ev;
        tap_any_ = f.now;
        switch (l) {
        case kListMach: {
            if (row >= nmach_) return;
            const int m = mrows_[row], t = ev.preset_track;
            mtap_t_ = f.now;
            tapped_mach_ = m;
            // The star key at the row's end: FAV (v33).
            if (mbrowse::has_browse_machine(ev) && x >= mach_.r() - star_w()) {
                f.act.send(mbrowse::star_machine_cmd(m));
                return;
            }
            // v33: BrowseMachine, the pick inside the browse (one undo step with it, CANCEL takes it
            // back, the sound the project plays on it or its first preset, heard once while stopped).
            if (mbrowse::has_browse_machine(ev)) {
                Command c{};
                c.type = Cmd::BrowseMachine;
                c.track = uint8_t(t);
                c.a = int16_t(m);
                f.act.send(c);
                return;
            }
            // An older engine: the machine at once from its defaults (UNDO takes it back), and the
            // browse again on it.
            if (!mbrowse::changes_machine(ev.tracks[track_].machine, m)) return;
            f.act.cmd(Cmd::SetMachine, t, 0, 0, m);
            f.act.cmd(Cmd::PresetBrowse, t, 0, 0, 1);
            want_machine_ = m;
            hold_until_ = f.now + kReopenS;
            return;
        }
        case kListHits: {
            // A result: the machine, the machine with that preset, or the user preset.
            if (row >= nhits_) return;
            hit_t_ = f.now;
            tapped_hit_ = row;
            Command c{};
            if (mbrowse::hit_cmd(hits_[row], ev, ev.preset_track, c)) f.act.send(c);
            return;
        }
        case kListPresets: {
            // A tap on a row loads it (the jog's audition, by finger).
            if (row >= nrows_) return;
            const int idx = rows_[row];
            row_t_ = f.now;
            tapped_row_ = idx;
            if (mbrowse::has_browse_machine(ev) && x >= list_.r() - star_w()) {   // the star key: FAV
                f.act.send(mbrowse::star_preset_cmd(ev, ev.preset_track, idx));
                return;
            }
            if (idx != psheet::current(ev)) f.act.cmd(Cmd::PresetLoad, ev.preset_track, 0, 0, idx, int(int32_t(ev.preset_gen)));
            return;
        }
        case kListFiles: {
            // A folder opens (its PICK key picks it: ASSIGN TO TRACK makes its files the zones); a
            // file is picked and heard (SampleAudition a = 1; again on the one heard: a = 0). Nothing
            // is assigned until ASSIGN.
            if (!mbrowse::sample_valid(ev, row)) return;
            ftap_t_ = f.now;
            ftapped_ = row;
            if (mbrowse::is_dir(ev, row) && x < pick_key_x()) {
                stop_audition(f);   // the row that says what sounds goes with the folder
                f.act.send(mbrowse::browse_cmd(ev, 1, row));
                pick_.clear();
            } else {
                pick_.set(ev, row);
                entry_ = row;
                Command c{};
                if (mbrowse::is_kit(ev, row)) stop_audition(f);
                else if (mbrowse::tap_audition(ev, row, c)) f.act.send(c);
            }
            return;
        }
        case kListZones:
            // The zone TO ZONE fills (again: none); the last row adds one.
            if (!mbrowse::zone_target_ok(ev, track_, row)) return;
            zone_t_ = zone_t_ == row ? -1 : row;
            ztap_t_ = f.now;
            return;
        default: return;
        }
    }

    // RENAME FILE (the name entry, then SampleRename) and DELETE FILE (two taps, then SampleDelete; the file
    // goes to Trash on the card) of the picked file (WG1). The engine refuses a folder and a file the project plays.
    bool file_picked(const EngineView& ev) const {
        return mbrowse::sample_valid(ev, entry_) && !mbrowse::is_dir(ev, entry_) && !mbrowse::read_only(ev, entry_) && !ev.sample_busy;
    }
    float decay_left(double now) const { return float(std::clamp(1.0 - (now - fdel_t_) / kDelArmS, 0.0, 1.0)); }
    bool file_armed(const EngineView& ev, double now) const {
        return fdel_entry_ >= 0 && fdel_entry_ == entry_ && fdel_gen_ == ev.sample_gen && now >= fdel_t_ && now - fdel_t_ < kDelArmS;
    }
    void file_action(Frame& f, int which) {
        const EngineView& ev = f.m.ev;
        if (!file_picked(ev)) {
            f.act.toast(ev.sample_busy ? "LOADING SAMPLES" : "PICK A FILE");
            return;
        }
        tap_t_[kActs + which] = f.now;
        tap_any_ = f.now;
        if (which == 0) {
            char stem[kSampleEntryLen] = {};
            std::snprintf(stem, sizeof stem, "%s", ev.sample[entry_].name);
            if (char* dot = std::strrchr(stem, '.')) *dot = 0;
            begin_naming(4, stem, entry_, ev.sample_gen);
            return;
        }
        if (file_armed(ev, f.now)) {
            fdel_entry_ = -1;
            f.act.cmd(Cmd::SampleDelete, 0, 0, entry_, 0, int(int32_t(ev.sample_gen)));
        } else {
            fdel_entry_ = entry_;
            fdel_gen_ = ev.sample_gen;
            fdel_t_ = f.now;
        }
    }
    // ASSIGN TO TRACK, TO ZONE, CLEAR (SampleAssign / SampleClear on the browsed track).
    void sample_action(Frame& f, SAct a) {
        const EngineView& ev = f.m.ev;
        const mbrowse::SCtx cx = sctx();
        if (!mbrowse::s_enabled(ev, track_, cx, a)) {
            if (const char* why = mbrowse::s_why_not(ev, track_, cx, a)) f.act.toast(why);
            return;
        }
        tap_t_[2 + int(a)] = f.now;
        tap_any_ = f.now;
        switch (a) {
        case SAct::Track: f.act.send(mbrowse::assign_cmd(ev, track_, cx.entry, -1)); break;
        case SAct::Zone: f.act.send(mbrowse::assign_cmd(ev, track_, cx.entry, cx.zone)); break;
        case SAct::Clear:
            if (clr_.tap(ev, track_, f.now)) {
                f.act.cmd(Cmd::SampleClear, track_);
                zone_t_ = -1;
            }
            break;
        default: break;
        }
    }
    // An audition heard or loading stops (SampleAudition a = 0).
    static void stop_audition(Frame& f) {
        Command c{};
        if (mbrowse::stop_on_leave(f.m.ev, c)) f.act.send(c);
    }
    void leave_level(Frame& f, bool at) {
        if (mbrowse::left_level(at_samples_, at)) stop_audition(f);
        at_samples_ = at;
    }
    // ---------------------------------------------------------------- machine lists, search, stars

    bool searching() const { return tab_ == mbrowse::kSearch && query_[0] != 0; }
    // The machine column under the open tab: a category, ALL, FAV, RECENT, or the search's machines.
    void fill_column() {
        if (tab_ == mbrowse::kSearch) nmach_ = mbrowse::hit_machines(hits_, nhits_, mrows_, kMaxMachines);
        else nmach_ = mbrowse::machines_in(tab_, lists_, mrows_, kMaxMachines);
    }
    // The results again when the query, the list (a user preset saved, another machine's list) or
    // the engine's index changed.
    void refresh_search(const EngineView& ev) {
        const PresetIndex* x = published_preset_index();
        const uint32_t ig = x ? x->generation : 0;
        const uint32_t lg = ev.preset_gen ^ (uint32_t(ev.preset_machine) << 24);
        if (std::strcmp(query_, hits_q_) == 0 && lg == hits_gen_ && ig == hits_idx_gen_) return;
        std::snprintf(hits_q_, sizeof hits_q_, "%s", query_);
        hits_gen_ = lg;
        hits_idx_gen_ = ig;
        nhits_ = mbrowse::search(query_, ev, hits_, mbrowse::kHitsMax);
    }
    // The star key at the end of a machine or preset row (FAV).
    float star_w() const { return 8 * T.grid_unit; }
    // A five-point star of outer radius r at (cx, cy): filled (starred) or hollow in a rule.
    static void star(NVGcontext* vg, float cx, float cy, float r, NVGcolor c, bool filled) {
        nvgBeginPath(vg);
        for (int i = 0; i < 10; ++i) {
            const float a = -1.5707963f + float(i) * 0.6283185f, rr = i % 2 ? r * 0.42f : r;
            const float x = cx + rr * std::cos(a), y = cy + rr * std::sin(a);
            if (i == 0) nvgMoveTo(vg, x, y);
            else nvgLineTo(vg, x, y);
        }
        nvgClosePath(vg);
        if (filled) {
            nvgFillColor(vg, c);
            nvgFill(vg);
        } else {
            nvgStrokeWidth(vg, T.rule_w);
            nvgStrokeColor(vg, c);
            nvgStroke(vg);
        }
    }

    // The search's results over the third column: a row a result, grouped by machine (the machine's
    // own row first, then its presets); a tap picks the machine, or the machine with that preset.
    void draw_hits(Gfx& g, Frame& f, const EngineView& ev) {
        NVGcontext* vg = f.vg;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h, rh = T.psh_row_h;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), faint = hex(T.rule_faint);
        const float xm = l3_.r() - 40 * U, xc = l3_.r() - 20 * U;
        const float hy = l3_.y + (T.psh_head_h - cap) * .5f;
        char head[96];
        std::snprintf(head, sizeof head, "\"%s\"  \xC2\xB7  %d RESULT%s", query_, nhits_, nhits_ == 1 ? "" : "S");
        g.legend(l3_.x + 2 * U, hy, head);
        g.legend(xm + 2 * U, hy, "MACHINE");
        g.legend(xc + 2 * U, hy, "CATEGORY");
        g.hrule(l3_.x, l3_.y + T.psh_head_h, l3_.w);
        for (const float x : {xm, xc}) g.vrule(x, l3_.y, l3_.h, faint);
        const Rect b = body(kListHits);
        if (nhits_ == 0) {
            g.text_cap(l3_.x + 2 * U, b.y + 3 * U, kSansBold, T.fs30, NVG_ALIGN_LEFT, ink2, "NOTHING FOUND");
            g.legend(l3_.x + 2 * U, b.y + 3 * U + T.fs30 * T.cap_h + 2 * U,
                     published_preset_index() ? "SEARCH AGAIN, OR ANOTHER TAB" : "THIS ENGINE PUBLISHES NO PRESET INDEX: MACHINES ONLY", ink3);
            return;
        }
        const int mine = ev.tracks[track_].machine;
        const float s = scroll_[kListHits].x();
        nvgSave(vg);
        nvgIntersectScissor(vg, b.x, b.y, b.w, b.h);
        for (int r = std::max(0, int(s / rh) - 1); r < nhits_; ++r) {
            const float y = Gfx::snap(b.y + float(r) * rh - s);
            if (y > b.b()) break;
            const mbrowse::Hit& h = hits_[r];
            const bool own = h.kind == mbrowse::HitKind::Machine;
            // A new machine's group starts with a full rule.
            if (r > 0 && hits_[r - 1].machine != h.machine) g.hrule(l3_.x, y, l3_.w);
            if (r == tapped_hit_) {
                const float t = decay(float(f.now - hit_t_), T.pulse_tap);
                if (t > 0.01f) g.reversed(l3_.x + 1, y + 1, l3_.w - 2, rh - 1, 0.25f * t);
            }
            const float base = y + (rh + T.fs24 * T.cap_h) * .5f;
            char nm[kPresetNameLen + 1] = {};
            std::snprintf(nm, sizeof nm, "%.*s", kPresetNameLen - 1, mbrowse::hit_name(h, ev));
            g.text_fit(l3_.x + (own ? 2 : 5) * U, base, xm - l3_.x - 7 * U, own ? kSansBold : kSansSemi, T.fs24, kLM,
                       own || int(h.machine) == mine ? ink : ink2, own ? machine_label(h.machine) : nm);
            g.text_fit(xm + 2 * U, base, xc - xm - 4 * U, kSansSemi, T.fs20, kLM, own ? ink : ink3, machine_label(h.machine));
            char ct[kPresetCatLen + 1] = {};
            std::snprintf(ct, sizeof ct, "%.*s", kPresetCatLen - 1, own ? category_label(machine_category(h.machine)) : mbrowse::hit_category(h));
            g.legend(xc + 2 * U, y + (rh - cap) * .5f, ct, ink3);
            g.hrule(l3_.x, y + rh, l3_.w, faint);
            if (row_down_ >= 0 && drag_list_ == kListHits && row_down_ == r)
                g.hand(l3_.x + 1, y + 1, l3_.w - 2, rh - 1, 1.f, -U * .5f, 2 * U, hex(T.light));
        }
        nvgRestore(vg);
        thumb(g, b, s, nhits_, rh);
    }

    mbrowse::SCtx sctx() const {
        mbrowse::SCtx c;
        c.sampler = sampler_;
        c.one = one_file();
        c.entry = entry_;
        c.zone = zone_t_;
        return c;
    }

    // ---------------------------------------------------------------- geometry

    bool list_shown(int l) const {
        switch (l) {
        case kListMach: return true;
        case kListHits: return searching();
        case kListPresets: return view_ == View::Presets && !searching();
        default: return view_ == View::Samples && !searching();
        }
    }
    // A list's scrolling body: under its legend row (or the folder row, the zones' head).
    Rect body(int l) const {
        switch (l) {
        case kListMach: return {mach_.x, mach_.y + T.psh_head_h, mach_.w, mach_.h - T.psh_head_h};
        case kListPresets: return {list_.x, list_.y + T.psh_head_h, list_.w, list_.h - T.psh_head_h};
        case kListFiles: return {files_.x, files_.y + T.brw_crumb_h, files_.w, files_.h - T.brw_crumb_h};
        case kListHits: return {l3_.x, l3_.y + T.psh_head_h, l3_.w, l3_.h - T.psh_head_h};
        default: return {zones_.x, zones_.y + T.brw_crumb_h, zones_.w, zones_.h - T.brw_crumb_h};
        }
    }
    float row_h(int l) const { return l == kListMach ? T.brw_mach_h : l == kListPresets || l == kListHits ? T.psh_row_h : T.brw_file_h; }
    int rows(const EngineView& ev, int l) const {
        switch (l) {
        case kListMach: return nmach_;
        case kListHits: return nhits_;
        case kListPresets: return nrows_;
        case kListFiles: return file_rows(ev);
        default: return zone_rows();
        }
    }
    // The entries, and a last row saying the folder holds more than the view carries.
    static int file_rows(const EngineView& ev) { return mbrowse::sample_count(ev) + (ev.sample_more ? 1 : 0); }
    // The zones, and the row that adds one while there is room.
    int zone_rows() const {
        if (one_file()) return std::max(nzones_, 1);   // LOOP: its file, or the row that says to assign one
        return nzones_ + (nzones_ < kSampleViewZones ? 1 : 0);
    }
    bool one_file() const { return mbrowse::one_sample(last_mach_); }   // 17: zone 1 only

    // The tabs: FAV, RECENT, ALL, the engine's machine categories, SEARCH (mbrowse::tab_of_cell).
    static constexpr int kTabs = mbrowse::kTabCells;
    Rect tab_rect(int c) const {
        const float w = std::floor(tabs_.w / float(kTabs));
        const float x = tabs_.x + w * float(c);
        return {x, tabs_.y, c == kTabs - 1 ? tabs_.r() - x : w, tabs_.h};
    }
    int tab_at(float x, float y) const {
        for (int c = 0; c < kTabs; ++c)
            if (tab_rect(c).contains(x, y)) return c;
        return -1;
    }
    // PRESETS / SAMPLES (a sample machine).
    Rect switch_rect(int i) const {
        const float width = sw_.w / (xp_tab_ ? 3.f : 2.f);
        return {sw_.x + width * float(i), sw_.y, width, sw_.h};
    }
    int switch_at(float x, float y) const {
        if (!sampler_ || searching()) return -1;
        for (int i = 0; i < (xp_tab_ ? 3 : 2); ++i)
            if (switch_rect(i).contains(x, y)) return i;
        return -1;
    }
    // A folder row's PICK key: its right end (the rest of the row opens the folder).
    float pick_key_x() const { return files_.r() - T.brw_key_w; }
    // TOP and UP in the folder row.
    Rect crumb_key(int i) const { return {files_.x + T.brw_key_w * float(i), files_.y, T.brw_key_w, T.brw_crumb_h}; }
    int crumb_key_at(float x, float y) const {
        for (int i = 0; i < 2; ++i)
            if (crumb_key(i).contains(x, y)) return i;
        return -1;
    }
    psheet::CatGrid grid(const EngineView& ev) const {
        // The panel's way (SHIFT + - / +) under the grid, unless the cells would drop under touch.min.
        const float avail = cat_.h - T.psh_head_h, foot = 6 * T.grid_unit;
        const psheet::CatGrid g = psheet::cat_grid(psheet::ncat(ev), avail - foot, T.psh_cat_h);
        return g.cell_h >= T.touch_min ? g : psheet::cat_grid(psheet::ncat(ev), avail, T.psh_cat_h);
    }
    bool cat_footer(const EngineView& ev) const { return grid(ev).cell_h * float(grid(ev).rows) <= cat_.h - T.psh_head_h - 6 * T.grid_unit; }
    Rect cat_cell(const psheet::CatGrid& gr, int c) const {
        const float w = cat_.w / 2;
        return {cat_.x + w * float(c % 2), cat_.y + T.psh_head_h + gr.cell_h * float(c / 2), w, gr.cell_h};
    }
    int cat_at(const EngineView& ev, float x, float y) const {
        if (!psheet::ready(ev)) return -1;
        const psheet::CatGrid gr = grid(ev);
        for (int c = 0; c < gr.cells; ++c)
            if (cat_cell(gr, c).contains(x, y)) return c;
        return -1;
    }
    // KEEP and CANCEL under the column's legend; the three of the view (the user preset's, or the
    // samples') under a second legend.
    // On the SAMPLES view two more cells share one row under the three sample actions: RENAME and
    // DELETE of the picked file (WG1), half the column each.
    static constexpr int kFileActs = 2, kSampleActCount = kActs + kFileActs;
    Rect act_rect(int a) const {
        const float h = T.psh_act_h, y0 = act_.y + T.psh_head_h;
        if (a >= kActs) {
            const float w = act_.w / float(kFileActs);
            return {act_.x + w * float(a - kActs), y0 + 2 * h + T.psh_head_h + h * float(kActs - 2), w, h};
        }
        const float y = a < 2 ? y0 + h * float(a) : y0 + 2 * h + T.psh_head_h + h * float(a - 2);
        return {act_.x, y, act_.w, h};
    }
    Rect preview_rect(int which) const {
        const float u = T.grid_unit;
        const float y = act_rect(kActs - 1).b() + 5 * u;
        const float w = (act_.w - 3 * u) * .5f;
        return {act_.x + u + float(which) * (w + u), y, w, 8 * u};
    }
    int act_at(float x, float y) const {
        const int n = view_ == View::Samples ? kSampleActCount : kActs;
        for (int a = 0; a < n; ++a)
            if (act_rect(a).contains(x, y)) return a;
        return -1;
    }
    // A scroll thumb on a list's right rule while there is more than fits.
    static void thumb(Gfx& g, const Rect& b, float s, int rows, float rh) {
        const float U = T.grid_unit, max = psheet::max_scroll(rows, rh, b.h);
        if (max <= 0) return;
        const float frac = b.h / (b.h + max), th_h = std::max(5 * U, b.h * frac);
        const float pos = std::clamp(s / max, 0.f, 1.f);
        g.rect(b.r() - T.rule_heavy - 1, b.y + pos * (b.h - th_h), T.rule_heavy, th_h, hex(T.text3));
    }

    // ---------------------------------------------------------------- the title row

    // Ruled cells over the columns: TRACK over the machines, MACHINE, then the preset and its place
    // in the list (SAMPLES: the folder and the zones), the card's state over the actions.
    void draw_title(Gfx& g, Frame& f, const EngineView& ev) {
        const float U = T.grid_unit, y = title_.y, h = title_.h, ly = y + U + 2, vy = y + 3 * U + 2, fs = T.fs30;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3);
        const float xm = mach_.r(), xp = xm + 3 * T.grid_module, xc = act_.x - 2 * T.grid_module, xs = act_.x;
        for (const float x : {xm, xp, xc, xs}) g.vrule(x, y, h);
        g.hrule(rect.x, y + h, rect.w);
        const TrackView& tv = ev.tracks[track_];
        // TRACK: the ID numeral in the track's colour, the name.
        g.legend(rect.x + 2 * U, ly, "TRACK");
        char id[16];
        std::snprintf(id, sizeof id, "%02d", track_ + 1);
        const float base = vy + fs * T.cap_h;
        const float iw = g.text(rect.x + 2 * U, base, kFineBold, T.fs13, kLM, track_col(tv.colour), id);
        g.text_fit(rect.x + 3 * U + iw, base, xm - 5 * U - iw, kSansBold, fs, kLM, ink, tv.name);
        // MACHINE: the track's (a machine change shows here at once).
        g.legend(xm + 2 * U, ly, "MACHINE");
        g.text_fit(xm + 2 * U, base, xp - xm - 4 * U, kSansBold, fs, kLM, ink, machine_label(tv.machine));
        const bool smp = view_ == View::Samples;
        if (xp_.open()) {
            g.legend(xp + 2 * U, ly, "SAMPLES");
            g.text_fit(xp + 2 * U, base, xc - xp - 4 * U, kSansBold, fs, kLM, ink, "EXPANSIONS");
            g.legend(xc + 2 * U, ly, "SOURCE");
            g.text_fit(xc + 2 * U, base, xs - xc - 4 * U, kSansBold, T.fs22, kLM, ink, "READ ONLY");
        } else if (smp) {
            // FOLDER: where the list is; ZONES: the track's, n / 16, missing ones in the warn ink.
            g.legend(xp + 2 * U, ly, "FOLDER");
            char path[kSampleDirLen + 32];
            crumb_fit(g, ev.sample_dir, path, sizeof path, xc - xp - 4 * U, kSansBold, fs);
            g.text_fit(xp + 2 * U, base, xc - xp - 4 * U, kSansBold, fs, kLM, ink, path);
            g.legend(xc + 2 * U, ly, one_file() ? "FILE" : "ZONES");
            char zn[16];
            std::snprintf(zn, sizeof zn, "%d / %d", nzones_, one_file() ? 1 : kSampleViewZones);
            g.text_fit(xc + 2 * U, base, xs - xc - 4 * U, kMonoBold, fs, kLM, nzones_ ? ink : ink3, zn);
        } else {
            // PRESET: the track's, MODIFIED with the hollow box when the sound no longer is it.
            float lx = xp + 2 * U + g.legend(xp + 2 * U, ly, "PRESET");
            const bool mod = ev.preset_modified && psheet::current(ev) >= 0;
            if (mod) modified_mark(g, lx + 2 * U, ly, ink, hex(T.bg));
            char nm[kPresetNameLen + 1] = {};
            std::snprintf(nm, sizeof nm, "%.*s", int(psheet::kNameMax), ev.preset_name);
            g.text_fit(xp + 2 * U, base, xc - xp - 4 * U, kSansBold, fs, kLM, nm[0] ? ink : ink3, nm[0] ? nm : "NONE");
            // The place in the list: "57 / 208".
            g.legend(xc + 2 * U, ly, "IN THE LIST");
            char cnt[24];
            psheet::counter(ev, cnt, sizeof cnt);
            g.text_fit(xc + 2 * U, base, xs - xc - 4 * U, kMonoBold, fs, kLM, ink, cnt[0] ? cnt : "\xE2\x80\x93");
        }
        // The card: reading a list, writing a preset or loading samples, or idle.
        g.legend(xs + 2 * U, ly, "CARD");
        const bool reading = smp ? !mbrowse::list_read(ev) : psheet::reading(ev);
        const bool busy = smp ? ev.sample_busy != 0 : ev.preset_busy != 0;
        const char* state = reading ? "READING" : busy ? (smp ? "LOADING" : "WRITING") : "READY";
        const float adv = g.text_cap(xs + 2 * U, vy, kSansSemi, T.fs22, NVG_ALIGN_LEFT, reading || busy ? ink : ink2, state);
        if (reading || busy) steps(g, f, xs + 3 * U + adv, vy + 2);
    }

    // A play mark (a triangle pointing right, h tall, centred on cx, cy): filled, or hollow in a rule.
    static void play_mark(NVGcontext* vg, float cx, float cy, float h, NVGcolor c, bool filled) {
        const float w = h * .87f, x0 = Gfx::snap(cx - w * .4f), y0 = Gfx::snap(cy - h * .5f);
        nvgBeginPath(vg);
        nvgMoveTo(vg, x0, y0);
        nvgLineTo(vg, x0 + w, y0 + h * .5f);
        nvgLineTo(vg, x0, y0 + h);
        nvgClosePath(vg);
        if (filled) {
            nvgFillColor(vg, c);
            nvgFill(vg);
        } else {
            nvgStrokeWidth(vg, T.rule_w);
            nvgStrokeColor(vg, c);
            nvgStroke(vg);
        }
    }

    // The folder as a breadcrumb cut from the left until it fits `w` at this face and size.
    static void crumb_fit(Gfx& g, const char* dir, char* out, std::size_t n, float w, Font face, float size) {
        for (std::size_t mc = kSampleDirLen + 16; mc > 8; mc -= 2) {
            mbrowse::crumb_text(dir, out, n, mc);
            if (g.measure(face, size, out) <= w) return;
        }
    }

    // The storage at work: four squares stepping (PROJECTS' title row, the header's BEAT cells).
    static void steps(Gfx& g, Frame& f, float x, float y) {
        const float U = T.grid_unit;
        const int step = int(f.now * 6.0) % 4;
        for (int i = 0; i < 4; ++i) g.rect(x + float(i) * 2 * U, y, U + U * .5f, U + U * .5f, hex(i == step ? T.text : T.field));
        f.keep_alive();
    }
    // The sound is not the preset any more: the D4 hollow box and MODIFIED, set by its cap top.
    static float modified_mark(Gfx& g, float x, float cap_top, NVGcolor ink, NVGcolor ground) {
        const float s = T.scale_saved, cap = T.fs_legend * T.cap_h, by = Gfx::snap(cap_top + (cap - s) * .5f);
        g.rect(Gfx::snap(x), by, s, s, ground);
        g.frame(Gfx::snap(x), by, s, s, T.rule_w, ink);
        return s + T.grid_unit + g.legend(x + s + T.grid_unit, cap_top, "MODIFIED", ink);
    }

    // ---------------------------------------------------------------- category tabs and machines

    // FAV, RECENT, ALL, the engine's categories and SEARCH: the count over the name, the open tab
    // reversed, a square on the track's machine's category; an empty one in the faint ink (it
    // exists, nothing in it). SEARCH shows its words once there are some.
    void draw_tabs(Gfx& g, Frame& f) {
        const float U = T.grid_unit;
        const NVGcolor ink = hex(T.text), ink3 = hex(T.text3), faint = hex(T.faint);
        const int mcat = machine_category(f.m.ev.tracks[track_].machine);
        g.hrule(tabs_.x, tabs_.b(), tabs_.w);
        for (int c = 0; c < kTabs; ++c) {
            const Rect r = tab_rect(c);
            if (c) g.vrule(r.x, r.y, r.h, hex(T.rule_faint));
            const int cat = mbrowse::tab_of_cell(c);
            const bool on = cat == tab_;
            const bool srch = cat == mbrowse::kSearch;
            const int n = srch ? (query_[0] ? nhits_ : 0) : mbrowse::category_size(cat, lists_);
            const float tap = c == tap_tab_ ? decay(float(f.now - tab_t_), T.pulse_tap) : 0.f;
            const float rv = on ? 1.f : 0.f;
            if (on) g.reversed(r.x + (c ? 1 : 0), r.y, r.w - (c ? 1 : 0), r.h);
            else if (tap > 0.01f) g.reversed(r.x + 1, r.y, r.w - 1, r.h, 0.25f * tap);
            if (tab_down_ == c) g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 1.f, -U * .5f, 2 * U, hex(T.light));
            char cnt[8];
            std::snprintf(cnt, sizeof cnt, "%d", n);
            if (!srch || query_[0]) g.text_cap(r.x + 2 * U, r.y + U + 2, kMono, T.fs11, NVG_ALIGN_LEFT, Gfx::rev_ink(ink3, rv), cnt);
            char words[mbrowse::kQueryMax + 3];
            std::snprintf(words, sizeof words, "\"%s\"", query_);
            g.text_fit(r.x + 2 * U, r.b() - 2 * U, r.w - 4 * U, kSansSemi, T.fs20, kLM,
                       Gfx::rev_ink(n || srch ? ink : faint, rv), srch && query_[0] ? words : mbrowse::tab_label(cat));
            if (cat >= 0 && cat == mcat) g.rect(r.r() - 2 * U, r.y + U + 2, U, U, Gfx::rev_ink(ink, rv));
            if (cat == mbrowse::kFav) star(f.vg, r.r() - 2.5f * U, r.y + 2 * U, U * 1.1f, Gfx::rev_ink(ink3, rv), true);
        }
    }

    // The machine column: the tab's machines, the track's reversed (a change fills it from the left);
    // a row is the name, the short name the OLEDs print, the tags.
    void draw_machines(Gfx& g, Frame& f, const EngineView& ev) {
        NVGcontext* vg = f.vg;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h, rh = T.brw_mach_h;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), faint = hex(T.rule_faint);
        g.vrule(mach_.r(), mach_.y, mach_.h);
        char head[40];
        std::snprintf(head, sizeof head, "MACHINE  \xC2\xB7  %s %d", mbrowse::tab_label(tab_), nmach_);
        g.legend(mach_.x + 2 * U, mach_.y + (T.psh_head_h - cap) * .5f, head);
        g.hrule(mach_.x, mach_.y + T.psh_head_h, mach_.w);
        const Rect b = body(kListMach);
        if (nmach_ == 0) {
            char none[40];
            if (tab_ == mbrowse::kFav) std::snprintf(none, sizeof none, "%s", "STAR A MACHINE OR A PRESET");
            else if (tab_ == mbrowse::kRecent) std::snprintf(none, sizeof none, "%s", "NO MACHINE PICKED YET");
            else if (tab_ == mbrowse::kSearch) std::snprintf(none, sizeof none, "%s", "NOTHING FOUND");
            else std::snprintf(none, sizeof none, "NO %s MACHINES YET", category_label(tab_));
            g.legend(b.x + 2 * U, b.y + 2 * U, none, ink3);
            return;
        }
        const int cur = ev.tracks[track_].machine;
        const float s = scroll_[kListMach].x();
        nvgSave(vg);
        nvgIntersectScissor(vg, b.x, b.y, b.w, b.h);
        for (int r = std::max(0, int(s / rh) - 1); r < nmach_; ++r) {
            const float y = Gfx::snap(b.y + float(r) * rh - s);
            if (y > b.b()) break;
            const int m = mrows_[r];
            const Rect rr{b.x, y, b.w, rh};
            float rv = 0;
            if (m == cur) {
                const float w = std::clamp(float(f.now - mland_t_) / std::max(T.psh_land, 1e-3f), 0.f, 1.f);
                g.reversed(rr.x, rr.y + 1, Gfx::snap((rr.w - 1) * ease::out_cubic(w)), rh - 1);
                rv = w;
            } else if (m == tapped_mach_) {
                const float t = decay(float(f.now - mtap_t_), T.pulse_tap);
                if (t > 0.01f) g.reversed(rr.x, rr.y + 1, rr.w - 1, rh - 1, 0.25f * t);
            }
            const float nb = y + U + 2 + T.fs20 * T.cap_h;
            // A full pool (v33): every instance plays elsewhere, a pick would be silent: faint, FULL.
            const bool full = mbrowse::pool_full(lists_, m) && m != cur;
            const float sw = mbrowse::has_browse_machine(ev) ? star_w() : 0.f;
            g.text_fit(rr.x + 2 * U, nb, rr.w - 9 * U - sw, m == cur ? kSansBold : kSansSemi, T.fs20, kLM,
                       Gfx::rev_ink(full ? faint : m == cur ? ink : ink2, rv), machine_label(m));
            g.text(rr.r() - 2 * U - sw, nb, kMono, T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, Gfx::rev_ink(ink3, rv),
                   full ? "FULL" : machine_short(m));
            char tags[64];
            mbrowse::tag_line(m, tags, sizeof tags, 3);
            // How many factory presets (the catalogue's count, layout 32), after the tags; none said when 0.
            const int np = machine_presets(m);
            char line[96];
            if (np > 0) std::snprintf(line, sizeof line, "%s%s%d PRESETS", tags, tags[0] ? "  \xC2\xB7  " : "", np);
            else std::snprintf(line, sizeof line, "%s", tags);
            if (line[0]) g.text_fit(rr.x + 2 * U, nb + U + 2 + cap, rr.w - 4 * U - sw, kLegend, T.fs_legend, kLM, Gfx::rev_ink(ink3, rv), line);
            // The star key: filled when starred, hollow to star it.
            if (sw > 0) {
                const bool on = mbrowse::starred(lists_, m);
                star(vg, rr.r() - sw * .5f, y + rh * .5f, U * 1.6f, Gfx::rev_ink(on ? ink : ink3, rv), on);
                g.vrule(rr.r() - sw, y + U, rh - 2 * U, Gfx::rev_ink(faint, rv));
            }
            g.hrule(b.x, y + rh, b.w, faint);
            if (row_down_ >= 0 && drag_list_ == kListMach && row_down_ == r)
                g.hand(rr.x + 1, rr.y + 1, rr.w - 2, rh - 1, 1.f, -U * .5f, 2 * U, hex(T.light));
        }
        nvgRestore(vg);
        thumb(g, b, s, nmach_, rh);
    }

    // PRESETS / SAMPLES over the third column (a sample machine): the shown one reversed.
    void draw_switch(Gfx& g, const EngineView& ev) {
        const float U = T.grid_unit;
        const NVGcolor ink = hex(T.text), ink3 = hex(T.text3);
        g.hrule(sw_.x, sw_.b(), sw_.w);
        for (int i = 0; i < (xp_tab_ ? 3 : 2); ++i) {
            const Rect r = switch_rect(i);
            if (i) g.vrule(r.x, r.y, r.h, hex(T.rule_faint));
            const bool on = i == (view_ == View::Samples ? 1 : 0);
            const float rv = on ? 1.f : 0.f;
            if (on) g.reversed(r.x + (i ? 1 : 0), r.y, r.w - (i ? 1 : 0), r.h);
            if (sw_down_ == i) g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 1.f, -U * .5f, 2 * U, hex(T.light));
            char sub[40];
            if (i == 0) std::snprintf(sub, sizeof sub, "%d OF THIS MACHINE", psheet::count(ev));
            else if (i == 2) std::snprintf(sub, sizeof sub, "%s",
                ev.tracks[track_].machine == uint8_t(MachineId::Rack) ? "WAV TO PAD" : "DRUMS / KEYS / WAV");
            else if (const int miss = mbrowse::missing_count(ev, track_)) std::snprintf(sub, sizeof sub, "%d ZONES  \xC2\xB7  %d MISSING", nzones_, miss);
            else if (one_file()) std::snprintf(sub, sizeof sub, "%s", nzones_ ? "ONE FILE" : "NO FILE: SILENT");
            else std::snprintf(sub, sizeof sub, nzones_ ? "%d ZONES" : "NO ZONES: SILENT", nzones_);
            const float lc = T.fs22 * T.cap_h, ty = r.y + (r.h - lc - U - T.fs_legend * T.cap_h) * .5f;
            g.text_cap(r.x + 2 * U, ty, on ? kSansBold : kSansSemi, T.fs22, NVG_ALIGN_LEFT, Gfx::rev_ink(ink, rv), i == 2 ? "EXPANSIONS" : i ? "SAMPLES" : "PRESETS");
            g.legend(r.x + 2 * U, ty + lc + U, sub, Gfx::rev_ink(ink3, rv));
        }
    }

    // ---------------------------------------------------------------- preset categories

    void draw_categories(Gfx& g, Frame& f, const EngineView& ev) {
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const NVGcolor ink = hex(T.text), ink3 = hex(T.text3);
        g.vrule(cat_.r(), cat_.y, cat_.h);
        g.legend(cat_.x + 2 * U, cat_.y + (T.psh_head_h - cap) * .5f, "PRESET CATEGORY");
        g.hrule(cat_.x, cat_.y + T.psh_head_h, cat_.w);
        if (!psheet::ready(ev)) {
            for (int c = 0; c < 8; ++c) {   // the grid's place, empty, while the card is read
                const psheet::CatGrid gr = psheet::cat_grid(15, cat_.h - T.psh_head_h - 6 * U, T.psh_cat_h);
                const Rect r = cat_cell(gr, c * 2);
                g.hrule(cat_.x, r.b(), cat_.w, hex(T.rule_faint));
            }
            return;
        }
        const psheet::CatGrid gr = grid(ev);
        const int cur_cat = psheet::category_of(ev, psheet::current(ev));
        for (int c = 0; c < gr.rows * 2; ++c) {
            const Rect r = cat_cell(gr, c);
            if (c % 2) g.vrule(r.x, r.y, r.h, hex(T.rule_faint));
            if (c % 2 == 0) g.hrule(cat_.x, r.b(), cat_.w, hex(T.rule_faint));
            if (c >= gr.cells) continue;
            const int filt = psheet::cell_filter(c);
            const bool on = filt == filter_;
            const float tap = c == tap_cat_ ? decay(float(f.now - cat_t_), T.pulse_tap) : 0.f;
            const float rv = on ? 1.f : 0.f;
            if (on) g.reversed(r.x + (c % 2), r.y + 1, r.w - (c % 2), r.h - 1);
            else if (tap > 0.01f) g.reversed(r.x + (c % 2), r.y + 1, r.w - (c % 2), r.h - 1, 0.25f * tap);
            if (cat_down_ == c) g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 1.f, -U * .5f, 2 * U, hex(T.light));
            char nm[kPresetCatLen + 1] = {};
            if (c == 0) std::snprintf(nm, sizeof nm, "%s", "ALL");
            else std::snprintf(nm, sizeof nm, "%.*s", int(kPresetCatLen - 1), ev.preset_cat[filt]);
            g.text_fit(r.x + 2 * U, r.y + r.h - 2 * U, r.w - 4 * U, kSansSemi, T.fs17, kLM, Gfx::rev_ink(ink, rv), nm);
            char n[16];
            std::snprintf(n, sizeof n, "%d", psheet::category_size(ev, filt));
            g.text_cap(r.x + 2 * U, r.y + U + 2, kMono, T.fs11, NVG_ALIGN_LEFT, Gfx::rev_ink(ink3, rv), n);
            // The track's preset is in here: a square in the cell's corner (in ALL too: it holds all).
            if (c > 0 && filt == cur_cat) g.rect(r.r() - 2 * U, r.y + U + 2, U, U, Gfx::rev_ink(ink, rv));
        }
        // How the panel does it (when the cells leave room for it).
        if (!cat_footer(ev)) return;
        const float fy = cat_.b() - 5 * U;
        g.hrule(cat_.x, fy - U, cat_.w);
        g.legend(cat_.x + 2 * U, fy + U, "SHIFT + \xE2\x88\x92 / +", ink);
        g.legend(cat_.x + 2 * U, fy + 3 * U, "FIRST OF THE NEXT CATEGORY", ink3);
    }

    // ---------------------------------------------------------------- the preset list

    struct Cols {
        float num, name, cat, src, end;
    };
    Cols cols() const {
        const float U = T.grid_unit;
        return {list_.x, list_.x + 7 * U, list_.r() - 34 * U, list_.r() - 19 * U, list_.r()};   // 8 U: the star key
    }

    void draw_list(Gfx& g, Frame& f, const EngineView& ev) {
        NVGcontext* vg = f.vg;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h, rh = T.psh_row_h;
        const Cols c = cols();
        const NVGcolor ink2 = hex(T.text2), ink3 = hex(T.text3), faint = hex(T.rule_faint);
        const float hy = list_.y + (T.psh_head_h - cap) * .5f;
        g.legend(c.num + 2 * U, hy, "NO.");
        char head[40];
        if (filter_ == psheet::kAll || !psheet::ready(ev)) std::snprintf(head, sizeof head, "%s", "PRESET");
        else std::snprintf(head, sizeof head, "PRESET  \xC2\xB7  %.*s %d", int(kPresetCatLen - 1), ev.preset_cat[filter_], psheet::category_size(ev, filter_));
        g.legend(c.name + 2 * U, hy, head);
        g.legend(c.cat + 2 * U, hy, "CATEGORY");
        g.legend(c.src + 2 * U, hy, "STATE / ORIGIN");
        g.hrule(list_.x, list_.y + T.psh_head_h, list_.w);
        for (const float x : {c.name, c.cat, c.src}) g.vrule(x, list_.y, list_.h, faint);
        const Rect b = body(kListPresets);
        if (!psheet::ready(ev) || nrows_ == 0) {
            // The list's place as empty ruled rows, what is happening over them.
            for (float y = b.y + rh; y < b.b(); y += rh) g.hrule(list_.x, y, list_.w, faint);
            g.rect(c.name + 1, b.y + 2 * rh + 1, c.cat - c.name - 1, 3 * rh - 1, hex(T.bg));
            const bool rd = psheet::reading(ev);
            const float x = c.name + 2 * U, y = b.y + 2 * rh + 3 * U;
            const float adv = g.text_cap(x, y, kSansBold, T.fs30, NVG_ALIGN_LEFT, ink2, rd ? "READING THE CARD" : "NO PRESETS");
            if (rd) steps(g, f, x + adv + 2 * U, y + T.fs30 * T.cap_h - U - U * .5f);
            char sub[64];
            const int m = ev.tracks[track_].machine;   // machine_label: "?" if unknown
            if (rd) std::snprintf(sub, sizeof sub, "%s: FACTORY PRESETS, THEN YOURS", machine_label(m));
            else std::snprintf(sub, sizeof sub, "%s", "SAVE KEEPS THIS SOUND AS THE FIRST");
            g.legend(x, y + 6 * U, sub, ink3);
            return;
        }
        const int cur = psheet::current(ev), pend = psheet::pending(ev);
        const float s = scroll_[kListPresets].x();
        nvgSave(vg);
        nvgIntersectScissor(vg, list_.x, b.y, list_.w, b.h);
        const int first = std::max(0, int(s / rh) - 1);
        for (int r = first; r < nrows_; ++r) {
            const float y = Gfx::snap(b.y + float(r) * rh - s);
            if (y > b.b()) break;
            const int idx = rows_[r];
            const Rect rr{list_.x, y, list_.w, rh};
            // The factory presets end here: a full rule, not a faint one (the source column says USER).
            const bool user = psheet::is_user(ev, idx), prev_user = r > 0 && psheet::is_user(ev, rows_[r - 1]);
            if (r > 0 && user && !prev_user) g.hrule(list_.x, y, list_.w);
            draw_row(g, f, ev, idx, r, rr, idx == cur, idx == pend);
            g.hrule(list_.x, y + rh, list_.w, faint);
        }
        nvgRestore(vg);
        thumb(g, b, s, nrows_, rh);
    }

    void draw_row(Gfx& g, Frame& f, const EngineView& ev, int idx, int row, Rect r, bool cur, bool pend) {
        const float U = T.grid_unit, rh = r.h;
        const Cols c = cols();
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3);
        // The track's preset: reversed. A load fills it from the left (motion.presets.land).
        float rv = 0;
        if (cur) {
            const float w = std::clamp(float(f.now - land_t_) / std::max(T.psh_land, 1e-3f), 0.f, 1.f);
            rv = 1.f;
            g.reversed(r.x + 1, r.y + 1, Gfx::snap((r.w - 2) * ease::out_cubic(w)), rh - 1);
            if (w < 1.f) {   // the type turns as the block passes; until then it reads on the ground
                rv = w;
                f.keep_alive();
            }
        } else if (idx == tapped_row_) {
            const float t = decay(float(f.now - row_t_), T.pulse_tap);
            if (t > 0.01f) g.reversed(r.x + 1, r.y + 1, r.w - 2, rh - 1, 0.25f * t);
        }
        const bool armed = del_.index == idx && del_.armed(ev, f.now);
        const float base = r.y + (rh + T.fs24 * T.cap_h) * .5f;
        char n[16];
        std::snprintf(n, sizeof n, "%03d", idx + 1);
        g.text(c.num + 2 * U, base, kMono, T.fs13, kLM, Gfx::rev_ink(ink3, rv), n);
        char nm[kPresetNameLen + 1] = {};
        std::memcpy(nm, ev.preset[idx].name, kPresetNameLen);
        const float nx = c.name + 2 * U, nw = c.cat - nx - 2 * U;
        const bool mod = cur && ev.preset_modified;
        const float mark_w = mod ? 14 * U : 0.f;
        g.text_fit(nx, base, nw - mark_w, cur ? kSansBold : kSansSemi, T.fs24, kLM, Gfx::rev_ink(cur ? ink : ink2, rv), nm);
        if (mod) {
            const float tw = std::min(g.measure(kSansBold, T.fs24, nm), nw - mark_w);
            modified_mark(g, nx + tw + 2 * U, base - T.fs24 * T.cap_h + (T.fs24 - T.fs_legend) * T.cap_h * .5f,
                          Gfx::rev_ink(ink, rv), mix(hex(T.bg), hex(T.invert), rv));
        }
        const int cat = psheet::category_of(ev, idx);
        if (cat >= 0) {
            char cn[kPresetCatLen + 1] = {};
            std::snprintf(cn, sizeof cn, "%.*s", int(kPresetCatLen - 1), ev.preset_cat[cat]);
            g.legend(c.cat + 2 * U, base - T.fs_legend * T.cap_h, cn, Gfx::rev_ink(ink3, rv));
        }
        // The jog's cursor while the track is heard (LV27): a choice that waits for the push, framed
        // amber as everything that waits; the source column says what loads it.
        if (pend) {
            g.pending(r.x + 1, r.y + 1, r.w - 2, rh - 1);
            g.legend(c.src + 2 * U, base - T.fs_legend * T.cap_h, psheet::row_role(ev, idx), hex(T.queue));
        } else if (cur) {
            g.legend(c.src + 2 * U, base - T.fs_legend * T.cap_h, psheet::row_role(ev, idx), Gfx::rev_ink(ink, rv));
        } else if (psheet::is_user(ev, idx)) {
            g.legend(c.src + 2 * U, base - T.fs_legend * T.cap_h, "USER", Gfx::rev_ink(ink2, rv));
        }
        // The star key at the row's end (FAV, v33): filled when starred.
        if (mbrowse::has_browse_machine(ev)) {
            const bool on = mbrowse::preset_starred(ev, idx);
            // Hollow only on the loaded row and under a finger: the key is there on every row, drawn where it matters.
            if (on || cur || row == row_down_) star(f.vg, r.r() - star_w() * .5f, r.y + rh * .5f, U * 1.4f, Gfx::rev_ink(on ? ink : ink3, rv), on);
        }
        // DELETE armed on it: a vermilion frame and a rule along its foot draining over the window.
        if (armed) {
            g.frame(r.x + 1, r.y + 1, r.w - 2, rh - 1, T.rule_heavy, hex(T.rec));
            g.rect(r.x + 1, r.b() - T.rule_heavy - 1, Gfx::snap((r.w - 2) * del_.left(f.now)), T.rule_heavy, hex(T.rec));
        }
        // The hand: a finger on the row, not moving yet.
        if (drag_list_ == kListPresets && row_down_ == row) g.hand(r.x + 1, r.y + 1, r.w - 2, rh - 1, 1.f, -U * .5f, 2 * U, hex(T.light));
    }

    // ---------------------------------------------------------------- samples

    // The folder row (TOP, UP, the path, what is in it and where a file is heard), then the folder's
    // entries: folders first (OPEN), then the .wav files; the picked file in crop marks (the hand's
    // choice, as PERFORM's selected lane), a file the track plays with its zone; v31: a file's key
    // column says its audition (a hollow play mark at rest, the storage steps while it loads, the
    // mark filled in ink while it sounds: no level, it plays once at its own pitch).
    void draw_files(Gfx& g, Frame& f, const EngineView& ev) {
        NVGcontext* vg = f.vg;
        const float U = T.grid_unit, rh = T.brw_file_h;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), faint = hex(T.rule_faint);
        g.vrule(files_.r(), files_.y, files_.h);
        // TOP and UP: ruled keys, faint at the top (nothing above).
        const bool deep = mbrowse::depth(ev.sample_dir) > 0;
        for (int i = 0; i < 2; ++i) {
            const Rect k = crumb_key(i);
            g.vrule(k.r(), k.y, k.h, hex(T.rule_faint));
            const float tap = decay(float(f.now - crumb_t_[i]), T.pulse_tap);
            if (tap > 0.01f) g.reversed(k.x, k.y + 1, k.w, k.h - 1, 0.25f * tap);
            if (crumb_down_ == i && deep) g.hand(k.x + 1, k.y + 1, k.w - 2, k.h - 2, 1.f, -U * .5f, 2 * U, hex(T.light));
            g.text_cap(k.cx(), k.cy() - T.fs17 * T.cap_h * .5f, kSansSemi, T.fs17, NVG_ALIGN_CENTER, deep ? ink : hex(T.faint),
                       i ? "UP" : "TOP");
        }
        const float px = files_.x + 2 * T.brw_key_w + 2 * U, pw = files_.r() - px - 2 * U;
        char what[64];
        const int nd = mbrowse::dir_count(ev), nf = mbrowse::sample_count(ev) - nd;
        if (!mbrowse::list_read(ev)) std::snprintf(what, sizeof what, "%s", "READING THE CARD");
        else if (ev.sample_more) std::snprintf(what, sizeof what, "%d SHOWN  \xC2\xB7  LIST OR PATH LIMIT", nd + nf);
        else if (nd && nf) std::snprintf(what, sizeof what, "%d FOLDERS  \xC2\xB7  %d FILES", nd, nf);
        else if (nd) std::snprintf(what, sizeof what, "%d FOLDERS", nd);
        else std::snprintf(what, sizeof what, "%d FILES", nf);
        // Where a tapped file is heard (CLICK OUT's place), right; the count takes what is left.
        float cw = pw;
        if (const char* on = mbrowse::heard_on(ev)) {
            char heard[32];
            std::snprintf(heard, sizeof heard, "HEARD ON %s", on);
            const float hw = g.legend(files_.r() - 2 * U, files_.y + U + 2, heard, mbrowse::auditioning(ev) ? ink : ink3, NVG_ALIGN_RIGHT);
            cw = pw - hw - 2 * U;
        }
        const NVGcolor wc = ev.sample_more ? hex(T.warn) : ink3;
        if (g.measure(kLegend, T.fs_legend, what) + float(std::strlen(what)) * T.fs_legend * T.track_label <= cw) g.legend(px, files_.y + U + 2, what, wc);
        else g.text_fit(px, files_.y + U + 2 + T.fs_legend * T.cap_h, cw, kLegend, T.fs_legend, kLM, wc, what);
        char path[kSampleDirLen + 32];
        crumb_fit(g, ev.sample_dir, path, sizeof path, pw, kSansSemi, T.fs20);
        g.text_fit(px, files_.y + T.brw_crumb_h - 2 * U, pw, kSansSemi, T.fs20, kLM, ink, path);
        g.hrule(files_.x, files_.y + T.brw_crumb_h, files_.w);
        const Rect b = body(kListFiles);
        const int n = mbrowse::sample_count(ev), total = file_rows(ev);
        if (!mbrowse::list_read(ev) || n == 0) {
            for (float y = b.y + rh; y < b.b(); y += rh) g.hrule(b.x, y, b.w, faint);
            g.rect(b.x + 1, b.y + rh + 1, b.w - 2, 2 * rh - 1, hex(T.bg));
            const bool rd = !mbrowse::list_read(ev);
            const float x = b.x + 2 * U, y = b.y + rh + 2 * U;
            const float adv = g.text_cap(x, y, kSansBold, T.fs30, NVG_ALIGN_LEFT, ink2, rd ? "READING THE CARD" : "NO SAMPLES HERE");
            if (rd) steps(g, f, x + adv + 2 * U, y + T.fs30 * T.cap_h - U - U * .5f);
            g.legend(x, y + 6 * U, "WAV FILES IN KERN-DATA/SAMPLES ON THE CARD", ink3);
            return;
        }
        const float s = scroll_[kListFiles].x();
        nvgSave(vg);
        nvgIntersectScissor(vg, b.x, b.y, b.w, b.h);
        for (int r = std::max(0, int(s / rh) - 1); r < total; ++r) {
            const float y = Gfx::snap(b.y + float(r) * rh - s);
            if (y > b.b()) break;
            const Rect rr{b.x, y, b.w, rh};
            const float base = y + (rh + T.fs20 * T.cap_h) * .5f;
            if (r >= n) {   // the cut: the folder holds more than the view carries
                g.legend(rr.x + 2 * U, base - T.fs_legend * T.cap_h, "MORE FILES OR PATH OVER 95 BYTES", hex(T.warn));
                continue;
            }
            const bool dir = mbrowse::is_dir(ev, r);
            if (r > 0 && !dir && mbrowse::is_dir(ev, r - 1)) g.hrule(b.x, y, b.w);   // the files start here
            const float tap = r == ftapped_ ? decay(float(f.now - ftap_t_), T.pulse_tap) : 0.f;
            if (tap > 0.01f) g.reversed(rr.x, rr.y + 1, rr.w - 1, rh - 1, 0.25f * tap);
            const bool picked = r == entry_;
            char nm[kSampleEntryLen + 1] = {};
            std::memcpy(nm, ev.sample[r].name, kSampleEntryLen);
            const float tag_w = 12 * U;
            if (dir) {
                // A folder: a ruled tab mark, the name; the row opens it. Its PICK key at the right
                // picks it for ASSIGN TO TRACK (reversed while picked).
                const float fx = rr.x + 2 * U, fy = base - T.fs20 * T.cap_h;
                g.frame(fx, fy + U * .5f, 2 * U, T.fs20 * T.cap_h - U * .5f, T.rule_w, ink2);
                g.rect(fx, fy, U, U * .5f + 1, ink2);
                const float kx = pick_key_x();
                g.text_fit(rr.x + 5 * U, base, kx - rr.x - 7 * U, picked ? kSansBold : kSansSemi, T.fs20, kLM, ink, nm);
                g.vrule(kx, rr.y + 1, rh - 1, faint);
                if (picked) g.reversed(kx + 1, rr.y + 1, rr.r() - kx - 2, rh - 1);
                g.text_cap(kx + (rr.r() - kx) * .5f, rr.y + (rh - T.fs15 * T.cap_h) * .5f, kSansSemi, T.fs15, NVG_ALIGN_CENTER,
                           Gfx::rev_ink(ink2, picked ? 1.f : 0.f), "PICK");
                if (picked) g.hand(rr.x + 1, rr.y + 1, rr.w - 3, rh - 1, 1.f, -U * .5f, 2 * U, hex(T.light));
            } else {
                // The audition's key column (the whole row is the target: a tap picks and plays).
                const bool aud = mbrowse::has_audition_view(ev);
                const float kx = aud ? pick_key_x() : rr.r() - U;
                const mbrowse::Aud as = mbrowse::audition_of(ev, r);
                const bool heard = as != mbrowse::Aud::Off;
                g.text_fit(rr.x + 5 * U, base, kx - rr.x - 6 * U - tag_w, picked || heard ? kSansBold : kSansSemi, T.fs20, kLM,
                           picked || heard ? ink : ink2, nm);
                const int z = mbrowse::zone_of(ev, track_, nm);
                if (z >= 0) {   // the track plays it: an ink square and its zone
                    char zt[16];
                    std::snprintf(zt, sizeof zt, "ZONE %d", z + 1);
                    g.rect(rr.x + 2 * U, base - T.fs20 * T.cap_h * .5f - U * .5f, U, U, ink);
                    g.legend(kx - 2 * U, base - T.fs_legend * T.cap_h, zt, ink, NVG_ALIGN_RIGHT);
                }
                if (aud) {
                    g.vrule(kx, rr.y + 1, rh - 1, faint);
                    const float mh = T.fs20 * T.cap_h, cx = kx + (rr.r() - kx) * .5f, cy = rr.y + rh * .5f;
                    if (mbrowse::is_kit(ev, r)) g.legend(cx, cy - T.fs_legend * T.cap_h * .5f, "KIT", ink2, NVG_ALIGN_CENTER);
                    else if (as == mbrowse::Aud::Loading) steps(g, f, cx - 4 * U + U * .25f, cy - U * .75f);
                    else play_mark(vg, cx, cy, mh, as == mbrowse::Aud::Sounding ? ink : ink3, as == mbrowse::Aud::Sounding);
                }
                if (picked) g.hand(rr.x + 1, rr.y + 1, rr.w - 3, rh - 1, 1.f, -U * .5f, 2 * U, hex(T.light));
            }
            g.hrule(b.x, y + rh, b.w, faint);
            if (drag_list_ == kListFiles && row_down_ == r) g.hand(rr.x + 1, rr.y + 1, rr.w - 3, rh - 1, 1.f, -U * .5f, 2 * U, hex(T.light));
        }
        nvgRestore(vg);
        thumb(g, b, s, total, rh);
    }

    // The track's zones: the count over the column, then a row a zone (number, file name, keys,
    // velocities, root); a file missing on the card in the warn ink with MISSING (it is silent);
    // the zone TO ZONE fills in crop marks; the last row adds a zone.
    void draw_zones(Gfx& g, Frame& f, const EngineView& ev) {
        NVGcontext* vg = f.vg;
        const float U = T.grid_unit, rh = T.brw_file_h;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), warn = hex(T.warn), faint = hex(T.rule_faint);
        const float hb = zones_.y + T.brw_crumb_h - 2 * U;
        g.legend(zones_.x + 2 * U, zones_.y + U + 2, one_file() ? "THE TRACK'S FILE" : "ZONES OF THE TRACK");
        char cnt[16];
        std::snprintf(cnt, sizeof cnt, "%d", nzones_);
        const float cw = g.text(zones_.x + 2 * U, hb, kMonoBold, T.fs22, kLM, nzones_ ? ink : ink3, cnt);
        g.text(zones_.x + 2 * U + cw + U, hb, kMono, T.fs13, kLM, ink3, one_file() ? "/ 1" : "/ 16");
        if (const int miss = mbrowse::missing_count(ev, track_)) {   // a quiet chip in the warn ink, as SOUND's step pool
            char mt[24];
            std::snprintf(mt, sizeof mt, "%d MISSING", miss);
            const float w = g.measure(kLegend, T.fs_legend, mt) + float(std::strlen(mt)) * T.fs_legend * T.track_label + 2 * U;
            const float x = zones_.r() - 2 * U - w, y = hb - 3 * U + 2;
            g.frame(x, y, w, 3 * U, T.rule_w, warn);
            g.legend(x + U, y + (3 * U - T.fs_legend * T.cap_h) * .5f, mt, warn);
        }
        g.hrule(zones_.x, zones_.y + T.brw_crumb_h, zones_.w);
        const Rect b = body(kListZones);
        const int total = zone_rows();
        const float s = scroll_[kListZones].x();
        nvgSave(vg);
        nvgIntersectScissor(vg, b.x, b.y, b.w, b.h);
        for (int z = std::max(0, int(s / rh) - 1); z < total; ++z) {
            const float y = Gfx::snap(b.y + float(z) * rh - s);
            if (y > b.b()) break;
            const Rect rr{b.x, y, b.w, rh};
            const float tap = z == zone_t_ ? decay(float(f.now - ztap_t_), T.pulse_tap) : 0.f;
            if (tap > 0.01f) g.reversed(rr.x, rr.y + 1, rr.w, rh - 1, 0.25f * tap);
            const float nb = y + U + 2 + T.fs17 * T.cap_h;
            char num[16];
            std::snprintf(num, sizeof num, "%02d", z + 1);
            if (z >= nzones_ && one_file()) {   // LOOP without its file
                g.text(rr.x + 2 * U, nb, kMono, T.fs13, kLM, ink3, num);
                g.text_fit(rr.x + 6 * U, nb, rr.w - 8 * U, kSansSemi, T.fs17, kLM, ink2, "NO FILE");
                g.legend(rr.x + 6 * U, nb + U + 2, "PICK ONE, THEN ASSIGN TO TRACK", ink3);
            } else if (z >= nzones_) {   // a new zone: what TO ZONE adds
                g.text(rr.x + 2 * U, nb, kMono, T.fs13, kLM, ink3, num);
                g.text_fit(rr.x + 6 * U, nb, rr.w - 8 * U, kSansSemi, T.fs17, kLM, ink2, "+ NEW ZONE");
                g.legend(rr.x + 6 * U, nb + U + 2, nzones_ ? "A FILE ADDED AS ONE MORE ZONE" : "OR ASSIGN TO TRACK", ink3);
            } else {
                const bool miss = mbrowse::zone_missing(ev, z);
                g.text(rr.x + 2 * U, nb, kMono, T.fs13, kLM, miss ? warn : ink3, num);
                char nm[kSampleEntryLen + 1] = {};
                std::memcpy(nm, ev.sample_zone_name[z], kSampleEntryLen);
                const float tagw = miss ? 10 * U : 0.f;
                g.text_fit(rr.x + 6 * U, nb, rr.w - 8 * U - tagw, kSansSemi, T.fs17, kLM, miss ? warn : ink, nm[0] ? nm : "\xE2\x80\x94");
                if (miss) {
                    const float tw = g.measure(kLegend, T.fs_legend, "MISSING") + 7 * T.fs_legend * T.track_label + 2 * U;
                    const float tx = rr.r() - 2 * U - tw, ty = nb - T.fs17 * T.cap_h - 1;
                    g.frame(tx, ty, tw, 3 * U - 2, T.rule_w, warn);
                    g.legend(tx + U, ty + (3 * U - 2 - T.fs_legend * T.cap_h) * .5f, "MISSING", warn);
                }
                char keys[24], vel[24], root[16], line[80];
                mbrowse::key_range(ev.sample_zone_key_lo[z], ev.sample_zone_key_hi[z], keys, sizeof keys);
                mbrowse::vel_range(ev.sample_zone_vel_lo[z], ev.sample_zone_vel_hi[z], vel, sizeof vel);
                mbrowse::root_text(ev.sample_zone_root[z], root, sizeof root);
                std::snprintf(line, sizeof line, "%s  \xC2\xB7  %s  \xC2\xB7  %s", keys, vel, root);
                g.legend(rr.x + 6 * U, nb + U + 2, miss ? "MISSING ON THE CARD: SILENT" : line, miss ? warn : ink3);
            }
            if (z == zone_t_) g.hand(rr.x + 2, rr.y + 1, rr.w - 3, rh - 1, 1.f, -U * .5f, 2 * U, hex(T.light));
            g.hrule(b.x, y + rh, b.w, faint);
            if (drag_list_ == kListZones && row_down_ == z) g.hand(rr.x + 2, rr.y + 1, rr.w - 3, rh - 1, 1.f, -U * .5f, 2 * U, hex(T.light));
        }
        nvgRestore(vg);
        thumb(g, b, s, total, rh);
    }

    // ---------------------------------------------------------------- the actions

    void draw_actions(Gfx& g, Frame& f, const EngineView& ev) {
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const NVGcolor ink = hex(T.text), ink3 = hex(T.text3), red = hex(T.rec);
        const bool smp = view_ == View::Samples;
        g.legend(act_.x + 2 * U, act_.y + (T.psh_head_h - cap) * .5f, "BROWSE");
        g.hrule(act_.x, act_.y + T.psh_head_h, act_.w);
        const float uy = act_rect(1).b();
        g.legend(act_.x + 2 * U, uy + (T.psh_head_h - cap) * .5f, smp ? "SAMPLES  \xC2\xB7  UNDO TAKES IT BACK" : "USER PRESET");
        g.hrule(act_.x, uy + T.psh_head_h, act_.w);
        const int cur = psheet::current(ev);
        const mbrowse::SCtx sx = sctx();
        static constexpr const char* kLabel[kActs] = {"KEEP", "CANCEL", "SAVE", "RENAME", "DELETE"};
        static constexpr const char* kSLabel[3] = {"ASSIGN TO TRACK", "TO ZONE", "CLEAR ZONES"};
        for (int a = 0; a < kActs; ++a) {
            const Rect r = act_rect(a);
            g.hrule(act_.x, r.b(), act_.w);
            const bool sa = smp && a >= 2;
            const Act act = Act(a);
            const SAct sact = SAct(std::max(0, a - 2));
            const bool en = sa ? mbrowse::s_enabled(ev, track_, sx, sact) : psheet::enabled(ev, act);
            const bool armed = sa ? sact == SAct::Clear && clr_.armed(ev, track_, f.now)
                                  : act == Act::Delete && del_.index >= 0 && del_.armed(ev, f.now);
            const float left = sa ? clr_.left(f.now) : del_.left(f.now);
            char label[24];
            std::snprintf(label, sizeof label, "%s", sa ? kSLabel[a - 2] : kLabel[a]);
            char sub[64] = {};
            NVGcolor fg = hex(en ? T.text : T.faint), sc = ink3;
            float rv = 0;
            if (sa) {
                switch (sact) {
                case SAct::Track:
                    if (en && mbrowse::is_kit(ev, sx.entry)) std::snprintf(sub, sizeof sub, "LOAD KIT FROM EXPANSION");
                    else if (en && mbrowse::is_dir(ev, sx.entry)) std::snprintf(sub, sizeof sub, "%.24s: A ZONE A FILE", ev.sample[sx.entry].name);
                    else if (en) std::snprintf(sub, sizeof sub, "%.24s: ALL KEYS", ev.sample[sx.entry].name);
                    break;
                case SAct::Zone:
                    if (sx.zone >= 0) std::snprintf(label, sizeof label, sx.zone < nzones_ ? "TO ZONE %d" : "AS ZONE %d", sx.zone + 1);
                    if (en) std::snprintf(sub, sizeof sub, "%s", sx.zone < nzones_ ? "KEEPS ITS KEYS AND VELOCITIES" : "ONE MORE ZONE");
                    break;
                case SAct::Clear:
                    if (en) { fg = red; std::snprintf(sub, sizeof sub, "%s", armed ? "TAP AGAIN: SILENT \xC2\xB7 UNDO TAKES IT BACK" : "ALL ZONES OFF THE TRACK"); }
                    if (armed) sc = red;
                    break;
                default: break;
                }
                if (!en && !sub[0]) if (const char* why = mbrowse::s_why_not(ev, track_, sx, sact)) std::snprintf(sub, sizeof sub, "%s", why);
            } else {
                switch (act) {
                case Act::Keep:
                    rv = en ? 1.f : 0.f;
                    // LV27: the jog's cursor waits on another preset: the panel's push loads that one
                    // first (KEEP here keeps what plays; a tap on the row loads it).
                    if (const int pend = psheet::pending(ev); pend >= 0) {
                        std::snprintf(sub, sizeof sub, "PUSH LOADS %.17s", ev.preset[pend].name);
                        sc = hex(T.queue);
                    } else {
                        std::snprintf(sub, sizeof sub, "%s", "JOG PUSH OR LOAD");
                    }
                    break;
                case Act::Cancel:
                    // After a machine change the browse began again on the new machine: CANCEL goes
                    // back to its sound at that change; UNDO brings the old machine back.
                    if (before_machine_ != ev.tracks[track_].machine)
                        std::snprintf(sub, sizeof sub, mbrowse::has_browse_machine(ev) ? "BACK TO %s" : "UNDO BRINGS BACK %s",
                                      machine_label(before_machine_));
                    else if (before_known_ && before_[0]) std::snprintf(sub, sizeof sub, "BACK TO %.*s", int(psheet::kNameMax), before_);
                    else std::snprintf(sub, sizeof sub, "%s", "ANY MODE BUTTON");
                    break;
                case Act::Save:
                    if (en) {
                        char nx[kPresetNameLen + 1];
                        psheet::next_free_name(ev, ev.preset_name, nx, sizeof nx);
                        std::snprintf(sub, sizeof sub, "AS %s", nx);
                    }
                    break;
                case Act::Rename:
                    if (en) std::snprintf(sub, sizeof sub, "%.*s", int(psheet::kNameMax), ev.preset[cur].name);
                    break;
                case Act::Delete:
                    if (en) { fg = red; std::snprintf(sub, sizeof sub, "%s", armed ? "TAP AGAIN TO DELETE" : "MOVES IT TO TRASH"); }
                    if (armed) sc = red;
                    break;
                default: break;
                }
                if (!en && !sub[0]) if (const char* why = psheet::why_not(ev, act)) std::snprintf(sub, sizeof sub, "%s", why);
            }
            if (rv > 0) g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1, rv);
            // A tap flashes the cell reversed; the finger on it is the hand.
            const float tap = decay(float(f.now - tap_t_[a]), T.pulse_tap);
            if (en && tap > 0.01f && rv == 0) g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1, 0.25f * tap);
            if (pressed_ == a || tap > 0.01f)
                g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, std::max(pressed_ == a ? 1.f : 0.f, tap), -U * .5f, 2 * U, hex(T.light));
            if (armed) {
                g.frame(r.x + 1, r.y + 1, r.w - 1, r.h - 1, T.rule_heavy, red);
                g.rect(r.x + 1, r.b() - T.rule_heavy - 1, Gfx::snap((r.w - 1) * left), T.rule_heavy, red);
            }
            const float lc = T.fs22 * T.cap_h;
            const float ty = r.y + (r.h - lc - U - cap) * .5f;
            g.text_cap(r.x + 2 * U, ty, a == 0 ? kSansBold : kSansSemi, T.fs22, NVG_ALIGN_LEFT, Gfx::rev_ink(fg, rv), label);
            if (sub[0]) {
                char cs[64];
                caps(sub, cs, sizeof cs);
                if (g.measure(kLegend, T.fs_legend, cs) <= r.w - 3 * U) g.legend(r.x + 2 * U, ty + lc + U, cs, Gfx::rev_ink(sc, rv));
                else g.text_fit(r.x + 2 * U, ty + lc + U + cap, r.w - 3 * U, kLegend, T.fs_legend, kLM, Gfx::rev_ink(sc, rv), cs);
            }
        }
        // RENAME and DELETE of the picked file (WG1): half a column each, in one row.
        if (smp) {
            for (int k = 0; k < kFileActs; ++k) {
                const Rect r = act_rect(kActs + k);
                g.hrule(act_.x, r.b(), act_.w);
                if (k) g.vrule(r.x, r.y, r.h);
                const bool en = file_picked(ev);
                const bool armed = k == 1 && file_armed(ev, f.now);
                const NVGcolor fg = hex(en ? (k == 1 ? T.rec : T.text) : T.faint);
                const char* sub = mbrowse::read_only(ev, entry_) ? "READ ONLY" : !en ? (ev.sample_busy ? "LOADING" : "PICK A FILE")
                                      : k == 0 ? "THE FILE'S NAME" : armed ? "TAP AGAIN: TO TRASH" : "TO TRASH";
                const float tap = decay(float(f.now - tap_t_[kActs + k]), T.pulse_tap);
                if (en && tap > 0.01f) g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1, 0.25f * tap);
                if (pressed_ == kActs + k || tap > 0.01f)
                    g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, std::max(pressed_ == kActs + k ? 1.f : 0.f, tap), -U * .5f, 2 * U, hex(T.light));
                if (armed) {
                    g.frame(r.x + 1, r.y + 1, r.w - 1, r.h - 1, T.rule_heavy, hex(T.rec));
                    g.rect(r.x + 1, r.b() - T.rule_heavy - 1, Gfx::snap((r.w - 1) * decay_left(f.now)), T.rule_heavy, hex(T.rec));
                }
                const float lc = T.fs22 * T.cap_h;
                const float ty = r.y + (r.h - lc - U - cap) * .5f;
                g.text_cap(r.x + 2 * U, ty, kSansSemi, T.fs22, NVG_ALIGN_LEFT, fg, k == 0 ? "RENAME" : "DELETE");
                g.text_fit(r.x + 2 * U, ty + lc + U + cap, r.w - 3 * U, kLegend, T.fs_legend, kLM, armed ? hex(T.rec) : ink3, sub);
            }
        }
        // The plate: what the panel does while the sheet is up.
        const float py = (smp ? act_rect(kSampleActCount - 1) : act_rect(kActs - 1)).b() + 2 * U;
        if (!smp) {
            char text[64];
            psheet::match_text(ev, text, sizeof text);
            g.legend(act_.x + U, py, text, ev.preset_match_pending ? hex(T.queue) : ink);
            for (int button = 0; button < 2; ++button) {
                const Rect r = preview_rect(button);
                const bool enabled = button == 0 || psheet::match_keep_enabled(ev);
                g.frame(r.x, r.y, r.w, r.h, T.rule_w, enabled ? ink : hex(T.faint));
                g.text_cap(r.cx(), r.y + 2 * U, kSansSemi, T.fs17, NVG_ALIGN_CENTER,
                           enabled ? ink : hex(T.faint), button == 0 ? "HOLD RAW" : "KEEP TRIM");
                g.legend(r.x + U, r.y + 5 * U, button == 0 ? "COMPARE GAIN" : "SAVE LEVEL", ink3);
            }
            const float bottom = preview_rect(0).b() + U;
            if (bottom + 2 * U < act_.b()) g.legend(act_.x + U, bottom, "KEEP USES ORIGINAL GAIN", ink3);
            return;
        }
        static constexpr const char* kKey[3] = {"JOG", "MODE", "Q-LINKS"};
        // LV27: while the transport runs and the track is heard, a turn only moves the cursor (the
        // audience hears no search) and the push loads; the line says so in amber.
        const bool quiet = psheet::quiet(ev);
        const char* kDoes[3] = {quiet ? "TURN MOVES \xC2\xB7 PUSH LOADS" : "TURN LOADS \xC2\xB7 PUSH KEEPS",
                                "ANY MODE BUTTON CANCELS", "SHAPE THE SOUND MEANWHILE"};
        // SAMPLES (v31): a tap plays the file it picks, a second stops it; before v31 it only picks.
        static constexpr const char* kSKey[3] = {"TAP", "AGAIN", "Q-LINKS"};
        const bool aud = mbrowse::has_audition_view(ev);
        const char* kSDoes[3] = {aud ? "A FOLDER OPENS \xC2\xB7 A FILE PLAYS" : "A FOLDER OPENS \xC2\xB7 A FILE IS PICKED",
                                 aud ? "THE FILE HEARD STOPS" : "NO AUDITION ON THIS ENGINE", "SHAPE THE SOUND MEANWHILE"};
        for (int i = 0; i < 3; ++i) {
            const float y = py + float(i) * 3 * U;
            if (y + 2 * U > act_.b()) break;
            const float kw = g.legend(act_.x + 2 * U, y, smp ? kSKey[i] : kKey[i], ink);
            const float dx = act_.x + 3 * U + std::max(kw, 7 * U), dw = act_.r() - U - dx;
            const NVGcolor dc = i == 0 && quiet && !smp ? hex(T.queue) : ink3;
            const char* does = smp ? kSDoes[i] : kDoes[i];
            if (g.measure(kLegend, T.fs_legend, does) <= dw)
                g.legend(dx, y, does, dc);
            else  // a wider face (Graphite): squeeze rather than run off the column
                g.text_fit(dx, y + T.fs_legend * T.cap_h, dw, kLegend, T.fs_legend, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, dc, does);
        }
        // Why: the track is heard, so the search is not (one line under the plate).
        if (quiet && !smp) {
            const float y = py + 3 * 3 * U;
            if (y + 2 * U <= act_.b()) g.legend(act_.x + 2 * U, y, "PLAYING AND HEARD: NO AUDITION", ink3);
        }
    }

    // ---------------------------------------------------------------- the name entry

    void begin_naming(int mode, const char* start, int index, uint32_t gen) {
        naming_ = mode;
        std::snprintf(name_, sizeof name_, "%.*s", int(psheet::kNameMax), start);
        for (char& ch : name_) ch = psheet::upper(ch);
        len_ = int(std::strlen(name_));
        std::snprintf(orig_, sizeof orig_, "%s", name_);
        rename_index_ = index;
        rename_gen_ = gen;
        for (double& t : key_t_) t = -10;
    }

    void type(Frame& f, int i) {
        key_t_[i] = f.now;
        const char c = keys_[i].c;
        if (c == '<') {
            if (len_ > 0) name_[--len_] = 0;
            return;
        }
        if (len_ >= psheet::kNameMax || (c == '_' && len_ == 0)) return;
        name_[len_++] = c == '_' ? ' ' : c;
        name_[len_] = 0;
        pop_.snap(1.35f);
        pop_.set(1.f);
    }

    // Unchanged on RENAME: nothing to do. Taken by another entry: not allowed (the card would
    // refuse a second user file of that name; a factory name would read twice).
    bool can_commit(const EngineView& ev) const {
        if (naming_ == 3) return true;   // SEARCH: any query; none clears it
        if (!psheet::name_ok(name_)) return false;
        if (naming_ == 4) return !file_name_taken(ev);   // a sample file: not its own name, not another's
        if (naming_ == 2 && std::strcmp(name_, orig_) == 0) return false;
        if (naming_ == 2 && psheet::same_name(name_, orig_)) return true;   // only the case changes
        return !psheet::name_taken(ev, name_);
    }

    // RENAME FILE: the name (without the extension) is the file's own, or another file's of the folder.
    bool file_name_taken(const EngineView& ev) const {
        for (int i = 0; i < ev.sample_count && i < kSampleListMax; ++i) {
            char stem[kSampleEntryLen] = {};
            std::snprintf(stem, sizeof stem, "%s", ev.sample[i].name);
            if (!(ev.sample[i].flags & kSampleEntryDir))
                if (char* dot = std::strrchr(stem, '.')) *dot = 0;
            if (psheet::same_name(stem, name_)) return i != rename_index_ || std::strcmp(name_, orig_) == 0;
        }
        return false;
    }

    void commit_name(Frame& f) {
        const EngineView& ev = f.m.ev;
        if (!can_commit(ev)) return;
        if (naming_ == 3) {   // SEARCH: SHOW lists the results; an empty query goes back to the categories
            int n = len_;
            while (n > 0 && name_[n - 1] == ' ') --n;
            std::snprintf(query_, sizeof query_, "%.*s", n, name_);
            tab_ = query_[0] ? mbrowse::kSearch : mbrowse::open_category(last_mach_);
            hits_q_[0] = 1;   // results again now
            refresh_search(ev);
            fill_column();
            scroll_[kListHits].snap_to(0);
            scroll_[kListMach].snap_to(0);
            naming_ = 0;
            return;
        }
        Command c[3];
        psheet::name_chunks(name_, c);
        for (const Command& k : c) f.act.send(k);
        if (naming_ == 1) f.act.cmd(Cmd::PresetSave, ev.preset_track, 0, 0, 0, 0);
        else if (naming_ == 4) f.act.cmd(Cmd::SampleRename, 0, 0, rename_index_, 0, int(int32_t(rename_gen_)));
        else f.act.cmd(Cmd::PresetRename, 0, 0, 0, rename_index_, int(int32_t(rename_gen_)));
        naming_ = 0;
    }

    void draw_naming(Gfx& g, Frame& f, const EngineView& ev) {
        NVGcontext* vg = f.vg;
        const float U = T.grid_unit;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3);
        char title[160];
        const int mach = psheet::ready(ev) ? int(ev.preset_machine) : 0;
        if (naming_ == 1) std::snprintf(title, sizeof title, "SAVE AS A USER PRESET  \xC2\xB7  %s  \xC2\xB7  ON THE CARD", machine_label(mach));
        else if (naming_ == 3) {
            // SEARCH: what the words find so far, counted as they are typed (14 §7).
            int nm = 0, np = 0;
            if (len_ > 0) {
                static mbrowse::Hit live[mbrowse::kHitsMax];
                const int n = mbrowse::search(name_, ev, live, mbrowse::kHitsMax);
                uint8_t ms[kMaxMachines];
                nm = mbrowse::hit_machines(live, n, ms, kMaxMachines);
                np = mbrowse::hit_presets(live, n);
            }
            if (len_ == 0) std::snprintf(title, sizeof title, "%s", "SEARCH MACHINES, TAGS AND PRESET NAMES  \xC2\xB7  \"ACID\", \"808\", \"PAD\"");
            else std::snprintf(title, sizeof title, "SEARCH  \xC2\xB7  %d MACHINE%s  \xC2\xB7  %d PRESET%s%s", nm, nm == 1 ? "" : "S",
                               np, np == 1 ? "" : "S", published_preset_index() ? "" : "  \xC2\xB7  NO PRESET INDEX ON THIS ENGINE");
        } else if (naming_ == 4) std::snprintf(title, sizeof title, "RENAME THE SAMPLE FILE %s  \xC2\xB7  ON THE CARD", orig_);
        else std::snprintf(title, sizeof title, "RENAME THE USER PRESET %s", orig_);
        g.legend(field_.x, list_.y + 2 * U, title);
        const bool taken = naming_ != 3 && psheet::name_ok(name_) && !can_commit(ev) && !((naming_ == 2 || naming_ == 4) && std::strcmp(name_, orig_) == 0);
        // The field: a ruled cell, the name large, the cursor, the count.
        const Rect& fr = field_;
        g.ruled_cell(fr.x, fr.y, fr.w, fr.h, Gfx::kEdgeAll, hex(T.rule), hex(T.field));
        if (taken) g.frame(fr.x, fr.y, fr.w + 1, fr.h + 1, T.rule_heavy, ink);
        const float big = T.fs44, cap = big * T.cap_h, cy = fr.y + (fr.h - cap) * .5f, tx = fr.x + 3 * U;
        if (len_) {
            const float before = len_ > 1 ? g.measure(kSansBold, big, name_, name_ + len_ - 1) : 0.f;
            g.text(tx, cy + cap, kSansBold, big, kLM, ink, name_, name_ + len_ - 1);
            nvgSave(vg);   // the last character typed pops in
            nvgTranslate(vg, tx + before, cy + cap);
            nvgScale(vg, pop_.x, pop_.x);
            g.text(0, 0, kSansBold, big, kLM, ink, name_ + len_ - 1, name_ + len_);
            nvgRestore(vg);
        } else {
            g.text_cap(tx, cy, kSansBold, big, NVG_ALIGN_LEFT, hex(T.faint), naming_ == 3 ? "WORDS" : "NAME");
        }
        const float tw = len_ ? g.measure(kSansBold, big, name_) : 0.f;
        if (std::fmod(f.now, 1.0) < 0.6 && len_ < psheet::kNameMax) g.rect(Gfx::snap(tx + tw + U / 2), cy, T.rule_heavy * 2, cap, ink);
        char cnt[16];
        std::snprintf(cnt, sizeof cnt, "%d/%d", len_, psheet::kNameMax);
        g.text(fr.r() - 2 * U, fr.b() - 2 * U, kMono, T.fs13, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, len_ >= psheet::kNameMax ? ink : ink3, cnt);
        if (taken) g.legend(fr.r() - 2 * U, fr.y + 2 * U, "TAKEN \xC2\xB7 ANOTHER NAME", ink, NVG_ALIGN_RIGHT);
        // CANCEL a ruled cell, DONE reversed when the name can go to the card.
        const bool can = can_commit(ev) && (naming_ == 3 || (naming_ == 4 ? !ev.sample_busy : !ev.preset_busy));
        g.ruled_cell(cancel_.x, cancel_.y, cancel_.w, cancel_.h, Gfx::kEdgeT | Gfx::kEdgeB | Gfx::kEdgeL);
        g.ruled_cell(done_.x, done_.y, done_.w, done_.h, Gfx::kEdgeAll);
        if (can) g.reversed(done_.x + 1, done_.y + 1, done_.w - 1, done_.h - 1);
        const float bc = T.fs22 * T.cap_h * .5f;
        g.text_cap(cancel_.cx(), cancel_.cy() - bc, kSansSemi, T.fs22, NVG_ALIGN_CENTER, ink2, "CANCEL");
        g.text_cap(done_.cx(), done_.cy() - bc, kSansBold, T.fs22, NVG_ALIGN_CENTER, can ? hex(T.ink) : hex(T.faint),
                   naming_ == 1 ? "SAVE" : naming_ == 3 ? "SHOW" : "RENAME");
        if (pressed_ == kDone) g.hand(done_.x + 1, done_.y + 1, done_.w - 2, done_.h - 2, 1.f, -U * .5f, 2 * U, can ? hex(T.ink) : hex(T.light));
        if (pressed_ == kCancelName) g.hand(cancel_.x + 1, cancel_.y + 1, cancel_.w - 2, cancel_.h - 2, 1.f, -U * .5f, 2 * U, hex(T.light));
        // The key grid: each key a ruled cell; a key just struck reverses and decays.
        const float right = keys_[9].r.r();
        for (int i = 0; i < nkeys_; ++i) {
            const Key& key = keys_[i];
            const Rect r = key.r;
            const bool last_col = r.r() >= right - 1, last_row = i >= nkeys_ - 9;
            g.ruled_cell(r.x, r.y, r.w, r.h, Gfx::kEdgeL | Gfx::kEdgeT | (last_col ? Gfx::kEdgeR : 0) | (last_row ? Gfx::kEdgeB : 0));
            const float hit = decay(float(f.now - key_t_[i]), T.pulse_key);
            if (hit > 0.01f) { g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1, hit); f.keep_alive(); }
            const bool off = key.c != '<' && len_ >= psheet::kNameMax;
            const NVGcolor tc = Gfx::rev_ink(off ? hex(T.faint) : key.c == '_' || key.c == '<' ? ink2 : ink, hit);
            if (key.c == '_' || key.c == '<') {
                g.text_cap(r.cx(), r.cy() - T.fs20 * T.cap_h * .5f, kSansSemi, T.fs20, NVG_ALIGN_CENTER, tc, key.c == '_' ? "SPACE" : "DELETE");
            } else {
                const char str[2] = {key.c, 0};
                g.text_cap(r.cx(), r.cy() - T.fs30 * T.cap_h * .5f, kSansSemi, T.fs30, NVG_ALIGN_CENTER, tc, str);
            }
        }
    }

    // ---------------------------------------------------------------- state

    Rect title_, tabs_, mach_, l3_, sw_, cat_, list_, files_, zones_, act_, field_, cancel_, done_;
    Key keys_[kMaxKeys];
    double key_t_[kMaxKeys] = {};
    int nkeys_ = 0;
    Spring k_{0, T.sp_sheet};
    Spring pop_{1, T.sp_pop_sheet};
    ListScroll scroll_[kLists];
    double now_ = 0;
    bool reveal_ = false, snap_ = false, mreveal_ = false;
    bool was_open_ = false, open_ = false, seen_ = false, seq_seen_ = false, before_known_ = false;
    int track_ = 0;
    // The machine level: the category tab (mbrowse::kAll: ALL), the column's machines; a machine
    // tap holds the sheet up until the engine's browse is open again on it.
    int tab_ = mbrowse::kAll;
    mbrowse::Lists lists_;   // FAV, RECENT, full pools (v33)
    // The search (14 §7): the query (SEARCH's keys, naming_ 3), its results, when they were made.
    char query_[mbrowse::kQueryMax + 1] = {}, hits_q_[mbrowse::kQueryMax + 1] = {};
    mbrowse::Hit hits_[mbrowse::kHitsMax] = {};
    int nhits_ = 0, tapped_hit_ = -1;
    uint32_t hits_gen_ = 0, hits_idx_gen_ = 0;
    double hit_t_ = -100;
    uint8_t mrows_[kMaxMachines] = {};
    int nmach_ = 0, last_mach_ = -1, before_machine_ = -1, want_machine_ = -1, tapped_mach_ = -1;
    double hold_until_ = 0, mland_t_ = -100, mtap_t_ = -100, tab_t_ = -100;
    View view_ = View::Presets;
    bool sampler_ = false;
    uint8_t panel_level_ = 0;     // SurfaceView browse_samples last seen (WM8)
    int16_t panel_cursor_ = -1;   // SurfaceView sample_cursor last seen
    // The preset level.
    int filter_ = psheet::kAll;
    int16_t rows_[kPresetListMax] = {};
    int nrows_ = 0;
    int last_cur_ = -2;
    uint32_t last_gen_ = 0, seq_ = 0;
    double land_t_ = -100, row_t_ = -100, cat_t_ = -100, tap_any_ = -100;
    double tap_t_[kSampleActCount] = {-100, -100, -100, -100, -100, -100, -100};
    int pressed_ = -1, cat_down_ = -1, row_down_ = -1, tapped_row_ = -1, tap_cat_ = -1, tap_tab_ = -1;
    bool preview_raw_down_ = false, preview_keep_down_ = false;
    int tab_down_ = -1, sw_down_ = -1, crumb_down_ = -1, drag_list_ = -1;
    psheet::DeleteArm del_;
    char before_[kPresetNameLen + 1] = {};
    // The sample level: the picked entry (by name), the zone TO ZONE fills, CLEAR's arm.
    mbrowse::Pick pick_;
    mbrowse::ClearArm clr_;
    int fdel_entry_ = -1;       // DELETE FILE armed on this entry of list fdel_gen_ at fdel_t_ (WG1)
    uint32_t fdel_gen_ = 0;
    double fdel_t_ = -100;
    bool at_samples_ = false;   // open on the sample level (leaving it stops an audition)
    int entry_ = -1, zone_t_ = -1, nzones_ = 0, ftapped_ = -1;
    double ftap_t_ = -100, ztap_t_ = -100, crumb_t_[2] = {-100, -100};
    bool asked_read_ = false;
    uint32_t last_dir_gen_ = 0;
    char dir_[kSampleDirLen] = {};
    // The name entry: 0 off, 1 SAVE, 2 RENAME (of rename_index_ in list rename_gen_).
    int naming_ = 0, len_ = 0, rename_index_ = -1;
    uint32_t rename_gen_ = 0;
    char name_[kPresetNameLen + 1] = {}, orig_[kPresetNameLen + 1] = {};
};

Widget* make_preset_sheet(Widget& parent) {
    PresetSheet* s = parent.add<PresetSheet>();
    s->rect = {0, th::kMainY, th::W, th::kMainH};
    s->visible = false;
    s->layout();
    return s;
}

}  // namespace kern::ui
