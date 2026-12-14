#include "ui/app/feedback_fx.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

int bits(uint64_t m) { return __builtin_popcountll(m); }
int lowest(uint64_t m) { return m ? __builtin_ctzll(m) : -1; }
uint64_t len_mask(int len) {
    len = std::clamp(len, 1, kTrackSteps);
    return len >= 64 ? ~0ull : (1ull << len) - 1ull;
}

// Caps copy of a name (ASCII letters only; UTF-8 bytes pass).
void upper(char* out, std::size_t n, const char* s) {
    std::size_t i = 0;
    for (; s[i] && i + 1 < n; ++i) out[i] = char(std::toupper(static_cast<unsigned char>(s[i])));
    if (n) out[i] = 0;
}

constexpr const char* kArrow = "\xE2\x86\x92";   // →
constexpr const char* kDot = "\xC2\xB7";          // ·

// Light around a shape and not on it (the content under the hand stays readable).
void halo(Gfx& g, const Cell& c, float spread, NVGcolor col) {
    col.a *= T.glow_k;   // light.glow: none in the instrument panel
    if (col.a <= T.glow_cutoff) return;
    NVGcontext* vg = g.vg;
    nvgSave(vg);
    nvgGlobalCompositeOperation(vg, NVG_LIGHTER);
    const NVGpaint p = nvgBoxGradient(vg, c.x, c.y, c.w, c.h, c.r, spread * T.glow_feather, col, with_alpha(col, 0));
    const float e = spread * T.glow_extent;
    nvgBeginPath(vg);
    nvgRect(vg, c.x - e, c.y - e, c.w + 2 * e, c.h + 2 * e);
    nvgRoundedRect(vg, c.x, c.y, c.w, c.h, c.r);
    nvgPathWinding(vg, NVG_HOLE);
    nvgFillPaint(vg, p);
    nvgFill(vg);
    nvgRestore(vg);
}

// The instrument panel (look.panel): receipts flat and square, frames and crop marks in ink
// (colour.text), no glow; what a receipt adds fades out with its flash (motion.receipt.flash), so
// nothing stands on the page's own mark until rx_life cuts it.
namespace px {
NVGcolor ink(float a = 1.f) { return hex(T.text, a); }
Cell square(const Cell& c, float sx, float sy) {
    const float w = c.w * sx, h = c.h * sy;
    return {c.x + (c.w - w) / 2, c.y + (c.h - h) / 2, w, h, 0};
}
// A frame round c grown by d px each side, rule_heavy wide.
void ring(Gfx& g, const Cell& c, float d, NVGcolor col) {
    g.frame(c.x - d, c.y - d, c.w + 2 * d, c.h + 2 * d, T.rule_heavy, col);
}
}  // namespace px

}  // namespace

// ------------------------------------------------------------------------------------ detection

CopyKind copy_kind(const SurfaceView& sv) {
    if (!(sv.modifier & 2u) || sv.copy_source == 255) return CopyKind::None;
    switch (sv.peek) {
    case Mode::Clip:
    case Mode::Navigate: return CopyKind::Pattern;
    case Mode::StepSeq: return CopyKind::Step;
    default: return CopyKind::Track;
    }
}

CopyKind ReceiptDetector::copy_held(const SurfaceView& sv) const {
    const CopyKind k = copy_kind(sv);
    if (k != CopyKind::None && confirmed_ != CopyKind::None && sv.copy_source == copy_src_) return confirmed_;
    return k;
}

int ReceiptDetector::vary_draws(const EngineView& ev) const {
    if (ev.version < 32 || !ev.vary_kind || !valid_) return 0;
    return int(ev.vary_seq - vary_base_);
}

