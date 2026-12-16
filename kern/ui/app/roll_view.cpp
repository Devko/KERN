// KERN UI: the note grid over STEP (BACKLOG SQ15, docs/concept/29-note-grid.md). The selected
// track's notes as a piano roll: pitch up the rows, steps along, each note as long as its LENGTH,
// velocity as bars in a lane under it, the selected note's fields in the band over the Q-Links.
// Touch: tap the grid to add a note, drag a note to move it (pitch and step), drag its right end for
// its length, drag a bar in the lane for its velocity, drag the empty grid, the ruler or the keys
// to scroll. Every gesture is previewed and sent once, as Cmd::EditNote, when the finger lifts.
//
// The logic (geometry, hit tests, the gestures' arithmetic, the command) is roll_logic.hpp, tested
// in tests/test_ui_roll.cpp; this file draws it in the instrument panel's grammar (flat, ruled,
// the hand in crop marks) and wires the pointer.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/roll_logic.hpp"
#include "ui/app/theme.hpp"
#include "ui/app/touch.hpp"

namespace kern::ui {
namespace {

using namespace roll;

enum class Key : uint8_t { None, ZoomOut, ZoomIn, Follow, Back, Delete };

// One finger's gesture.
struct Gest {
    enum Kind : uint8_t { None, Key_, Gutter, Pan, Add, Body, Handle, Lane, FieldDrag } kind = None;
    Key key = Key::None;
    Field field = Field::Pitch;
    int step0 = -1;            // the note's step when the finger went down
    NoteData was;              // the note then
    Edit start, cur;           // as it was, as the gesture has it now
    int add_step = -1, add_note = 0;
    int track = -1, pattern = -1;
    int aud = -1;              // the note sounding for audition, -1 none
    float vx0 = 0;             // the view when the finger went down
    int vtop0 = 0;
    bool lock_x = false, lock_y = false;   // a pan on the ruler or the keys
    DragAcc acc;
    int base = 0;              // FieldDrag: values moved so far
};

class RollView : public Widget {
public:
    bool hittable() const override { return up_; }
    bool hit_test(float x, float y) const override { return up_ && rect.contains(x, y); }

    void update(Frame& f) override {
        const Model& m = f.m;
        App& app = f.act.app();
        up_ = app.roll_up() && app.page() == Page::Step && m.engine;
        // A clip landing or a panel switch ends the old audition, never an edit on the new lane.
        if (seen_track_ >= 0 && (!up_ || m.ev.selected_track != seen_track_ ||
                                 m.edit_pattern(seen_track_) != seen_pattern_)) {
            for (Gest& gs : gest_) cancel(f, gs);
            ov_ = {};
        }
        if (!up_) { seen_track_ = -1; return; }
        const int t = m.ev.selected_track;
        const int len = track_len(m, t);
        const Geo g0 = geo(m);
        // The track or the pattern changed under the grid: start from its notes.
        if (t != seen_track_ || m.edit_pattern(t) != seen_pattern_) {
            seen_track_ = t;
            seen_pattern_ = m.edit_pattern(t);
            sel_ = -1;
            ov_.on = false;
            top_ = fit_top(m, t, len, g0.rows);
            x0_ = 0;
        }
        top_ = clamp_top(top_, g0.rows);
        // A note that is gone (undo, a pad, DELETE) is not selected any more.
        // (A note just added or moved is selected before the engine's view has it: a short grace.)
        if (sel_ >= 0 && !(m.trigs(t) >> sel_ & 1u) && !(ov_.on && ov_.e.step == sel_) && f.now > sel_grace_) sel_ = -1;
        // The grid follows the playhead a window at a time while it runs, unless the hand scrolled.
        const float lp = m.lane_pos(t);
        if (follow_ && lp >= 0 && !panning()) {
            const int vis = kZoomSteps[zoom_];
            const float want = x0_for_page(int(lp), len, vis);
            if (want != x0_) x0_ = want;
        }
        x0_ = clamp_x0(x0_, len, kZoomSteps[zoom_]);
        // What the screen shows in place of a note the engine has not caught up with yet.
        if (ov_.pending) {
            const NoteData n = read_note(m, t, ov_.e.step);
            const bool landed = n.on && n.note == ov_.e.note && n.len == ov_.e.len && n.vel == ov_.e.vel &&
                                (ov_.from == ov_.e.step || !(m.trigs(t) >> ov_.from & 1u));
            if (landed || f.now - ov_.t > 0.4) ov_ = {};
        }
        if (m.ev.playing || ov_.pending) f.keep_alive();
    }

    void draw(Frame& f) override {
        if (!up_) return;
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const TrackView& tv = m.ev.tracks[t];
        const NVGcolor tc = track_col(tv.colour);
        const int len = track_len(m, t);
        const Geo ge = geo(m);
        const float U = T.grid_unit;

        nvgSave(vg);
        nvgScissor(vg, rect.x, rect.y, rect.w, rect.h);
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg));
        draw_title(f, tv, tc, len, ge);
        draw_ruler(f, ge, len);
        draw_grid(f, ge, tc, len);
        draw_gutter(f, ge);
        draw_lane(f, ge, tc, len);
        draw_band(f, ge, tc, len);
        // The playhead: one ink line from the ruler through the grid and the lane.
        const float lp = m.lane_pos(t);
        if (lp >= 0 && lp >= ge.x0 && lp < ge.x0 + float(ge.vis)) {
            const float top = rect.y + T.stp_title_h;
            g.beam(ge.step_x(lp), top, ge.ly + ge.lh - top);
        }
        (void)U;
        nvgRestore(vg);
    }

