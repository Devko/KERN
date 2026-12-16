// KERN UI: the SAMPLE EDIT sheet (ED3, docs/concept/32-sample-edit.md). SHIFT + EDIT latches the knob page
// SampleEdit (SurfaceView.knob_page 15); while it is up the screen shows the sample the edit works on:
// the waveform of the selected track's zone 1, a ruler in seconds, the cues (slice points) as numbered
// ticks, and for a SAMPLER track START and END as two handles (the knobs of the same name, which TRIM
// cuts to). Under it the page's own choices as ruled rows: EDIT, AMOUNT, CHOP BY, the result of the last
// edit and APPLY. The Q-Links and the jog push do the same; the header and the Q-Link strip stay.
//
// The grammar of the panel look: the waveform is flat blocks in one ink (a column is four pixels, three
// drawn), what the edit would keep is bright and the rest faint, the reversed cell is the choice made,
// amber the work in flight (the storage thread writes the file), crop marks the handle held.
//
// Touch: the handles drag (START and END go out on release as the knobs they are: two SetParam, one undo step), a cell
// sets its choice, APPLY runs the edit on the selected track (Cmd::SampleEdit). Nothing here is needed to
// edit: the panel does all of it.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "core/machines.hpp"
#include "core/params.hpp"
#include "core/sample_edit.hpp"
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
inline float U() { return T.grid_unit; }

constexpr int kKnobPageSampleEdit = 15;   // KnobPage::SampleEdit (personalities/step/step_map.hpp)

const char* const kOpName[kSampleEditOps] = {"TRIM", "NORMALISE", "REVERSE", "FADE IN", "FADE OUT", "CHOP", "FIND BPM"};
const char* const kOpNote[kSampleEditOps] = {"TO START AND END", "PEAK TO LEVEL", "BACKWARDS", "RAMP IN", "RAMP OUT", "SLICE POINTS", "TEMPO GUESS"};
const char* const kChopName[kChopModes] = {"TRANSIENT", "THRESHOLD", "BEATS", "EQUAL"};

class SampleEdit : public Widget {
public:
    bool hittable() const override { return true; }
    bool hit_test(float x, float y) const override { return rect.contains(x, y); }

    // ------------------------------------------------------------------------------------------ geometry
    float title_h() const { return 7 * U(); }
    Rect slice_action(int i) const {
        return {rect.x + rect.w * (.56f + i * .22f), rect.y, rect.w * .22f, title_h()};
    }
    Rect wave() const { return {rect.x + 4 * U(), rect.y + title_h() + 3 * U(), float(kSmpWaveCols) * 4.f, 33 * U()}; }
    Rect ruler() const { const Rect w = wave(); return {w.x, w.y - 3 * U(), w.w, 3 * U()}; }
    float rows_y() const { return rect.y + title_h() + 3 * U() + 33 * U() + 3 * U(); }
    // Row r (0 EDIT, 1 AMOUNT, 2 CHOP BY): a legend line and the cells under it.
    float row_y(int r) const { return rows_y() + float(r) * 10 * U(); }
    static constexpr float kLegendW = 0.f;
    Rect cell(int r, int i, int n) const {
        const Rect w = wave();
        const float cw = w.w / float(n);
        return {w.x + cw * float(i), row_y(r) + 3 * U(), cw, 7 * U()};
    }
    Rect chop_cell(int i) const {   // CHOP BY shares its row with RESULT and APPLY: four cells on the left half
        const Rect w = wave();
        const float cw = (w.w * .5f - 2 * U()) / float(kChopModes);
        return {w.x + cw * float(i), row_y(2) + 3 * U(), cw, 7 * U()};
    }
    Rect result() const { const Rect w = wave(); return {w.x + w.w * .5f, row_y(2) + 3 * U(), w.w * .25f - U(), 7 * U()}; }
    Rect apply() const { const Rect w = wave(); return {w.x + w.w * .75f, row_y(2) + 3 * U(), w.w * .25f, 7 * U()}; }