int ReceiptDetector::observe(const EngineView& ev, const SurfaceView& sv, double now, Receipt* out, int n) {
    int k = 0;
    auto emit = [&](Receipt r) {
        if (k >= n) return;
        r.t = now;
        out[k++] = r;
    };
    // Modifiers: remembered for a moment, the engine's view of the edit may come a frame later.
    if (sv.modifier & 1u) del_t_ = now;
    if ((sv.modifier & 2u) && sv.copy_source != 255) {
        if (sv.copy_source != copy_src_) confirmed_ = CopyKind::None;
        copy_src_ = sv.copy_source;
        copy_kind_ = copy_kind(sv);
        copy_t_ = now;
    } else if (now - copy_t_ > kModGrace) {
        confirmed_ = CopyKind::None;
        copy_src_ = 255;
    }
    auto project = [&] {
        uint32_t h = 2166136261u;
        for (int i = 0; i < kProjectNameLen && ev.project_name[i]; ++i) h = (h ^ uint8_t(ev.project_name[i])) * 16777619u;
        return h;
    };
    auto adopt = [&] {
        seq_ = ev.seq_publish;
        project_ = project();
        pattern_ = ev.pattern;
        queued_ = ev.queued_pattern;
        playing_ = ev.playing != 0;
        all_stopped_ = ev.version >= 9 && (ev.all_stopped || ev.stop_all_pending);
        track_count_ = ev.track_count;
        selected_ = ev.selected_track;
        used_[0] = ev.pattern_used[0];
        used_[1] = ev.pattern_used[1];
        pend_mute_ = ev.pending_mute;
        pend_solo_ = ev.pending_solo;
        if (ev.version >= 32) {
            if (ev.vary_kind && !vary_kind_) vary_base_ = valid_ ? vary_seq_ : ev.vary_seq - 1;   // a candidate began
            vary_seq_ = ev.vary_seq;
            vary_kind_ = ev.vary_kind;
            vary_tracks_ = ev.vary_tracks;
        }
        undo_ = ev.undo_depth;
        std::memcpy(note_, ev.step_note64, sizeof note_);
        for (int t = 0; t < kMaxTracks; ++t) {
            const TrackView& tv = ev.tracks[t];
            trig_[t] = ev.trig_mask64[t];
            std::memcpy(vel_[t], ev.velocity64[t], kTrackSteps);
            lock_[t] = ev.lock_mask64[t];
            prob_[t] = ev.prob_mask64[t];
            len_[t] = tv.length;
            mute_[t] = tv.mute;
            solo_[t] = tv.solo;
        }
        valid_ = true;
    };
    if (!valid_) { adopt(); return 0; }
    if (ev.seq_publish == seq_) return 0;
    // A project loading (or another one loaded, or fewer tracks): everything changes, nothing was
    // done by hand.
    if ((ev.version >= 7 && (ev.project_busy == 2 || project() != project_)) || ev.track_count < track_count_) {
        adopt();
        return 0;
    }
    const bool del = now - del_t_ <= kModGrace;
    const bool copy = copy_src_ != 255 && now - copy_t_ <= kModGrace;

    if (ev.selected_track != selected_) {
        Receipt r;
        r.kind = Rx::Select;
        r.track = ev.selected_track;
        r.a = selected_;
        emit(r);
    }
    const int nt = std::min({int(ev.track_count), int(track_count_), kMaxTracks});
    const bool rec = ev.version >= 8 && ev.rec_mode;
    int track_clears = 0;
    // MUTATE / GEN (v32): a new draw changes the candidate's tracks; a candidate gone with its steps
    // changed back and no undo step was REVERT, else KEEP (the steps stay as heard). The tracks a
    // draw or a revert changed are not cleared, pasted or DELETEd by hand.
    uint64_t vary = 0, kept = 0;
    if (ev.version >= 32 && ev.pattern == pattern_) {
        const bool draw = ev.vary_kind && ev.vary_seq != vary_seq_;
        const bool ended = vary_kind_ && !ev.vary_kind;
        bool back = false;
        for (int t = 0; ended && t < nt; ++t)
            back = back || ((vary_tracks_ >> t & 1u) && (ev.trig_mask64[t] != trig_[t] || std::memcmp(ev.velocity64[t], vel_[t], kTrackSteps)));
        const bool revert = ended && back && ev.undo_depth <= undo_;
        if (draw) vary |= ev.vary_tracks;
        if (revert) vary |= vary_tracks_;
        if (ended && !revert) kept = vary_tracks_;
    }
    if (ev.pattern == pattern_) {
        for (int t = 0; t < nt; ++t) {
            const TrackView& tv = ev.tracks[t];
            const bool vt = vary >> t & 1u;
            if (kept >> t & 1u) {
                Receipt r;
                r.kind = Rx::VaryKeep;
                r.track = uint8_t(t);
                r.a = vary_kind_;
                emit(r);
            }
            if (vt && tv.length == len_[t]) {
                // A draw or a revert: what came and went, and what changed in place.
                const uint64_t lm = len_mask(tv.length);
                const uint64_t cur = ev.trig_mask64[t] & lm, old = trig_[t] & lm;
                uint64_t moved = 0;
                for (int s = 0; s < kTrackSteps; ++s)
                    if ((cur & old) >> s & 1u)
                        if (ev.velocity64[t][s] != vel_[t][s] || (t == ev.selected_track && t == selected_ && ev.step_note64[s] != note_[s]))
                            moved |= 1ull << s;
                Receipt r;
                r.track = uint8_t(t);
                if (old & ~cur) { r.kind = Rx::StepOff; r.mask = old & ~cur; emit(r); }
                if (cur & ~old) { r.kind = Rx::StepOn; r.mask = cur & ~old; emit(r); }
                if (moved) { r.kind = Rx::VaryChange; r.mask = moved; emit(r); }
                continue;
            }
            const bool changed = ev.trig_mask64[t] != trig_[t] || tv.length != len_[t] || ev.lock_mask64[t] != lock_[t] ||
                                 ev.prob_mask64[t] != prob_[t];
            if (!changed) continue;
            // COPY + TRACK SELECT: the track now equals the source, length and all.
            if (copy && copy_kind_ != CopyKind::Pattern && copy_src_ < nt && t != copy_src_) {
                const TrackView& src = ev.tracks[copy_src_];
                const bool same = ev.trig_mask64[t] == ev.trig_mask64[copy_src_] && tv.length == src.length && ev.lock_mask64[t] == ev.lock_mask64[copy_src_];
                const int diff = bits((ev.trig_mask64[t] ^ trig_[t]) | (ev.lock_mask64[t] ^ lock_[t]));
                if (same && (copy_kind_ == CopyKind::Track || t != ev.selected_track || diff >= 2 || tv.length != len_[t])) {
                    Receipt r;
                    r.kind = Rx::TrackCopy;
                    r.track = uint8_t(t);
                    r.a = copy_src_;
                    r.mask = ev.trig_mask64[t] & len_mask(tv.length);
                    emit(r);
                    confirmed_ = CopyKind::Track;
                    continue;
                }
            }
            if (tv.length != len_[t]) continue;                       // a length edit
            if (rec && t == ev.rec_track) continue;                   // recording has its own marks
            const uint64_t lm = len_mask(tv.length);
            const uint64_t cur = ev.trig_mask64[t] & lm, old = trig_[t] & lm;
            const uint64_t added = cur & ~old, removed = old & ~cur;
            const uint64_t other = ((ev.lock_mask64[t] ^ lock_[t]) | (ev.prob_mask64[t] ^ prob_[t])) & lm;
            if (!(added | removed | other)) continue;
            Receipt r;
            r.track = uint8_t(t);
            if (!cur && bits(removed) >= 2) {
                r.kind = Rx::TrackClear;
                r.mask = removed;
                emit(r);
                ++track_clears;
                continue;
            }
            if (copy && copy_kind_ == CopyKind::Step && t == ev.selected_track && copy_src_ < kTrackSteps) {
                const uint64_t dst = (added | removed | other) & ~(1ull << copy_src_);
                if (dst) {
                    r.kind = Rx::StepCopy;
                    r.a = copy_src_;
                    r.mask = dst;
                    emit(r);
                    confirmed_ = CopyKind::Step;
                    continue;
                }
            }
            if (del && removed) {
                r.kind = Rx::StepClear;
                r.mask = removed;
                emit(r);
            } else if (removed) {
                r.kind = Rx::StepOff;
                r.mask = removed;
                emit(r);
            }
            if (added) {
                r.kind = Rx::StepOn;
                r.mask = added;
                emit(r);
            }
        }
    }
    // A pattern emptied: by CLEAR (DELETE + pattern pad, or the menu). Emptying the playing pattern
    // step by step by hand is not a clear.
    for (int p = 0; p < kPatternSlots; ++p) {
        if (!((used_[p >> 6] & ~ev.pattern_used[p >> 6]) >> (p & 63) & 1u)) continue;
        if (p == ev.pattern && !del && !track_clears) continue;
        Receipt r;
        r.kind = Rx::PatternClear;
        r.a = uint8_t(p);
        emit(r);
    }
    // A queued pattern gone while the playing one plays on: cancelled (tapped again, or the playing
    // pattern tapped). Not a cancel: a landing (the pattern changed), a stop, STOP ALL (it drops the
    // queue when it lands; a relaunch after it restarts the same pattern).
    if (queued_ != 255 && ev.queued_pattern == 255 && ev.pattern == pattern_ && queued_ != pattern_ && playing_ &&
        ev.playing && !all_stopped_ && !(ev.version >= 9 && (ev.all_stopped || ev.stop_all_pending))) {
        Receipt r;
        r.kind = Rx::PatternCancel;
        r.a = queued_;
        r.b = ev.pattern;
        emit(r);
    }
    // Mutes and solos: a pending bit that was set means it waited for the line and landed now; a
    // pending bit that dropped with the flag unchanged was cancelled (pressed again before the line).
    for (int t = 0; t < nt; ++t) {
        const TrackView& tv = ev.tracks[t];
        for (int w = 0; w < 2; ++w) {
            const uint8_t now_on = w ? tv.solo : tv.mute, was = w ? solo_[t] : mute_[t];
            const bool pend_was = ((w ? pend_solo_ : pend_mute_) >> t) & 1u;
            const bool pend_now = ((w ? ev.pending_solo : ev.pending_mute) >> t) & 1u;
            if (bool(now_on) == bool(was) && pend_was && !pend_now) {
                Receipt r;
                r.kind = w ? Rx::SoloCancel : Rx::MuteCancel;
                r.track = uint8_t(t);
                r.on = !now_on;
                r.bar = ev.bar + 1;
                emit(r);
                continue;
            }
            if (bool(now_on) == bool(was)) continue;
            Receipt r;
            r.kind = w ? Rx::SoloLand : Rx::MuteLand;
            r.track = uint8_t(t);
            r.on = now_on != 0;
            r.quantized = ((w ? pend_solo_ : pend_mute_) >> t) & 1u;
            r.bar = ev.bar + 1;
            emit(r);
        }
    }
    adopt();
    return k;
}