    bool press(Frame& f, Pointer& p) override {
        if (!up_) return false;
        const Model& m = f.m;
        const int t = m.ev.selected_track, len = track_len(m, t);
        const Geo ge = geo(m);
        Gest& gs = gest_[p.id];
        gs = {};
        gs.track = t;
        gs.pattern = m.edit_pattern(t);
        gs.vx0 = x0_;
        gs.vtop0 = top_;
        // Keys: the title row's and the band's.
        if (const Key k = key_at(m, p.x, p.y); k != Key::None) { gs.kind = Gest::Key_; gs.key = k; return true; }
        // The band's fields over the Q-Links.
        if (const int fi = field_at(p.x, p.y); fi >= 0) {
            if (sel_ < 0) return true;   // nothing to drag; the press is only taken
            const NoteData n = read_note(m, t, sel_);
            if (!n.on) return true;
            gs.kind = Gest::FieldDrag;
            gs.field = Field(fi);
            gs.step0 = sel_;
            gs.was = n;
            gs.start = gs.cur = edit_of(n, sel_);
            gs.acc.begin(p.y, f.now);
            ov_.on = false;
            return true;
        }
        // The ruler scrolls time; the keys sound a note (and scroll pitch when dragged).
        if (p.y >= rect.y + T.stp_title_h && p.y < ge.gy && p.x >= ge.gx) {
            gs.kind = Gest::Pan;
            gs.lock_y = true;
            return true;
        }
        if (p.x >= rect.x && p.x < ge.gx && p.y >= ge.gy && p.y < ge.gy + ge.gh()) {
            gs.kind = Gest::Gutter;
            gs.lock_x = true;
            audition(f, gs, ge.note_at(p.y));
            return true;
        }
        // The velocity lane: the nearest note's bar takes the finger.
        if (ge.in_lane(p.x, p.y)) {
            const int s = lane_note(m, ge, t, len, p.x, std::max(ge.colw() * 0.5f, T.touch_min * 0.5f));
            if (s < 0) { gs.kind = Gest::Pan; gs.lock_y = true; return true; }
            gs.kind = Gest::Lane;
            gs.step0 = s;
            gs.was = read_note(m, t, s);
            gs.start = gs.cur = edit_of(gs.was, s);
            gs.cur.vel = velocity_at(ge, p.y);
            sel_ = s;
            publish_ov(gs);
            return true;
        }
        // The grid: a note's body or its right end, else the empty cell (a tap adds, a drag scrolls).
        if (ge.in_grid(p.x, p.y)) {
            const Hit h = hit_note(m, ge, t, len, p.x, p.y, T.roll_handle, T.roll_min_w, T.roll_slack);
            if (h.zone != Zone::None) {
                gs.kind = h.zone == Zone::Handle ? Gest::Handle : Gest::Body;
                gs.step0 = h.step;
                gs.was = read_note(m, t, h.step);
                gs.start = gs.cur = edit_of(gs.was, h.step);
                sel_ = h.step;
                ov_.on = false;
                audition(f, gs, gs.was.note);
                return true;
            }
            gs.kind = Gest::Add;
            gs.add_step = ge.step_at(p.x);
            gs.add_note = ge.note_at(p.y);
            return true;
        }
        return true;   // the rest of the overlay takes the touch: nothing behind it answers
    }

    void drag(Frame& f, Pointer& p) override {
        Gest& gs = gest_[p.id];
        if (!current(f, gs)) { cancel(f, gs); return; }
        const Model& m = f.m;
        const int t = m.ev.selected_track, len = track_len(m, t);
        const Geo ge = geo(m);
        switch (gs.kind) {
            case Gest::Gutter:
                if (!p.moved) break;
                audition(f, gs, -1);
                pan(gs, p, ge, len);
                break;
            case Gest::Pan: case Gest::Add:
                if (!p.moved) break;
                gs.kind = Gest::Pan;
                pan(gs, p, ge, len);
                break;
            case Gest::Body:
                if (!p.moved) break;
                gs.cur = move_edit(gs.start, p.x - p.x0, p.y - p.y0, ge, len);
                if (gs.cur.note != gs.start.note) { top_ = top_to_show(top_, ge.rows, gs.cur.note); audition(f, gs, gs.cur.note); }
                publish_ov(gs);
                break;
            case Gest::Handle:
                if (!p.moved) break;
                gs.cur = length_edit(gs.start, p.x - p.x0, ge, len);
                publish_ov(gs);
                break;
            case Gest::Lane:
                gs.cur.vel = velocity_at(ge, p.y);
                publish_ov(gs);
                break;
            case Gest::FieldDrag: {
                const int n = gs.acc.steps(p.y, f.now, kFieldPx[int(gs.field)]);
                if (!n) break;
                if (gs.field == Field::Micro) {   // a nudge: the engine merges a turn into one undo step
                    f.act.cmd(Cmd::NudgeStepField, t, gs.step0, int(StepField::Micro), n);
                    break;
                }
                gs.base += n;
                gs.cur = field_edit(gs.start, gs.field, gs.base, len);
                if (gs.field == Field::Pitch) audition(f, gs, gs.cur.note);
                publish_ov(gs);
                break;
            }
            default: break;
        }
    }

