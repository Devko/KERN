// KERN UI: MIXER's GROUPS view (FX11, docs/concept/25-effects.md §10): the four group buses on the screen,
// in the place of the eight channel strips while MIXER's page is GROUP (the seventh tab, or KNOBS past
// SEND D). Left, four columns G1-G4: the bus's name and who is in it, INSERT 1 and INSERT 2 (the type
// and its picture), the fader on its engraved scale with the dB readout, and the mute. Right, the
// assignment: the tracks of the bank against NONE and G1-G4, a tap puts the track there.
//
// The grammar of the panel look: the fader's cap an ink mark on its slot, the mute engaged = reversed,
// the group the inserts address (the selected track's: EngineView.group_edit) in the hand's crop
// marks, a bypassed insert in ink4 with BYP in amber, a spent pool FULL in red. The engine publishes
// the inserts of every group (v50), but the sheet and the knobs address the selected track's group: a
// tap on another group's insert selects its first track, a second tap opens the type sheet.
//
// Touch: the fader drags the byte (Cmd::GroupSet kGrpLevel, 100 = 0 dB, 127 = +6 dB; a double tap
// resets to 0 dB), M toggles the mute, an insert cell opens the type sheet (slot 8 / 9), a cell of the
// assignment table sets the track's group (kGrpAssign). All of it is what the Q-Links and pads send.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/fx_view.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

inline NVGcolor ink(float a = 1.f) { return hex(T.text, a); }
inline NVGcolor ink2(float a = 1.f) { return hex(T.text2, a); }
inline NVGcolor ink3(float a = 1.f) { return hex(T.text3, a); }
inline NVGcolor ink4(float a = 1.f) { return hex(T.faint, a); }
inline NVGcolor amber() { return hex(T.queue); }

constexpr int kUnity = 100, kTop = 127;   // core/project.hpp kGroupUnity; the byte's top (+6 dB)

// The fader's byte for a dB value, and back (core/project.hpp group_gain: a square under unity, linear above).
float byte_of_db(float db) {
    return db >= 0.f ? float(kUnity) + float(kTop - kUnity) * (std::pow(10.f, db / 20.f) - 1.f) : float(kUnity) * std::pow(10.f, db / 40.f);
}

class GroupView : public Widget {
public:
    bool hittable() const override { return true; }

    static float U() { return T.grid_unit; }
    float head_h() const { return T.snd_head_h; }
    float col_w() const { return 20 * U(); }                                          // 160, a group's column
    Rect col(int g) const { return {rect.x + col_w() * float(g), rect.y + head_h(), col_w(), rect.h - head_h()}; }
    Rect gname(int g) const { const Rect c = col(g); return {c.x, c.y, c.w, 9 * U()}; }
    Rect members(int g) const { const Rect c = col(g); return {c.x, c.y + 9 * U(), c.w, 6 * U()}; }
    Rect insert(int g, int k) const { const Rect c = col(g); return {c.x, c.y + 15 * U() + float(k) * 9 * U(), c.w, 9 * U()}; }
    Rect fader_area(int g) const { const Rect c = col(g); return {c.x, c.y + 33 * U(), c.w, c.h - 33 * U() - 8 * U() - 4 * U()}; }
    Rect travel(int g) const { const Rect a = fader_area(g); return {a.x + 6 * U(), a.y + 2 * U(), 3 * U(), a.h - 4 * U()}; }
    Rect mute(int g) const { const Rect c = col(g); return {c.x, c.b() - 8 * U(), c.w, 8 * U()}; }
    Rect readout(int g) const { const Rect c = col(g); return {c.x, c.b() - 12 * U(), c.w, 4 * U()}; }
    // The assignment table.
    float tx() const { return rect.x + 4 * col_w(); }
    float tw() const { return rect.w - 4 * col_w(); }
    float name_w() const { return 8 * U(); }
    float cell_w() const { return std::floor((tw() - name_w()) / 5.f); }
    float row_h() const { return 7 * U(); }
    float table_y() const { return rect.y + head_h() + 6 * U(); }
    Rect assign(int i, int g) const { return {tx() + name_w() + cell_w() * float(g), table_y() + row_h() * float(i), cell_w(), row_h()}; }
    Rect assign_row(int i) const { return {tx(), table_y() + row_h() * float(i), tw(), row_h()}; }

