// KERN UI: the CAPTURE page (RS3, IL3; docs/concept/22-resample.md, 31-input-looper.md). MASTER's second page,
// opened by SHIFT + MASTER on the panel (SurfaceView.knob_page 11, RESAMPLE's latched page) and by the
// CAPTURE tab of the MASTER view, takes the place of the MASTER view's performance cells; the master
// column stays. Left RESAMPLE, right the INPUT LOOPER.
//
// RESAMPLE: the take's state (READY, ARMED amber, REC in the red lamp with the bars done on an
// engraved run, SAVING), SOURCE (MASTER, INPUT, or a track: the arrows step it), LENGTH, START, the
// input's peak on a dB scale, and TAKE / DROP. The take goes to the selected track (a SAMPLER, LOOP or
// GRAIN track: RESAMPLE says so by a toast if it is another).
//
// INPUT LOOPER: the state, the loop's length and the pass as a ruled field of bar lines with the
// playhead and one stripe a layer (the layers heard in ink, the room left as a faint outline, the layer
// being recorded in the red hatch), LOOP IN with the label of what a press does now, UNDO, REDO, CLEAR,
// MUTE, EXPORT, and LENGTH, MONITOR and LEVEL. What the layers hold is not published (a waveform would
// need a peaks view: IL3's open item), so a stripe is whole.
//
// The grammar of the panel look: armed = amber, record = the vermilion lamp (the one red), a muted loop
// or a held command the hand's crop marks; engaged cells reversed. Touch is what the pads and Q-Links
// send: Cmd::Resample, ResampleSet, InLooper, InLooperSet.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "core/machines.hpp"
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

inline NVGcolor ink(float a = 1.f) { return hex(T.text, a); }
inline NVGcolor ink2(float a = 1.f) { return hex(T.text2, a); }
inline NVGcolor ink3(float a = 1.f) { return hex(T.text3, a); }
inline NVGcolor ink4(float a = 1.f) { return hex(T.faint, a); }
inline NVGcolor amber() { return hex(T.queue); }
inline NVGcolor red() { return hex(T.rec); }

// What a control is: the hit id of every touchable cell.
enum Hit : int {
    kNone = -1,
    kRsSource = 0,    // + 0..2: MASTER, INPUT, TRACK (3: the track's - and 4: +)
    kRsLength = 10,   // + index into kResampleBars
    kRsStart = 20,    // + 0..2
    kRsTake = 30, kRsDrop = 31, kRsFreeze = 32, kRsDest = 33,
    kLpPress = 40, kLpUndo, kLpRedo, kLpClear, kLpMute, kLpExport,
    kLpLength = 50,   // + index
    kLpMonitor = 60,  // + 0..2
    kLpLevel = 70,
};

class CaptureView : public Widget {
public:
    bool hittable() const override { return true; }

    static float U() { return T.grid_unit; }
    float head() const { return T.snd_head_h; }
    float half() const { return rect.w * .5f; }
    Rect left() const { return {rect.x, rect.y + head(), half(), rect.h - head()}; }
    Rect right() const { return {rect.x + half(), rect.y + head(), half(), rect.h - head()}; }
    Rect tab() const { return {rect.r() - 2 * T.touch_primary - 2 * U(), rect.y, 2 * T.touch_primary + 2 * U(), head()}; }
    // A settings row: a legend column and the cells.
    float row_h() const { return 7 * U(); }
    float legend_w() const { return 11 * U(); }
    Rect cell(const Rect& panel, float y, int i, int n, float x0 = -1.f) const {
        const float x = x0 < 0 ? panel.x + legend_w() : x0, w = (panel.r() - x - 2 * U()) / float(n);
        return {x + w * float(i), y, w, row_h()};
    }

    // RESAMPLE's rows (y from the panel's top).
    float rs_state_y(const Rect& p) const { return p.y; }
    float rs_row_y(const Rect& p, int r) const { return p.y + 20 * U() + float(r) * row_h(); }
    Rect rs_meter(const Rect& p) const { return {p.x + legend_w(), rs_row_y(p, 3) + 2 * U(), p.w - legend_w() - 3 * U(), 3 * U()}; }
    Rect rs_take(const Rect& p) const { return {p.x + 2 * U(), rs_row_y(p, 4) + 3 * U(), (p.w - 6 * U()) * .66f, 8 * U()}; }
    Rect rs_drop(const Rect& p) const { const Rect t = rs_take(p); return {t.r() + 2 * U(), t.y, p.r() - 2 * U() - t.r() - 2 * U(), t.h}; }
    Rect rs_dest(const Rect& p) const {
        const auto t = rs_take(p);
        return {t.x, t.b() + U(), .36f * p.w, 7 * U()};
    }
    Rect rs_freeze(const Rect& p) const { const Rect t = rs_take(p); return {t.x, t.b() + 9 * U(), p.w * .34f, t.h}; }