    void release(Frame& f, Pointer& p) override {
        Gest gs = gest_[p.id];
        gest_[p.id] = {};
        audition(f, gs, -1);
        if (!current(f, gs)) return;
        const Model& m = f.m;
        const int t = m.ev.selected_track, len = track_len(m, t);
        const Geo ge = geo(m);
        switch (gs.kind) {
            case Gest::Key_:
                if (key_at(m, p.x, p.y) == gs.key) do_key(f, gs.key);
                break;
            case Gest::Pan:
                x0_ = std::round(x0_);   // columns come to rest on a line
                x0_ = clamp_x0(x0_, len, kZoomSteps[zoom_]);
                break;
            case Gest::Add:
                if (!p.moved && !p.long_fired && gs.add_step >= 0 && gs.add_step < len && gs.add_note >= 0 &&
                    gs.add_note <= kNoteMax) {
                    f.act.cmd(Cmd::EditNote, t, gs.add_step, gs.add_note, -1, note_edit_b(-1, 0));
                    sel_ = gs.add_step;
                    sel_grace_ = f.now + 0.5;   // the engine's view has the note a moment later
                    top_ = top_to_show(top_, ge.rows, gs.add_note);
                    ov_ = {};
                }
                (void)ge;
                break;
            case Gest::Body: case Gest::Handle: case Gest::Lane: case Gest::FieldDrag:
                finish(f, gs, t);
                break;
            default: break;
        }
    }

private:
    // ---- model and layout ----------------------------------------------------------------------

    static int track_len(const Model& m, int t) { return std::clamp(int(m.ev.tracks[t].length), 1, kTrackSteps); }

    Geo geo(const Model& m) const {
        (void)m;
        Geo g;
        g.gx = rect.x + T.stp_col_x;
        g.gw = rect.w - T.stp_col_x;
        g.row_h = T.roll_row_h;
        g.gy = rect.y + T.stp_title_h + T.roll_ruler_h;
        const float room = rect.h - T.stp_title_h - T.roll_ruler_h - T.stp_band_h - T.roll_lane_min;
        g.rows = std::max(4, int(room / g.row_h));
        g.ly = g.gy + g.gh();
        g.lh = rect.b() - T.stp_band_h - g.ly;
        g.vis = kZoomSteps[zoom_];
        g.x0 = x0_;
        g.top = clamp_top(top_, g.rows);
        return g;
    }

    bool panning() const {
        for (const Gest& g : gest_) if (g.kind == Gest::Pan) return true;
        return false;
    }

    // The title row's keys and the band's DELETE.
    Rect key_rect(Key k) const {
        const float M = T.grid_module, y = rect.y + 8, h = T.stp_title_h - 16;
        switch (k) {
            case Key::ZoomIn: return {rect.x + 12 * M - 8 - 64, y, 64, h};
            case Key::ZoomOut: return {rect.x + 12 * M - 8 - 64 - 8 - 64, y, 64, h};
            case Key::Follow: return {rect.x + 12 * M + 8, y, 2 * M - 16, h};
            case Key::Back: return {rect.x + 14 * M + 8, y, 2 * M - 16, h};
            case Key::Delete: {
                const float cw = rect.w / 8;
                return {rect.x + 7 * cw, rect.b() - T.stp_band_h + T.stp_band_head, cw, T.stp_band_h - T.stp_band_head};
            }
            default: return {};
        }
    }
    Key key_at(const Model& m, float x, float y) const {
        for (Key k : {Key::Back, Key::Follow, Key::ZoomIn, Key::ZoomOut}) {
            const Rect r = grow_to(key_rect(k), T.touch_min, T.touch_min);
            if (r.contains(x, y)) return k;
        }
        if (sel_ >= 0 && read_note(m, m.ev.selected_track, sel_).on && key_rect(Key::Delete).contains(x, y)) return Key::Delete;
        return Key::None;
    }
    // The band's cell under (x, y) when it is one of the five fields, else -1.
    int field_at(float x, float y) const {
        const float cy = rect.b() - T.stp_band_h + T.stp_band_head;
        if (y < cy || y >= rect.b()) return -1;
        const int i = int((x - rect.x) / (rect.w / 8));
        return i >= 0 && i < kFields ? i : -1;
    }