// ------------------------------------------------------------------------------------ words

bool parse_engine_toast(const char* s, Receipt& r) {
    char a = 0, b = 0;
    int x = 0, y = 0;
    if (std::sscanf(s, "Pattern %c%d copied to %c%d", &a, &x, &b, &y) != 4) return false;
    if (a < 'A' || a > 'P' || b < 'A' || b > 'P' || x < 1 || x > 8 || y < 1 || y > 8) return false;
    r = Receipt{};
    r.kind = Rx::PatternCopy;
    r.a = uint8_t((a - 'A') * 8 + x - 1);
    r.b = uint8_t((b - 'A') * 8 + y - 1);
    return true;
}

void receipt_words(const char* in, char* out, std::size_t n) {
    if (!n) return;
    Receipt r;
    if (parse_engine_toast(in, r)) {
        std::snprintf(out, n, "COPIED %c%d %s %c%d", 'A' + r.a / 8, r.a % 8 + 1, kArrow, 'A' + r.b / 8, r.b % 8 + 1);
        return;
    }
    std::size_t o = 0;
    for (std::size_t i = 0; in[i] && o + 1 < n; ++i) {
        if (in[i] == ':' && in[i + 1] == ' ') {   // "Launch quantize: 1 BAR" -> "LAUNCH QUANTIZE · 1 BAR"
            const int w = std::snprintf(out + o, n - o, " %s", kDot);
            if (w < 0 || o + std::size_t(w) >= n) break;
            o += std::size_t(w);
            continue;
        }
        out[o++] = char(std::toupper(static_cast<unsigned char>(in[i])));
    }
    out[o] = 0;
}