    // ------------------------------------------------------------------------------------------ state
    static MachineId selected_machine(const EngineView& v) {
        const int t = v.selected_track;
        return t < v.track_count && t < kMaxTracks ? MachineId(v.tracks[t].machine) : MachineId::Count;
    }
    static bool takes_edits(const EngineView& v) {
        const MachineId machine = selected_machine(v);
        return machine != MachineId::Count && machine != MachineId::Rack && machine_has(machine, kMachSampleMap);
    }
    static bool has_sample(const EngineView& v) {
        return v.sample_track == v.selected_track && v.sample_nzones > 0 && v.sample_zone_loaded[0] && v.smp_frames > 0;
    }
    static SampleTrimStatus trim_status(const EngineView& v) {
        if (v.sample_track != v.selected_track) return kSampleTrimNoSample;
        return v.version >= 76 ? SampleTrimStatus(v.sample_trim_status) :
               sample_trim_status(selected_machine(v), v.sample_nzones, v.params[kSampleTrimModeParam].base, has_sample(v));
    }
    const char* edit_unavailable(const EngineView& v) const {
        if (cur_op(v) == int(SampleEditOp::Trim)) {
            switch (trim_status(v)) {
                case kSampleTrimMachine: return "TRIM NEEDS SAMPLER";
                case kSampleTrimZones: return "TRIM NEEDS ONE ZONE";
                case kSampleTrimSlice: return "CHOOSE ONE OR MULTI";
                case kSampleTrimNoSample: return "NO SAMPLE LOADED";
                case kSampleTrimReady: break;
            }
        }
        if (!takes_edits(v)) return "SELECT A SAMPLE TRACK";
        return has_sample(v) ? nullptr : "NO SAMPLE LOADED";
    }
    static int param_named(const EngineView& v, const char* name) {
        for (int i = 0; i < kTrackParams; ++i) if (!std::strcmp(v.params[i].name, name)) return i;
        return -1;
    }
    // START and END appear only when the current operation can trim this sample.
    bool span(const EngineView& v, float& s, float& e) const {
        if (cur_op(v) != int(SampleEditOp::Trim) || edit_unavailable(v)) return false;
        const int ps = param_named(v, "START"), pl = param_named(v, "LENGTH");
        if (ps < 0 || pl < 0) return false;
        s = std::clamp(v.params[ps].base, 0.f, 1.f);
        const float len = std::clamp(v.params[pl].base, 0.f, 1.f);
        e = s + len * (1.f - s);
        return true;
    }
    int cur_op(const EngineView& v) const { return std::min<int>(v.ed_op, kSampleEditOps - 1); }
    int cur_chop(const EngineView& v) const { return std::min<int>(v.ed_chop, kChopModes - 1); }
    float x_of(float frac) const { const Rect w = wave(); return w.x + frac * w.w; }

    bool loop_track(const EngineView& v) const {
        return v.selected_track < v.track_count && v.selected_track < kMaxTracks &&
               v.tracks[v.selected_track].machine == uint8_t(MachineId::Loop);
    }
    bool can_suggest(const EngineView& v) const {
        return !edit_unavailable(v) && v.smp_frames;
    }
    int proposal_at(const EngineView& v, float x, float y) const {
        if (v.sample_busy || !v.smp_frames || v.sample_track != v.selected_track) return 0;
        if (cur_op(v) == int(SampleEditOp::Chop) && !edit_unavailable(v)) {
            if (slice_action(0).contains(x, y)) return kEdSliceKit;
            if (slice_action(1).contains(x, y)) return kEdSliceRemix;
        }
        if (v.sample_audition == 2 && v.sample_audition_entry == -1 && result().contains(x, y)) return -1;
        if ((v.ed_points || v.ed_loop_end) && wave().contains(x, y)) return kEdListen;
        if (cur_op(v) == int(SampleEditOp::Chop) && result().contains(x, y)) return kEdPreview;
        if (cur_op(v) == int(SampleEditOp::Trim) && can_suggest(v)) {
            if (cell(1, 0, 3).contains(x, y)) return kEdPreview;
            if (cell(1, 1, 3).contains(x, y) && v.ed_loop_end) return kEdUseLoop;
        }
        if (cur_op(v) == int(SampleEditOp::Bpm) && loop_track(v) && v.ed_beats && cell(1, 0, 3).contains(x, y))
            return kEdUseBpm;
        return 0;
    }

    void update(Frame& f) override {
        const EngineView& v = f.m.ev;
        if (v.sample_busy || v.smp_done < kSmpWaveCols || drag_ >= 0) f.keep_alive();
    }

