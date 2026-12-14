// Action receipts (ui/app/feedback_fx): what the screen learns from successive views. A step lit
// is a step entered, removed with DELETE held a clear, a lane emptied a track clear; with COPY held
// a step or a whole lane that changes is a paste from the source; a pending mute whose bit drops
// has landed on the line. The engine's toast for a pattern copy is a receipt too. Plus the toast
// words, what counts as on screen, the spring envelope, the toast stack and the mode-change kinds.
#include <cstring>
#include "tests/ui_check.hpp"
#include "ui/app/feedback_fx.hpp"

using namespace kern;
using namespace kern::ui;

namespace {

struct Views {
    EngineView ev{};
    SurfaceView sv{};
    double t = 0;
    Views() {
        ev.version = kViewVersion;
        ev.track_count = 16;
        ev.selected_track = 6;
        ev.queued_pattern = 255;
        for (int i = 0; i < 16; ++i) {
            ev.tracks[i].length = 16;
            std::snprintf(ev.tracks[i].name, kNameLen, "T%d", i + 1);
        }
        std::snprintf(ev.tracks[6].name, kNameLen, "Bass");
        std::snprintf(ev.tracks[0].name, kNameLen, "KICK");
        ev.trig_mask64[0] = 0x1111;
        ev.trig_mask64[6] = 0x0909;
        ev.pattern_used[0] = 0x3;
        sv.mode = sv.peek = Mode::StepSeq;
        sv.copy_source = 255;
        sv.held_step = 255;
    }
    // One publish: returns the receipts.
    int step(ReceiptDetector& d, Receipt* out, int n = 8) {
        ++ev.seq_publish;
        t += 1.0 / 60;
        return d.observe(ev, sv, t, out, n);
    }
};

}  // namespace