bool receipt_text(const Receipt& r, const Model& m, char* out, std::size_t n) {
    char name[kNameLen] = {}, src[kNameLen] = {};
    if (r.track < kMaxTracks) upper(name, sizeof name, m.ev.tracks[r.track].name);
    if (r.a < kMaxTracks) upper(src, sizeof src, m.ev.tracks[r.a].name);
    const bool sel = r.track == m.ev.selected_track;
    char where[24] = "";   // "KICK " when the steps are not the selected track's
    if (!sel) std::snprintf(where, sizeof where, "%s ", name);
    switch (r.kind) {
    case Rx::StepClear:
        if (bits(r.mask) == 1) std::snprintf(out, n, "CLEARED %sSTEP %02d", where, lowest(r.mask) + 1);
        else std::snprintf(out, n, "CLEARED %s%d STEPS", where, bits(r.mask));
        return true;
    case Rx::StepCopy:
        if (bits(r.mask) == 1) std::snprintf(out, n, "COPIED %sSTEP %02d %s %02d", where, r.a + 1, kArrow, lowest(r.mask) + 1);
        else std::snprintf(out, n, "COPIED %sSTEP %02d %s %d STEPS", where, r.a + 1, kArrow, bits(r.mask));
        return true;
    case Rx::TrackClear: std::snprintf(out, n, "CLEARED %s", name); return true;
    case Rx::TrackCopy: std::snprintf(out, n, "COPIED %s %s %s", src, kArrow, name); return true;
    case Rx::PatternCopy:
        std::snprintf(out, n, "COPIED %c%d %s %c%d", 'A' + r.a / 8, r.a % 8 + 1, kArrow, 'A' + r.b / 8, r.b % 8 + 1);
        return true;
    case Rx::PatternClear: std::snprintf(out, n, "CLEARED %c%d", 'A' + r.a / 8, r.a % 8 + 1); return true;
    case Rx::PatternCancel: {
        // "A2 GROOVE CANCELLED · A1 INTRO PLAYS ON"; the slot alone when the pattern has no name.
        char q[kPatternNameLen + 8], p[kPatternNameLen + 8];
        const auto slot = [&](int i, char* o, std::size_t on) {
            if (m.pattern_named(i)) std::snprintf(o, on, "%c%d %s", 'A' + i / 8, i % 8 + 1, m.pattern_name(i));
            else std::snprintf(o, on, "%c%d", 'A' + i / 8, i % 8 + 1);
            upper(o, on, o);
        };
        slot(r.a % kPatternSlots, q, sizeof q);
        slot(r.b % kPatternSlots, p, sizeof p);
        std::snprintf(out, n, "%s CANCELLED %s %s PLAYS ON", q, kDot, p);
        return true;
    }
    case Rx::MuteCancel:
    case Rx::SoloCancel: {
        const char* what = r.kind == Rx::MuteCancel ? (r.on ? "MUTE" : "UNMUTE") : (r.on ? "SOLO" : "SOLO OFF");
        std::snprintf(out, n, "%s %s CANCELLED", name, what);
        return true;
    }
    case Rx::MuteLand:
    case Rx::SoloLand: {
        const char* what = r.kind == Rx::MuteLand ? (r.on ? "MUTED" : "UNMUTED") : (r.on ? "SOLO" : "SOLO OFF");
        if (r.quantized) std::snprintf(out, n, "%s %s AT BAR %u", name, what, unsigned(r.bar));
        else std::snprintf(out, n, "%s %s", name, what);
        return true;
    }
    default: return false;
    }
}

bool receipt_visible(const Receipt& r, Page page, const Model& m) {
    const int b0 = m.bank_first_track();
    const bool in_bank = r.track >= b0 && r.track < b0 + kBankTracks;
    switch (r.kind) {
    case Rx::StepOn:
    case Rx::StepOff:
    case Rx::StepClear:
    case Rx::StepCopy:
    case Rx::TrackClear:
    case Rx::TrackCopy:
        return (page == Page::Perform && in_bank) || (page == Page::Step && r.track == m.ev.selected_track);
    case Rx::MuteLand:
    case Rx::SoloLand:
    case Rx::MuteCancel:
    case Rx::SoloCancel: return (page == Page::Perform || page == Page::Mixer) && in_bank;
    case Rx::PatternCopy:
    case Rx::PatternClear:
    case Rx::PatternCancel: {
        const int p = r.kind == Rx::PatternCopy ? r.b : r.a;
        if (page == Page::Chain) return true;
        if (page != Page::Perform || m.sv.peek == Mode::XyFx) return false;
        // The PERFORM bank shows the queued pattern's bank, else the playing one's.
        const int np = m.next_pattern();
        return (np != 255 ? np : m.ev.pattern) / 8 == p / 8;
    }
    default: return true;
    }
}

NVGcolor receipt_colour(const Receipt& r, const Model& m) {
    switch (r.kind) {
    case Rx::StepClear:
    case Rx::TrackClear:
    case Rx::PatternClear: return hex(T.rec);
    case Rx::MuteLand:
    case Rx::SoloLand: return r.track < kMaxTracks ? track_col(m.ev.tracks[r.track].colour) : hex(T.text2);
    case Rx::StepCopy:
    case Rx::TrackCopy:
    case Rx::PatternCopy: return hex(T.light);
    case Rx::PatternCancel:
    case Rx::MuteCancel:
    case Rx::SoloCancel: return hex(T.queue);   // the waiting state that ended
    default: return hex(T.text2);
    }
}

// ------------------------------------------------------------------------------------ envelope