    float level_y(int g, int byte) const {
        const Rect t = travel(g);
        return Gfx::snap(t.y + t.h * (1.f - float(std::clamp(byte, 0, kTop)) / float(kTop)));
    }

    void update(Frame& f) override {
        const EngineView& v = f.m.ev;
        for (int g = 0; g < kGroupBuses; ++g) {
            if (level_[g].x == 0 && !seen_) level_[g].snap(float(v.group_level[g]));
            level_[g].set(drag_g_ == g ? float(drag_v_) : float(v.group_level[g]));
            if (level_[g].step(f.dt)) f.keep_alive();
        }
        seen_ = true;
        if (drag_g_ >= 0) f.keep_alive();
    }

    // Who is in group g (1-based): the tracks of the project, in order.
    static int members_of(const EngineView& v, int g, int* out, int cap) {
        int n = 0;
        for (int t = 0; t < v.track_count && t < kMaxTracks; ++t) {
            if (v.group_of[t] != g) continue;
            if (n < cap) out[n] = t;
            ++n;
        }
        return n;
    }

    void draw(Frame& f) override {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const EngineView& v = m.ev;
        const float u = U();
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg));
        g.legend(rect.x + 2 * u, rect.y + u, "GROUPS  \xC2\xB7  FOUR BUSES BETWEEN THE TRACKS AND THE MIX", ink3());
        g.legend(tx() + 2 * u, rect.y + u, "ASSIGN", ink3());
        g.hrule(rect.x, rect.y + head_h() - 1, rect.w);
        const int edit = v.group_edit;   // the selected track's group, 1..4 (0 none)
        for (int gi = 0; gi < kGroupBuses; ++gi) {
            const Rect c = col(gi);
            const bool muted = v.group_muted >> gi & 1u;
            const bool focus = edit == gi + 1;
            g.vrule(c.x, c.y, c.h, hex(T.rule_faint));
            // Name, member count and who.
            const Rect nm = gname(gi);
            char id[8];
            std::snprintf(id, sizeof id, "G%d", gi + 1);
            g.text_cap(nm.x + 2 * u, nm.y + 2 * u, kSansBold, T.fs44, NVG_ALIGN_LEFT, muted ? ink3() : ink(), id);
            int mem[kMaxTracks];
            const int n = std::min(members_of(v, gi + 1, mem, kMaxTracks), kMaxTracks);
            char cnt[24];
            std::snprintf(cnt, sizeof cnt, n ? "%d TRACK%s" : "EMPTY", n, n == 1 ? "" : "S");
            g.legend(nm.r() - 2 * u, nm.y + 2 * u + 2, cnt, n ? ink2() : ink4(), NVG_ALIGN_RIGHT);
            if (focus) g.hand(c.x + 2, c.y + 2, c.w - 4, 15 * u - 4, 1.f, 0, T.hand_arm, hex(T.light));
            const Rect mr = members(gi);
            for (int k = 0; k < n && k < 16; ++k) {   // the members' ID numerals, two rows of eight
                char nb[16];
                const int t = mem[k];
                std::snprintf(nb, sizeof nb, "%02d", t + 1);
                const float x = mr.x + 2 * u + float(k % 4) * 4.4f * u, y = mr.y + (k / 4 ? 3.f : 0.f) * u;
                if (k / 4 >= 2) break;
                g.text_cap(x, y + u, kMono, T.fs11, NVG_ALIGN_LEFT, muted ? ink4() : track_col(v.tracks[t].colour), nb);
            }
            if (n > 8) g.text_cap(mr.r() - u, mr.y + 4 * u, kMono, T.fs9, NVG_ALIGN_RIGHT, ink3(), "+");
            g.hrule(c.x, c.y + 15 * u, c.w, hex(T.rule));
            // The inserts of the group.
            for (int k = 0; k < 2; ++k) {
                const Rect r = insert(gi, k);
                g.hrule(r.x, r.b(), r.w, hex(T.rule_faint));
                const int type = v.group_ins_type[gi][k];
                const bool byp = v.group_ins_bypass >> (2 * gi + k) & 1u;
                const bool live_slot = focus;   // the engine's knobs and the sheet address this one
                const bool refused = focus && fx_slot_refused(v, kFxPanelGroup1 + k);
                g.legend(r.x + 2 * u, r.y + u + 2, k ? "INSERT 2" : "INSERT 1", ink3());
                if (type == 0) {
                    g.text_cap(r.x + 2 * u, r.y + 4 * u, kSansBold, T.fs20, NVG_ALIGN_LEFT, ink4(), "OFF");
                } else {
                    const NVGcolor tc = byp ? ink4() : ink();
                    g.text_fit(r.x + 2 * u, r.y + 4 * u + T.fs20 * T.cap_h, r.w - 4 * u, kSansBold, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, tc,
                               type < v.fx_types ? v.fx_type_name[type] : "?");
                    const int cat = type < kFxTypesMax && type < v.fx_types ? v.fx_type_cat[type] : -1;
                    if (cat >= 0 && cat != kFxNoCategory)
                        draw_fx_picture(g, {r.r() - 8 * u, r.y + u + 2, 6 * u, 3 * u}, cat, live_slot ? &v.group_fx_knob[k][0] : nullptr, tc, ink4());
                    if (refused) g.legend(r.r() - 2 * u, r.b() - 3 * u, "FULL", hex(T.rec), NVG_ALIGN_RIGHT);
                    else if (byp) g.legend(r.r() - 2 * u, r.b() - 3 * u, "BYP", amber(), NVG_ALIGN_RIGHT);
                }
                if (down_ == 100 + gi * 2 + k) g.hand(r.x + 2, r.y + 2, r.w - 4, r.h - 4, 1.f, 0, T.hand_arm, hex(T.light));
            }
            g.hrule(c.x, fader_area(gi).y, c.w, hex(T.rule));
            // The fader: the engraved dB scale, the slot, the cap.
            {
                const Rect t = travel(gi);
                const float sx = Gfx::snap(t.x + t.w * .5f);
                static const float kMaj[6] = {6, 0, -6, -12, -24, -48};
                nvgBeginPath(vg);
                for (const float d : kMaj) {
                    const float y = level_y(gi, int(std::lround(byte_of_db(d))));
                    nvgRect(vg, sx - 2 - T.scale_major, y, T.scale_major, T.rule_w);
                    nvgRect(vg, sx + 3, y, T.scale_major, T.rule_w);
                }
                nvgRect(vg, sx, t.y, T.rule_w, t.h + T.rule_w);
                nvgFillColor(vg, ink3());
                nvgFill(vg);
                for (const float d : kMaj) {
                    char tx[8];
                    std::snprintf(tx, sizeof tx, d > 0 ? "+%d" : "%d", int(d));
                    g.text(sx - 2 - T.scale_major - u * .75f, level_y(gi, int(std::lround(byte_of_db(d)))) + T.rule_w * .5f, kMono, T.fs11,
                           NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, d == 0 ? ink2() : ink3(), tx);
                }
                const float cy = level_y(gi, int(std::lround(level_[gi].x)));
                // The run under the cap, in ink2: how far the bus is open.
                g.rect(sx - 1, cy, 3, t.b() - cy + T.rule_w, muted ? ink4() : ink2());
                if (v.version >= 67 && (v.over_groups >> gi & 1u)) g.rect(sx - 10, t.y - 8, 21, 5, hex(T.clip));   // LV42: over 0 dBFS until touched
                const float cw = T.mix_cap_w, ch = T.mix_cap_h;
                g.rect(Gfx::snap(sx - cw * .5f), cy - std::floor(ch * .5f), cw, ch, muted ? ink3() : ink());
                g.rect(Gfx::snap(sx - cw * .5f) + 2, cy, cw - 4, T.rule_w, hex(T.bg));
            }
            // The readout and the mute.
            {
                const Rect r = readout(gi);
                char tx[16], num[16], unit[8];
                std::snprintf(tx, sizeof tx, "%s", v.group_level_text[gi]);
                value_unit(tx, num, sizeof num, unit, sizeof unit);
                const float vw = g.measure(kMonoBold, T.fs22, num), uw = g.measure(kLegend, T.fs_legend, "DB");
                const float x0 = r.cx() - (vw + 3 + uw) * .5f, yb = r.b() - u;
                g.text(x0, yb, kMonoBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, muted ? ink3() : ink(), num);
                g.text(x0 + vw + 3, yb, kLegend, T.fs_legend, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink3(), "dB");
                const Rect mu = mute(gi);
                g.hrule(mu.x, mu.y, mu.w);
                if (muted) g.reversed(mu.x + 1, mu.y + 1, mu.w - 1, mu.h - 1);
                g.text_cap(mu.cx(), mu.cy() - T.fs22 * T.cap_h * .5f, kSansBold, T.fs22, NVG_ALIGN_CENTER, muted ? hex(T.ink) : ink3(), "M");
            }
        }
        g.vrule(tx(), rect.y + head_h(), rect.h - head_h(), hex(T.rule));
        // The assignment table: the bank's eight tracks against NONE, G1-G4.
        {
            const float hy = rect.y + head_h() + 2 * u;
            static const char* const kHead[5] = {"NONE", "G1", "G2", "G3", "G4"};
            for (int k = 0; k < 5; ++k) {
                const Rect c = assign(0, k);
                g.legend(c.cx(), hy, kHead[k], k == 0 ? ink3() : ink2(), NVG_ALIGN_CENTER);
            }
            g.hrule(tx(), table_y(), tw());
            for (int i = 0; i < 8; ++i) {
                const int t = m.bank_first_track() + i;
                const Rect r = assign_row(i);
                g.hrule(r.x, r.b(), r.w, hex(T.rule_faint));
                if (t >= v.track_count || t >= kMaxTracks) continue;
                const TrackView& tv = v.tracks[t];
                const int own = v.group_of[t];
                char nb[16];
                std::snprintf(nb, sizeof nb, "%02d", t + 1);
                g.text_cap(r.x + 2 * u, r.y + u + 2, kMono, T.fs11, NVG_ALIGN_LEFT, track_col(tv.colour), nb);
                g.text_fit(r.x + 2 * u, r.b() - 2 * u, name_w() - 3 * u, kSansBold, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                           t == v.selected_track ? ink() : ink2(), tv.name);
                if (t == v.selected_track) g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 1.f, 0, T.hand_arm, hex(T.light));
                for (int k = 0; k < 5; ++k) {
                    const Rect c = assign(i, k);
                    const bool on = own == k;
                    if (on && k) g.reversed(Gfx::snap(c.cx()) - 2 * u, Gfx::snap(c.cy()) - 1.5f * u, 4 * u, 3 * u);
                    else if (on) g.rect(Gfx::snap(c.cx()) - 3, Gfx::snap(c.cy()) - 1, 7, 3, ink3());
                    else g.rect(Gfx::snap(c.cx()) - 1, Gfx::snap(c.cy()) - 1, 3, 3, ink4());
                }
            }
            const float ny = table_y() + 8 * row_h() + 2 * u;
            g.legend(tx() + 2 * u, ny, "A TAP PUTS THE TRACK IN THAT GROUP", ink3());
            g.legend(tx() + 2 * u, ny + 3 * u, "ITS DRY SOUND LEAVES THE MIX FOR THE BUS;", ink3());
            g.legend(tx() + 2 * u, ny + 6 * u, "ITS SENDS STAY ITS OWN. A DRUM TRACK IN A", ink3());
            g.legend(tx() + 2 * u, ny + 9 * u, "GROUP LEAVES THE DRUM BUS.", ink3());
        }
    }

    // ------------------------------------------------------------------------------------------- touch
    // Which control: 0..3 a fader, 10..13 a mute, 100 + 2 g + k an insert, 200 + 8 i + g a table cell (g 0 none).
    int hit(float x, float y) const {
        for (int g = 0; g < kGroupBuses; ++g) {
            const Rect fa = fader_area(g);
            if (Rect{fa.x, fa.y, fa.w, fa.h}.contains(x, y)) return g;
            if (mute(g).contains(x, y)) return 10 + g;
            for (int k = 0; k < 2; ++k) if (insert(g, k).contains(x, y)) return 100 + g * 2 + k;
            if (gname(g).contains(x, y) || members(g).contains(x, y)) return 20 + g;
        }
        for (int i = 0; i < 8; ++i)
            for (int g = 0; g < 5; ++g)
                if (assign(i, g).contains(x, y)) return 200 + i * 8 + g;
        return -1;
    }
    int byte_at(int g, float y) const {
        const Rect t = travel(g);
        return int(std::lround(std::clamp((t.b() - y) / t.h, 0.f, 1.f) * float(kTop)));
    }

    bool press(Frame& f, Pointer& p) override {
        const int h = hit(p.x, p.y);
        down_ = h;
        {   // LV42: a touch on a bus forgets its clip flag
            const int gi = h >= 0 && h < 4 ? h : h >= 10 && h < 14 ? h - 10 : h >= 20 && h < 24 ? h - 20 : h >= 100 && h < 108 ? (h - 100) / 2 : -1;
            if (gi >= 0 && f.m.ev.version >= 67 && (f.m.ev.over_groups >> gi & 1u)) f.act.cmd(Cmd::OverClear, 0, 0, kOverGroup, gi);
        }
        if (h >= 0 && h < 4) {
            drag_g_ = h;
            drag_v_ = byte_at(h, p.y);
            f.act.cmd(Cmd::GroupSet, uint8_t(h), 0, kGrpLevel, int16_t(drag_v_), 0);
        }
        return h >= 0;
    }
    void drag(Frame& f, Pointer& p) override {
        if (drag_g_ < 0) return;
        const int v = byte_at(drag_g_, p.y);
        if (v != drag_v_) {
            drag_v_ = v;
            f.act.cmd(Cmd::GroupSet, uint8_t(drag_g_), 0, kGrpLevel, int16_t(v), 0);
        }
    }
    void release(Frame& f, Pointer& p) override {
        const Model& m = f.m;
        const EngineView& v = m.ev;
        const int was = down_, g = drag_g_;
        down_ = -1;
        drag_g_ = -1;
        if (was < 0) return;
        if (g >= 0) {   // a double tap on the fader: back to 0 dB
            if (!p.moved && f.now - last_tap_t_ < T.double_tap_s && last_tap_g_ == g) {
                f.act.cmd(Cmd::GroupSet, uint8_t(g), 0, kGrpLevel, kUnity, 0);
                last_tap_t_ = -100;
            } else {
                last_tap_t_ = f.now;
                last_tap_g_ = g;
            }
            return;
        }
        if (p.moved || hit(p.x, p.y) != was) return;
        if (was >= 10 && was < 14) { f.act.cmd(Cmd::GroupSet, uint8_t(was - 10), 0, kGrpMute, 2, 0); return; }
        if ((was >= 20 && was < 24) || (was >= 100 && was < 108)) {
            const int gi = was >= 100 ? (was - 100) / 2 : was - 20;
            if (v.group_edit == gi + 1) {   // the group the engine addresses: the sheet for an insert
                if (was >= 100) f.act.app().open_fx_sheet(kFxPanelGroup1 + (was - 100) % 2);
                return;
            }
            for (int t = 0; t < v.track_count && t < kMaxTracks; ++t)   // select its first track: the knobs and sheet follow
                if (v.group_of[t] == gi + 1) { f.act.cmd(Cmd::SelectTrack, uint8_t(t)); return; }
            char tx[32];
            std::snprintf(tx, sizeof tx, "G%d HAS NO TRACKS YET", gi + 1);
            f.act.toast(tx);
            return;
        }
        if (was >= 200) {
            const int i = (was - 200) / 8, g2 = (was - 200) % 8, t = m.bank_first_track() + i;
            if (t < v.track_count) f.act.cmd(Cmd::GroupSet, uint8_t(t), 0, kGrpAssign, int16_t(g2), 0);
        }
    }

private:
    Spring level_[kGroupBuses] = {Spring(0, T.sp_value), Spring(0, T.sp_value), Spring(0, T.sp_value), Spring(0, T.sp_value)};
    bool seen_ = false;
    int down_ = -1, drag_g_ = -1, drag_v_ = 0, last_tap_g_ = -1;
    double last_tap_t_ = -100;
};

}  // namespace

Widget* make_group_view(Widget& parent) { return parent.add<GroupView>(); }

}  // namespace kern::ui