    // ------------------------------------------------------------------------------------------ drawing
    void draw(Frame& f) override {
        Gfx& g = f.g;
        const Model& m = f.m;
        const EngineView& v = m.ev;
        const float u = U();
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg));
        draw_title(f);
        draw_wave(f);
        const int op = cur_op(v), chop = cur_chop(v);
        const bool busy = v.sample_busy != 0;
        // EDIT
        g.legend(rect.x + 4 * u, row_y(0) + u, "EDIT  \xC2\xB7  Q1", ink2());
        for (int i = 0; i < kSampleEditOps; ++i) {
            const Rect c = cell(0, i, kSampleEditOps);
            g.ruled_cell(c.x, c.y, c.w, c.h);
            if (i == op) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
            g.text_cap(c.cx(), c.y + u + 2, kSansBold, T.fs17, NVG_ALIGN_CENTER, i == op ? hex(T.ink) : ink(), kOpName[i]);
            g.legend(c.cx(), c.y + 4 * u + 4, kOpNote[i], i == op ? hex(T.ink) : ink3(), NVG_ALIGN_CENTER);
        }
        // AMOUNT
        const int steps = sample_edit_amount_steps(SampleEditOp(op), ChopMode(chop));
        const char* an = op == int(SampleEditOp::Normalise) ? "LEVEL" : (op == int(SampleEditOp::FadeIn) || op == int(SampleEditOp::FadeOut)) ? "FADE"
                         : op != int(SampleEditOp::Chop) ? "AMOUNT" : chop == int(ChopMode::Transient) ? "SENSE" : chop == int(ChopMode::Threshold) ? "BELOW PEAK"
                         : chop == int(ChopMode::Beats) ? "NOTE" : "SLICES";
        char lg[40];
        std::snprintf(lg, sizeof lg, "%s  \xC2\xB7  Q2", an);
        const bool suggest = op == int(SampleEditOp::Trim) && can_suggest(v);
        const bool beats = op == int(SampleEditOp::Bpm) && loop_track(v) && v.smp_frames;
        g.legend(rect.x + 4 * u, row_y(1) + u, suggest ? "LOOP SUGGESTION" : beats ? "LOOP SOURCE TEMPO" : lg,
                 steps || suggest || beats ? ink2() : ink4());
        if (suggest || beats) {
            const auto button = [&](int i, const char* text, bool available) {
                const Rect c = cell(1, i, 3);
                g.ruled_cell(c.x, c.y, c.w, c.h);
                g.text_cap(c.cx(), c.cy() - T.fs17 * T.cap_h * .5f, kSansBold, T.fs17, NVG_ALIGN_CENTER,
                           available && !busy ? amber() : ink3(), text);
            };
            if (suggest) {
                button(0, "FIND LOOP", true);
                button(1, "TRIM TO LOOP", v.ed_loop_end != 0);
                button(2, v.ed_loop_end ? "TAP WAVE TO HEAR / TRIM TO RESET" : "APPLY USES THE HANDLES", false);
            } else {
                char label[48];
                std::snprintf(label, sizeof label, "USE BPM  /  SET %d BEATS", int(v.ed_beats));
                button(0, v.ed_beats ? label : v.ed_token ? "NO MATCHING BEAT COUNT" : "APPLY TO FIND BPM", v.ed_beats != 0);
                button(1, "PROJECT TEMPO STAYS FIXED", false);
            }
        } else if (steps == 0) {
            const Rect w = wave();
            g.hrule(w.x, row_y(1) + 3 * u, w.w, hex(T.rule_faint));
            g.hrule(w.x, row_y(1) + 10 * u - 1, w.w, hex(T.rule_faint));
            g.legend(w.x + 2 * u, row_y(1) + 6 * u, "THIS EDIT HAS NO AMOUNT", ink4());
        } else {
            for (int i = 0; i < steps; ++i) {
                const Rect c = cell(1, i, steps);
                g.ruled_cell(c.x, c.y, c.w, c.h);
                if (i == v.ed_amount) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
                char t[16];
                sample_edit_amount_text(SampleEditOp(op), ChopMode(chop), i, t, sizeof t);
                g.text_cap(c.cx(), c.cy() - T.fs17 * T.cap_h * .5f, kSansBold, T.fs17, NVG_ALIGN_CENTER, i == v.ed_amount ? hex(T.ink) : ink(), t);
            }
        }
        // CHOP BY, RESULT, APPLY
        const bool is_chop = op == int(SampleEditOp::Chop);
        g.legend(rect.x + 4 * u, row_y(2) + u, "CHOP BY  \xC2\xB7  Q3", is_chop ? ink2() : ink4());
        for (int i = 0; i < kChopModes; ++i) {
            const Rect c = chop_cell(i);
            g.ruled_cell(c.x, c.y, c.w, c.h);
            const bool on = is_chop && i == chop;
            if (on) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
            g.text_cap(c.cx(), c.cy() - T.fs13 * T.cap_h * .5f, kSansBold, T.fs13, NVG_ALIGN_CENTER, on ? hex(T.ink) : is_chop ? ink() : ink4(), kChopName[i]);
        }
        g.legend(result().x + 2 * u, row_y(2) + u, is_chop && v.ed_points ? "TAP WAVE TO HEAR A SLICE" : "RESULT  \xC2\xB7  Q4", ink2());
        {
            const Rect r = result();
            g.ruled_cell(r.x, r.y, r.w, r.h);
            if (busy) g.pending(r.x + 1, r.y + 1, r.w - 2, r.h - 2);
            const bool listening = v.sample_audition == 2 && v.sample_audition_entry == -1;
            const char* t = busy ? "WORKING" : listening ? "STOP PREVIEW" : is_chop && !v.ed_points ? "PREVIEW" :
                            v.ed_text[0] ? v.ed_text : "-";
            g.text_cap(r.cx(), r.cy() - T.fs20 * T.cap_h * .5f, kSansBold, T.fs20, NVG_ALIGN_CENTER, busy || is_chop ? amber() : v.ed_text[0] ? ink() : ink4(), t);
        }
        {
            const Rect a = apply();
            const char* disabled = edit_unavailable(v);
            g.legend(a.x + 2 * u, row_y(2) + u, disabled ? disabled : "JOG PUSH", ink3());
            g.ruled_cell(a.x, a.y, a.w, a.h);
            if (busy) g.pending(a.x + 1, a.y + 1, a.w - 2, a.h - 2);
            else if (!disabled) g.reversed(a.x + 1, a.y + 1, a.w - 1, a.h - 1);
            g.text_cap(a.cx(), a.cy() - T.fs20 * T.cap_h * .5f, kSansBold, T.fs20, NVG_ALIGN_CENTER,
                       busy ? amber() : disabled ? ink4() : hex(T.ink), busy ? "WORKING" : "APPLY");
            if (apply_down_) g.hand(a.x + 2, a.y + 2, a.w - 4, a.h - 4, 1.f, 0, T.hand_arm, hex(T.light));
        }
        g.hrule(rect.x, rect.y + title_h() - 1, rect.w);
    }

    void draw_title(Frame& f) {
        Gfx& g = f.g;
        const EngineView& v = f.m.ev;
        const float u = U();
        const int t = v.selected_track;
        const float ty = rect.y + (title_h() - T.fs30 * T.cap_h) * .5f;
        const float adv = g.text_cap(rect.x + 4 * u, ty, kSansBold, T.fs30, NVG_ALIGN_LEFT, ink(), "SAMPLE EDIT");
        char s[96];
        if (v.sample_nzones > 0 && v.smp_frames) {
            const float sec = float(v.smp_frames) / float(std::max<uint32_t>(1, v.smp_rate));
            std::snprintf(s, sizeof s, "T%d \xC2\xB7 %.39s \xC2\xB7 %.2f S \xC2\xB7 %.1f KHZ %s", t + 1, v.sample_zone_name[0], sec, float(v.smp_rate) / 1000.f,
                          v.smp_channels == 2 ? "STEREO" : "MONO");
        } else if (!takes_edits(v)) {
            std::snprintf(s, sizeof s, "T%d TAKES NO SAMPLES", t + 1);
        } else {
            std::snprintf(s, sizeof s, "T%d \xC2\xB7 NO SAMPLE TO EDIT", t + 1);
        }
        if (cur_op(v) == int(SampleEditOp::Chop)) {
            const float x = rect.x + 7 * u + adv;
            g.text_fit(x, slice_action(0).cy(), slice_action(0).x - x - u, kSansBold, T.fs13,
                       NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, ink2(), "TO AN EMPTY TRACK");
            for (int i = 0; i < 2; ++i) {
                const Rect r = slice_action(i);
                g.ruled_cell(r.x, r.y, r.w, r.h);
                g.text_fit(r.cx(), r.cy(), r.w - 2 * u, kSansBold, T.fs17, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                           v.sample_busy || edit_unavailable(v) ? ink4() : ink(), i ? "KIT + REMIX" : "SLICE KIT");
            }
            return;
        }
        g.legend(rect.x + 4 * u + adv + 3 * u, rect.y + title_h() * .5f - u * .5f, s, ink2());
        g.legend(rect.r() - 4 * u, rect.y + title_h() * .5f - u * .5f, "AN EDIT WRITES A NEW FILE  \xC2\xB7  ONE UNDO STEP", ink3(), NVG_ALIGN_RIGHT);
    }

    void draw_wave(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const EngineView& v = f.m.ev;
        const float u = U();
        const Rect w = wave(), r = ruler();
        g.ruled_cell(w.x, w.y, w.w, w.h);
        g.hrule(w.x, w.cy(), w.w, hex(T.rule_faint));
        if (!v.smp_frames) {
            const char* empty = takes_edits(v) ? "NO SAMPLE LOADED ON THIS TRACK" : "SELECT A SAMPLE TRACK";
            g.legend(w.cx(), w.cy() - u, empty, ink3(), NVG_ALIGN_CENTER);
            return;
        }
        const float sec = float(v.smp_frames) / float(std::max<uint32_t>(1, v.smp_rate));
        // The ruler: a tick a second (a step wide enough for the numerals), the numerals every few.
        {
            const float px_s = w.w / std::max(.01f, sec);
            const float stepf = px_s >= 8 * u ? 1.f : px_s >= 4 * u ? 2.f : px_s >= 2 * u ? 5.f : 10.f;
            for (float s = 0; s <= sec; s += stepf) {
                const float x = Gfx::snap(w.x + s * px_s);
                g.rect(x, r.b() - u, T.rule_w, u, ink3());
                char t[12];
                std::snprintf(t, sizeof t, "%d", int(s));
                if (int(s) % std::max(1, int(stepf)) == 0) g.text(x + 3, r.b() - u - 2, kMono, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_BOTTOM, ink3(), t);
            }
            g.hrule(w.x, r.b(), w.w, hex(T.rule));
        }
        // The kept span: TRIM's START and END; elsewhere the whole file.
        float s0 = 0.f, e0 = 1.f;
        const bool has_span = span(v, s0, e0);
        if (has_span && press_track_ == v.selected_track) {
            if (drag_ == 1) s0 = drag_v_;
            if (drag_ == 2) e0 = drag_v_;
        }
        // The columns: three of four pixels, the lowest to the highest of the column; faint outside the span.
        nvgSave(vg);
        nvgScissor(vg, w.x, w.y, w.w, w.h);
        const float half = w.h * .5f - u;
        for (int c = 0; c < kSmpWaveCols; ++c) {
            if (c >= v.smp_done && c > v.smp_done) break;
            const float frac = (float(c) + .5f) / float(kSmpWaveCols);
            const float lo = float(v.smp_wave[c][0]) / 127.f, hi = float(v.smp_wave[c][1]) / 127.f;
            const float y0 = w.cy() - hi * half, y1 = w.cy() - lo * half;
            const bool kept = frac >= s0 && frac <= e0;
            g.rect(w.x + float(c) * 4.f, y0, 3.f, std::max(2.f, y1 - y0), kept ? ink() : ink4());
        }
        // Cues: a tick the height of the field with its number on top.
        if (v.ed_loop_end) {
            for (const auto edge : {v.ed_loop_start, v.ed_loop_end}) {
                const float x = x_of(float(edge) / float(v.smp_frames));
                g.rect(x - T.rule_w, w.y, T.rule_w * 2, w.h, amber());
            }
        }
        for (int k = 0; k < v.ed_points && k < kSmpViewCues; ++k) {
            const float x = x_of(float(v.ed_marks[k]) / float(v.smp_frames));
            g.rect(x, w.y, T.rule_w * 2, w.h, amber());
            if (v.ed_points < 32) g.textf(x + 3, w.y + u * 2, kMono, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, amber(), "%d", k + 2);
        }
        for (int k = 0; !v.ed_points && k < v.smp_ncue; ++k) {
            const float x = Gfx::snap(x_of(float(v.smp_cue[k]) / 65535.f));
            g.rect(x, w.y, T.rule_w, w.h, ink3(.8f));
            if (v.smp_ncue <= 32) {
                char t[8];
                std::snprintf(t, sizeof t, "%d", k + 2);
                g.text(x + 3, w.y + u * 2, kMono, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, ink2(), t);
            }
        }
        if (v.smp_ncue > 0 || v.ed_points) g.text(w.x + 3, w.y + u * 2, kMono, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, ink2(), "1");
        // START and END.
        if (has_span) {
            for (int k = 0; k < 2; ++k) {
                const float x = Gfx::snap(x_of(k ? e0 : s0));
                const bool held = drag_ == 1 + k;
                const NVGcolor c = held ? amber() : ink();
                g.rect(x - (k ? T.rule_w * 2 : 0.f), w.y, T.rule_w * 2, w.h, c);
                const Rect hd{k ? x - 11 * u : x, k ? w.b() - 4 * u : w.y, 11 * u, 4 * u};
                g.rect(hd.x, hd.y, hd.w, hd.h, c);
                char t[24];
                std::snprintf(t, sizeof t, "%s %.2f", k ? "END" : "START", (k ? e0 : s0) * sec);
                g.text_cap(hd.cx(), hd.cy() - T.fs11 * T.cap_h * .5f, kMono, T.fs11, NVG_ALIGN_CENTER, hex(T.ink), t);
                if (held) g.hand(x - (k ? 11 : 0) * u, w.y + 1, 11 * u, w.h - 2, 1.f, 0, T.hand_arm, amber());
            }
        }
        nvgRestore(vg);
        if (v.smp_done < kSmpWaveCols) g.legend(w.r() - 2 * u, w.y + u, "READING", amber(), NVG_ALIGN_RIGHT);
    }

    // ------------------------------------------------------------------------------------------ touch
    // Which handle a touch is on (1 START, 2 END), within a finger's width of its line.
    int handle_at(const EngineView& v, float x, float y) const {
        float s = 0.f, e = 1.f;
        if (!v.smp_frames || !span(v, s, e)) return 0;
        const Rect w = wave();
        if (y < w.y || y >= w.b()) return 0;
        const float reach = T.touch_min * .5f;
        const float ds = std::fabs(x - x_of(s)), de = std::fabs(x - x_of(e));
        if (ds > reach && de > reach) return 0;
        // Both close (an empty span): the side the finger is on.
        if (ds <= de) return 1;
        return 2;
    }
    bool press(Frame& f, Pointer& p) override {
        const EngineView& v = f.m.ev;
        press_ = Press::None;
        apply_down_ = false;
        press_track_ = v.selected_track;
        if (const int action = proposal_at(v, p.x, p.y)) {
            press_ = Press::Proposal;
            idx_ = action;
            track_ = v.selected_track;
            token_ = v.ed_token;
            op_ = cur_op(v);
            return true;
        }
        if (const int h = v.sample_busy || v.ed_points ? 0 : handle_at(v, p.x, p.y)) {
            press_ = Press::Handle;
            drag_ = h;
            float s = 0.f, e = 1.f;
            span(v, s, e);
            start_ = s; end_ = e;
            drag_v_ = h == 1 ? s : e;
            return true;
        }
        const int op = cur_op(v);
        for (int i = 0; i < kSampleEditOps; ++i) if (cell(0, i, kSampleEditOps).contains(p.x, p.y)) { press_ = Press::Op; idx_ = i; return true; }
        const int steps = sample_edit_amount_steps(SampleEditOp(op), ChopMode(cur_chop(v)));
        for (int i = 0; i < steps; ++i) if (cell(1, i, steps).contains(p.x, p.y)) { press_ = Press::Amount; idx_ = i; return true; }
        if (op == int(SampleEditOp::Chop))
            for (int i = 0; i < kChopModes; ++i) if (chop_cell(i).contains(p.x, p.y)) { press_ = Press::Chop; idx_ = i; return true; }
        if (apply().contains(p.x, p.y) && !v.sample_busy && !edit_unavailable(v)) {
            press_ = Press::Apply;
            apply_down_ = true;
            return true;
        }
        return rect.contains(p.x, p.y);   // the sheet takes the touch: nothing under it is meant
    }
    void drag(Frame& f, Pointer& p) override {
        (void)f;
        if (press_ != Press::Handle || drag_ < 0) return;
        const Rect w = wave();
        float t = std::clamp((p.x - w.x) / w.w, 0.f, 1.f);
        // START stays left of END by at least a column, END right of START.
        const float gap = 1.f / float(kSmpWaveCols);
        t = drag_ == 1 ? std::min(t, end_ - gap) : std::max(t, start_ + gap);
        drag_v_ = std::clamp(t, 0.f, 1.f);
    }
    void release(Frame& f, Pointer& p) override {
        const EngineView& v = f.m.ev;
        const Press what = press_;
        press_ = Press::None;
        apply_down_ = false;
        const int h = drag_;
        drag_ = -1;
        if (what == Press::Handle) {
            if (h < 1 || !p.moved || v.selected_track != press_track_ || v.sample_busy ||
                cur_op(v) != int(SampleEditOp::Trim) || edit_unavailable(v)) return;
            float s = start_, e = end_;
            (h == 1 ? s : e) = drag_v_;
            // START knob = s; LENGTH knob = how much of what is left after START the span covers.
            const float len = s >= 1.f ? 1.f : std::clamp((e - s) / (1.f - s), 0.f, 1.f);
            const int ps = param_named(v, "START"), pl = param_named(v, "LENGTH");
            if (ps >= 0 && pl >= 0) {
                f.act.cmd(Cmd::SetParam, v.selected_track, 0, ps, 0, 0, s);
                f.act.cmd(Cmd::SetParam, v.selected_track, 1, pl, 0, 0, len);   // step 1: the same undo step as START
            }
            return;
        }
        if (p.moved) return;
        if (what == Press::Proposal) {
            if (track_ == v.selected_track && op_ == cur_op(v) && token_ == v.ed_token && idx_ == proposal_at(v, p.x, p.y))
            {
                if (idx_ == -1) f.act.cmd(Cmd::SampleAudition);
                else f.act.cmd(Cmd::SampleEdit, track_, 0, idx_, 0, token_, std::clamp((p.x - wave().x) / wave().w, 0.f, 1.f));
            }
            return;
        }
        if (what == Press::Op) { if (cell(0, idx_, kSampleEditOps).contains(p.x, p.y)) f.act.cmd(Cmd::SampleEditSet, 0, 0, kEdOp, idx_); }
        else if (what == Press::Amount) {
            const int steps = sample_edit_amount_steps(SampleEditOp(cur_op(v)), ChopMode(cur_chop(v)));
            if (idx_ < steps && cell(1, idx_, steps).contains(p.x, p.y)) f.act.cmd(Cmd::SampleEditSet, 0, 0, kEdAmount, idx_);
        } else if (what == Press::Chop) { if (chop_cell(idx_).contains(p.x, p.y)) f.act.cmd(Cmd::SampleEditSet, 0, 0, kEdChop, idx_); }
        else if (what == Press::Apply) {
            if (apply().contains(p.x, p.y) && v.selected_track == press_track_ && !v.sample_busy && !edit_unavailable(v))
                f.act.cmd(Cmd::SampleEdit, v.selected_track, 0, 0, -1);
        }
    }

private:
    enum class Press { None, Handle, Op, Amount, Chop, Apply, Proposal };
    int track_ = 0, op_ = 0;
    int32_t token_ = 0;
    Press press_ = Press::None;
    int idx_ = 0, drag_ = -1;
    int press_track_ = -1;
    float drag_v_ = 0, start_ = 0, end_ = 1;
    bool apply_down_ = false;
};

}  // namespace

Widget* make_sample_edit(Widget& parent) { return parent.add<SampleEdit>(); }

bool sample_edit_up(const Model& m) {
    return panel_look() && m.ev.version >= 59 && m.sv.knob_page == kKnobPageSampleEdit && !m.sv.viz;
}

}  // namespace kern::ui