float spring_offset(float t, SpringSpec s) {
    if (t <= 0) return 1.f;
    const float w = std::max(1e-3f, s.omega), z = std::max(0.f, s.zeta);
    if (std::fabs(z - 1.f) < 1e-4f) return std::exp(-w * t) * (1.f + w * t);
    if (z < 1.f) {
        const float wd = w * std::sqrt(1.f - z * z);
        return std::exp(-z * w * t) * (std::cos(wd * t) + z * w / wd * std::sin(wd * t));
    }
    const float q = std::sqrt(z * z - 1.f), r1 = -w * (z - q), r2 = -w * (z + q);
    return (r2 * std::exp(r1 * t) - r1 * std::exp(r2 * t)) / (r2 - r1);
}

// ------------------------------------------------------------------------------------ toasts

float ToastStack::slot_y(int i) { return T.header_h + T.toast_gap + float(i) * (T.toast_h + T.toast_gap); }
float ToastStack::hidden_y() { return T.header_h - T.toast_h - T.toast_gap; }

void ToastStack::push(const char* text, NVGcolor mark, double now) {
    for (Entry& e : e_) {
        if (e.live && !e.leaving && e.gone_t < 0 && !std::strcmp(e.text, text)) {
            e.t0 = now;   // the same again: refresh it where it is
            e.mark = mark;
            return;
        }
    }
    for (int i = kStore - 1; i > 0; --i) e_[i] = e_[i - 1];
    for (int i = kSlots; i < kStore; ++i)
        if (e_[i].live && e_[i].gone_t < 0) e_[i].gone_t = now;   // pushed out: fades a slot lower
    Entry& e = e_[0];
    e = Entry{};
    std::snprintf(e.text, sizeof e.text, "%s", text);
    e.mark = mark;
    e.t0 = now;
    e.live = true;
    e.y.snap(hidden_y());
}

bool ToastStack::update(double now, float dt) {
    bool any = false;
    int slot = 0;
    for (Entry& e : e_) {
        if (!e.live) continue;
        if (!e.leaving && e.gone_t < 0 && now - e.t0 > double(T.toast_s)) e.leaving = true;
        if (e.gone_t >= 0) {
            e.y.set(slot_y(kSlots));
            if (now - e.gone_t > double(T.rx_flash) * 5) e.live = false;
        } else if (e.leaving) {
            e.y.set(hidden_y());
            if (e.y.settled()) e.live = false;
        } else {
            e.y.set(slot_y(slot++));
        }
        e.y.step(dt);
        any |= e.live;
    }
    return any;
}

int ToastStack::shown() const {
    int n = 0;
    for (const Entry& e : e_) n += e.live && !e.leaving && e.gone_t < 0;
    return n;
}

void ToastStack::draw(Gfx& g, double now) const {
    NVGcontext* vg = g.vg;
    nvgSave(vg);
    nvgScissor(vg, 0, T.header_h, kPanelW, kPanelH - T.header_h);   // they come out from under the header
    for (int i = kStore - 1; i >= 0; --i) {
        const Entry& e = e_[i];
        if (!e.live) continue;
        const float tw = g.measure(kSansSemi, T.fs15, e.text) + float(std::strlen(e.text)) * T.fs15 * T.track_label;
        const float w = tw + 64, h = T.toast_h, x = (kPanelW - w) / 2, y = e.y.x;
        if (y + h < T.header_h) continue;
        const float fade = e.gone_t >= 0 ? decay(float(now - e.gone_t), T.rx_flash) : 1.f;
        const float fresh = decay(float(now - e.t0), T.rx_flash);   // the mark lights as it arrives
        nvgGlobalAlpha(vg, fade);
        g.float_panel(x, y, w, h, T.r20);
        const float mx = x + 24, cy = y + h / 2;
        g.glow_circle(mx, cy, 4, T.glow10, scale_alpha(e.mark, 0.35f + 0.5f * fresh));
        g.circle(mx, cy, 4, e.mark);
        g.label(x + 40, cy + 1, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), e.text);
    }
    nvgRestore(vg);
}

// ------------------------------------------------------------------------------------ mode change

ModeFx::Change ModeFx::watch(const SurfaceView& sv) {
    if (!valid_) {
        mode_ = sv.mode;
        peek_ = sv.peek;
        valid_ = true;
        return NoChange;
    }
    if (sv.mode == mode_ && sv.peek == peek_) return NoChange;
    // The latched mode changed: a real mode change. Only the peek: a mode button held or let go.
    const Change c = sv.mode != mode_ ? ModeChange : PeekChange;
    mode_ = sv.mode;
    peek_ = sv.peek;
    return c;
}

float ModeFx::alpha(double now) const {
    const float k = spring_offset(float(now - t_), T.sp_mode);
    return 1.f - (1.f - (light_ ? T.peek_dip : T.mode_dip)) * k;
}
float ModeFx::dy(double now) const { return light_ ? 0.f : T.mode_shift * spring_offset(float(now - t_), T.sp_mode); }
bool ModeFx::active(double now) const { return now - t_ < 7.0 / double(std::max(1.f, T.sp_mode.omega)); }

// ------------------------------------------------------------------------------------ hand frame

bool HandFrame::update(const Rect& target, bool visible, double now, float dt) {
    const bool moved = std::fabs(target.x - last_.x) > 0.5f || std::fabs(target.y - last_.y) > 0.5f;
    if (!init_ || (visible && vis_.x < 0.02f)) {
        // First sight, or coming back into view (another bank): appear in place.
        x_.snap(target.x); y_.snap(target.y); w_.snap(target.w); h_.snap(target.h);
        last_ = target;
        init_ = true;
    } else if (visible && moved) {
        moved_t_ = now;
        last_ = target;
    }
    if (visible) { x_.set(target.x); y_.set(target.y); w_.set(target.w); h_.set(target.h); }
    vis_.set(visible ? 1.f : 0.f);
    bool m = vis_.step(dt);
    for (Spring* s : {&x_, &y_, &w_, &h_}) m |= s->step(dt);
    return m || now - moved_t_ < double(T.hand_tau) * 5;
}