    // The looper's rows.
    Rect lp_field(const Rect& p) const { return {p.x + 2 * U(), p.y + 16 * U(), p.w - 4 * U(), 20 * U()}; }
    Rect lp_ctl(const Rect& p, int k) const {   // six cells in two rows of three
        const float w = (p.w - 4 * U()) / 3.f, y = p.y + 38 * U() + float(k / 3) * 8 * U();
        return {p.x + 2 * U() + w * float(k % 3), y, w, 8 * U()};
    }
    float lp_row_y(const Rect& p, int r) const { return p.y + 55 * U() + float(r) * row_h(); }
    Rect lp_level(const Rect& p) const { return {p.x + legend_w(), lp_row_y(p, 2) + 2 * U(), p.w - legend_w() - 9 * U(), 3 * U()}; }

    void update(Frame& f) override {
        const EngineView& v = f.m.ev;
        if (v.rs_state == 1 || v.rs_state == 2 || v.il_state ||
            v.freeze_state == kFreezeArmed || v.freeze_state == kFreezeCapturing) f.keep_alive();
        if (drag_ == kLpLevel) f.keep_alive();
    }

    // ------------------------------------------------------------------------------------------ drawing
    void seg(Gfx& g, const Rect& r, const char* s, bool on, bool dim = false, bool amber_on = false) {
        if (on && amber_on) g.pending(r.x + 1, r.y + 1, r.w - 2, r.h - 2);
        else if (on) g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1);
        g.vrule(r.x, r.y + 1, r.h - 2, hex(T.rule_faint));
        g.text_cap(r.cx(), r.cy() - T.fs17 * T.cap_h * .5f, kSansBold, T.fs17, NVG_ALIGN_CENTER,
                   on && !amber_on ? hex(T.ink) : on ? amber() : dim ? ink4() : ink(), s);
    }
    void row_legend(Gfx& g, const Rect& p, float y, const char* s) {
        g.hrule(p.x, y, p.w, hex(T.rule_faint));
        g.legend(p.x + 2 * U(), y + (row_h() - T.fs_legend * T.cap_h) * .5f, s, ink3());
    }

    void draw(Frame& f) override {
        Gfx& g = f.g;
        const Model& m = f.m;
        const EngineView& v = m.ev;
        const float u = U();
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg));
        g.legend(rect.x + 2 * u, rect.y + u, "CAPTURE  \xC2\xB7  RESAMPLE AND THE INPUT LOOPER", ink3());
        {
            const Rect t = tab();
            g.ruled_cell(t.x, t.y, t.w, t.h);
            g.legend(t.cx(), t.cy() - T.fs_legend * T.cap_h * .5f, "PERFORMANCE", ink2(), NVG_ALIGN_CENTER);
        }
        g.hrule(rect.x, rect.y + head() - 1, rect.w);
        draw_resample(f, left());
        g.vrule(rect.x + half(), rect.y + head(), rect.h - head(), hex(T.rule));
        draw_looper(f, right());
        (void)m; (void)v;
    }

    void draw_resample(Frame& f, const Rect& p) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const EngineView& v = m.ev;
        const float u = U();
        g.legend(p.x + 2 * u, p.y + u, "RESAMPLE", ink2());
        g.legend(p.r() - 2 * u, p.y + u, "A TAKE INTO A SAMPLE", ink3(), NVG_ALIGN_RIGHT);
        // The state.
        const int st = v.rs_state;   // 0 idle, 1 armed, 2 recording, 3 saving
        const bool active = st != 0, snapshot = active && v.version >= 76;
        const bool loop = snapshot && (v.rs_take_flags & kResampleTakeLoop) != 0;
        const bool ending = snapshot && (v.rs_take_flags & kResampleTakeEnding) != 0;
        const int source = snapshot ? v.rs_take_source : v.rs_source;
        const int start = snapshot ? v.rs_take_start : v.rs_start;
        const int length = snapshot ? v.rs_take_length : v.rs_length;
        const bool grid = snapshot ? (v.rs_take_flags & kResampleTakeGrid) != 0 : start == kResampleBar;
        const float y0 = p.y + 4 * u;
        const char* word = st == 1 ? "ARMED" : st == 2 ? "REC" : st == 3 ? "SAVING" : "READY";
        const NVGcolor wc = st == 1 ? amber() : st == 2 ? red() : ink();
        if (st == 2) g.rec_lamp(p.x + 4 * u, y0 + 4 * u, true, 1.f);
        else if (st == 1) g.pending(p.x + 2 * u, y0 + 2 * u, 4 * u, 4 * u, .8f);
        g.text_cap(p.x + 8 * u, y0 + u, kSansBold, T.fs52, NVG_ALIGN_LEFT, wc, word);
        char sub[96];
        const int bars = loop ? 0 : kResampleBars[std::clamp<int>(length, 0, kResampleLengths - 1)];
        if (st == 2) {
            if (loop) std::snprintf(sub, sizeof sub, "EXPORTING ONE LOOP CYCLE");
            else if (ending) std::snprintf(sub, sizeof sub, "%.1f BARS  \xC2\xB7  ENDING AT BAR LINE", double(v.rs_bars_done));
            else if (bars) std::snprintf(sub, sizeof sub, "%.1f OF %d BARS  \xC2\xB7  RS-%03d", double(v.rs_bars_done), bars, v.rs_number);
            else std::snprintf(sub, sizeof sub, "%.1f BARS  \xC2\xB7  FREE LENGTH", double(v.rs_bars_done));
        } else if (st == 1) {
            const char* when = loop ? "STARTS AT THE LOOP BOUNDARY" : start == kResampleBar ?
                               (v.playing ? "STARTS AT THE NEXT BAR LINE" : "STARTS WITH PLAY") :
                               start == kResampleNow ? "STARTS NOW" : "STARTS WHEN THE SIGNAL PASSES -36 dBFS";
            std::snprintf(sub, sizeof sub, "%s", when);
        } else if (st == 3) {
            std::snprintf(sub, sizeof sub, "WRITING TAKE RS-%03d TO THE CARD", v.rs_number);
        } else {
            std::snprintf(sub, sizeof sub, "LAST: RS-%03d  \xC2\xB7  TAKE ARMS A NEW ONE", v.rs_number);
        }
        g.text_cap(p.x + 8 * u, y0 + 10 * u, kSansBold, T.fs16, NVG_ALIGN_LEFT, st ? ink2() : ink3(), sub);
        if (st == 2 && bars && !ending) {   // the take on an engraved run
            const float x = p.x + 2 * u, w = p.w - 4 * u, y = y0 + 14 * u;
            g.rect(x, y, w, T.rule_w, ink4());
            for (int b = 0; b <= bars; ++b) g.rect(Gfx::snap(x + w * float(b) / float(bars)), y - (b % 4 == 0 ? u : u * .5f), T.rule_w, b % 4 == 0 ? u : u * .5f, ink3());
            g.rect(x, y - 2, w * std::clamp(v.rs_bars_done / float(bars), 0.f, 1.f), 5, red());
        }
        if (active) {
            char src[24], limits[48];
            if (loop) std::snprintf(src, sizeof src, "LOOPER");
            else if (source < kResampleTrack0) std::snprintf(src, sizeof src, "%s", source == kResampleInput ? "INPUT 1/2" : "MASTER");
            else std::snprintf(src, sizeof src, "TRACK %d", source - kResampleTrack0 + 1);
            if (loop) std::snprintf(limits, sizeof limits, "ONE CYCLE");
            else if (bars) std::snprintf(limits, sizeof limits, "%s  \xC2\xB7  %d BAR%s",
                                         resample_start_name(start), bars, bars == 1 ? "" : "S");
            else std::snprintf(limits, sizeof limits, "%s  \xC2\xB7  FREE", resample_start_name(start));
            g.legend(p.r() - 2 * u, y0 + u, src, ink2(), NVG_ALIGN_RIGHT);
            g.legend(p.r() - 2 * u, y0 + 4 * u, limits, ink3(), NVG_ALIGN_RIGHT);
            if (v.rs_dropped) g.legend(p.r() - 2 * u, y0 + 7 * u, "FRAMES LOST", red(), NVG_ALIGN_RIGHT);
        }
        // SOURCE.
        const float ry0 = rs_row_y(p, 0);
        row_legend(g, p, ry0, active ? "NEXT SOURCE" : "SOURCE");
        {
            const bool trk = v.rs_source >= kResampleTrack0;
            const Rect a = cell(p, ry0, 0, 3), b = cell(p, ry0, 1, 3), c = cell(p, ry0, 2, 3);
            seg(g, a, "MASTER", v.rs_source == kResampleMaster);
            seg(g, b, v.rs_input ? "INPUT" : "NO INPUT", v.rs_source == kResampleInput, !v.rs_input);
            char tb[32];
            const int t = v.rs_source - kResampleTrack0;
            std::snprintf(tb, sizeof tb, trk ? "TRACK %d" : "TRACK", t + 1);
            seg(g, c, tb, trk);
            if (trk) {   // the arrows
                const float hw = u * .5f;
                nvgBeginPath(g.vg);
                nvgMoveTo(g.vg, c.x + 2 * u + hw, c.cy() - hw); nvgLineTo(g.vg, c.x + 2 * u + hw, c.cy() + hw); nvgLineTo(g.vg, c.x + 2 * u - hw, c.cy());
                nvgMoveTo(g.vg, c.r() - 2 * u - hw, c.cy() - hw); nvgLineTo(g.vg, c.r() - 2 * u - hw, c.cy() + hw); nvgLineTo(g.vg, c.r() - 2 * u + hw, c.cy());
                nvgFillColor(g.vg, hex(T.ink));
                nvgFill(g.vg);
            }
        }
        // LENGTH and START.
        row_legend(g, p, rs_row_y(p, 1), active ? "NEXT LENGTH" : "LENGTH");
        for (int i = 0; i < kResampleLengths; ++i) {
            char nb[8];
            std::snprintf(nb, sizeof nb, i ? "%d" : "FREE", kResampleBars[i]);
            seg(g, cell(p, rs_row_y(p, 1), i, kResampleLengths), nb, v.rs_length == i);
        }
        row_legend(g, p, rs_row_y(p, 2), active ? "NEXT START" : "START");
        static const char* const kStart[kResampleStarts] = {"BAR LINE", "NOW", "LEVEL"};
        for (int i = 0; i < kResampleStarts; ++i) seg(g, cell(p, rs_row_y(p, 2), i, kResampleStarts), kStart[i], v.rs_start == i);
        // The input's peak on a dB scale.
        {
            row_legend(g, p, rs_row_y(p, 3), "INPUT");
            const Rect mr = rs_meter(p);
            g.rect(mr.x, mr.y, mr.w, mr.h, hex(T.field));
            const float pk = std::clamp(v.rs_input ? v.rs_in_peak : 0.f, 0.f, 1.f);
            const float db = pk > 1e-4f ? 20.f * std::log10(pk) : -60.f;
            auto xpos = [&](float d) { return mr.x + mr.w * std::clamp((d + 48.f) / 48.f, 0.f, 1.f); };
            if (db > -48.f) g.rect(mr.x, mr.y, xpos(db) - mr.x, mr.h, hex(db > -3.f ? T.text : T.text2));
            for (const float d : {-48.f, -36.f, -24.f, -12.f, -6.f, 0.f}) {
                g.rect(Gfx::snap(xpos(d)), mr.b() + 2, T.rule_w, 4, ink3());
                char tx[8];
                std::snprintf(tx, sizeof tx, "%d", int(d));
                g.text_cap(xpos(d), mr.b() + 8, kMono, T.fs9, NVG_ALIGN_CENTER, ink3(), tx);
            }
            if (!v.rs_input) g.legend(mr.cx(), mr.y + (mr.h - T.fs_legend * T.cap_h) * .5f, "THE DEVICE HAS NO AUDIO INPUT", ink4(), NVG_ALIGN_CENTER);
        }
        // TAKE and DROP, and where the take goes.
        {
            g.hrule(p.x, rs_row_y(p, 4), p.w, hex(T.rule_faint));
            const Rect t = rs_take(p), d = rs_drop(p);
            const char* tl = st == 0 ? "TAKE" : st == 1 ? "CANCEL" : st == 3 ? "SAVING" :
                             grid && !ending && v.playing ? "END AT THE BAR LINE" : "STOP NOW";
            const bool lit = st == 2;
            if (lit) g.reversed(t.x, t.y, t.w, t.h); else g.ruled_cell(t.x, t.y, t.w, t.h);
            if (st == 2) g.rec_lamp(t.x + 3 * u, t.cy(), true, 1.f);
            g.text_cap(t.cx(), t.cy() - T.fs22 * T.cap_h * .5f, kSansBold, T.fs22, NVG_ALIGN_CENTER, lit ? hex(T.ink) : st == 1 ? amber() : ink(), tl);
            g.ruled_cell(d.x, d.y, d.w, d.h);
            char label[32];
            std::snprintf(label, sizeof label, "T%02d > INST", int(v.selected_track) + 1);
            g.text_fit(d.cx(), d.cy(), d.w - 8, kSansBold, T.fs17, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                       st == 3 ? ink4() : ink2(), st ? "DROP" : label);
            const int tr = active ? v.rs_track : v.selected_track;
            const bool valid_track = tr < v.track_count && tr < kMaxTracks;
            const MachineId machine = valid_track ? MachineId(v.tracks[tr].machine) : MachineId::Count;
            const auto target = rs_dest(p);
            const bool assign = v.rs_destination == kTakeAssign;
            seg(g, target, v.rs_file_only ? "FILE ONLY" : "AUTO ASSIGN", v.rs_file_only, active);
            char dest[64];
            if (assign) std::snprintf(dest, sizeof dest, "TO T%02d %.14s", tr + 1, valid_track ? v.tracks[tr].name : "");
            else std::snprintf(dest, sizeof dest, "%s", v.rs_destination == kTakeMulti ? "MULTI SAFE / FILE ONLY" :
                v.rs_destination == kTakeRackFull ? "RACK FULL / FILE ONLY" :
                v.rs_destination == kTakeChanged ? "CHANGED / FILE ONLY" :
                v.rs_destination == kTakeNoSamples ? "NO SAMPLE SLOT / FILE ONLY" : "WAV ONLY");
            g.legend(target.r() + u, target.y + u, dest, assign ? ink2() : amber());
            g.legend(target.r() + u, target.y + 4 * u, assign ?
                (machine == MachineId::Rack ? "FIRST EMPTY PAD" : "ONE ZONE + WAV") : "SAMPLES / RESAMPLE", ink3());
        }
        if (down_ == kRsTake) { const Rect t = rs_take(p); g.hand(t.x, t.y, t.w, t.h, 1.f, -2, T.hand_arm, hex(T.light)); }
        const Rect bz = rs_freeze(p);
        const bool frozen = v.freeze_state == kFreezePlaying;
        const bool pending = v.freeze_state == kFreezeArmed || v.freeze_state == kFreezeCapturing;
        if (frozen) g.reversed(bz.x, bz.y, bz.w, bz.h);
        else g.ruled_cell(bz.x, bz.y, bz.w, bz.h);
        if (pending) g.pending(bz.x + 1, bz.y + 1, bz.w - 2, bz.h - 2);
        g.text_fit(bz.cx(), bz.cy() + T.fs17 * T.cap_h * .5f, bz.w - 4 * u, kSansBold, T.fs17,
                   NVG_ALIGN_CENTER | NVG_ALIGN_BASELINE, frozen ? hex(T.ink) : pending ? amber() : ink(),
                   frozen ? "UNFREEZE" : pending ? "CANCEL FREEZE" : "FREEZE");
        if (down_ == kRsFreeze) g.hand(bz.x, bz.y, bz.w, bz.h, 1.f, -2, T.hand_arm, hex(T.light));
        char freeze_text[64];
        if (frozen || pending) {
            const char* action = frozen ? "FROZEN" : v.freeze_state == kFreezeArmed ? "WAITING FOR CYCLE" : "CAPTURING CYCLE";
            const int pat = v.freeze_pattern;
            std::snprintf(freeze_text, sizeof freeze_text, "T%02d  %c%d  \xC2\xB7  %s",
                          int(v.freeze_track) + 1, 'A' + pat / 8, 1 + pat % 8, action);
        } else {
            std::snprintf(freeze_text, sizeof freeze_text, "T%02d  \xC2\xB7  CURRENT PATTERN", int(v.selected_track) + 1);
        }
        g.legend(bz.r() + 2 * u, bz.y + u, freeze_text, pending ? amber() : ink2());
        g.legend(bz.r() + 2 * u, bz.y + 4 * u, "SESSION ONLY", ink3());
    }

    void draw_looper(Frame& f, const Rect& p) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const EngineView& v = m.ev;
        const float u = U();
        g.legend(p.x + 2 * u, p.y + u, "INPUT LOOPER", ink2());
        const bool direct = (v.input_monitor_status & kInputMonitorLooperLive) != 0;
        const bool paused = (v.input_monitor_status & kInputMonitorLooperPaused) != 0;
        const char* monitor = direct ? (v.input_monitor_enabled ? "BOTH INPUT ROUTES LIVE" : "LOOPER DIRECT IS LIVE")
                                     : paused ? "DIRECT PAUSED \xC2\xB7 SELECT MONITOR TO REARM"
                                              : v.input_monitor_enabled ? "MIXER INPUT MONITOR IS LIVE" : "INPUTS 1-2, A LAYER A CYCLE";
        g.legend(p.r() - 2 * u, p.y + u, monitor, direct || paused || v.input_monitor_enabled ? amber() : ink3(), NVG_ALIGN_RIGHT);
        const int st = v.il_state;   // 0 idle, 1 armed, 2 recording, 3 playing, 4 overdubbing
        const bool muted = v.il_flags & kInLoopFlagMuted, waiting = v.il_flags & kInLoopFlagWaiting, grid = v.il_flags & kInLoopFlagGrid;
        const char* word = st == 1 ? "ARMED" : st == 2 ? "REC" : st == 3 ? (waiting ? "WAITING" : muted ? "MUTED" : "PLAYING") : st == 4 ? "OVERDUB" : "IDLE";
        const NVGcolor wc = st == 1 || waiting ? amber() : st == 2 || st == 4 ? red() : st == 3 && !muted ? ink() : ink3();
        const float y0 = p.y + 4 * u;
        if (st == 2 || st == 4) g.rec_lamp(p.x + 4 * u, y0 + 4 * u, true, 1.f);
        else if (st == 1) g.pending(p.x + 2 * u, y0 + 2 * u, 4 * u, 4 * u, .8f);
        g.text_cap(p.x + 8 * u, y0 + u, kSansBold, T.fs52, NVG_ALIGN_LEFT, wc, word);
        char sub[96];
        if (v.il_flags & kInLoopFlagNoInput) std::snprintf(sub, sizeof sub, "THE DEVICE HAS NO AUDIO INPUT");
        else if (v.il_flags & kInLoopFlagNoMem) std::snprintf(sub, sizeof sub, "NO MEMORY FOR THE LOOP");
        else if (st == 0) std::snprintf(sub, sizeof sub, "LOOP IN ARMS A PASS");
        else if (st == 1) std::snprintf(sub, sizeof sub, "%s", v.rs_start == kResampleBar ? "STARTS AT THE NEXT BAR LINE" : v.rs_start == kResampleNow ? "STARTS NOW" : "STARTS ON THE SIGNAL");
        else if (st == 2) std::snprintf(sub, sizeof sub, "%.1f S  \xC2\xB7  %s", double(v.il_seconds), v.il_bars || kResampleBars[std::clamp<int>(v.il_length, 0, kResampleLengths - 1)] ? "ENDS ON ITS BARS" : "LOOP IN ENDS THE PASS");
        else std::snprintf(sub, sizeof sub, "%s%d BAR%s  \xC2\xB7  %.1f S  \xC2\xB7  L%d OF %d", grid ? "" : "FREE  \xC2\xB7  ", v.il_bars ? v.il_bars : 0, v.il_bars == 1 ? "" : "S", double(v.il_seconds), v.il_layers, v.il_max_layers);
        g.text_cap(p.x + 8 * u, y0 + 10 * u, kSansBold, T.fs16, NVG_ALIGN_LEFT, st ? ink2() : ink3(), sub);
        // The field: the loop's length in bars, the playhead, one stripe a layer.
        {
            const Rect r = lp_field(p);
            g.rect(r.x, r.y, r.w, r.h, hex(T.field));
            const int bars = v.il_bars;
            const float x0 = r.x + u, w = r.w - 2 * u;
            const int ticks = bars ? bars : 8;
            for (int b = 0; b <= ticks; ++b) {
                const float x = Gfx::snap(x0 + w * float(b) / float(ticks));
                g.rect(x, r.y, T.rule_w, 2 * u, b % 4 == 0 || b == ticks ? ink3() : ink4());
                if (bars && b < bars) {
                    char nb[8];
                    std::snprintf(nb, sizeof nb, "%d", b + 1);
                    g.text_cap(x + 3, r.y + 2, kMono, T.fs9, NVG_ALIGN_LEFT, ink3(), nb);
                }
            }
            const int rows = std::max<int>(1, st ? v.il_max_layers : 8);
            const float sh = std::min(2.5f * u, (r.h - 4 * u) / float(rows));
            for (int k = 0; k < rows; ++k) {
                const float y = r.y + 3 * u + float(k) * (sh + 2);
                const bool heard = k < v.il_layers, rec_now = st == 4 && k == v.il_layers, first = st == 2 && k == 0;
                if (heard) g.rect(x0, y, w, sh, muted ? ink4() : ink2(.85f));
                else if (rec_now || first) {
                    g.hatch(x0, y, w, sh, red());
                    g.frame(x0, y, w, sh, T.rule_w, red());
                } else {
                    g.frame(x0, y, w, sh, T.rule_w, ink4(.6f));
                }
            }
            if (st >= 3) {
                const float x = Gfx::snap(x0 + w * std::clamp(v.il_pos, 0.f, 1.f));
                g.rect(x, r.y, T.rule_heavy, r.h, hex(T.text));
            } else if (st == 2) {   // the first pass: a growing run
                const int bars_set = kResampleBars[std::clamp<int>(v.il_length, 0, kResampleLengths - 1)];
                if (bars_set) g.rect(x0, r.b() - u, w * std::clamp(v.il_seconds / (float(bars_set) * 60.f / std::max(20.f, v.bpm) * 4.f), 0.f, 1.f), u * .5f, red());
            }
            (void)vg;
        }
        // The controls: LOOP IN, UNDO, REDO, CLEAR, MUTE, EXPORT.
        {
            const char* lp = st == 0 ? "LOOP IN" : st == 1 ? "CANCEL" : st == 2 ? "END PASS" : st == 3 ? "OVERDUB" : "LAYER OUT";
            const bool lp_on = st == 2 || st == 4;
            const bool can_undo = v.il_layers > 0 || st == 4, can_redo = v.il_flags & kInLoopFlagRedo, loop = v.il_layers > 0 || st >= 3;
            struct C { const char* label; bool on, can; NVGcolor c; };
            const C cs[6] = {{lp, lp_on, true, st == 1 ? amber() : ink()}, {"UNDO", false, can_undo, ink()}, {"REDO", false, can_redo, ink()},
                             {"CLEAR", false, loop || st, hex(T.rec)}, {"MUTE", muted, loop, ink()},
                             {(v.il_flags & kInLoopFlagExport) ? "EXPORTING" : "EXPORT", (v.il_flags & kInLoopFlagExport) != 0, loop, ink()}};
            for (int k = 0; k < 6; ++k) {
                const Rect c = lp_ctl(p, k);
                if (cs[k].on) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1); else g.ruled_cell(c.x, c.y, c.w, c.h);
                if (k == 0 && lp_on) g.rec_lamp(c.x + 2 * u, c.cy(), true, 1.f);
                if (k == 0 && st == 1) g.pending(c.x + 1, c.y + 1, c.w - 2, c.h - 2);
                g.text_cap(c.cx(), c.cy() - T.fs22 * T.cap_h * .5f, kSansBold, T.fs22, NVG_ALIGN_CENTER,
                           cs[k].on ? hex(T.ink) : cs[k].can ? (k == 3 ? red() : cs[k].c) : ink4(), cs[k].label);
                if (down_ == kLpPress + k) g.hand(c.x + 1, c.y + 1, c.w - 2, c.h - 2, 1.f, -2, T.hand_arm, hex(T.light));
            }
        }
        // LENGTH, MONITOR, LEVEL.
        row_legend(g, p, lp_row_y(p, 0), "LENGTH");
        for (int i = 0; i < kResampleLengths; ++i) {
            char nb[8];
            std::snprintf(nb, sizeof nb, i ? "%d" : "FREE", kResampleBars[i]);
            seg(g, cell(p, lp_row_y(p, 0), i, kResampleLengths), nb, v.il_length == i);
        }
        row_legend(g, p, lp_row_y(p, 1), "DIRECT");
        for (int i = 0; i < kInLoopMonitors; ++i) seg(g, cell(p, lp_row_y(p, 1), i, kInLoopMonitors), inloop_monitor_name(i), v.il_monitor == i);
        row_legend(g, p, lp_row_y(p, 2), "LEVEL");
        {
            const Rect r = lp_level(p);
            Gfx::Scale sc;
            sc.value = float(v.il_level) / 127.f;
            sc.divs = 10;
            sc.major = 5;
            g.scale(r.x, r.cy(), r.w, sc);
            char tx[16];
            std::snprintf(tx, sizeof tx, "%d", v.il_level);
            g.text_cap(p.r() - 2 * u, lp_row_y(p, 2) + (row_h() - T.fs15 * T.cap_h) * .5f, kMonoBold, T.fs15, NVG_ALIGN_RIGHT, ink(), tx);
        }
        g.hrule(p.x, lp_row_y(p, 3), p.w, hex(T.rule_faint));
        g.legend(p.x + 2 * u, lp_row_y(p, 3) + 2 * u, "IN THE PANEL: MASTER PADS 27-29 (SHIFT: EXPORT, REDO)", ink4());
    }

    // -------------------------------------------------------------------------------------------- touch
    int hit(float x, float y) const {
        const Rect l = left(), r = right();
        if (tab().contains(x, y)) return 1000;
        for (int i = 0; i < 3; ++i) if (cell(l, rs_row_y(l, 0), i, 3).contains(x, y)) return kRsSource + i;
        for (int i = 0; i < kResampleLengths; ++i) {
            if (cell(l, rs_row_y(l, 1), i, kResampleLengths).contains(x, y)) return kRsLength + i;
            if (cell(r, lp_row_y(r, 0), i, kResampleLengths).contains(x, y)) return kLpLength + i;
        }
        for (int i = 0; i < kResampleStarts; ++i) if (cell(l, rs_row_y(l, 2), i, kResampleStarts).contains(x, y)) return kRsStart + i;
        if (rs_take(l).contains(x, y)) return kRsTake;
        if (rs_drop(l).contains(x, y)) return kRsDrop;
        if (rs_dest(l).contains(x, y)) return kRsDest;
        if (rs_freeze(l).contains(x, y)) return kRsFreeze;
        for (int k = 0; k < 6; ++k) if (lp_ctl(r, k).contains(x, y)) return kLpPress + k;
        for (int i = 0; i < kInLoopMonitors; ++i) if (cell(r, lp_row_y(r, 1), i, kInLoopMonitors).contains(x, y)) return kLpMonitor + i;
        if (Rect{lp_level(r).x - 2 * U(), lp_row_y(r, 2), lp_level(r).w + 4 * U(), row_h()}.contains(x, y)) return kLpLevel;
        return kNone;
    }
    int level_at(float x) const {
        const Rect r = lp_level(right());
        return int(std::lround(std::clamp((x - r.x) / r.w, 0.f, 1.f) * 127.f));
    }
    bool press(Frame& f, Pointer& p) override {
        down_ = hit(p.x, p.y);
        pressed_track_ = f.m.ev.selected_track;
        pressed_state_ = f.m.ev.rs_state;
        if (down_ == kLpLevel) { drag_ = kLpLevel; f.act.cmd(Cmd::InLooperSet, 0, 0, kInLoopLevel, int16_t(level_at(p.x)), 0); }
        return down_ != kNone;
    }
    void drag(Frame& f, Pointer& p) override {
        if (drag_ == kLpLevel) f.act.cmd(Cmd::InLooperSet, 0, 0, kInLoopLevel, int16_t(level_at(p.x)), 0);
    }
    void release(Frame& f, Pointer& p) override {
        const int h = down_;
        down_ = drag_ = -1;
        if (h == kNone || h == kLpLevel || p.moved || hit(p.x, p.y) != h) return;
        const EngineView& v = f.m.ev;
        const uint8_t sel = v.selected_track;
        if (h == 1000) {   // back to the performance cells: a mode button leaves the latched page
            f.act.button(Control::Master);
            return;
        }
        if (h >= kRsSource && h < kRsSource + 3) {
            if (h == kRsSource) f.act.cmd(Cmd::ResampleSet, 0, 0, kResampleSource, kResampleMaster, 0);
            else if (h == kRsSource + 1) { if (v.rs_input) f.act.cmd(Cmd::ResampleSet, 0, 0, kResampleSource, kResampleInput, 0); }
            else {
                const Rect c = cell(left(), rs_row_y(left(), 0), 2, 3);
                if (v.rs_source < kResampleTrack0) f.act.cmd(Cmd::ResampleSet, 0, 0, kResampleSource, int16_t(kResampleTrack0 + sel), 0);
                else f.act.cmd(Cmd::ResampleSet, 0, 0, kResampleSource, p.x < c.cx() ? -1 : 1, 1);
            }
        } else if (h >= kRsLength && h < kRsLength + kResampleLengths) f.act.cmd(Cmd::ResampleSet, 0, 0, kResampleLength, int16_t(h - kRsLength), 0);
        else if (h >= kRsStart && h < kRsStart + kResampleStarts) f.act.cmd(Cmd::ResampleSet, 0, 0, kResampleStart, int16_t(h - kRsStart), 0);
        else if (h == kRsTake && v.rs_state != 3) f.act.cmd(Cmd::Resample, v.rs_state ? v.rs_track : sel, 0, 0, 1);
        else if (h == kRsDrop && !pressed_state_ && !v.rs_state && sel == pressed_track_)
            f.act.cmd(Cmd::Resample, sel, 0, kResampleInstrument, 1);
        else if (h == kRsDrop && pressed_state_ && (v.rs_state == 1 || v.rs_state == 2)) f.act.cmd(Cmd::Resample, v.rs_track, 0, 0, 2);
        else if (h == kRsDest && !v.rs_state) f.act.cmd(Cmd::ResampleSet, 0, 0, kResampleDestination, !v.rs_file_only, 0);
        else if (h == kRsFreeze) f.act.cmd(Cmd::TrackFreeze, sel, 0, 0, v.freeze_state == kFreezeIdle ? 1 : 0, 0);
        else if (h >= kLpPress && h <= kLpExport) {
            static const int kAct[6] = {kInLoopPress, kInLoopUndo, kInLoopRedo, kInLoopClear, kInLoopMute, kInLoopExport};
            f.act.cmd(Cmd::InLooper, sel, 0, 0, int16_t(kAct[h - kLpPress]), 0);
        } else if (h >= kLpLength && h < kLpLength + kResampleLengths) f.act.cmd(Cmd::InLooperSet, 0, 0, kInLoopLength, int16_t(h - kLpLength), 0);
        else if (h >= kLpMonitor && h < kLpMonitor + kInLoopMonitors) f.act.cmd(Cmd::InLooperSet, 0, 0, kInLoopMonitor, int16_t(h - kLpMonitor), 0);
    }

private:
    int down_ = -1, drag_ = -1, pressed_track_ = -1, pressed_state_ = -1;
};

}  // namespace

Widget* make_capture_view(Widget& parent) { return parent.add<CaptureView>(); }

}  // namespace kern::ui