    void do_key(Frame& f, Key k) {
        const Model& m = f.m;
        const int t = m.ev.selected_track, len = track_len(m, t);
        switch (k) {
            case Key::Back: f.act.app().set_roll_up(false); break;
            case Key::Follow: follow_ = !follow_; break;
            case Key::ZoomIn: case Key::ZoomOut: {
                const int nz = std::clamp(zoom_ + (k == Key::ZoomIn ? -1 : 1), 0, kZooms - 1);
                if (nz == zoom_) break;
                const float centre = x0_ + float(kZoomSteps[zoom_]) * 0.5f;   // the step in the middle stays there
                zoom_ = nz;
                x0_ = clamp_x0(std::round(centre - float(kZoomSteps[zoom_]) * 0.5f), len, kZoomSteps[zoom_]);
                break;
            }
            case Key::Delete:
                if (sel_ >= 0) f.act.cmd(Cmd::ClearStep, t, sel_);
                sel_ = -1;
                break;
            default: break;
        }
    }

    void pan(Gest& gs, const Pointer& p, const Geo& ge, int len) {
        if (!gs.lock_x) {
            const float nx = clamp_x0(gs.vx0 - (p.x - p.x0) / ge.colw(), len, ge.vis);
            if (nx != x0_ && std::fabs(p.x - p.x0) > std::fabs(p.y - p.y0)) follow_ = false;   // the hand took the time axis
            x0_ = nx;
        }
        if (!gs.lock_y) top_ = clamp_top(gs.vtop0 + int(std::lround((p.y - p.y0) / ge.row_h)), ge.rows);
    }

    bool current(Frame& f, const Gest& gs) const {
        return up_ && f.act.app().roll_up() && f.act.app().page() == Page::Step && f.m.engine &&
               gs.track == f.m.ev.selected_track && gs.pattern == f.m.edit_pattern(gs.track);
    }
    void cancel(Frame& f, Gest& gs) {
        audition(f, gs, -1);
        gs = {};
    }

    // The note a finger sounds (Cmd::NoteOn / NoteOff); not while REC records, which would write it.
    void audition(Frame& f, Gest& gs, int note) {
        const int t = gs.track;
        if (gs.aud == note) return;
        if (gs.aud >= 0) f.act.cmd(Cmd::NoteOff, t, 0, 0, gs.aud);
        gs.aud = -1;
        if (note < 0 || note > kNoteMax || f.m.ev.recording) return;
        f.act.cmd(Cmd::NoteOn, t, 0, 0, note, 100);
        gs.aud = note;
    }

    void publish_ov(const Gest& gs) {
        ov_.on = true;
        ov_.pending = false;
        ov_.from = gs.step0;
        ov_.e = gs.cur;
        ov_.was = gs.was;
    }

    // A finger lifted off a note, its handle, the lane or a field: one command if anything changed.
    void finish(Frame& f, Gest& gs, int t) {
        if (gs.step0 < 0) return;
        if (gs.kind != Gest::FieldDrag || gs.field != Field::Micro) {
            if (is_change(gs.step0, gs.was, gs.cur)) {
                f.act.cmd(Cmd::EditNote, t, gs.step0, gs.cur.note == gs.was.note ? -1 : gs.cur.note,
                          gs.cur.step == gs.step0 ? -1 : gs.cur.step, note_edit_b(gs.cur.len == gs.was.len ? -1 : gs.cur.len,
                                                                               gs.cur.vel == gs.was.vel ? 0 : gs.cur.vel));
                sel_ = gs.cur.step;
                sel_grace_ = f.now + 0.5;
                ov_.on = true;
                ov_.pending = true;
                ov_.t = f.now;
                ov_.from = gs.step0;
                ov_.e = gs.cur;
                ov_.was = gs.was;
                return;
            }
        }
        ov_ = {};
    }

    // ---- drawing -------------------------------------------------------------------------------

    void key_cap(Gfx& g, const Rect& r, const char* label, bool on, bool danger = false) const {
        const float U = T.grid_unit;
        if (on) g.reversed(r.x, r.y, r.w, r.h);
        else g.frame(r.x, r.y, r.w, r.h, T.rule_w, hex(danger ? T.rec : T.text3));
        const NVGcolor c = on ? hex(T.ink) : hex(danger ? T.rec : T.text);
        g.text_cap(r.cx(), r.cy() - T.fs18 * T.cap_h * .5f, kSansBold, T.fs18, NVG_ALIGN_CENTER, c, label);
        (void)U;
    }