void HandFrame::draw(Gfx& g, float r, double now) const {
    if (panel_look()) {   // the hand = crop marks, bright just after a select, then at rest
        const float v = std::clamp(vis_.x, 0.f, 1.f);
        const float a = v * (T.hand_rest + (1.f - T.hand_rest) * decay(float(now - moved_t_), T.hand_tau));
        g.hand(x_.x, y_.x, w_.x, h_.x, a, T.hand_off, T.hand_arm, px::ink());
        return;
    }
    const float v = std::clamp(vis_.x, 0.f, 1.f);
    if (v < 0.01f) return;
    const float hot = decay(float(now - moved_t_), T.hand_tau);
    const float a = v * (T.hand_rest + (1.f - T.hand_rest) * hot);
    const float x = x_.x, y = y_.x, w = w_.x, h = h_.x;
    if (hot > 0.02f) halo(g, Cell{x, y, w, h, r}, T.glow10, hex(T.light, 0.35f * hot * v));
    g.rrect_stroke(x - 1.5f, y - 1.5f, w + 3, h + 3, r + 1.5f, T.sw2, hex(T.light, a));
}

// ------------------------------------------------------------------------------------ Feedback

void Feedback::keep(const Receipt& r) {
    // Drop what has played out, then append (the oldest goes when full).
    int w = 0;
    for (int i = 0; i < n_; ++i)
        if (now_ - keep_[i].t < double(T.rx_life)) keep_[w++] = keep_[i];
    n_ = w;
    if (n_ == kKeep) {
        for (int i = 1; i < n_; ++i) keep_[i - 1] = keep_[i];
        --n_;
    }
    keep_[n_++] = r;
}

void Feedback::update(const Model& m, Page page, double now) {
    now_ = now;
    if (!m.engine) { det_.reset(); return; }
    Receipt buf[24];
    const int k = det_.observe(m.ev, m.sv, now, buf, 24);
    // One publish, one toast per kind of thing: a pattern clear says it for its lanes; several
    // mutes landing on the same line are one toast ("KICK +2 MUTED AT BAR 25").
    bool pattern_clear = false;
    int lands = 0;
    for (int i = 0; i < k; ++i) {
        pattern_clear |= buf[i].kind == Rx::PatternClear;
        lands += (buf[i].kind == Rx::MuteLand || buf[i].kind == Rx::SoloLand) && !receipt_visible(buf[i], page, m);
    }
    bool land_said = false;
    for (int i = 0; i < k; ++i) {
        const Receipt& r = buf[i];
        keep(r);
        if ((receipt_visible(r, page, m) && !is_cancel(r.kind)) || nout_ >= 4) continue;
        if (pattern_clear && (r.kind == Rx::TrackClear || r.kind == Rx::StepOff)) continue;
        const bool land = r.kind == Rx::MuteLand || r.kind == Rx::SoloLand;
        if (land && land_said) continue;
        if (!receipt_text(r, m, out_[nout_].text, sizeof out_[nout_].text)) continue;
        if (land && lands > 1) {
            Receipt one = r;
            char name[kNameLen + 8];
            upper(name, sizeof name, m.ev.tracks[r.track].name);
            std::snprintf(name + std::strlen(name), sizeof name - std::strlen(name), " +%d", lands - 1);
            char rest[64];
            receipt_text(one, m, rest, sizeof rest);   // "<NAME> MUTED AT BAR n": swap the name
            std::snprintf(out_[nout_].text, sizeof out_[nout_].text, "%s%s", name, rest + std::strlen(m.ev.tracks[r.track].name));
            land_said = true;
        }
        out_[nout_++].mark = receipt_colour(r, m);
    }
}

bool Feedback::engine_toast(const char* text, const Model& m, Page page, double now, char* out, std::size_t n) {
    Receipt r;
    if (parse_engine_toast(text, r)) {
        r.t = now;
        keep(r);
        if (receipt_visible(r, page, m)) return false;
    }
    receipt_words(text, out, n);
    return true;
}

bool Feedback::pop_toast(char* out, std::size_t n, NVGcolor& mark) {
    if (!nout_) return false;
    std::snprintf(out, n, "%s", out_[0].text);
    mark = out_[0].mark;
    for (int i = 1; i < nout_; ++i) out_[i - 1] = out_[i];
    --nout_;
    return true;
}

bool Feedback::active(double now) const {
    for (int i = 0; i < n_; ++i)
        if (now - keep_[i].t < double(T.rx_life)) return true;
    return false;
}

// ------------------------------------------------------------------------------------ drawing

float fx_pattern_land(const Feedback& fx, int pattern) {
    float s = 1.f;
    for (int i = 0; i < fx.count(); ++i) {
        const Receipt& r = fx.at(i);
        if (r.kind == Rx::PatternCopy && r.b == pattern && fx.live(r))
            if (const float a = fx.age(r) - T.rx_arrive; a >= 0) s = 1.f + T.rx_land * spring_offset(a, T.sp_receipt);
    }
    return s;
}

namespace {
Cell scaled(const Cell& c, float sx, float sy) {
    const float w = c.w * sx, h = c.h * sy;
    return {c.x + (c.w - w) / 2, c.y + (c.h - h) / 2, w, h, c.r};
}
}  // namespace