int main() {
    Receipt r[8];
    // The first view only adopts; an unchanged publish says nothing.
    {
        Views v;
        ReceiptDetector d;
        UCHECK(v.step(d, r) == 0);
        UCHECK(v.step(d, r) == 0);
    }
    // Steps entered and removed: one receipt each, with the steps as a mask.
    {
        Views v;
        ReceiptDetector d;
        v.step(d, r);
        v.ev.trig_mask64[0] |= 1u << 6;
        int n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::StepOn && r[0].track == 0 && r[0].mask == 1u << 6);
        v.ev.trig_mask64[0] &= ~(1u << 4);
        n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::StepOff && r[0].mask == 1u << 4);
        // SQ3: steps 33-64 of a long track count too.
        v.ev.tracks[0].length = 64;
        v.step(d, r);
        v.ev.trig_mask64[0] |= 1ull << 50;
        n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::StepOn && r[0].mask == 1ull << 50);
        v.ev.trig_mask64[0] &= ~(1ull << 50);
        UCHECK(v.step(d, r) == 1 && r[0].kind == Rx::StepOff && r[0].mask == 1ull << 50);
        v.ev.tracks[0].length = 16;
        v.step(d, r);
        // Past the track's length nothing counts; a length edit is no step receipt.
        v.ev.trig_mask64[0] |= 1u << 20;
        UCHECK(v.step(d, r) == 0);
        v.ev.tracks[0].length = 12;
        UCHECK(v.step(d, r) == 0);
        // A new pattern changes everything at once: no step receipts.
        v.ev.pattern = 1;
        v.ev.trig_mask64[0] = 0xF;
        UCHECK(v.step(d, r) == 0);
    }
    // DELETE held (or let go a moment ago): a removed step is a clear.
    {
        Views v;
        ReceiptDetector d;
        v.step(d, r);
        v.sv.modifier = 1;
        v.step(d, r);
        v.sv.modifier = 0;   // released before the engine's view shows it
        v.ev.trig_mask64[6] &= ~(1u << 3);
        const int n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::StepClear && r[0].track == 6 && r[0].mask == 1u << 3);
        // Long after: a plain removal.
        for (int i = 0; i < 60; ++i) v.step(d, r);
        v.ev.trig_mask64[6] &= ~(1u << 0);
        UCHECK(v.step(d, r) == 1 && r[0].kind == Rx::StepOff);
    }
    // A lane emptied: a track clear, with what it had.
    {
        Views v;
        ReceiptDetector d;
        v.step(d, r);
        v.ev.trig_mask64[0] = 0;
        const int n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::TrackClear && r[0].track == 0 && r[0].mask == 0x1111);
    }
    // COPY + step 4 (STEP SEQ), then step 13: a step paste on the selected track.
    {
        Views v;
        ReceiptDetector d;
        v.step(d, r);
        v.sv.modifier = 2;
        v.sv.copy_source = 3;
        v.step(d, r);
        UCHECK(d.copy_held(v.sv) == CopyKind::Step);
        v.ev.trig_mask64[6] |= 1u << 12;
        const int n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::StepCopy && r[0].track == 6 && r[0].a == 3 && r[0].mask == 1u << 12);
        // A lock pasted onto a step that was already on counts too.
        v.ev.lock_mask64[6] |= 1u << 8;
        UCHECK(v.step(d, r) == 1 && r[0].kind == Rx::StepCopy && r[0].mask == 1u << 8);
    }
    // COPY + TRACK SELECT (MATRIX): the destination now equals the source, length and all. Then
    // the held source is known to be a track.
    {
        Views v;
        ReceiptDetector d;
        v.sv.mode = v.sv.peek = Mode::Matrix;
        v.step(d, r);
        v.sv.modifier = 2;
        v.sv.copy_source = 0;
        v.step(d, r);
        UCHECK(d.copy_held(v.sv) == CopyKind::Track);
        v.ev.trig_mask64[5] = v.ev.trig_mask64[0];
        v.ev.tracks[5].length = 16;
        const int n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::TrackCopy && r[0].track == 5 && r[0].a == 0 && r[0].mask == 0x1111);
    }
    // ... in STEP SEQ the same source reads as a step until a paste shows it was a track.
    {
        Views v;
        ReceiptDetector d;
        v.step(d, r);
        v.sv.modifier = 2;
        v.sv.copy_source = 0;
        v.step(d, r);
        UCHECK(d.copy_held(v.sv) == CopyKind::Step);
        v.ev.trig_mask64[2] = v.ev.trig_mask64[0];
        UCHECK(v.step(d, r) == 1 && r[0].kind == Rx::TrackCopy && r[0].track == 2);
        UCHECK(d.copy_held(v.sv) == CopyKind::Track);
        v.sv.modifier = 0;
        v.sv.copy_source = 255;
        for (int i = 0; i < 60; ++i) v.step(d, r);
        v.sv.modifier = 2;
        v.sv.copy_source = 0;
        v.step(d, r);
        UCHECK(d.copy_held(v.sv) == CopyKind::Step);   // a new COPY starts unknown again
    }
    // CLIP: COPY's source is a pattern; a pattern emptied by DELETE is a pattern clear (the playing
    // one emptied step by step by hand is not).
    {
        Views v;
        ReceiptDetector d;
        v.sv.mode = v.sv.peek = Mode::Clip;
        v.sv.modifier = 2;
        v.sv.copy_source = 1;
        UCHECK(copy_kind(v.sv) == CopyKind::Pattern);
        v.sv.modifier = 0;
        v.sv.copy_source = 255;
        v.step(d, r);
        v.ev.pattern_used[0] = 0x1;   // pattern 1 (not playing) emptied
        int n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::PatternClear && r[0].a == 1);
        v.ev.trig_mask64[0] = 0x1;
        v.ev.trig_mask64[6] = 0;
        v.step(d, r);
        v.ev.trig_mask64[0] = 0;
        v.ev.pattern_used[0] = 0;     // the playing pattern emptied by hand
        n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::StepOff);
        // SQ4: a pattern in another bank (P8, slot 127) emptied.
        v.ev.pattern_used[1] = 1ull << 63;
        v.step(d, r);
        v.ev.pattern_used[1] = 0;
        n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::PatternClear && r[0].a == 127);
    }
    // A quantized mute: pending, then it lands with the bar it landed on; one at once is not quantized.
    {
        Views v;
        ReceiptDetector d;
        v.step(d, r);
        v.ev.pending_mute = 1u << 6;
        UCHECK(v.step(d, r) == 0);
        v.ev.pending_mute = 0;
        v.ev.tracks[6].mute = 1;
        v.ev.bar = 24;
        int n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::MuteLand && r[0].track == 6 && r[0].on && r[0].quantized && r[0].bar == 25);
        v.ev.tracks[0].solo = 1;
        n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::SoloLand && r[0].on && !r[0].quantized);
        // Select.
        v.ev.selected_track = 2;
        n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::Select && r[0].track == 2 && r[0].a == 6);
    }
    // Recording writes are not receipts (the record marks show them).
    {
        Views v;
        ReceiptDetector d;
        v.ev.rec_mode = 1;
        v.ev.rec_track = 6;
        v.step(d, r);
        v.ev.trig_mask64[6] |= 1u << 5;
        UCHECK(v.step(d, r) == 0);
    }

    // Another project (or one loading): no receipts for what changed with it.
    {
        Views v;
        ReceiptDetector d;
        v.step(d, r);
        std::snprintf(v.ev.project_name, kProjectNameLen, "SET 2");
        v.ev.trig_mask64[0] = 0;
        v.ev.trig_mask64[6] = 0xFF;
        UCHECK(v.step(d, r) == 0);
        v.ev.project_busy = 2;
        v.ev.trig_mask64[6] = 0;
        UCHECK(v.step(d, r) == 0);
    }
    // Cancels (11-live-set-flow §4 item 6): a queued pattern gone while the playing one plays on;
    // a pending mute or solo gone with the flag unchanged. A landing, STOP ALL, a stop or a project
    // load is no cancel.
    {
        Views v;
        ReceiptDetector d;
        v.ev.playing = 1;
        v.step(d, r);
        v.ev.queued_pattern = 1;
        UCHECK(v.step(d, r) == 0);
        v.ev.queued_pattern = 255;   // tapped again
        int n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::PatternCancel && r[0].a == 1 && r[0].b == 0 && is_cancel(r[0].kind));
        // It lands: the pattern changes with the queue.
        v.ev.queued_pattern = 1;
        v.step(d, r);
        v.ev.queued_pattern = 255;
        v.ev.pattern = 1;
        UCHECK(v.step(d, r) == 0);
        // Replaced by another: no cancel (NEXT just names the new one).
        v.ev.queued_pattern = 2;
        v.step(d, r);
        v.ev.queued_pattern = 3;
        UCHECK(v.step(d, r) == 0);
        // STOP ALL lands and drops the queue: no cancel; nor a relaunch after it.
        v.ev.stop_all_pending = 1;
        v.step(d, r);
        v.ev.stop_all_pending = 0;
        v.ev.all_stopped = 1;
        v.ev.queued_pattern = 255;
        UCHECK(v.step(d, r) == 0);
        v.ev.all_stopped = 0;
        v.ev.queued_pattern = 1;
        v.step(d, r);
        // Stopped: the queue goes with nothing heard.
        v.ev.playing = 0;
        v.ev.queued_pattern = 255;
        UCHECK(v.step(d, r) == 0);
    }
    {
        Views v;
        ReceiptDetector d;
        v.ev.playing = 1;
        v.ev.tracks[0].solo = 1;
        v.step(d, r);
        v.ev.pending_mute = 1;       // KICK mute waits
        v.ev.pending_solo = 1;       // KICK solo off waits
        UCHECK(v.step(d, r) == 0);
        v.ev.pending_mute = 0;       // pressed again before the line
        v.ev.bar = 7;
        int n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::MuteCancel && r[0].track == 0 && r[0].on);
        v.ev.pending_solo = 0;
        n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::SoloCancel && !r[0].on);
        // Landing is not a cancel.
        v.ev.pending_mute = 1;
        v.step(d, r);
        v.ev.pending_mute = 0;
        v.ev.tracks[0].mute = 1;
        n = v.step(d, r);
        UCHECK(n == 1 && r[0].kind == Rx::MuteLand && r[0].quantized);
    }
    // A cancel always toasts (nothing landed that could show it), in the hardware's words.
    {
        Model m;
        m.engine = true;
        m.ev = Views().ev;
        m.ev.playing = 1;
        std::snprintf(m.ev.pattern_names[1], kPatternNameLen, "GROOVE");
        Feedback fx;
        double t = 1;
        fx.update(m, Page::Perform, t);
        m.ev.queued_pattern = 1;
        ++m.ev.seq_publish;
        fx.update(m, Page::Perform, t += 0.016);
        m.ev.queued_pattern = 255;
        ++m.ev.seq_publish;
        fx.update(m, Page::Perform, t += 0.016);
        char w[64];
        NVGcolor mark;
        UCHECK(fx.pop_toast(w, sizeof w, mark) && !std::strcmp(w, "A2 GROOVE CANCELLED \xC2\xB7 A1 PLAYS ON"));
        UCHECK(fx.count() == 1 && fx.at(0).kind == Rx::PatternCancel);
        m.ev.pending_mute = 1;
        ++m.ev.seq_publish;
        fx.update(m, Page::Perform, t += 0.016);
        m.ev.pending_mute = 0;
        ++m.ev.seq_publish;
        fx.update(m, Page::Perform, t += 0.016);
        UCHECK(fx.pop_toast(w, sizeof w, mark) && !std::strcmp(w, "KICK MUTE CANCELLED"));
        Receipt c;
        c.kind = Rx::SoloCancel; c.track = 6; c.on = false;
        UCHECK(receipt_text(c, m, w, sizeof w) && !std::strcmp(w, "BASS SOLO OFF CANCELLED"));
        c.kind = Rx::PatternCancel; c.a = 9; c.b = 1;
        UCHECK(receipt_text(c, m, w, sizeof w) && !std::strcmp(w, "B2 CANCELLED \xC2\xB7 A2 GROOVE PLAYS ON"));
        UCHECK(receipt_visible(c, Page::Chain, m) && !receipt_visible(c, Page::Mixer, m));
    }

    // Off screen, as toasts: three mutes landing on one line are one toast; the engine's pattern
    // copy is a receipt, and no toast when its destination is on screen.
    {
        Model m;
        m.engine = true;
        m.ev = Views().ev;
        Feedback fx;
        double t = 1;
        fx.update(m, Page::Chain, t);
        m.ev.pending_mute = 0x7;
        ++m.ev.seq_publish;
        fx.update(m, Page::Chain, t += 0.016);
        m.ev.pending_mute = 0;
        for (int i = 0; i < 3; ++i) m.ev.tracks[i].mute = 1;
        m.ev.bar = 4;
        ++m.ev.seq_publish;
        fx.update(m, Page::Chain, t += 0.016);
        char w[64];
        NVGcolor mark;
        UCHECK(fx.pop_toast(w, sizeof w, mark) && !std::strcmp(w, "KICK +2 MUTED AT BAR 5"));
        UCHECK(!fx.pop_toast(w, sizeof w, mark));
        UCHECK(fx.count() == 3 && fx.active(t) && !fx.active(t + 1.0));
        // On PERFORM the lanes show it: no toast.
        for (int i = 0; i < 3; ++i) m.ev.tracks[i].mute = 0;
        ++m.ev.seq_publish;
        fx.update(m, Page::Perform, t += 0.016);
        UCHECK(!fx.pop_toast(w, sizeof w, mark));
        UCHECK(!fx.engine_toast("Pattern A3 copied to A7", m, Page::Perform, t, w, sizeof w));
        UCHECK(fx.engine_toast("Pattern A3 copied to B7", m, Page::Perform, t, w, sizeof w) &&
               !std::strcmp(w, "COPIED A3 \xE2\x86\x92 B7"));
        UCHECK(fx_pattern_land(fx, 6) == 1.f);   // lands when the ghost arrives, not before
        UCHECK(fx.engine_toast("Saved to slot 2", m, Page::Perform, t, w, sizeof w) && !std::strcmp(w, "SAVED TO SLOT 2"));
    }

    // Words: the engine's sentences in the hardware's words.
    {
        char w[64];
        Receipt p;
        UCHECK(parse_engine_toast("Pattern A2 copied to B5", p) && p.kind == Rx::PatternCopy && p.a == 1 && p.b == 12);
        UCHECK(!parse_engine_toast("Saved to slot 2", p));
        receipt_words("Pattern A2 copied to A5", w, sizeof w);
        UCHECK(!std::strcmp(w, "COPIED A2 \xE2\x86\x92 A5"));
        receipt_words("Launch quantize: 1 BAR", w, sizeof w);
        UCHECK(!std::strcmp(w, "LAUNCH QUANTIZE \xC2\xB7 1 BAR"));
        receipt_words("Saved to slot 2", w, sizeof w);
        UCHECK(!std::strcmp(w, "SAVED TO SLOT 2"));
        receipt_words("Undo", w, 3);   // truncates safely
        UCHECK(!std::strcmp(w, "UN"));

        Model m;
        m.engine = true;
        m.ev = Views().ev;
        Receipt c;
        c.kind = Rx::StepClear; c.track = 6; c.mask = 1u << 8;
        UCHECK(receipt_text(c, m, w, sizeof w) && !std::strcmp(w, "CLEARED STEP 09"));
        c.track = 0;
        UCHECK(receipt_text(c, m, w, sizeof w) && !std::strcmp(w, "CLEARED KICK STEP 09"));
        c.kind = Rx::MuteLand; c.track = 6; c.on = true; c.quantized = true; c.bar = 25;
        UCHECK(receipt_text(c, m, w, sizeof w) && !std::strcmp(w, "BASS MUTED AT BAR 25"));
        c.on = false; c.quantized = false;
        UCHECK(receipt_text(c, m, w, sizeof w) && !std::strcmp(w, "BASS UNMUTED"));
        c.kind = Rx::StepCopy; c.a = 2; c.mask = 1u << 8;
        UCHECK(receipt_text(c, m, w, sizeof w) && !std::strcmp(w, "COPIED STEP 03 \xE2\x86\x92 09"));
        c.kind = Rx::TrackCopy; c.track = 6; c.a = 0;
        UCHECK(receipt_text(c, m, w, sizeof w) && !std::strcmp(w, "COPIED KICK \xE2\x86\x92 BASS"));
        c.kind = Rx::PatternClear; c.a = 12;
        UCHECK(receipt_text(c, m, w, sizeof w) && !std::strcmp(w, "CLEARED B5"));
        c.kind = Rx::StepOn;
        UCHECK(!receipt_text(c, m, w, sizeof w));   // too chatty to toast

        // On screen: the lanes of the bank on PERFORM, the selected track on STEP, mutes on MIXER,
        // patterns on CHAIN and in the PERFORM bank shown.
        c.kind = Rx::StepClear; c.track = 6;
        UCHECK(receipt_visible(c, Page::Perform, m));
        UCHECK(receipt_visible(c, Page::Step, m));
        UCHECK(!receipt_visible(c, Page::Chain, m));
        c.track = 9;   // the second bank
        UCHECK(!receipt_visible(c, Page::Perform, m));
        c.kind = Rx::MuteLand; c.track = 3;
        UCHECK(receipt_visible(c, Page::Mixer, m) && !receipt_visible(c, Page::Step, m));
        c.kind = Rx::PatternCopy; c.a = 0; c.b = 4;
        UCHECK(receipt_visible(c, Page::Perform, m) && receipt_visible(c, Page::Chain, m));
        c.b = 12;
        UCHECK(!receipt_visible(c, Page::Perform, m));
        m.sv.peek = Mode::XyFx;   // XYFX: the XY field covers the pattern bank
        c.b = 4;
        UCHECK(!receipt_visible(c, Page::Perform, m));
    }

    // The spring envelope: 1 at the start, settles to 0; under-damped swings below 0 and back;
    // critically damped never does.
    {
        const SpringSpec land{32, 0.42f}, crit{30, 1};
        UNEAR(spring_offset(0, land), 1, 1e-6);
        UNEAR(spring_offset(-1, land), 1, 1e-6);
        float lo = 1, clo = 1;
        for (int i = 1; i < 120; ++i) {
            lo = std::min(lo, spring_offset(float(i) / 240, land));
            clo = std::min(clo, spring_offset(float(i) / 240, crit));
        }
        UCHECK(lo < -0.1f);
        UCHECK(clo >= 0);
        UCHECK(std::fabs(spring_offset(0.6f, land)) < 0.01f);
        UCHECK(std::fabs(spring_offset(0.6f, crit)) < 0.01f);
        UCHECK(std::fabs(spring_offset(0.3f, SpringSpec{30, 1.5f})) < 0.2f);   // over-damped, finite
    }

    // Toasts: newest on top, at most two shown, the same text refreshes, each leaves after
    // motion.toast_s and is gone once back under the header.
    {
        ToastStack s;
        double t = 0;
        s.push("ONE", hex(T.ok), t);
        s.push("TWO", hex(T.ok), t);
        UCHECK(s.shown() == 2 && !std::strcmp(s.entry(0).text, "TWO"));
        s.push("THREE", hex(T.ok), t);
        UCHECK(s.shown() == 2 && !std::strcmp(s.entry(1).text, "TWO"));
        s.push("TWO", hex(T.ok), t + 0.5);   // refresh in place
        UCHECK(s.shown() == 2 && !std::strcmp(s.entry(0).text, "THREE"));
        bool moving = true;
        for (int i = 0; i < 60 * 4 && moving; ++i) { t += 1.0 / 60; moving = s.update(t, 1.f / 60); }
        UCHECK(!moving);
        UCHECK(s.shown() == 0);
        UCHECK(ToastStack::slot_y(0) > T.header_h && ToastStack::hidden_y() + T.toast_h < T.header_h);
    }

    // Mode changes: a latched mode change is a real one; a peek (only the held mode) is light.
    {
        ModeFx mf;
        SurfaceView sv{};
        sv.mode = sv.peek = Mode::StepSeq;
        UCHECK(mf.watch(sv) == ModeFx::NoChange);
        sv.peek = Mode::Mixer;
        UCHECK(mf.watch(sv) == ModeFx::PeekChange);
        sv.peek = Mode::StepSeq;
        UCHECK(mf.watch(sv) == ModeFx::PeekChange);
        sv.mode = sv.peek = Mode::Clip;
        UCHECK(mf.watch(sv) == ModeFx::ModeChange);
        UCHECK(mf.watch(sv) == ModeFx::NoChange);
        mf.start(ModeFx::ModeChange, 10.0);
        UNEAR(mf.alpha(10.0), T.mode_dip, 1e-5);
        UNEAR(mf.dy(10.0), T.mode_shift, 1e-4);
        UCHECK(mf.active(10.1) && !mf.active(11.0));
        UNEAR(mf.alpha(11.0), 1, 1e-3);
        mf.start(ModeFx::PeekChange, 20.0);
        UNEAR(mf.alpha(20.0), T.peek_dip, 1e-5);
        UNEAR(mf.dy(20.0), 0, 0);
    }
    return uitest_result("test_ui_feedback");
}
