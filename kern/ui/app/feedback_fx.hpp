// KERN UI: action receipts. Every action the player takes on the hardware gets a short, visible
// confirmation at the place it affects (ADR-0010: the screen confirms). The engine publishes state,
// not events, so the UI learns what happened by comparing successive views (ReceiptDetector): a
// step that lit is a step entered, a lane that emptied with DELETE held is a clear, a quantized
// mute whose pending bit dropped has landed on the line. The pages draw each receipt at its target
// (fx_* below); a receipt whose target is not on screen becomes a toast in the hardware's words
// ("CLEARED STEP 09", "BASS MUTED AT BAR 25"). Light decays, objects spring, nothing loops: every
// receipt is a closed-form envelope of its age, so a page needs no per-cell state to draw it.
//
// Detection, wording, visibility, the spring envelope and the toast stack are pure (host-tested in
// test_ui_feedback); the fx_* functions draw.
#pragma once
#include <cstddef>
#include <cstdint>
#include "ipc/views.hpp"
#include "ui/app/routing.hpp"
#include "ui/data/model.hpp"
#include "ui/kit/anim.hpp"
#include "ui/kit/gfx.hpp"
#include "ui/kit/widget.hpp"

namespace kern::ui {

// What the player did, as the views show it.
enum class Rx : uint8_t {
    StepOn,        // steps entered (mask) on `track`
    StepOff,       // steps removed (mask)
    StepClear,     // DELETE + step: removed (mask)
    StepCopy,      // COPY: step `a` -> steps `mask` of `track`
    TrackClear,    // the track's steps (mask: what it had) cleared
    TrackCopy,     // COPY: track `a` -> `track` (mask: its steps now)
    PatternCopy,   // pattern `a` -> `b`
    PatternClear,  // pattern `a`
    MuteLand,      // `track` muted (on) / unmuted; `quantized`: it waited for the line; `bar` 1-based
    SoloLand,
    Select,        // `track` selected, `a` the one before
    // Cancels (11 §4 item 6): something that waited for the launch line went away without landing.
    PatternCancel, // queued pattern `a` dropped; `b` plays on
    MuteCancel,    // `track`'s pending mute flip dropped; `on`: what it would have become
    SoloCancel,
    // MUTATE and GEN (20, EngineView v32): a draw (a press, again, an EVOLVE step) or a REVERT changes
    // the candidate's tracks; steps that came and went are StepOn / StepOff, steps that kept their trig
    // and took another velocity or note VaryChange (mask). KEEP leaves the steps as heard: VaryKeep on
    // each track the candidate held (`a`: 1 MUTATE, 2 GEN). The engine's toasts say the words.
    VaryChange,
    VaryKeep,
};
// A cancel is a receipt that always toasts: what did not happen leaves nothing on the pads to see.
inline bool is_cancel(Rx k) { return k == Rx::PatternCancel || k == Rx::MuteCancel || k == Rx::SoloCancel; }

struct Receipt {
    Rx kind = Rx::StepOn;
    uint8_t track = 255;
    uint8_t a = 255, b = 255;
    bool on = false, quantized = false;
    uint64_t mask = 0;         // steps 1-64 (SQ3)
    uint32_t bar = 0;
    double t = -100;   // UI clock when the view showed it
};

// What COPY's source (SurfaceView.copy_source) is in this mode: the control map binds COPY + step
// pad in STEP SEQ, COPY + pattern pad in CLIP, COPY + TRACK SELECT everywhere. In STEP SEQ a track
// source cannot be told from a step source (the view does not say which); the pads light the step
// there too, so the screen does the same until a paste shows it was a track.
enum class CopyKind : uint8_t { None, Step, Track, Pattern };
CopyKind copy_kind(const SurfaceView& sv);

// Compares each new snapshot with the last one. A DELETE or COPY seen up to kModGrace s before the
// change still counts (the surface view and the engine view publish independently).
class ReceiptDetector {
public:
    static constexpr double kModGrace = 0.35;
    // Appends up to n receipts to out; returns how many. The first call only adopts the state.
    int observe(const EngineView& ev, const SurfaceView& sv, double now, Receipt* out, int n);
    void reset() { valid_ = false; }
    // COPY held with a source: what the source is (None when not held).
    CopyKind copy_held(const SurfaceView& sv) const;
    // MUTATE / GEN (20): draws since the candidate that plays began (a press, again, EVOLVE), 0 none.
    int vary_draws(const EngineView& ev) const;

private:
    bool valid_ = false;
    uint32_t seq_ = 0;
    uint8_t pattern_ = 0, track_count_ = 0, selected_ = 0;
    uint8_t queued_ = 255;
    bool playing_ = false, all_stopped_ = false;
    uint32_t project_ = 0;   // hash of the project's name: another project is no edit
    uint64_t used_[2] = {};   // patterns 1-128 (SQ3)
    uint64_t pend_mute_ = 0, pend_solo_ = 0;
    uint64_t trig_[kMaxTracks] = {}, lock_[kMaxTracks] = {}, prob_[kMaxTracks] = {};
    uint8_t len_[kMaxTracks] = {}, mute_[kMaxTracks] = {}, solo_[kMaxTracks] = {};
    double del_t_ = -100, copy_t_ = -100;
    uint8_t copy_src_ = 255;
    CopyKind copy_kind_ = CopyKind::None;
    CopyKind confirmed_ = CopyKind::None;   // a paste showed what the held source is
    // MUTATE / GEN (v32): the candidate as last seen, the draw count before it began, the undo
    // depth (KEEP adds a step, REVERT none), the velocities of every track and the selected track's
    // notes (a draw that keeps a trig can change them).
    uint32_t vary_seq_ = 0, vary_base_ = 0;
    uint8_t vary_kind_ = 0, undo_ = 0;
    uint64_t vary_tracks_ = 0;
    uint8_t vel_[kMaxTracks][kTrackSteps] = {}, note_[kTrackSteps] = {};
};

// "Pattern A1 copied to A5" (the engine's toast) -> a PatternCopy receipt.
bool parse_engine_toast(const char* s, Receipt& r);
// The engine's sentence in the hardware's words: caps, ": " -> " · ", "Pattern A1 copied to A5" ->
// "COPIED A1 → A5".
void receipt_words(const char* in, char* out, std::size_t n);
// A receipt as a toast ("CLEARED STEP 09"); false when it never toasts (steps in / out, select).
bool receipt_text(const Receipt& r, const Model& m, char* out, std::size_t n);
// Its target is on screen (page, track bank, the selected track on STEP, the pattern bank shown).
bool receipt_visible(const Receipt& r, Page page, const Model& m);
// The toast's mark colour: white for copy, red for clear, the track's colour for mute / solo.
NVGcolor receipt_colour(const Receipt& r, const Model& m);

// Closed-form spring released from 1 at rest towards 0, age in s (1 at age 0; under-damped specs
// swing below 0 and back). A receipt's scale is 1 + amplitude * spring_offset(age).
float spring_offset(float age, SpringSpec s);

// Toasts as receipts: at most two, the newest on top under the header, the older one a slot down;
// each lives motion.toast_s, then slides back under the header. The same text again refreshes it.
class ToastStack {
public:
    static constexpr int kSlots = 2;    // on screen
    static constexpr int kStore = 3;    // the third is the one being pushed out (fades)
    struct Entry {
        char text[64] = {};
        NVGcolor mark{};
        double t0 = -100;
        double gone_t = -1;    // pushed out by a third: fades from then
        Spring y{0, T.sp_toast_stack};
        bool live = false;     // on screen or moving
        bool leaving = false;  // sliding back under the header
    };
    void push(const char* text, NVGcolor mark, double now);
    bool update(double now, float dt);   // true while anything moves or shows
    void draw(Gfx& g, double now) const;
    const Entry& entry(int i) const { return e_[i]; }
    int shown() const;                   // live, not leaving, not pushed out
    static float slot_y(int i);          // top edge of slot i
    static float hidden_y();             // under the header

private:
    Entry e_[kStore];
};

// The page transition for a mode change without a page change (e.g. STEP SEQ -> CLIP, both on
// PERFORM): the page dips and settles; a peek (mode button held) only dims a little.
class ModeFx {
public:
    enum Change : uint8_t { NoChange, ModeChange, PeekChange };
    // Classifies the change since the last call (and remembers the state).
    Change watch(const SurfaceView& sv);
    void start(Change c, double now) { if (c != NoChange) { t_ = now; light_ = c == PeekChange; } }
    float alpha(double now) const;
    float dy(double now) const;
    bool active(double now) const;

private:
    bool valid_ = false;
    Mode mode_ = Mode::StepSeq, peek_ = Mode::StepSeq;
    double t_ = -100;
    bool light_ = false;
};

// The white frame of the hand round the selected lane or strip: it slides (spring) to the new one
// and is bright just after a select, then rests faint.
class HandFrame {
public:
    // target: the selected lane / strip, or visible = false to fade out where it is.
    bool update(const Rect& target, bool visible, double now, float dt);
    void draw(Gfx& g, float r, double now) const;

private:
    Spring x_{0, T.sp_hand}, y_{0, T.sp_hand}, w_{0, T.sp_hand}, h_{0, T.sp_hand};
    Spring vis_{0, T.sp_ui};
    double moved_t_ = -100;
    bool init_ = false;
    Rect last_;
};

// The receipts of one frame: the detector's output, kept rx_life seconds for the pages to draw.
class Feedback {
public:
    static constexpr int kKeep = 32;
    // Detects, keeps, and returns receipts whose target is not on screen through toast().
    void update(const Model& m, Page page, double now);
    // An engine toast: reworded; false when its receipt is already visible (pattern copy).
    bool engine_toast(const char* text, const Model& m, Page page, double now, char* out, std::size_t n);
    // Toasts made by update(), drained by the app.
    bool pop_toast(char* out, std::size_t n, NVGcolor& mark);
    bool active(double now) const;
    int count() const { return n_; }
    const Receipt& at(int i) const { return keep_[i]; }
    float age(const Receipt& r) const { return float(now_ - r.t); }
    bool live(const Receipt& r) const { return now_ - r.t < double(T.rx_life) && now_ >= r.t; }
    CopyKind copy_held(const SurfaceView& sv) const { return det_.copy_held(sv); }
    int vary_draws(const EngineView& ev) const { return det_.vary_draws(ev); }
    double now() const { return now_; }

private:
    void keep(const Receipt& r);
    ReceiptDetector det_;
    Receipt keep_[kKeep];
    int n_ = 0;
    double now_ = 0;
    struct Out { char text[64]; NVGcolor mark; } out_[4];
    int nout_ = 0;
};

// ---------------------------------------------------------------- drawing at the target

// A cell rect with its corner radius.
struct Cell { float x = 0, y = 0, w = 0, h = 0, r = 0; };

// Step entered: the cell pops (springs back from motion.receipt.pop larger), white ring decays.
void fx_pop_in(Gfx& g, const Cell& c, NVGcolor tc, float age);
// Step removed: the lit body collapses into its slot.
void fx_pop_out(Gfx& g, const Cell& c, NVGcolor tc, float age);
// DELETE: red-hot flash, the content collapses.
void fx_clear(Gfx& g, const Cell& c, float age);
// Pasted: lands with a spring from motion.receipt.land larger, white ring decays.
void fx_land(Gfx& g, const Cell& c, NVGcolor tc, float age, bool lit = true);
// COPY: the source's ghost flies to the destination (white, the hand carries it).
void fx_ghost(Gfx& g, const Cell& from, const Cell& to, float age);
// COPY held: the source glows white.
void fx_source(Gfx& g, const Cell& c);
// Cancelled (a queued pattern, a pending mute or solo): the amber outline of the waiting state
// collapses into the cell and fades.
void fx_cancel(Gfx& g, const Cell& c, float age);
// A whole lane / tile flashes (red for clear, white for paste) and the edge rings.
void fx_area_flash(Gfx& g, const Cell& c, NVGcolor col, float age);
// Mute / solo landed: a ring of light bursts from the badge (amber turning white when it waited
// for the line), and with line_x >= 0 the line it landed on (where the playhead was) flashes
// across the lane.
void fx_badge_land(Gfx& g, const Cell& badge, bool quantized, float age, float line_x, float line_y, float line_h);

// Scale of the tile a pattern paste is landing on (1 when none): the tile itself springs.
float fx_pattern_land(const Feedback& fx, int pattern);
// Pattern receipts on tiles: COPY's source glows, a paste lands with a ghost from the source tile,
// a clear flashes red. tile(p, cell) gives pattern p's tile, false when it is not on screen;
// from_off: where a ghost comes from when its source tile is not on screen (the bank tab), or null.
template <class TileFn>
void fx_pattern_receipts(Gfx& g, const Feedback& fx, const SurfaceView& sv, TileFn tile, const Cell* from_off);

// The receipts of track `track` drawn on its steps: entered, removed, cleared, pasted (with the
// ghost from the source step), a lane cleared or pasted (lane: the whole lane, and src_lane the
// source lane's rect when it is on screen). cell(s) gives step s's rect, for steps [from, len) (STEP
// shows a page of 32 of the 64: from = its first step, len = the page's end).
template <class CellFn>
void fx_track_receipts(Gfx& g, const Feedback& fx, int track, NVGcolor tc, const Cell& lane, CellFn cell,
                       int len, const Cell* src_lane = nullptr, int from = 0);

// ---------------------------------------------------------------- template bodies

template <class TileFn>
void fx_pattern_receipts(Gfx& g, const Feedback& fx, const SurfaceView& sv, TileFn tile, const Cell* from_off) {
    Cell c, s;
    if (fx.copy_held(sv) == CopyKind::Pattern && tile(int(sv.copy_source), c)) fx_source(g, c);
    for (int i = 0; i < fx.count(); ++i) {
        const Receipt& r = fx.at(i);
        if (!fx.live(r)) continue;
        const float age = fx.age(r);
        if (r.kind == Rx::PatternCopy && tile(int(r.b), c)) {
            if (tile(int(r.a), s)) fx_ghost(g, s, c, age);
            else if (from_off) fx_ghost(g, *from_off, c, age);
            fx_land(g, c, hex(T.light), age - T.rx_arrive, false);
        } else if (r.kind == Rx::PatternClear && tile(int(r.a), c)) {
            fx_clear(g, c, age);
        } else if (r.kind == Rx::PatternCancel && tile(int(r.a), c)) {
            fx_cancel(g, c, age);
        }
    }
}

template <class CellFn>
void fx_track_receipts(Gfx& g, const Feedback& fx, int track, NVGcolor tc, const Cell& lane, CellFn cell,
                       int len, const Cell* src_lane, int from) {
    for (int i = 0; i < fx.count(); ++i) {
        const Receipt& r = fx.at(i);
        if (r.track != track || !fx.live(r)) continue;
        const float age = fx.age(r);
        switch (r.kind) {
        case Rx::StepOn:
        case Rx::StepOff:
        case Rx::StepClear:
        case Rx::TrackClear:
            if (r.kind == Rx::TrackClear) fx_area_flash(g, lane, hex(T.rec), age);
            for (int s = from; s < len; ++s) {
                if (!(r.mask >> s & 1u)) continue;
                const Cell c = cell(s);
                if (r.kind == Rx::StepOn) fx_pop_in(g, c, tc, age);
                else if (r.kind == Rx::StepOff) fx_pop_out(g, c, tc, age);
                else fx_clear(g, c, age);
            }
            break;
        case Rx::StepCopy:
            for (int s = from; s < len; ++s) {
                if (!(r.mask >> s & 1u)) continue;
                const Cell c = cell(s);
                if (r.a >= from && r.a < len) fx_ghost(g, cell(r.a), c, age);
                fx_land(g, c, tc, age - T.rx_arrive);
            }
            break;
        case Rx::TrackCopy:
            fx_area_flash(g, lane, hex(T.light), age);
            if (src_lane) fx_ghost(g, *src_lane, lane, age);
            for (int s = from; s < len; ++s)
                if (r.mask >> s & 1u) fx_land(g, cell(s), tc, age - (src_lane ? T.rx_arrive : 0.f) - T.rx_stagger * float(s));
            break;
        case Rx::VaryChange:   // MUTATE / GEN: a step that kept its trig and changed lands again
            for (int s = from; s < len; ++s)
                if (r.mask >> s & 1u) fx_land(g, cell(s), tc, age);
            break;
        case Rx::VaryKeep:     // KEEP: the lane rings in ink, as a paste (the candidate is now the pattern's)
            fx_area_flash(g, lane, hex(T.light), age);
            break;
        default: break;
        }
    }
}

}  // namespace kern::ui