void fx_pop_in(Gfx& g, const Cell& c, NVGcolor tc, float age) {
    if (panel_look()) {   // springs from larger in the ID colour and an ink frame, both fading
        if (age < 0) return;
        const float s = 1.f + T.rx_pop * spring_offset(age, T.sp_receipt), l = decay(age, T.rx_flash);
        if (l < 0.01f) return;
        const Cell k = px::square(c, s, s);
        g.rect(k.x, k.y, k.w, k.h, scale_alpha(tc, l));
        px::ring(g, k, 1, px::ink(0.9f * l));
        return;
    }
    if (age < 0) return;
    const float s = 1.f + T.rx_pop * spring_offset(age, T.sp_receipt);
    const float l = decay(age, T.rx_flash);
    const Cell k = scaled(c, s, s);
    g.lit(k.x, k.y, k.w, k.h, k.r, tc, 1.f);
    if (l > 0.01f) {
        g.glow_rect(k.x, k.y, k.w, k.h, k.r, T.glow10, hex(T.light, 0.5f * l));
        g.rrect(k.x, k.y, k.w, k.h, k.r, hex(T.light, 0.45f * l));
    }
}

void fx_pop_out(Gfx& g, const Cell& c, NVGcolor tc, float age) {
    if (panel_look()) {   // the block collapses into its slot, a hairline frame fades
        if (age < 0) return;
        const float k = spring_offset(age, T.sp_collapse);
        if (k < 0.02f) return;
        const Cell b = px::square(c, 0.5f + 0.5f * k, k);
        g.rect(b.x, b.y, b.w, b.h, scale_alpha(tc, 0.75f * k));
        g.frame(c.x - 1, c.y - 1, c.w + 2, c.h + 2, T.rule_w, px::ink(0.45f * decay(age, T.rx_flash)));
        return;
    }
    if (age < 0) return;
    const float k = spring_offset(age, T.sp_collapse);
    if (k < 0.02f) return;
    const Cell b = scaled(c, 0.5f + 0.5f * k, k);
    g.rrect(b.x, b.y, b.w, b.h, b.r, scale_alpha(tc, 0.75f * k));
    g.rrect_stroke(c.x - 1, c.y - 1, c.w + 2, c.h + 2, c.r, T.sw1, hex(T.light, 0.35f * decay(age, T.rx_flash)));
}

void fx_clear(Gfx& g, const Cell& c, float age) {
    if (panel_look()) {   // vermilion, collapsing, its frame fading
        if (age < 0) return;
        const float k = spring_offset(age, T.sp_collapse), l = decay(age, T.rx_flash);
        const NVGcolor red = hex(T.rec);
        if (k > 0.02f) {
            const Cell b = px::square(c, 1.f, k);
            g.rect(b.x, b.y, b.w, b.h, scale_alpha(red, std::max(l, 0.5f) * k));
        }
        px::ring(g, c, 1, scale_alpha(red, 0.9f * l));
        return;
    }
    if (age < 0) return;
    const float k = spring_offset(age, T.sp_collapse), l = decay(age, T.rx_flash);
    const NVGcolor red = hex(T.rec);
    if (l > 0.01f) g.glow_rect(c.x, c.y, c.w, c.h, c.r, T.glow14, scale_alpha(red, 0.8f * l));
    if (k > 0.02f) {
        const Cell b = scaled(c, 1.f, k);
        g.rrect(b.x, b.y, b.w, b.h, b.r, mix(red, hex(T.light), 0.5f * l));
    }
    g.rrect_stroke(c.x - 1, c.y - 1, c.w + 2, c.h + 2, c.r, T.sw1_5, scale_alpha(red, 0.9f * l));
}

void fx_land(Gfx& g, const Cell& c, NVGcolor tc, float age, bool lit) {
    if (panel_look()) {   // lands from larger: the ID colour and an ink frame, fading
        if (age < 0) return;
        const float s = 1.f + T.rx_land * spring_offset(age, T.sp_receipt);
        const float l = decay(age, T.rx_flash), lf = decay(age, T.rx_flash * 2);
        if (lf < 0.01f) return;
        const Cell k = px::square(c, s, s);
        if (lit) g.rect(k.x, k.y, k.w, k.h, scale_alpha(tc, l));
        px::ring(g, k, 2, px::ink(0.9f * lf));
        return;
    }
    if (age < 0) return;
    const float s = 1.f + T.rx_land * spring_offset(age, T.sp_receipt);
    const float l = decay(age, T.rx_flash);
    const Cell k = scaled(c, s, s);
    if (lit) g.lit(k.x, k.y, k.w, k.h, k.r, tc, 1.f);
    if (l > 0.01f) {
        g.glow_rect(k.x, k.y, k.w, k.h, k.r, T.glow14, hex(T.light, 0.55f * l));
        g.rrect(k.x, k.y, k.w, k.h, k.r, hex(T.light, 0.35f * l));
    }
    g.rrect_stroke(k.x - 2, k.y - 2, k.w + 4, k.h + 4, k.r + 2, T.sw2, hex(T.light, 0.9f * decay(age, T.rx_flash * 2)));
}