    void draw_title(Frame& f, const TrackView& tv, NVGcolor tc, int len, const Geo& ge) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float U = T.grid_unit, M = T.grid_module;
        const float y0 = rect.y, h = T.stp_title_h, x0 = rect.x;
        const float ly = y0 + 2 * U - 2, base = y0 + 5 * U + 4;
        for (float x : {4 * M, 8 * M, 12 * M, 14 * M}) g.vrule(x0 + x, y0, h);
        g.hrule(x0, y0 + h, rect.w);
        // The track: ID numeral, name, machine.
        char id[8];
        std::snprintf(id, sizeof id, "%02d", t + 1);
        g.text_cap(x0 + 2 * U, base - T.fs40 * T.cap_h, kSansBold, T.fs14, NVG_ALIGN_LEFT, tc, id);
        g.text_fit(x0 + 5 * U, base, 4 * M - 6 * U, kSansBold, T.fs40, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), tv.name);
        g.legend(x0 + 19 * U, ly, "NOTE GRID");
        // NOTES: how many, and the range they cover.
        int n = 0, lo = 128, hi = -1;
        for (int s = 0; s < len; ++s) {
            const NoteData nd = read_note(m, t, s);
            if (!nd.on) continue;
            ++n;
            lo = std::min(lo, nd.note);
            hi = std::max(hi, nd.note);
        }
        g.legend(x0 + 4 * M + 2 * U, ly, "NOTES");
        char txt[64], a[16], b[16];
        if (n) {
            note_name(a, sizeof a, lo);
            note_name(b, sizeof b, hi);
            std::snprintf(txt, sizeof txt, "%d  %s \xE2\x80\x93 %s", n, a, b);
        } else {
            std::snprintf(txt, sizeof txt, "NONE");
        }
        g.text_fit(x0 + 4 * M + 2 * U, base, 4 * M - 4 * U, kSansSemi, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                   hex(n ? T.text : T.faint), txt);
        // ZOOM: steps across.
        g.legend(x0 + 8 * M + 2 * U, ly, "ZOOM");
        std::snprintf(txt, sizeof txt, "%d STEPS", ge.vis);
        g.text_fit(x0 + 8 * M + 2 * U, base, 2.2f * M, kSansSemi, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), txt);
        key_cap(g, key_rect(Key::ZoomOut), "\xE2\x88\x92", false);
        key_cap(g, key_rect(Key::ZoomIn), "+", false);
        key_cap(g, key_rect(Key::Follow), "FOLLOW", follow_);
        key_cap(g, key_rect(Key::Back), "STEP", false);
    }

    void draw_ruler(Frame& f, const Geo& ge, int len) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const float y0 = rect.y + T.stp_title_h, h = T.roll_ruler_h, cw = ge.colw();
        g.hrule(rect.x, y0 + h, rect.w);
        g.legend(rect.x + 2 * T.grid_unit, y0 + (h - T.fs_legend * T.cap_h) * .5f, "STEP");
        g.vrule(ge.gx - 2, y0, h, hex(T.rule_faint));
        nvgSave(vg);
        nvgScissor(vg, ge.gx, y0, ge.gw, h);
        const int s0 = std::max(0, int(std::floor(ge.x0)) - 1), s1 = std::min(kTrackSteps, int(std::ceil(ge.x0)) + ge.vis + 1);
        const int b16 = f.m.bar16(), bt16 = f.m.beat16();   // SQ13: the meter's bar and beat in steps
        for (int s = s0; s < s1; ++s) {
            const float x = ge.step_x(float(s));
            const bool past = s >= len;
            // Numerals on every beat; on the widest zoom out every bar.
            const int every = cw * float(bt16) >= 40 ? bt16 : b16;
            const float tick = s % b16 == 0 ? h : (s % bt16 == 0 ? h * .5f : h * .25f);
            if (!past || s % bt16 == 0) g.rect(Gfx::snap(x), y0 + h - tick, 1, tick, hex(s % b16 == 0 ? T.text3 : T.faint));
            if (s % every == 0 && s < len) {
                char nb[8];
                std::snprintf(nb, sizeof nb, "%d", s + 1);
                g.text_cap(x + 4, y0 + 4, s % b16 == 0 ? kMonoBold : kMono, T.fs12, NVG_ALIGN_LEFT, hex(s % b16 == 0 ? T.text : T.text3), nb);
            }
        }
        nvgRestore(vg);
    }

    void draw_gutter(Frame& f, const Geo& ge) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const uint16_t keym = key_rows(m);
        const bool chrom = keym == 0xFFF;
        const int root = m.ev.key_root % 12;
        const bool rack = m.ev.tracks[m.ev.selected_track].machine == uint8_t(MachineId::Rack);
        g.vrule(ge.gx - 1, ge.gy, ge.gh());
        for (int r = 0; r < ge.rows; ++r) {
            const int note = ge.top - r;
            if (note < 0) break;
            const float y = ge.note_y(note);
            const bool blk = black_key(note), in_key = keym >> (note % 12) & 1u, is_root = note % 12 == root;
            if (rack && note >= kRackFirstNote && note < kRackFirstNote + kRackPads) {   // a drum rack (55): the row is a pad, named
                const int n = note - kRackFirstNote;
                const bool has = (m.ev.rack_have >> n) & 1u;
                char nm[16];
                if (m.ev.rack_name[n][0]) std::snprintf(nm, sizeof nm, "%.7s", m.ev.rack_name[n]);
                else std::snprintf(nm, sizeof nm, "PAD %d", n + 1);
                g.rect(rect.x, y, T.stp_col_x - 1, ge.row_h, hex(T.field));
                g.rect(rect.x, Gfx::snap(y + ge.row_h) - 1, T.stp_col_x - 1, 1, hex(T.rule_faint));
                g.text_cap(rect.x + T.stp_col_x - 8, y + (ge.row_h - T.fs12 * T.cap_h) * .5f, kMonoBold, T.fs12, NVG_ALIGN_RIGHT,
                           hex(has ? T.text : T.text3), nm);
                continue;
            }
            // A printed keyboard: white keys a ruled field, black keys a block from the left.
            g.rect(rect.x, y, T.stp_col_x - 1, ge.row_h, hex(T.field));
            if (blk) g.rect(rect.x, y + 3, (T.stp_col_x - 1) * .55f, ge.row_h - 6, hex(T.text3));
            g.rect(rect.x, Gfx::snap(y + ge.row_h) - 1, T.stp_col_x - 1, 1, hex(T.rule_faint));
            if (!blk && (note % 12 == 0 || (is_root && !chrom))) {
                char nm[16];
                note_name(nm, sizeof nm, note);
                g.text_cap(rect.x + T.stp_col_x - 10, y + (ge.row_h - T.fs14 * T.cap_h) * .5f, kMonoBold, T.fs14, NVG_ALIGN_RIGHT,
                           hex(is_root && !chrom ? T.text : T.text2), nm);
            }
            if (!chrom && in_key) g.rect(rect.x + T.stp_col_x - 5, y + ge.row_h * .5f - 2, 3, 4, hex(is_root ? T.light : T.text2));
        }
    }

    void draw_grid(Frame& f, const Geo& ge, NVGcolor tc, int len) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const TrackView& tv = m.ev.tracks[t];
        const float cw = ge.colw();
        const uint16_t keym = key_rows(m);
        nvgSave(vg);
        nvgScissor(vg, ge.gx, ge.gy, ge.gw, ge.gh());
        // Rows: white keys a field, black keys the ground; an out-of-key row a touch darker.
        for (int r = 0; r < ge.rows; ++r) {
            const int note = ge.top - r;
            if (note < 0) break;
            const float y = ge.note_y(note);
            g.rect(ge.gx, y, ge.gw, ge.row_h, black_key(note) ? hex(T.bg) : hex(T.field));
            if (!(keym >> (note % 12) & 1u)) g.rect(ge.gx, y, ge.gw, ge.row_h, hex(T.bg, .35f));
            g.rect(ge.gx, Gfx::snap(y + ge.row_h) - 1, ge.gw, 1, hex(note % 12 == 0 ? T.rule : T.rule_faint));
        }
        // Columns: every other beat lightly lifted, a rule on each step line that has room, heavier on
        // the beat and the bar.
        const int s0 = std::max(0, int(std::floor(ge.x0))), s1 = std::min(kTrackSteps, int(std::ceil(ge.x0)) + ge.vis + 1);
        const int b16 = f.m.bar16(), bt16 = f.m.beat16();   // SQ13
        for (int s = s0; s < s1; ++s) {
            const float x = ge.step_x(float(s));
            if (s % (2 * bt16) >= bt16 && s < len) g.rect(x, ge.gy, cw, ge.gh(), hex(T.light, .035f));
            const bool beat = s % bt16 == 0;
            if (beat || cw >= 30) g.rect(Gfx::snap(x), ge.gy, 1, ge.gh(), hex(s % b16 == 0 ? T.rule : T.rule_faint));
        }
        // Past the track's end: nothing plays there.
        if (len < s1) {
            const float x = std::max(ge.gx, ge.step_x(float(len)));
            g.rect(x, ge.gy, ge.gx + ge.gw - x, ge.gh(), hex(T.bg, .8f));
            g.rect(Gfx::snap(ge.step_x(float(len))), ge.gy, T.rule_heavy, ge.gh(), hex(T.text3));
        }
        // The notes.
        const float lp = m.lane_pos(t);
        for (int s = 0; s < len; ++s) {
            if (ov_.on && s == ov_.from) continue;   // drawn below as the gesture has it
            const NoteData n = read_note(m, t, s);
            if (!n.on || !ge.note_shown(n.note)) continue;
            const Rect r = note_rect(ge, s, n.micro, n.note, n.len, len, T.roll_min_w);
            if (r.r() < ge.gx || r.x > ge.gx + ge.gw) continue;
            const bool play = lp >= 0 && lp >= float(s) + float(n.micro) / 24.f &&
                              lp < float(s) + std::max(0.125f, length_in_steps(n.len, s, len));
            draw_note(g, r, tc, n, s == sel_, play, tv.mute, false);
        }
        if (ov_.on) {
            const Edit& e = ov_.e;
            const Rect r = note_rect(ge, e.step, ov_.was.micro, e.note, e.len, len, T.roll_min_w);
            NoteData nd = ov_.was;
            nd.note = e.note;
            nd.len = e.len;
            nd.vel = e.vel;
            draw_note(g, r, tc, nd, true, false, tv.mute, true);
        }
        nvgRestore(vg);
    }

    // One note: a flat block in the track's ID colour, its name inside when there is room; a hatch
    // under 100 % chance, hollow when the track is muted, the hand's crop marks and a handle bar when
    // selected, an ink block while it plays.
    void draw_note(Gfx& g, const Rect& r, NVGcolor tc, const NoteData& n, bool sel, bool play, bool muted, bool ghost) const {
        const float in = 1;
        const Rect b{r.x + in, r.y + in + 1, r.w - 2 * in, r.h - 2 * in - 2};
        NVGcolor fill = play ? hex(T.invert) : tc;
        if (ghost) fill = scale_alpha(fill, .85f);
        if (muted && !play) g.frame(b.x, b.y, b.w, b.h, T.rule_w * 2, scale_alpha(tc, .7f));
        else g.rect(b.x, b.y, b.w, b.h, fill);
        if (n.prob < 100 && !muted) g.hatch(b.x, b.y, b.w, b.h, hex(T.ink, .55f));
        const NVGcolor on = play ? hex(T.ink) : hex(T.ink);
        // The same diamond as STEP: a sound lock survives after the hand lets go.
        // Keep it independent of the pitch label, also at the narrowest zoom.
        if (n.locked && b.w >= 8 && b.h >= 8) {
            const float cx = b.x + 5, cy = b.y + 5, d = 3;
            nvgBeginPath(g.vg);
            nvgMoveTo(g.vg, cx, cy - d); nvgLineTo(g.vg, cx + d, cy);
            nvgLineTo(g.vg, cx, cy + d); nvgLineTo(g.vg, cx - d, cy);
            nvgClosePath(g.vg);
            nvgFillColor(g.vg, muted && !play ? tc : on);
            nvgFill(g.vg);
        }
        if (b.w >= 44 && !(muted && !play)) {
            char nm[16];
            note_name(nm, sizeof nm, n.note);
            const float inset = n.locked ? 12.f : 6.f;
            g.text_fit(b.x + inset, b.cy() + T.fs14 * T.cap_h * .5f, b.w - inset - 6, kSansBold, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, on, nm);
        }
        if (sel) {
            g.hand(b.x, b.y, b.w, b.h, 1.f);
            if (b.w >= T.roll_handle * 1.5f) g.rect(b.r() - 5, b.y + 4, 3, b.h - 8, muted ? hex(T.light) : hex(T.ink));
        }
    }

    void draw_lane(Frame& f, const Geo& ge, NVGcolor tc, int len) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float U = T.grid_unit, cw = ge.colw();
        g.hrule(rect.x, ge.ly, rect.w);
        g.rect(rect.x, ge.ly + 1, rect.w, ge.lh - 1, hex(T.field));
        g.vrule(ge.gx - 1, ge.ly, ge.lh);
        g.legend(rect.x + 2 * U, ge.ly + ge.lh - U - T.fs_legend * T.cap_h, "VELOCITY");
        for (int v : {127, 64}) {
            const float y = ge.ly + ge.lh - float(v) / 127.f * (ge.lh - 2 * U) - U;
            char nb[8];
            std::snprintf(nb, sizeof nb, "%d", v);
            g.text_cap(rect.x + T.stp_col_x - 10, y - T.fs11 * T.cap_h * .5f, kMono, T.fs11, NVG_ALIGN_RIGHT, hex(T.text3), nb);
            g.rect(ge.gx, Gfx::snap(y), ge.gw, 1, hex(T.rule_faint));
        }
        nvgSave(vg);
        nvgScissor(vg, ge.gx, ge.ly, ge.gw, ge.lh);
        const int s0 = std::max(0, int(std::floor(ge.x0))), s1 = std::min(kTrackSteps, int(std::ceil(ge.x0)) + ge.vis + 1);
        const float bw = std::clamp(cw * .3f, 6.f, 18.f), full = ge.lh - 2 * U;
        auto bar = [&](int s, int vel, bool sel) {
            const float h = float(vel) / 127.f * full, x = ge.step_x(float(s) + .5f) - bw * .5f;
            g.rect(Gfx::snap(x), ge.ly + ge.lh - U - h, bw, h, sel ? hex(T.invert) : tc);
            g.rect(Gfx::snap(x - 1), ge.ly + ge.lh - U - h - 1, bw + 2, 2, sel ? hex(T.invert) : tc);
        };
        for (int s = s0; s < s1 && s < len; ++s) {
            if (ov_.on && s == ov_.from) continue;
            const NoteData n = read_note(m, t, s);
            if (n.on) bar(s, n.vel, s == sel_);
        }
        if (ov_.on) bar(ov_.e.step, ov_.e.vel, true);
        nvgRestore(vg);
    }

    void draw_band(Frame& f, const Geo& ge, NVGcolor tc, int len) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float U = T.grid_unit, x0 = rect.x, y0 = rect.b() - T.stp_band_h, cy = y0 + T.stp_band_head, ch = rect.b() - cy;
        const float cw = rect.w / 8, ly = y0 + (T.stp_band_head - T.fs_legend * T.cap_h) * .5f;
        g.rect(x0, y0, rect.w, rect.b() - y0, hex(T.bg));
        g.hrule(x0, y0, rect.w);
        g.hrule(x0, cy, rect.w, hex(T.rule_faint));
        NoteData n;
        Edit e;
        if (sel_ >= 0) {
            n = read_note(m, t, sel_);
            if (ov_.on && ov_.from == sel_) { n.note = ov_.e.note; n.len = ov_.e.len; n.vel = ov_.e.vel; }
            e = edit_of(n, ov_.on && ov_.from == sel_ ? ov_.e.step : sel_);
            if (!n.on && ov_.on) n = ov_.was;
        }
        const bool has = sel_ >= 0 && (n.on || ov_.on);
        char txt[48];
        if (has) {
            std::snprintf(txt, sizeof txt, "SELECTED NOTE \xC2\xB7 STEP %02d", e.step + 1);
            g.legend(x0 + 2 * U, ly, txt, hex(T.text2));
            g.legend(rect.r() - 2 * U, ly, "DRAG A FIELD", hex(T.text3), NVG_ALIGN_RIGHT);
        } else {
            g.legend(x0 + 2 * U, ly, "NO NOTE SELECTED", hex(T.text3));
        }
        for (int i = 0; i < 8; ++i) {
            const float x = x0 + float(i) * cw;
            if (i && (has || i < 6)) g.vrule(x, cy, ch);   // the hint runs on over the empty cells
            const float lx = x + 2 * U, rx = x + cw - 2 * U;
            const bool drag = [&] { for (const Gest& gs : gest_) if (gs.kind == Gest::FieldDrag && int(gs.field) == i) return true; return false; }();
            if (drag) g.reversed(x + 1, cy + 1, cw - 1, ch - 1);
            const NVGcolor ink = Gfx::rev_ink(hex(T.text), drag), ink2 = Gfx::rev_ink(hex(T.text2), drag), ink3 = Gfx::rev_ink(hex(T.text3), drag);
            if (i >= kFields) {
                if (i == 7) {   // DELETE: red, only with a note selected
                    const Rect k = key_rect(Key::Delete);
                    if (has) key_cap(g, k.inset(U, U), "DELETE", false, true);
                } else if (i == 5 && !has) {
                    const char* hint[2] = {"Tap the grid to add a note", "Drag a note to move it, its right end for length"};
                    for (int k = 0; k < 2; ++k) g.text_cap(lx, cy + U + 1 + float(k) * (3 * U - 2), kSans, T.fs15, NVG_ALIGN_LEFT, hex(T.text2), hint[k]);
                }
                continue;
            }
            static const char* const kNames[kFields] = {"PITCH", "STEP", "LENGTH", "VELOCITY", "MICRO"};
            g.legend(lx, cy + U, kNames[i], drag ? ink : hex(T.text3));
            if (!has) { g.legend(lx, cy + 3 * U, "\xE2\x80\x94", hex(T.faint)); continue; }
            char val[16] = "", unit[8] = "";
            float sv = 0;
            bool bip = false;
            switch (Field(i)) {
                case Field::Pitch: note_name(val, sizeof val, e.note); sv = float(e.note) / 127.f; break;
                case Field::Step: std::snprintf(val, sizeof val, "%02d", e.step + 1); sv = len > 1 ? float(e.step) / float(len - 1) : 0.f; break;
                case Field::Length: {
                    char lt[16];
                    step_length_text(lt, sizeof lt, e.len);
                    if (const char* sp = std::strchr(lt, ' ')) { std::snprintf(val, sizeof val, "%.*s", int(sp - lt), lt); std::snprintf(unit, sizeof unit, "%s", sp + 1); }
                    else std::snprintf(val, sizeof val, "%s", lt);
                    sv = float(e.len) / float(kLengthMax);
                    break;
                }
                case Field::Velocity: std::snprintf(val, sizeof val, "%d", e.vel); sv = float(e.vel) / 127.f; break;
                default:
                    std::snprintf(val, sizeof val, "%+d", n.micro);
                    if (!n.micro) std::snprintf(val, sizeof val, "0");
                    std::snprintf(unit, sizeof unit, "/24");
                    sv = .5f + float(n.micro) / float(2 * kMicroMax);
                    bip = true;
                    break;
            }
            const float vb = cy + 2 * U + 4 + T.fs26 * T.cap_h;
            const float vw = std::min(g.measure(kMonoBold, T.fs26, val), rx - lx - (unit[0] ? 3 * U : 0));
            g.text_fit(lx, vb, rx - lx - (unit[0] ? 3 * U : 0), kMonoBold, T.fs26, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, val);
            if (unit[0]) g.text(lx + vw + 3, vb, kSans, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2, unit);
            Gfx::Scale sc;
            sc.value = sv;
            sc.bipolar = bip;
            sc.ink = ink;
            sc.dim = ink3;
            g.scale(lx, rect.b() - U, rx - lx, sc);
            if (drag) g.hand(x + 1, cy + 1, cw - 1, ch - 1, 1.f, -2.f, U, hex(T.ink));
        }
        (void)ge;
        (void)tc;
    }

    // ---- state ---------------------------------------------------------------------------------

    bool up_ = false;
    int zoom_ = kZoomDefault;
    float x0_ = 0;
    int top_ = 72;
    bool follow_ = true;
    int sel_ = -1;                 // the selected note's step, -1 none
    double sel_grace_ = 0;         // until then a selection with no note in the view yet stays
    int seen_track_ = -1, seen_pattern_ = -1;
    PerPointer<Gest> gest_;
    // The note as a gesture has it, drawn in place of the engine's until the engine's view has it.
    struct Override {
        bool on = false, pending = false;
        int from = -1;
        Edit e;
        NoteData was;
        double t = 0;
    } ov_;
};

}  // namespace

Widget* make_roll(Widget& parent) { return parent.add<RollView>(); }

}  // namespace kern::ui