void fx_ghost(Gfx& g, const Cell& from, const Cell& to, float age) {
    if (panel_look()) {   // an ink outline flies from the source
        if (age < 0) return;
        const float p = spring_offset(age, T.sp_ghost), a = T.rx_ghost * std::min(1.f, p * 3.f);
        if (a < 0.01f) return;
        const Cell c{lerp(to.x, from.x, p), lerp(to.y, from.y, p), lerp(to.w, from.w, p), lerp(to.h, from.h, p), 0};
        g.rect(c.x, c.y, c.w, c.h, px::ink(0.15f * a));
        g.frame(c.x, c.y, c.w, c.h, T.rule_heavy, px::ink(a));
        return;
    }
    if (age < 0) return;
    const float p = spring_offset(age, T.sp_ghost);   // 1 at the source, 0 arrived
    const float a = T.rx_ghost * std::min(1.f, p * 3.f);
    if (a < 0.01f) return;
    const Cell c{lerp(to.x, from.x, p), lerp(to.y, from.y, p), lerp(to.w, from.w, p), lerp(to.h, from.h, p), to.r};
    g.glow_rect(c.x, c.y, c.w, c.h, c.r, T.glow10, hex(T.light, 0.4f * a));
    g.rrect(c.x, c.y, c.w, c.h, c.r, hex(T.light, 0.3f * a));
    g.rrect_stroke(c.x, c.y, c.w, c.h, c.r, T.sw1_5, hex(T.light, a));
}

void fx_source(Gfx& g, const Cell& c) {
    if (panel_look()) { g.hand(c.x, c.y, c.w, c.h, 1.f, T.hand_off, T.hand_arm, px::ink()); return; }   // the hand holds it
    halo(g, c, T.glow14, hex(T.light, T.rx_source));
    g.rrect_stroke(c.x - 2, c.y - 2, c.w + 4, c.h + 4, c.r + 2, T.sw2, hex(T.light));
}

void fx_cancel(Gfx& g, const Cell& c, float age) {
    if (panel_look()) {   // the amber frame of the waiting state draws in and fades
        if (age < 0) return;
        const float l = decay(age, T.rx_flash * 2.f);
        if (l < 0.01f) return;
        const float d = std::round(T.rx_cancel_in * (1.f - spring_offset(age, T.sp_collapse)));
        g.frame(c.x + d, c.y + d, std::max(0.f, c.w - 2 * d), std::max(0.f, c.h - 2 * d), T.rule_heavy, hex(T.queue, 0.9f * l));
        return;
    }
    if (age < 0) return;
    const float l = decay(age, T.rx_flash * 2.f);
    if (l < 0.01f) return;
    // The amber of the waiting state, drawn in towards the centre as it goes out.
    const float k = 1.f - spring_offset(age, T.sp_collapse);
    const float d = T.rx_cancel_in * k, w = std::max(0.f, c.w - 2 * d), h = std::max(0.f, c.h - 2 * d);
    const NVGcolor a = hex(T.queue);
    g.glow_rect(c.x + d, c.y + d, w, h, c.r, T.glow10, scale_alpha(a, 0.4f * l));
    g.rrect_stroke(c.x + d, c.y + d, w, h, std::max(0.f, c.r - d * 0.5f), T.sw2, scale_alpha(a, 0.9f * l));
}

void fx_area_flash(Gfx& g, const Cell& c, NVGcolor col, float age) {
    if (panel_look()) {
        if (age < 0) return;
        const float l = decay(age, T.rx_flash * 1.5f);
        if (l < 0.01f) return;
        g.rect(c.x, c.y, c.w, c.h, scale_alpha(col, 0.16f * l));
        g.frame(c.x + 1, c.y + 1, c.w - 2, c.h - 2, T.rule_heavy, scale_alpha(col, 0.85f * l));
        return;
    }
    if (age < 0) return;
    const float l = decay(age, T.rx_flash * 1.5f);
    if (l < 0.01f) return;
    g.rrect(c.x, c.y, c.w, c.h, c.r, scale_alpha(col, 0.16f * l));
    g.rrect_stroke(c.x + 1, c.y + 1, c.w - 2, c.h - 2, c.r, T.sw2, scale_alpha(col, 0.85f * l));
}

void fx_badge_land(Gfx& g, const Cell& b, bool quantized, float age, float line_x, float line_y, float line_h) {
    if (panel_look()) {   // a frame bursts from the cell, amber turning ink when it waited
        if (age < 0) return;
        const float l = decay(age, T.rx_flash * 1.5f);
        if (l < 0.01f) return;
        const NVGcolor c = quantized ? mix(hex(T.queue), px::ink(), smoothstep(0.f, 0.12f, age)) : px::ink();
        const float d = std::round(T.rx_burst * (1.f - spring_offset(age, T.sp_collapse)));
        px::ring(g, Cell{b.x, b.y, b.w, b.h, 0}, d, scale_alpha(c, 0.9f * l));
        if (quantized && line_x >= 0) g.rect(Gfx::snap(line_x - 1), line_y, T.rule_heavy, line_h, scale_alpha(c, l));
        return;
    }
    if (age < 0) return;
    const float l = decay(age, T.rx_flash * 1.5f);
    if (l < 0.01f) return;
    // Amber while it waited, white once it landed: the light turns as it bursts.
    const NVGcolor c = quantized ? mix(hex(T.queue), hex(T.light), smoothstep(0.f, 0.12f, age)) : hex(T.light);
    const float d = T.rx_burst * (1.f - spring_offset(age, T.sp_collapse));
    g.glow_rect(b.x, b.y, b.w, b.h, b.r, T.glow10, scale_alpha(c, 0.6f * l));
    g.rrect_stroke(b.x - d, b.y - d, b.w + 2 * d, b.h + 2 * d, b.r + d, T.sw2, scale_alpha(c, 0.9f * l));
    if (quantized && line_x >= 0) {
        g.glow_rect(line_x - 1, line_y, 2, line_h, T.r1_5, T.glow10, scale_alpha(c, 0.5f * l));
        g.rrect(line_x - 1, line_y, 2, line_h, T.r1_5, scale_alpha(c, l));
    }
}

}  // namespace kern::ui
