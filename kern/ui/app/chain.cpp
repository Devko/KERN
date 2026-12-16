// KERN UI: CHAIN, the song (03 §3 NAVIGATE). Shown while NAVIGATE is latched or held. Top: the
// chain as a row of pattern blocks in their colours and names, the playing one lit with a playhead
// running through it, the next one marked, a jump waiting pulses amber; when the chain advances the
// row slides one block left and the new block lands. Bottom: the whole project, both banks, with
// how often each pattern appears in the chain.
//
// The instrument panel (look.panel, spikes/ui-look-2/panel): the song is a ruled timeline. A title
// row of ruled cells (SONG, CHAIN, SLOT, the append prompt, NEXT, IN); a ruler with the slot numbers
// in fine print and the playhead's caret; the blocks two modules wide, sharing their rules (slot
// label and ID mark, the name, NOW's bars on an engraved scale), NOW reversed, NEXT / JUMP in amber
// frames, the played ones in ink4; a repeat sign (chain on) or a final bar line (off) after the
// last; the NAVIGATE pads' window as crop marks. Below, the project's 16 patterns as a ruled 8 x 2
// table on the same columns: label, ID mark, name, which slots use it.
//
// KS3 (SQ7, SQ10; docs/concept/21-kits-and-sections.md): each block carries its song section: ×n
// when it plays more than once, the fields it sets in fine print under the name ("SCN 1/2 · E+40"),
// the kit its bank plays when the project uses kits; NOW says which play this is ("PLAY 1 OF 3"),
// and a repeat waiting is NEXT "AGAIN", not a jump. A slot held on the panel (SurfaceView
// held_slot: its section on the Q-Links, the strip shows the fields) is in the hand's crop marks.
// The title row's SECTION cell is NOW's section, the KIT cell the kit heard, amber "1 → 2" while
// the next pattern brings another kit (it swaps at that pattern's line). The project's legend row
// names each letter's kit.
//
// Touch: a block = jump there at the end of the pattern (ChainJump); long press = jump now, delete
// the slot, name and colour, the section: the state now (SectionCapture) or plain (SectionClear). A project tile = queue it; long press = append to the chain, switch
// now, name and colour.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/feedback_fx.hpp"
#include "ui/app/theme.hpp"
#include "ui/kit/layer.hpp"
#include "core/project.hpp"   // kChainEnd*
#include "personalities/step/song_view.hpp"
#include "ui/app/auto_lines.hpp"
#include "ui/app/song_return_ui.hpp"
#include "ui/app/stage_grid.hpp"

namespace kern::ui {
namespace {

const float &kBlockW = T.chain_block_w, &kBlockH = T.chain_block_h, &kBlockGap = T.chain_block_gap;
// KS3 (panel): the title row's KIT cell starts this many modules in (SECTION 6-9, KIT 9-11); a
// block's section line and NOW's play count sit this many units down the block.
const float &kKitCellM = T.chain_kit_cell_m, &kSecLineU = T.chain_sec_line_u, &kPlayLineU = T.chain_play_line_u;
inline float kPitch() { return kBlockW + kBlockGap; }

class ChainPage : public Widget {
public:
    ChainPage() { lines_ = make_auto_lines(*this, &scroll_.x); }
    bool hittable() const override { return true; }

    // Two slabs (Graphite & Light, spikes/ui-look): the song on top (title row, the chain row in a
    // recessed well, the pad window), the project under it (both banks as tiles).
    void layout() override {
        if (panel_look()) {
            // Full-width bands on the 8 px unit: title, ruler, blocks, the pads' line, the project.
            const float ty = rect.y + T.chain_title_h, ry = ty + T.chain_ruler_h;
            top_ = {rect.x, rect.y, rect.w, T.chain_title_h};
            well_ = {rect.x, ty, rect.w, T.chain_ruler_h + kBlockH + T.chain_tag_h};
            row_ = {rect.x, ry, rect.w, kBlockH};
            return_ = {rect.x, well_.b(), rect.w, song_return::kHeight};
            proj_ = {rect.x, return_.b(), rect.w, rect.b() - return_.b()};
            song_ = {rect.x, rect.y, rect.w, return_.y - rect.y};
            lines_->rect = proj_;
            return;
        }
        const float y0 = rect.y + 12;
        song_ = {16, y0, rect.w - 32, 52 + kBlockH + 28 + 24 + song_return::kHeight};
        top_ = {song_.x + 18, y0 + 8, song_.w - 36, 40};
        well_ = {song_.x + 12, y0 + 52, song_.w - 24, kBlockH + 28};
        row_ = {well_.x + 12, well_.y + 14, well_.w - 24, kBlockH};
        return_ = {top_.x, song_.b() - song_return::kHeight - 4, top_.w, song_return::kHeight};
        proj_ = {16, song_.b() + 12, rect.w - 32, rect.b() - song_.b() - 24};
    }

    // v6 publishers only; an older engine has no chain.
    static bool has_chain(const Model& m) { return m.ev.version >= 6; }

    void update(Frame& f) override {
        const Model& m = f.m;
        if (m.ev.version < 78 || !m.engine) stage_open_ = false;
        lines_->visible = panel_look() && !stage_open_;
        auto_lines_place(lines_, row_.x, kPitch());
        if (lines_->visible) lines_->update(f);
        follow_bank(m);
        const int pos = has_chain(m) && m.ev.chain_pos != 255 ? m.ev.chain_pos : -1;
        if (pos != pos_) {
            if (pos >= 0 && pos_ >= 0 && pos != pos_) {
                land_t_ = f.now;
                land_.snap(1.10f);
                land_.set(1.f);
            }
            pos_ = pos;
        }
        // Keep one played block visible on the left; the row slides (critically damped) on advance.
        // The playing block always sits second from the left (one played block before it), so the
        // eyes find NOW in the same place; on every advance the row slides one block left.
        const int len = has_chain(m) ? m.ev.chain_len : 0;
        const float target = float((pos_ < 0 ? 0 : pos_) - 1);
        scroll_.set(target);
        if (first_) { scroll_.snap(target); first_ = false; }
        if (scroll_.step(f.dt)) f.keep_alive();
        if (land_.step(f.dt)) f.keep_alive();
        if (f.now - land_t_ < 0.7) f.keep_alive();
        edit_.set(m.sv.chain_edit || held_empty(m) ? 1.f : 0.f);   // the end slot shows where a pattern lands
        if (edit_.step(f.dt)) f.keep_alive();
        if (len != len_) {
            if (len > len_ && len_ >= 0) { grow_t_ = f.now; }
            len_ = len;
        }
        if (f.now - grow_t_ < 0.5) f.keep_alive();
        if (m.ev.playing) f.keep_alive();
    }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const bool ok = has_chain(m);
        const int len = ok ? m.ev.chain_len : 0;
        const bool on = ok && m.ev.chain_on;
        const bool loops = on && m.ev.chain_end == kChainEndLoop;   // END LAST / STOP: no wrap
        const int next = ok && m.ev.chain_next != 255 ? m.ev.chain_next : -1;
        const float beat_s = 60.f / std::max(20.f, m.ev.bpm);
        const float pulse = m.ev.playing ? decay(m.beat_phase() * beat_s, T.pulse_beat) : 0.5f;
        const int L = m.cycle_len();
        const double cpos = m.cycle_pos(), rem = double(L) - cpos;

        // The matte surfaces and the project's resting tiles come from the layer (prepare()).
        if (layer_.valid()) layer_.draw_region(vg, 0, 0, rect.w, rect.h, rect.x, rect.y);
        else draw_static(f);

        // Title row: SONG, chain on/off, slot n of len, time to the next block.
        const float cy = top_.cy();
        g.text(top_.x, cy, kSansBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), "SONG");
        float x = top_.x + 84;
        {
            // The chain chip: lit green while the song loops (it is live), a recessed pill when off.
            const char* s = !on ? "CHAIN OFF" : m.ev.chain_end == kChainEndLast ? "CHAIN ON \xC2\xB7 END LAST"
                             : m.ev.chain_end == kChainEndStop ? "CHAIN ON \xC2\xB7 END STOP" : "CHAIN ON";
            const float w = g.measure(kSansSemi, T.fs11, s) + 40, y = cy - 13;
            if (on) {
                g.rrect(x, y, w, 26, T.r13, hex(T.ok, 0.08f));
                g.rrect_stroke(x, y, w, 26, T.r13, T.sw1, hex(T.ok, 0.25f));
                g.glow_circle(x + 14, cy, 3.5f, T.glow8, hex(T.ok, 0.6f));
            } else {
                g.recess(x, y, w, 26, T.r13);
            }
            g.circle(x + 14, cy, 3.5f, on ? hex(T.ok) : hex(T.faint));
            g.label(x + 26, cy + .5f, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(on ? T.text : T.text3), s);
            x += w + 26;
        }
        if (len > 0) {
            const int shown = pos_ >= 0 ? pos_ + 1 : 0;
            x += g.label(x, cy + 1, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "SLOT") + 10;
            x += g.textf(x, cy + 1, kMonoBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), "%02d", shown);
            g.textf(x + 6, cy + 2, kMonoBold, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "/ %02d", len);
        }
        if (next >= 0 && m.ev.playing) {
            // NEXT IN <n> BARS | BEATS: caps labels around a mono count; amber while a jump waits.
            const bool jump = next != (pos_ + 1) % std::max(1, len) || m.ev.queued_pattern != 255;
            const bool bars = rem > double(m.bar16());
            const int n = bars ? bars_left(rem, m.bar16()) : beats_left(rem, m.beat16());
            const char* unit = bars ? "BARS" : n == 1 ? "BEAT" : "BEATS";
            const NVGcolor lc = jump ? mix(hex(T.queue), hex(T.light), 0.4f * pulse) : hex(T.text3);
            const NVGcolor nc = jump ? lc : hex(T.text);
            char ns[16];
            std::snprintf(ns, sizeof ns, "%d", n);
            float rx = top_.r() - label_w(g, T.fs11, unit) - 8 - g.measure(kMonoBold, T.fs22, ns) - 8 - label_w(g, T.fs11, "NEXT IN");
            rx += g.label(rx, cy + 1, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, lc, "NEXT IN") + 8;
            rx += g.text(rx, cy + 1, kMonoBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, nc, ns) + 8;
            g.label(rx, cy + 1, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, lc, unit);
        }

        // The row of blocks, in the recessed well across the song slab.
        nvgSave(vg);
        nvgScissor(vg, well_.x + 2, row_.y - 30, well_.w - 4, row_.h + 60);
        if (len == 0) {
            g.text(row_.cx(), row_.cy() - 14, kSansBold, T.fs24, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.text2),
                   ok ? "The chain is empty" : "This engine has no chain");
            if (ok)
                g.text(row_.cx(), row_.cy() + 20, kSansSemi, T.fs17, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.text3),
                       "Hold NAVIGATE and press patterns to append, or long press a pattern below");
        }
        const float sx = row_.x - scroll_.x * kPitch();
        for (int i = 0; i < len; ++i) {
            const float bx = sx + float(i) * kPitch();
            if (bx > well_.r() + 8 || bx + kBlockW < well_.x - 8) continue;
            draw_block(f, i, bx, row_.y, pulse, cpos, L, next, false);
        }
        // Chain on: the song loops, so its start follows the end, ghosted, after a loop mark.
        float loop_x = -1;
        if (loops && len > 0 && edit_.x < 0.01f) {
            const float mx = sx + float(len) * kPitch() - kBlockGap / 2;
            nvgSave(vg);
            nvgGlobalAlpha(vg, 0.35f);
            for (int j = 0; j < kChainLen; ++j) {
                const float bx = sx + float(len + j) * kPitch();
                if (bx > well_.r() + 8) break;
                draw_block(f, j % len, bx, row_.y, pulse, cpos, L, next, true);
            }
            nvgRestore(vg);
            if (mx < well_.r()) loop_x = mx;
        }
        // NAVIGATE held: the slot the next pattern pad appends to, pulsing amber (it will happen).
        if (edit_.x > 0.01f && len < kChainLen) {
            const float bx = sx + float(len) * kPitch(), k = edit_.x;
            const NVGcolor c = hex(T.queue, (0.45f + 0.45f * pulse) * k);
            halo(vg, {bx, row_.y, kBlockW, kBlockH}, T.r12, T.glow10, hex(T.queue, (0.1f + 0.25f * pulse) * k));
            g.rrect(bx, row_.y, kBlockW, kBlockH, T.r12, hex(T.recess));
            g.rrect_stroke(bx + 1, row_.y + 1, kBlockW - 2, kBlockH - 2, T.r12, T.sw2, c);
            g.text(bx + kBlockW / 2, row_.y + kBlockH / 2 - 8, kSansBold, T.fs44, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, c, "+");
            g.label(bx + kBlockW / 2, row_.y + kBlockH / 2 + 34, T.fs11, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, c, "PRESS A PATTERN");
        } else if (len > 0 && len < kChainLen && !on) {
            const float bx = sx + float(len) * kPitch();
            g.label(bx + 8, row_.y + kBlockH / 2, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "END");
        }
        // Pads: which slots the NAVIGATE pads show (rows 1-4: 32 slots from chain_scroll). The hand's
        // window: a white frame with a soft outer light around those blocks, a PADS tab under it.
        Rect win{};
        if (ok && m.sv.peek == Mode::Navigate && len > 0) {
            const int a = m.sv.chain_scroll, b = std::min(len, a + 32) - 1;
            if (b >= a) {
                const float x0 = sx + float(a) * kPitch() - 6, x1 = sx + float(b) * kPitch() + kBlockW + 6;
                if (x1 > well_.x && x0 < well_.r()) {
                    win = {x0, row_.y - 6, x1 - x0, row_.h + 12};
                    halo(vg, win, T.r14, T.glow14, hex(T.light, 0.22f));
                    g.rrect_stroke(win.x, win.y, win.w, win.h, T.r14, T.sw2, hex(T.light, 0.92f));
                    win.x = std::max(win.x, well_.x + 4);
                    win.w = std::min(x1, well_.r() - 4) - win.x;
                    // The chain runs to 64 slots on two pad pages: the arrow keys UP / DOWN turn them.
                    std::snprintf(win_txt_, sizeof win_txt_, "PADS  \xC2\xB7  SLOTS %d-%d%s", a + 1, b + 1,
                                  a > 0 ? "  \xC2\xB7  UP: 1-32" : len >= 32 ? "  \xC2\xB7  DOWN: 33-64" : "");
                }
            }
        }
        // The loop mark, over the pad window's edge when they meet.
        if (loop_x >= 0) {
            g.rect(loop_x - 1, well_.y + 6, 2, well_.h - 12, hex(T.text3, 0.5f));
            g.circle(loop_x, row_.cy(), 14, hex(T.float_hi));
            g.text(loop_x, row_.cy() + 1, kSansBold, T.fs16, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.text2), "\xE2\x86\xBA");
        }
        nvgRestore(vg);
        // Edges fade into the well so the row reads as continuing.
        if (scroll_.x > 0.05f) fade(vg, well_.x + 2, well_.y + 2, 40, well_.h - 4, true);
        if ((on && len > 0) || sx + float(len + 1) * kPitch() > row_.r()) fade(vg, well_.r() - 42, well_.y + 2, 40, well_.h - 4, false);
        if (win.w > 0) {
            const float tw = label_w(g, T.fs10, win_txt_) + 20;
            const float tx = std::min(win.x + 14, well_.r() - tw - 8), ty = win.b() - 2;
            g.glow_rect(tx, ty, tw, 20, T.r6, T.glow12, hex(T.light, 0.22f));
            g.rrect(tx, ty, tw, 20, T.r6, hex(T.invert));
            g.label(tx + 10, ty + 10.5f, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.ink), win_txt_);
        }

        // The project's live tiles: the playing pattern (lit) and the queued one (pulsing).
        int uses[kPatternSlots];
        count_uses(m, uses);
        for (int p = bank_ * 16; p < bank_ * 16 + 16; ++p)
            if (live_tile(m, p)) draw_tile(f, p, pulse, uses[p]);
        // Pattern receipts on the tiles (feedback_fx.hpp): COPY's source glows, a paste lands with
        // the source's ghost, a clear flashes red.
        auto tile_cell = [&](int p, Cell& out) {
            if (!in_bank(p)) return false;
            const Rect c = tile(p);
            out = {c.x, c.y, c.w, c.h, T.r10};
            return true;
        };
        fx_pattern_receipts(g, f.act.app().fx(), m.sv, tile_cell, nullptr);
        stage_draw(f);
    }

    // Static content (slabs, the well, the project's resting tiles) is cached in a layer and
    // re-rendered only when its key changes.
    void prepare(Frame& f) override {
        const uint64_t k = panel_look() ? panel_key(f.m) : static_key(f.m);
        if (k == layer_key_ && f.px_scale == layer_scale_ && layer_.valid()) return;
        NVGcontext* vg = f.vg;
        if (!layer_.begin(vg, rect.w, rect.h, f.px_scale)) return;
        layer_.clear(0, 0, rect.w, rect.h);
        nvgSave(vg);
        nvgTranslate(vg, -rect.x, -rect.y);
        layer_pass_ = true;
        if (panel_look()) draw_static_panel(f, true);
        else draw_static(f);
        layer_pass_ = false;
        layer_timeline_ = panel_look();
        nvgRestore(vg);
        layer_.end();
        layer_key_ = k;
        layer_scale_ = f.px_scale;
    }
    uint64_t static_key(const Model& m) const {
        struct K {
            float x, y, w, h;
            int cur, q, bank;
            uint64_t used[2];
            int uses[kPatternSlots];
            uint32_t col[kPatternSlots];
            uint8_t named[kPatternSlots];
        } k{};
        k.x = rect.x; k.y = rect.y; k.w = rect.w; k.h = rect.h;
        k.cur = m.ev.pattern; k.q = m.ev.queued_pattern; k.bank = bank_;
        k.used[0] = m.ev.pattern_used[0]; k.used[1] = m.ev.pattern_used[1];
        count_uses(m, k.uses);
        for (int p = 0; p < kPatternSlots; ++p) {
            k.col[p] = uint32_t(m.pattern_colour(p));
            k.named[p] = m.pattern_named(p);
        }
        uint64_t h = fnv(&k, sizeof k);
        for (int p = bank_ * 16; p < bank_ * 16 + 16; ++p) {
            const char* n = m.pattern_name(p);
            h = fnv(n, unsigned(std::strlen(n)) + 1, h);
        }
        return h;
    }
    // The panel's layer: the title row's rules and the project's table (every tile: NOW, the
    // queued one and the slots that use each pattern change it).
    uint64_t panel_key(const Model& m) const {
        const SongState st = song_state(m);
        struct K {
            float x, y, w, h;
            int cur, q, len, ok, bank, nav;
            uint64_t used[2];
            uint8_t chain[kChainLen];
            uint32_t col[kPatternSlots];
            uint8_t named[kPatternSlots];
        } k{};
        k.x = rect.x; k.y = rect.y; k.w = rect.w; k.h = rect.h;
        k.cur = m.ev.pattern; k.q = st.queued ? st.qpat : -1;
        k.len = st.len; k.ok = st.ok; k.bank = bank_; k.nav = m.sv.peek == Mode::Navigate;
        k.used[0] = m.ev.pattern_used[0]; k.used[1] = m.ev.pattern_used[1];
        if (st.ok) std::memcpy(k.chain, m.ev.chain, sizeof k.chain);
        for (int p = 0; p < kPatternSlots; ++p) {
            k.col[p] = uint32_t(m.pattern_colour(p));
            k.named[p] = m.pattern_named(p);
        }
        uint64_t h = fnv(&k, sizeof k, 0x9e3779b97f4a7c15ull);
        // The timeline at rest: where it stands, what NOW / NEXT are, what follows, the pads' window.
        struct TK {
            int pos, next, jump, edit, nav, scroll;
            float target;
        } t{};
        t.pos = pos_; t.next = st.next; t.jump = st.jump; t.edit = edit_.x > 0.5f;
        t.nav = m.sv.peek == Mode::Navigate; t.scroll = m.sv.chain_scroll; t.target = scroll_.target;
        h = fnv(&t, sizeof t, h);
        // KS3: the sections, the kits, the held slot, the plays left.
        if (song_view::has_sections(m.ev)) {
            struct SK {
                uint8_t kit_live, rep_left, held, shown;
                uint16_t used;
                uint8_t bank_kit[kKitBanks];
            } sk{};
            sk.kit_live = m.ev.kit_live; sk.rep_left = m.ev.chain_rep_left; sk.used = m.ev.kits_used;
            sk.held = uint8_t(song_view::held_slot(m.ev, m.sv) + 1); sk.shown = song_view::kits_shown(m.ev);
            std::memcpy(sk.bank_kit, m.ev.bank_kit, sizeof sk.bank_kit);
            h = fnv(&sk, sizeof sk, h);
            h = fnv(m.ev.section, unsigned(sizeof(Section)) * unsigned(std::min<int>(st.len, kChainLen)), h);
        }
        for (int p = bank_ * 16; p < bank_ * 16 + 16; ++p) {
            const char* n = m.pattern_name(p);
            h = fnv(n, unsigned(std::strlen(n)) + 1, h);
        }
        return h;
    }
    // An empty slot held on the pads (SurfaceView.held_slot at or past the chain's end).
    static bool held_empty(const Model& m) {
        return song_view::has_sections(m.ev) && m.sv.held_slot < kChainLen && m.sv.held_slot >= m.ev.chain_len;
    }
    static void count_uses(const Model& m, int* uses) {
        for (int p = 0; p < kPatternSlots; ++p) uses[p] = 0;
        if (has_chain(m))
            for (int i = 0; i < m.ev.chain_len && i < kChainLen; ++i) ++uses[pattern_slot(m.ev.chain[i])];
    }
    static bool live_tile(const Model& m, int p) { return p == m.ev.pattern || p == m.ev.queued_pattern; }

    void draw_static(Frame& f) {
        Gfx& g = f.g;
        const Model& m = f.m;
        g.slab(song_.x, song_.y, song_.w, song_.h, T.r14);
        g.slab(proj_.x, proj_.y, proj_.w, proj_.h, T.r14);
        g.recess(well_.x, well_.y, well_.w, well_.h, T.r12);
        const Rect r = proj_;
        g.label(r.x + 18, r.y + 22, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "PROJECT");
        g.text(r.x + 100, r.y + 22, kSansSemi, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3),
               "tap = queue  \xC2\xB7  long press = append to the chain, name and colour");
        const char la[2] = {char('A' + 2 * bank_), 0}, lb[2] = {char('B' + 2 * bank_), 0};
        g.text(r.x + 30, tile(bank_ * 16).cy(), kSansBold, T.fs20, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.text3), la);
        g.text(r.x + 30, tile(bank_ * 16 + 8).cy(), kSansBold, T.fs20, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.text3), lb);
        int uses[kPatternSlots];
        count_uses(m, uses);
        for (int p = bank_ * 16; p < bank_ * 16 + 16; ++p)
            if (!live_tile(m, p)) draw_tile(f, p, 0.f, uses[p]);
    }

    void draw_block(Frame& f, int i, float bx, float by, float pulse, double cpos, int L, int next, bool ghost) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int p = pattern_slot(m.ev.chain[i]);
        const NVGcolor pc = pattern_col(m, p);
        const bool cur = !ghost && i == pos_, played = !ghost && pos_ >= 0 && i < pos_;
        const bool nx = !ghost && i == next && !cur;
        const bool jump = nx && pos_ >= 0 && next != (pos_ + 1) % std::max(1, int(m.ev.chain_len));
        const bool queued = nx && m.ev.queued_pattern != 255;
        const float w = kBlockW, h = kBlockH;
        char slot[8], num[16];   // enough for a full signed int, including the terminator
        pattern_label(slot, sizeof slot, p);
        std::snprintf(num, sizeof num, "%02d", i + 1);
        const char* name = m.pattern_name(p);
        nvgSave(vg);
        float sc = 1.f;
        if (cur) sc = land_.x;
        // A block appended a moment ago grows in.
        if (!ghost && i == len_ - 1 && f.now - grow_t_ < 0.5) sc *= 0.85f + 0.15f * ease::out_back(clamp01(float(f.now - grow_t_) / 0.35f));
        nvgTranslate(vg, bx + w / 2, by + h / 2);
        nvgScale(vg, sc, sc);
        nvgTranslate(vg, -(bx + w / 2), -(by + h / 2));
        if (cur) {
            // Playing: lit in its colour with light under it, a burst as it lands, the playhead beam.
            const float age = float(f.now - land_t_);
            if (age < 0.6f) g.glow_rect(bx, by, w, h, T.r12, 40 * age / 0.6f + 6, scale_alpha(pc, 0.7f * (1 - age / 0.6f)));
            g.glow_rect(bx, by, w, h, T.r12, T.glow22, scale_alpha(pc, 0.45f));
            g.rrect(bx, by, w, h, T.r12, hex(T.recess));
            g.lit(bx, by, w, h, T.r12, pc);
            // Progress through the pattern: the played part a shade darker.
            const float ph = float(std::clamp(cpos / double(std::max(1, L)), 0.0, 1.0));
            nvgSave(vg);
            nvgIntersectScissor(vg, bx, by, w * ph, h);
            g.rrect(bx, by, w, h, T.r12, hex(T.shadow, 0.2f));
            nvgRestore(vg);
            g.rrect(bx + 10, by + h - 12, w - 20, 4, T.r2, hex(T.ink, 0.28f));
            if (m.ev.playing) g.beam(bx + w * ph, by, h);
            g.text(bx + 12, by + 18, kMonoBold, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.ink, 0.6f), num);
            g.text(bx + w - 12, by + 18, kMonoBold, T.fs13, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.ink, 0.55f), slot);
            const float size = fit_size(g, kSansBold, T.fs30, w - 20, name, T.fs15);
            g.text(bx + w / 2, by + h / 2 + 4, kSansBold, size, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.ink), name);
            const float nw = label_w(g, T.fs11, "NOW") + 14, nx0 = bx + (w - nw) / 2;
            play_mark(vg, nx0 + 3, by + h - 28, hex(T.ink, 0.6f));
            g.label(nx0 + 14, by + h - 28, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.ink, 0.7f), "NOW");
        } else {
            // At rest: a matte slab with the pattern's colour bar; played ones sink back.
            face(g, bx, by, w, h, T.r12, pc, played ? 0.f : 0.07f, played ? 0.f : 0.5f);
            g.rrect(bx + 10, by + h - 12, w - 20, 4, T.r2, scale_alpha(pc, played ? 0.35f : 0.9f));
            g.text(bx + 12, by + 18, kMonoBold, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(played ? T.faint : T.text2), num);
            g.text(bx + w - 12, by + 18, kMonoBold, T.fs13, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(played ? T.faint : T.text3), slot);
            const float size = fit_size(g, kSansBold, T.fs28, w - 20, name, T.fs15);
            g.text(bx + w / 2, by + h / 2 + 4, kSansBold, size, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                   played ? hex(T.text3) : mix(hex(T.text), pc, 0.25f), name);
            if (nx) {
                // Next: amber outline and a little amber light; a jump (or a queued pattern) pulses.
                const bool hot = jump || queued;
                const NVGcolor qc = hex(T.queue, hot ? 0.55f + 0.45f * pulse : 0.95f);
                halo(vg, {bx, by, w, h}, T.r12, T.glow10, hex(T.queue, hot ? 0.15f + 0.35f * pulse : 0.3f));
                g.rrect_stroke(bx + 1, by + 1, w - 2, h - 2, T.r12, hot ? T.sw2_5 : T.sw2, qc);
                g.label(bx + w / 2, by + h - 28, T.fs11, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, qc, jump ? "JUMP" : "NEXT");
            }
        }
        nvgRestore(vg);
        // A dot from NOW to NEXT when they are neighbours, in the gap.
        if (cur && next == i + 1 && !ghost) {
            const float ax = bx + w + kBlockGap / 2;
            g.circle(ax, by + h / 2, 3, hex(T.queue, 0.8f));
        }
    }

    void draw_tile(Frame& f, int p, float pulse, int uses) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const Rect c = tile(p);
        const bool cur = p == m.ev.pattern, q = p == m.ev.queued_pattern;
        const bool used = m.pattern_used(p), named = m.pattern_named(p);
        const NVGcolor pc = pattern_col(m, p);
        char slot[8];
        pattern_label(slot, sizeof slot, p);
        if (cur) {
            // Playing: lit in its colour with light under it.
            g.glow_rect(c.x, c.y, c.w, c.h, T.r10, T.glow22, scale_alpha(pc, 0.45f));
            g.rrect(c.x, c.y, c.w, c.h, T.r10, hex(T.recess));
            g.lit(c.x, c.y, c.w, c.h, T.r10, pc);
            g.rrect(c.x + 10, c.b() - 10, c.w - 20, 3, T.r2, hex(T.ink, 0.28f));
        } else if (used || q) {
            g.slab(c.x, c.y, c.w, c.h, T.r10, 0.5f);
            g.rrect(c.x, c.y, c.w, c.h, T.r10, scale_alpha(pc, q ? 0.06f + 0.12f * pulse : 0.07f));
            g.rrect(c.x + 10, c.b() - 10, c.w - 20, 3, T.r2, scale_alpha(pc, used ? 0.9f : 0.45f));
            if (q) {
                // Queued: amber, pulsing on the beat.
                halo(f.vg, c, T.r10, T.glow10, hex(T.queue, 0.15f + 0.35f * pulse));
                g.rrect_stroke(c.x + 1, c.y + 1, c.w - 2, c.h - 2, T.r10, T.sw2, hex(T.queue, 0.55f + 0.45f * pulse));
                g.label(c.cx(), c.b() - 24, T.fs11, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.queue, 0.55f + 0.45f * pulse), "NEXT");
            }
        } else {
            g.recess(c.x, c.y, c.w, c.h, T.r10);
            if (named) g.rrect(c.x + 10, c.b() - 10, c.w - 20, 3, T.r2, scale_alpha(pc, 0.35f));   // named, still empty
            else g.rrect(c.x + 10, c.y + 26, 14, 2, T.r1_5, hex(T.track_off));
        }
        const NVGcolor tc = cur ? hex(T.ink, 0.55f) : used || q ? hex(T.text3) : hex(T.faint);
        g.text(c.x + 10, c.y + 15, kMonoBold, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, tc, slot);
        if (cur) play_mark(f.vg, c.x + 14 + g.measure(kMonoBold, T.fs12, slot), c.y + 15, hex(T.ink, 0.5f));
        if (named || used) {
            const char* name = m.pattern_name(p);
            const float size = fit_size(g, kSansBold, T.fs22, c.w - 16, name, T.fs12);
            g.text(c.cx(), c.cy() + 4, kSansBold, size, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                   cur ? hex(T.ink) : used || q ? mix(hex(T.text), pc, 0.25f) : scale_alpha(pc, 0.6f), name);
        }
        if (uses) {
            // How often it appears in the chain: a small chip, recessed into the tile.
            char u[8];
            std::snprintf(u, sizeof u, "\xC3\x97%d", uses);
            const float uw = g.measure(kMonoBold, T.fs13, u) + 12;
            g.rrect(c.r() - uw - 6, c.y + 6, uw, 19, T.r9, cur ? hex(T.ink, 0.22f) : hex(T.recess, 0.85f));
            g.text(c.r() - 6 - uw / 2, c.y + 16, kMonoBold, T.fs13, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                   cur ? hex(T.ink) : hex(T.text2), u);
        }
    }

    // ---------------------------------------------------------------- the instrument panel

    // What waits in the song: the next slot is a jump (not the slot after NOW) or a queued pattern.
    struct SongState {
        bool ok = false, on = false;
        bool loops = false;   // on, END LOOP: slot 1 follows the last
        int len = 0, next = -1;
        bool jump = false, queued = false;
        bool again = false;   // KS3: the next play is NOW's slot again (its section's repeats)
        bool hold = false;    // WM4: HOLD (CLIP, LAUNCH 1): NOW's slot again until released
        int qpat = -1;   // the queued pattern (EngineView.queued_pattern), -1 none
        bool waiting() const { return (next >= 0 && jump) || queued; }
    };
    SongState song_state(const Model& m) const {
        SongState s;
        s.ok = has_chain(m);
        s.len = s.ok ? m.ev.chain_len : 0;
        s.on = s.ok && m.ev.chain_on;
        s.loops = s.on && m.ev.chain_end == kChainEndLoop;
        s.next = s.ok && m.ev.chain_next != 255 ? m.ev.chain_next : -1;
        s.hold = m.ev.version >= 39 && (m.ev.song_flags & kSongFlagHold) && s.next >= 0 && s.next == pos_;
        s.again = s.next >= 0 && s.next == pos_ && m.ev.queued_pattern == 255 &&
                  ((song_view::has_sections(m.ev) && (m.ev.chain_rep_left > 0 || s.hold)) ||
                   (m.ev.chain_end == kChainEndLast && pos_ == s.len - 1));   // END LAST: the last slot stays
        s.jump = s.next >= 0 && pos_ >= 0 && s.next != (pos_ + 1) % std::max(1, s.len) && !s.again;
        // A queued pattern that is the song's own next slot anyway is not a change of course.
        const int q = m.ev.queued_pattern;
        s.queued = q != 255 && !(s.next >= 0 && !s.jump && pattern_slot(m.ev.chain[s.next]) == q);
        s.qpat = q != 255 ? q : -1;
        // A pattern queued from outside the song plays next, not the slot (kern-engine then
        // publishes chain_next from the last jump, or none).
        if (s.queued && s.next >= 0 && pattern_slot(m.ev.chain[s.next]) != q) s.next = -1, s.jump = false;
        return s;
    }

    // The timeline stands still between advances: then it comes from the layer too, and only NOW's
    // scale and bar count are drawn per frame.
    bool timeline_rest(const Frame& f) const {
        return std::fabs(scroll_.x - scroll_.target) < 1e-3f && f.now - land_t_ > T.chain_land_wipe && f.now - grow_t_ > 0.3;
    }

    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const SongState st = song_state(m);
        const bool cached = layer_.valid() && layer_timeline_ && timeline_rest(f);
        if (cached) {
            layer_.draw_region(vg, 0, 0, rect.w, rect.h, rect.x, rect.y);
        } else if (layer_.valid()) {   // the title row's rules and the project's table
            layer_.draw_region(vg, 0, 0, rect.w, top_.h + 1, rect.x, rect.y);
            layer_.draw_region(vg, 0, proj_.y - rect.y, rect.w, proj_.h, rect.x, proj_.y);
        } else {
            draw_static_panel(f, false);
        }
        draw_title_panel(f, st);
        const float sx = row_.x - scroll_.x * kPitch();
        if (cached) {
            if (pos_ >= 0 && pos_ < st.len) {
                nvgSave(vg);
                nvgIntersectScissor(vg, well_.x, well_.y, well_.w, well_.h);
                draw_now_dynamic(f, sx + float(pos_) * kPitch());
                nvgRestore(vg);
            }
        } else {
            draw_timeline(f, st, sx, true);
        }
        // Pattern receipts on the project's tiles (feedback_fx.hpp), over the layer.
        auto tile_cell = [&](int p, Cell& out) {
            if (!in_bank(p)) return false;
            const Rect c = tile(p);
            out = {c.x, c.y, c.w, c.h, T.r10};
            return true;
        };
        fx_pattern_receipts(g, f.act.app().fx(), m.sv, tile_cell, nullptr);
        stage_draw(f);
        if (lines_->visible) lines_->draw(f);   // SQ14a: over the project's table, the tab in its legend row
    }

    // The timeline: the band's rules, the ruler, the blocks, what follows the last block, the pads'
    // window. `dyn`: with NOW's scale and bar count (false: for the layer).
    void draw_timeline(Frame& f, const SongState& st, float sx, bool dyn) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float U = T.grid_unit;
        nvgSave(vg);
        nvgIntersectScissor(vg, well_.x, well_.y, well_.w, well_.h);
        g.hrule(well_.x, row_.y, well_.w);
        g.hrule(well_.x, row_.b(), well_.w);
        const float ry = well_.y, rb = row_.y;   // ruler top, ruler baseline = the blocks' top rule
        if (st.len == 0) {
            g.text_cap(row_.x + 2 * U, row_.y + 7 * U, kSansBold, T.fs30, NVG_ALIGN_LEFT, hex(T.text2),
                       st.ok ? "THE SONG IS EMPTY" : "THIS ENGINE HAS NO CHAIN");
            if (st.ok)
                g.text_cap(row_.x + 2 * U, row_.y + 13 * U, kSansSemi, T.fs17, NVG_ALIGN_LEFT, hex(T.text3),
                           "Hold NAVIGATE and press patterns to append, or hold a pattern below");
        }
        const bool edit = edit_.x > 0.5f && st.ok && st.len < kChainLen;
        // Every block's left rule and its ruler tick in two paths (a dozen blocks).
        {
            const float x0 = std::max(sx, sx + std::floor((well_.x - sx) / kPitch()) * kPitch());
            const int n_ghost = st.loops && st.len > 0 && !edit ? kChainLen : 0;
            const float x1 = std::min(well_.r(), sx + float(st.len + n_ghost) * kPitch());
            nvgBeginPath(vg);
            for (float x = x0; x < x1; x += kPitch()) nvgRect(vg, Gfx::snap(x), Gfx::snap(row_.y), T.rule_w, Gfx::snap(row_.b()) - Gfx::snap(row_.y));
            nvgFillColor(vg, hex(T.rule));
            nvgFill(vg);
            nvgBeginPath(vg);
            for (float x = x0; x < x1; x += kPitch()) nvgRect(vg, Gfx::snap(x), Gfx::snap(row_.y - T.scale_major), T.rule_w, T.scale_major);
            nvgFillColor(vg, hex(T.text3));
            nvgFill(vg);
        }
        for (int i = 0; i < st.len; ++i) {
            const float bx = sx + float(i) * kPitch();
            if (bx > well_.r() || bx + kBlockW < well_.x) continue;
            draw_block_panel(f, i, bx, false, st);
            if (dyn && i == pos_) draw_now_dynamic(f, bx);
        }
        // After the last block: NAVIGATE held = the slot the next pattern pad appends to (amber, it
        // will happen); chain on = a repeat sign and the start again in ink4; off = a final bar line.
        const float ex = sx + float(st.len) * kPitch();
        if (edit) {
            g.pending(ex, row_.y, kBlockW, row_.h);
            ruler_mark(g, ex, ry, rb, st.len, hex(T.queue));
            g.text_cap(ex + kBlockW * .5f, row_.y + 7 * U, kSansBold, T.fs44, NVG_ALIGN_CENTER, hex(T.queue), "+");
            g.legend(ex + kBlockW * .5f, row_.b() - 5 * U, "PRESS A PATTERN", hex(T.queue), NVG_ALIGN_CENTER);
        } else if (st.len > 0 && st.loops) {
            for (int j = 0; j < kChainLen; ++j) {
                const float bx = ex + float(j) * kPitch();
                if (bx > well_.r()) break;
                draw_block_panel(f, j % st.len, bx, true, st);
            }
            bar_line(g, ex, true);
        } else if (st.len > 0) {
            bar_line(g, ex, false);
            g.legend(ex + 2 * U, row_.y + 2 * U, "END", hex(T.text3));
        }
        // The NAVIGATE pads show 32 slots from chain_scroll: crop marks round them (the hand), the
        // range in fine print on the line under the blocks.
        if (st.ok && m.sv.peek == Mode::Navigate && st.len > 0) {
            const int a = m.sv.chain_scroll, b = std::min(st.len, a + 32) - 1;
            if (b >= a) {
                const float x0 = sx + float(a) * kPitch(), x1 = sx + float(b + 1) * kPitch();
                if (x1 > well_.x && x0 < well_.r()) {
                    g.hand(x0, row_.y, x1 - x0, row_.h, 1.f, U * .5f, 2 * U, hex(T.light));
                    char t[40];
                    std::snprintf(t, sizeof t, "PADS \xC2\xB7 SLOTS %d-%d", a + 1, b + 1);
                    const float tx = std::max(x0, well_.x) + 2 * U;
                    g.text_cap(tx, row_.b() + (T.chain_tag_h - T.fs11 * T.cap_h) * .5f, kMono, T.fs11, NVG_ALIGN_LEFT, hex(T.text2), t);
                }
            }
        }
        nvgRestore(vg);
    }

    // What changes only with the song's content or NOW / the queue: the title row's rules, the
    // timeline's rules, the project's table.
    void draw_static_panel(Frame& f, bool timeline) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = T.grid_unit, M = T.grid_module;
        const SongState st = song_state(m);
        const float x0 = top_.x, y0 = top_.y, h = top_.h;
        for (const float x : {x0 + 2 * M, x0 + 4 * M, x0 + 6 * M, x0 + 11 * M, x0 + 14 * M}) g.vrule(x, y0, h);
        if (st.len && song_view::kits_shown(m.ev)) g.vrule(x0 + kKitCellM * M, y0, h, hex(T.rule_faint));   // KS3: SECTION | KIT
        g.hrule(x0, y0 + h, top_.w);
        // The timeline where the row comes to rest (scroll_ at its target).
        if (timeline) draw_timeline(f, st, row_.x - scroll_.target * kPitch(), false);
        // The project: the bank of 16 (two letters) on the blocks' columns; the eight banks as tabs
        // in the legend row (SQ3: 128 patterns, NAVIGATE's LEFT / RIGHT walk them).
        g.hrule(proj_.x, proj_.y, proj_.w);
        g.legend(proj_.x + 2 * U, proj_.y + 2 * U, "PATTERNS");
        g.legend(proj_.r() - (m.ev.version >= 59 ? 160.f : 0.f) - 2 * U, proj_.y + 2 * U, "TAP: QUEUE  \xC2\xB7  HOLD: APPEND, SWITCH, NAME", hex(T.text3), NVG_ALIGN_RIGHT);
        if (song_view::kits_shown(m.ev)) {   // KS3: the kit each letter of the shown bank of 16 plays
            char k[48];
            const int la = 2 * bank_, lb = 2 * bank_ + 1;
            std::snprintf(k, sizeof k, "%c: KIT %d  \xC2\xB7  %c: KIT %d", char('A' + la), song_view::bank_kit(m.ev, la) + 1,
                          char('A' + lb), song_view::bank_kit(m.ev, lb) + 1);
            g.legend(bank_tab(kPatternBanks - 1).r() + 2 * U, proj_.y + 2 * U, k, hex(T.text2));
        }
        draw_bank_tabs(f, st);
        int uses[kPatternSlots];
        count_uses(m, uses);
        for (int p = bank_ * 16; p < bank_ * 16 + 16; ++p) draw_tile_panel(f, p, uses[p], st);
        const Rect t0 = tile(bank_ * 16), t8 = tile(bank_ * 16 + 8);
        g.hrule(proj_.x, t0.y, proj_.w);
        g.hrule(proj_.x, t8.y, proj_.w, hex(T.rule_faint));
        for (int c = 1; c < 8; ++c) g.vrule(tile(bank_ * 16 + c).x, t0.y, t8.b() - t0.y, hex(T.rule_faint));
        for (int c = 2; c < 8; c += 2) g.reg_cross(tile(bank_ * 16 + c).x, t8.y);
    }

    // The title row: ruled cells on the module, legends on unit 10 px, readings on 26 px (the header's).
    void draw_title_panel(Frame& f, const SongState& st) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = T.grid_unit, M = T.grid_module;
        const float x0 = top_.x, y0 = top_.y, h = top_.h, ly = y0 + U + 2, vy = y0 + 3 * U + 2, in = 2 * U;
        const NVGcolor ink = hex(T.text), ink3 = hex(T.text3), amber = hex(T.queue);
        const float c1 = x0 + 2 * M, c2 = x0 + 4 * M, c3 = x0 + 6 * M, c4 = x0 + 11 * M, c5 = x0 + 14 * M;

        // SONG: how many slots.
        g.legend(x0 + in, ly, "SONG");
        char s[48];
        if (st.len) std::snprintf(s, sizeof s, "%d %s", st.len, st.len == 1 ? "SLOT" : "SLOTS");
        g.text_cap(x0 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, st.len ? ink : ink3, st.len ? s : "EMPTY");
        // CHAIN: reversed while the song plays on by itself (engaged).
        g.reversed(c1 + 1, y0, c2 - c1 - 1, h, st.on ? 1.f : 0.f);
        g.legend(c1 + in, ly, "CHAIN", Gfx::rev_ink(ink3, st.on ? 1.f : 0.f));
        g.text_cap(c1 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, st.on ? hex(T.ink) : ink3, !st.on ? "OFF" : st.loops ? "ON \xC2\xB7 LOOPS"
                    : m.ev.chain_end == kChainEndLast ? "ON \xC2\xB7 END LAST" : "ON \xC2\xB7 END STOP");
        // SLOT n / len.
        g.legend(c2 + in, ly, "SLOT");
        if (st.len) {
            std::snprintf(s, sizeof s, "%02d", pos_ >= 0 ? pos_ + 1 : 0);
            const float adv = g.text_cap(c2 + in, vy, kMonoBold, T.fs20, NVG_ALIGN_LEFT, pos_ >= 0 ? ink : ink3, s);
            std::snprintf(s, sizeof s, "/ %02d", st.len);
            g.text_cap(c2 + in + adv + U * .5f, vy, kMonoBold, T.fs20, NVG_ALIGN_LEFT, ink3, s);
        }
        // The prompt while a pattern pad would land in the song, amber, it will happen: NAVIGATE held
        // (it appends), an empty slot held (the patterns pressed go onto the end), a slot held (a
        // pattern pad replaces its pattern, COPY + pad inserts one before it).
        const int hs = song_view::held_slot(m.ev, m.sv);
        if (st.ok && (edit_.x > 0.5f || hs >= 0)) {
            g.pending(c3 + 1, y0, c4 - c3 - 1, h);
            if (hs >= 0) {
                std::snprintf(s, sizeof s, "SLOT %02d HELD", hs + 1);
                g.legend(c3 + in, ly, s, amber);
                g.text_cap(c3 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, amber, "PATTERN: REPLACE \xC2\xB7 COPY: INSERT");
            } else {
                g.legend(c3 + in, ly, m.sv.chain_edit ? "NAVIGATE HELD" : "EMPTY SLOT HELD", amber);
                if (st.len < kChainLen) std::snprintf(s, sizeof s, "PRESS A PATTERN: SLOT %02d", st.len + 1);
                else std::snprintf(s, sizeof s, "THE SONG IS FULL (%d SLOTS)", kChainLen);
                g.text_cap(c3 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, amber, s);
            }
        } else if (st.len && song_view::has_sections(m.ev)) {
            draw_section_cells(f, c3, c4, y0, h, ly, vy, in);
        }
        // NEXT and IN: amber while a jump or a queued pattern waits for the end of NOW.
        const bool wait = st.waiting();
        const NVGcolor nc = wait ? amber : ink, lc = wait ? amber : ink3;
        if (wait) g.pending(c4 + 1, y0, x0 + top_.w - c4 - 1, h);
        g.legend(c4 + in, ly, st.jump ? "JUMP" : st.queued ? "QUEUED" : "NEXT", lc);
        // What plays after NOW: the song's next slot, or a pattern queued from outside the song.
        const int np = st.next >= 0 && st.len ? pattern_slot(m.ev.chain[st.next]) : st.queued ? st.qpat : -1;
        if (np >= 0 && st.again) {
            // KS3: NOW's slot again (its section's repeats): "A3 AGAIN · 2 OF 3"; WM4: "A3 HOLD".
            char lbl[8];
            pattern_label(lbl, sizeof lbl, np);
            int play = 0, of = 0;
            song_view::slot_play(m.ev, play, of);
            if (st.hold) std::snprintf(s, sizeof s, "HOLD");
            else std::snprintf(s, sizeof s, "AGAIN \xC2\xB7 %d OF %d", std::min(play + 1, of), of);
            const float adv = g.text_cap(c4 + in, vy, kMonoBold, T.fs20, NVG_ALIGN_LEFT, ink3, lbl);
            g.text_cap(c4 + in + adv + U, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, hex(T.text2), s);
        } else if (np >= 0) {
            const int p = np;
            char lbl[8];
            pattern_label(lbl, sizeof lbl, p);
            const float adv = g.text_cap(c4 + in, vy, kMonoBold, T.fs20, NVG_ALIGN_LEFT, wait ? amber : ink3, lbl);
            g.text_fit(c4 + in + adv + U, vy + T.fs20 * T.cap_h, c5 - c4 - 2 * in - adv - U, kSansSemi, T.fs20,
                       NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, nc, m.pattern_name(p));
        } else if (st.len && !st.on && m.ev.version >= 5) {
            // Chain off, nothing queued: NOW plays again.
            char lbl[8];
            pattern_label(lbl, sizeof lbl, m.ev.pattern);
            const float adv = g.text_cap(c4 + in, vy, kMonoBold, T.fs20, NVG_ALIGN_LEFT, ink3, lbl);
            g.text_cap(c4 + in + adv + U, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, hex(T.text2), "AGAIN");
        } else {
            g.text_cap(c4 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink3, "\xE2\x80\x94");
        }
        g.legend(c5 + in, ly, "IN", lc);
        if (np >= 0 && m.ev.playing) {
            const double rem = double(m.cycle_len()) - m.cycle_pos();
            const bool bars = rem > double(m.bar16());
            const int n = bars ? bars_left(rem, m.bar16()) : beats_left(rem, m.beat16());
            std::snprintf(s, sizeof s, "%d", n);
            const float adv = g.text_cap(c5 + in, vy, kMonoBold, T.fs20, NVG_ALIGN_LEFT, nc, s);
            g.text_cap(c5 + in + adv + U * .5f, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, nc,
                       bars ? "BARS" : n == 1 ? "BEAT" : "BEATS");
        } else {
            g.text_cap(c5 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink3, "\xE2\x80\x94");
        }
    }

    // KS3: the title row's SECTION cell (NOW's section: which play of its repeats, the fields it
    // set) and, when the project uses kits, the KIT cell (the kit heard; amber "1 → 2" while the
    // next pattern brings another kit, which swaps at that pattern's line).
    void draw_section_cells(Frame& f, float c3, float c4, float y0, float h, float ly, float vy, float in) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float M = T.grid_module, U = T.grid_unit;
        const bool kits = song_view::kits_shown(m.ev);
        const float ck = kits ? top_.x + kKitCellM * M : c4;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), amber = hex(T.queue);
        char s[96];
        const Section* sec = pos_ >= 0 ? song_view::slot_section(m.ev, pos_) : nullptr;
        if (sec) std::snprintf(s, sizeof s, "SECTION %02d", pos_ + 1);
        g.legend(c3 + in, ly, sec ? s : "SECTION");
        if (sec) {
            int play = 0, of = 0;
            char pl[24], buf[96];
            const char* tok[9];
            int nt = 0;
            if (song_view::slot_play(m.ev, play, of)) {
                std::snprintf(pl, sizeof pl, "PLAY %d OF %d", play, of);
                tok[nt++] = pl;
            }
            nt += song_view::field_tokens(*sec, buf, sizeof buf, tok + nt, 8);
            if (nt) fit_tokens(g, kSansSemi, T.fs20, ck - c3 - 2 * in, tok, nt, s, sizeof s);
            else std::snprintf(s, sizeof s, "ONCE \xC2\xB7 SETS NOTHING");
            g.text_cap(c3 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, nt ? ink : ink3, s);
        } else {
            g.text_cap(c3 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink3, "\xE2\x80\x94");
        }
        if (!kits) return;
        const int live = song_view::kit_live(m.ev), next = song_view::kit_next(m.ev);
        if (next >= 0) g.pending(ck + 1, y0, c4 - ck - 1, h);
        g.legend(ck + in, ly, next >= 0 ? "KIT \xC2\xB7 NEXT" : "KIT", next >= 0 ? amber : ink3);
        std::snprintf(s, sizeof s, "%d", live + 1);
        const float adv = g.text_cap(ck + in, vy, kMonoBold, T.fs20, NVG_ALIGN_LEFT, ink, s);
        if (next >= 0) {
            std::snprintf(s, sizeof s, "\xE2\x86\x92 %d", next + 1);
            g.text_cap(ck + in + adv + U, vy, kMonoBold, T.fs20, NVG_ALIGN_LEFT, amber, s);
        } else if (song_view::kits_count(m.ev) > 1) {
            std::snprintf(s, sizeof s, "OF %d", song_view::kits_count(m.ev));
            g.text_cap(ck + in + adv + U, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink2, s);
        }
    }

    // A slot's mark on the ruler: a major tick at the block's left rule and its number in fine print.
    static void ruler_mark(Gfx& g, float x, float ry, float rb, int i, NVGcolor c, bool tick = true) {
        const float U = T.grid_unit;
        if (tick) g.vrule(x, rb - T.scale_major, T.scale_major, c);
        char n[12];
        std::snprintf(n, sizeof n, "%02d", i + 1);
        g.text_cap(x + U, ry + U - 1, kMono, T.fs11, NVG_ALIGN_LEFT, c, n);
    }

    // After the last block: a repeat sign (dots, thin, thick: the song goes round) or a final bar
    // line (thin, thick: it ends), as in printed music, across the block row.
    void bar_line(Gfx& g, float x, bool repeat) const {
        const float U = T.grid_unit, y = row_.y + 1, h = row_.h - 1;
        const NVGcolor c = hex(T.text2);
        g.rect(Gfx::snap(x) - U * .5f, y, U * .5f, h, c);
        g.vrule(x - U, y, h, c);
        if (repeat) {
            const float d = U * .5f, cy = row_.cy();
            g.rect(Gfx::snap(x - 2 * U) - d, Gfx::snap(cy - 2 * U), d, d, c);
            g.rect(Gfx::snap(x - 2 * U) - d, Gfx::snap(cy + 2 * U) - d, d, d, c);
        }
    }

    void draw_block_panel(Frame& f, int i, float bx, bool ghost, const SongState& st) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float U = T.grid_unit, w = kBlockW, h = row_.h, by = row_.y, ry = well_.y;
        const int p = pattern_slot(m.ev.chain[i]);
        const bool cur = !ghost && i == pos_, played = !ghost && pos_ >= 0 && i < pos_;
        const bool nx = !ghost && i == st.next && !cur;
        const bool hot = nx && st.waiting();
        nvgSave(vg);
        if (ghost) nvgGlobalAlpha(vg, 0.4f);
        // A block appended a moment ago comes in (its content rises into place).
        const float grow = !ghost && i == len_ - 1 && !layer_pass_ ? clamp01(float(f.now - grow_t_) / 0.3f) : 1.f;
        // NOW: reversed; as a slot lands the ink fills it from the left (motion.chain.land_wipe).
        float rev = 0;
        if (cur) {
            rev = 1.f;
            const float wipe = layer_pass_ ? 1.f : clamp01(float(f.now - land_t_) / std::max(0.01f, T.chain_land_wipe));
            g.reversed(bx + 1, by + 1, (w - 1) * wipe, h - 1);
        }
        const NVGcolor ink = Gfx::rev_ink(hex(played ? T.faint : T.text), rev), ink3 = Gfx::rev_ink(hex(played ? T.faint : T.text3), rev);
        const NVGcolor amber = hex(T.queue);
        ruler_mark(g, bx, ry, row_.y, i, cur ? hex(T.text) : nx ? amber : ink3, cur || nx);   // rules: draw_panel
        nvgTranslate(vg, 0, (1.f - ease::out_cubic(grow)) * 2 * U);
        // Slot label and the pattern's ID mark.
        char lbl[16];
        pattern_label(lbl, sizeof lbl, p);
        // KS3: the kit the slot's bank plays, after the label, where the song changes kit (it differs
        // from the slot before's; the first slot: from the last when the song loops).
        const int prev = i > 0 ? i - 1 : st.loops && st.len > 1 ? st.len - 1 : -1;
        if (song_view::kits_shown(m.ev) &&
            (prev < 0 || song_view::pattern_kit(m.ev, pattern_slot(m.ev.chain[prev])) != song_view::pattern_kit(m.ev, p))) {
            const size_t ln = std::strlen(lbl);
            std::snprintf(lbl + ln, sizeof lbl - ln, " \xC2\xB7 KIT %d", song_view::pattern_kit(m.ev, p) + 1);
        }
        g.text_cap(bx + 2 * U, by + 2 * U, kMono, T.fs11, NVG_ALIGN_LEFT, ink3, lbl);
        g.rect(bx + w - 3 * U, by + 2 * U, U, U, pattern_col(m, p, played ? 0.45f : 1.f));
        // KS3: its section. ×n when it plays more than once (right, before the ID mark), the fields
        // it sets in fine print under the name.
        const Section* sec = song_view::slot_section(m.ev, i);
        if (sec && song_view::repeats(*sec) > 1) {
            char r[8];
            std::snprintf(r, sizeof r, "\xC3\x97%d", song_view::repeats(*sec));
            g.text_cap(bx + w - 4 * U, by + 2 * U, kMonoBold, T.fs13, NVG_ALIGN_RIGHT, ink, r);
        }
        if (sec && song_view::field_count(*sec)) {
            char buf[96], line[112];
            const char* tok[8];
            const int nt = song_view::field_tokens(*sec, buf, sizeof buf, tok, 8);
            fit_tokens(g, kMono, T.fs11, w - 4 * U, tok, nt, line, sizeof line);
            g.text_cap(bx + 2 * U, by + kSecLineU * U, kMono, T.fs11, NVG_ALIGN_LEFT, Gfx::rev_ink(hex(played ? T.faint : T.text2), rev), line);
        }
        // The name at size (squeezed to the block).
        const char* name = m.pattern_name(p);
        const float size = fit_size(g, kSansBold, T.fs40, w - 4 * U, name, T.fs20);
        g.text_cap(bx + 2 * U, by + 8 * U, kSansBold, size, NVG_ALIGN_LEFT, hot ? amber : ink, name);
        if (cur) {
            const NVGcolor rk = Gfx::rev_ink(hex(T.text), rev);
            play_mark(vg, bx + 2 * U + 3, by + 15 * U + T.fs_legend * T.cap_h * .5f, rk);
            g.legend(bx + 4 * U, by + 15 * U, "NOW", rk);
            int play = 0, of = 0;   // KS3: which play of its repeats
            if (song_view::slot_play(m.ev, play, of)) {
                char pl[24];
                std::snprintf(pl, sizeof pl, "PLAY %d OF %d", play, of);
                g.legend(bx + 2 * U, by + kPlayLineU * U, pl, rk);
            }
        } else if (nx) {
            g.pending(bx + 1, by + 1, w - 1, h - 1);
            g.legend(bx + 2 * U, by + 15 * U, st.jump ? "JUMP" : "NEXT", amber);
        }
        nvgRestore(vg);
        // KS3: the slot held on the panel (its section on the Q-Links): the hand, inside the block.
        if (!ghost && i == song_view::held_slot(m.ev, m.sv)) g.hand(bx + 1, by + 1, w - 1, h - 1, 1.f, -U, T.hand_arm, hex(T.light));
    }

    // NOW and where in it (per frame): an engraved scale of its beats (a major per bar), the run to
    // the playhead; "BAR 1 OF 2" over it, on the reversed block.
    void draw_now_dynamic(Frame& f, float bx) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = T.grid_unit, w = kBlockW, h = row_.h, by = row_.y;
        const int L = m.cycle_len(), beats = std::max(1, L / m.beat16()), bars = std::max(1, (L + m.bar16() - 1) / m.bar16());
        const double cpos = m.cycle_pos();
        const float ph = float(std::clamp(cpos / double(std::max(1, L)), 0.0, 1.0));
        const NVGcolor rk = hex(T.ink), rk3 = Gfx::rev_ink(hex(T.text2), 1.f);
        char b[24];
        std::snprintf(b, sizeof b, "BAR %d OF %d", std::min(bars, int(cpos / double(m.bar16())) + 1), bars);
        g.legend(bx + w - 2 * U, by + 15 * U, b, rk3, NVG_ALIGN_RIGHT);
        Gfx::Scale sc;
        sc.value = ph;
        sc.divs = beats;
        sc.major = std::max(1, m.beats_per_bar());   // SQ13: a major per bar
        sc.needle = U + 1;
        sc.ink = rk;
        sc.dim = rk3;
        g.scale(bx + 2 * U, by + h - 2 * U, w - 4 * U, sc);
    }

    void draw_tile_panel(Frame& f, int p, int uses, const SongState& st) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = T.grid_unit;
        const Rect c = tile(p);
        const bool cur = p == m.ev.pattern, q = st.queued && p == st.qpat;   // queued against the song's course
        const bool used = m.pattern_used(p), named = m.pattern_named(p);
        const float rev = cur ? 1.f : 0.f;
        if (cur) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
        if (q) g.pending(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
        const NVGcolor ink = Gfx::rev_ink(hex(T.text), rev), ink3 = Gfx::rev_ink(hex(T.text3), rev);
        const NVGcolor amber = hex(T.queue);
        char lbl[8];
        pattern_label(lbl, sizeof lbl, p);
        const float adv = g.text_cap(c.x + 2 * U, c.y + 2 * U, kMono, T.fs11, NVG_ALIGN_LEFT, used || cur || q ? ink3 : hex(T.faint), lbl);
        if (cur) play_mark(f.vg, c.x + 2 * U + adv + U, c.y + 2 * U + T.fs11 * T.cap_h * .5f, ink);
        if (used || named) g.rect(c.r() - 3 * U, c.y + 2 * U, U, U, pattern_col(m, p, used ? 1.f : 0.45f));
        if (used || named || q) {
            const char* name = m.pattern_name(p);
            const float size = fit_size(g, kSansBold, T.fs24, c.w - 4 * U, name, T.fs13);
            g.text_cap(c.x + 2 * U, c.y + 5 * U, kSansBold, size, NVG_ALIGN_LEFT, q ? amber : used || cur ? ink : ink3, name);
        }
        if (q) g.legend(c.x + 2 * U, c.y + 10 * U, "NEXT", amber);
        else if (cur) g.legend(c.x + 2 * U, c.y + 10 * U, "NOW", ink);
        // Where it is in the song: "x3 · 02 03 07" in fine print at the foot.
        if (uses && has_chain(m)) {
            char u[64];
            int n = std::snprintf(u, sizeof u, "\xC3\x97%d ", uses);
            int shown = 0;
            for (int i = 0; i < m.ev.chain_len && i < kChainLen && n < int(sizeof u) - 8; ++i) {
                if (pattern_slot(m.ev.chain[i]) != p) continue;
                if (shown == 4) { n += std::snprintf(u + n, sizeof u - size_t(n), " \xE2\x80\xA6"); break; }
                n += std::snprintf(u + n, sizeof u - size_t(n), " %02d", i + 1);
                ++shown;
            }
            g.text_cap(c.x + 2 * U, c.b() - 3 * U, kMono, T.fs11, NVG_ALIGN_LEFT, cur ? ink : hex(T.text2), u);
        }
    }

    // The project's table shows one bank of 16 (pattern p's place in it; patterns of other banks
    // have none: in_bank).
    bool in_bank(int p) const { return p >= bank_ * 16 && p < bank_ * 16 + 16; }
    Rect tile(int p) const {
        const int i = ((p - bank_ * 16) % 16 + 16) % 16;
        if (panel_look()) {
            const Rect grid{proj_.x, proj_.y + T.chain_legend_h, proj_.w, proj_.h - T.chain_legend_h};
            return grid.row(i / 8, 2).col(i % 8, 8);
        }
        const Rect grid{proj_.x + 60, proj_.y + 42, proj_.w - 72, proj_.h - 54};
        return grid.row(i / 8, 2, 12).col(i % 8, 8, 10);
    }
    int tile_at(float x, float y) const {
        const float grow = panel_look() ? 0.f : -4.f;   // the panel's cells touch: the cell is the target
        for (int p = bank_ * 16; p < bank_ * 16 + 16; ++p) if (tile(p).inset(grow).contains(x, y)) return p;
        return -1;
    }
    // The bank tabs (panel): eight cells of a module in the legend row from the second module, one
    // per bank of 16 ("A B" .. "O P"); the hit area takes touch.min of height.
    Rect bank_tab(int b) const {
        const float M = T.grid_module;
        return {proj_.x + 2 * M + float(b) * M, proj_.y, M, T.chain_legend_h};
    }
    int bank_tab_at(float x, float y) const {
        if (!panel_look()) return -1;
        for (int b = 0; b < kPatternBanks; ++b) {
            const Rect t = bank_tab(b);
            const float grow = std::max(0.f, (T.touch_min - t.h) * .5f);
            if (Rect{t.x, t.y - grow, t.w, t.h + 2 * grow}.contains(x, y)) return b;
        }
        return -1;
    }
    // Which bank the table shows: in NAVIGATE the pads' (SurfaceView.pattern_bank: rows 5-6 hold
    // it, LEFT / RIGHT walk it); elsewhere the one picked here, else the playing pattern's.
    void follow_bank(const Model& m) {
        const bool nav = m.sv.peek == Mode::Navigate;
        if (nav && (m.sv.pattern_bank != nav_seen_ || !nav_was_)) bank_ = std::min<int>(m.sv.pattern_bank, kPatternBanks - 1);
        nav_seen_ = m.sv.pattern_bank;
        if (!nav && nav_was_) picked_ = false;
        nav_was_ = nav;
        if (!nav && !picked_) bank_ = pattern_bank_of(m.ev.pattern);
    }
    // The tabs: the bank shown reversed; a swatch where a bank holds patterns; NOW's bank with the
    // play mark, a bank whose pattern waits (queued, the song's next) framed amber.
    void draw_bank_tabs(Frame& f, const SongState& st) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = T.grid_unit;
        const int np = st.queued ? st.qpat : st.next >= 0 && st.len ? pattern_slot(m.ev.chain[st.next]) : -1;
        for (int b = 0; b < kPatternBanks; ++b) {
            const Rect t = bank_tab(b);
            const bool on = b == bank_, now = pattern_bank_of(m.ev.pattern) == b;
            bool used = false;
            for (int p = b * 16; p < b * 16 + 16; ++p) used = used || m.pattern_used(p);
            g.vrule(t.x, t.y, t.h, hex(T.rule_faint));
            if (on) g.reversed(t.x + 1, t.y + 1, t.w - 1, t.h - 1);
            const NVGcolor ink = Gfx::rev_ink(hex(used || now ? T.text : T.text3), on ? 1.f : 0.f);
            char l[8] = {char('A' + 2 * b), ' ', char('B' + 2 * b), 0};
            const float adv = g.text_cap(t.x + 2 * U, pn_cap_mid(t.y, t.h, T.fs13), kSansBold, T.fs13, NVG_ALIGN_LEFT, ink, l);
            if (now) play_mark(f.vg, t.x + 2 * U + adv + U + 2, t.y + t.h * .5f, ink);
            else if (used) g.rect(t.r() - 2 * U, t.y + t.h * .5f - U * .25f, U * .5f, U * .5f, Gfx::rev_ink(hex(T.text3), on ? 1.f : 0.f));
            if (np >= 0 && pattern_bank_of(np) == b && !now) g.pending(t.x + 1, t.y + 1, t.w - 1, t.h - 1);
        }
        g.vrule(bank_tab(kPatternBanks - 1).r(), proj_.y, T.chain_legend_h, hex(T.rule_faint));
    }
    static float pn_cap_mid(float y, float h, float size) { return y + (h - size * T.cap_h) * .5f; }
    int block_at(const Model& m, float x, float y) const {
        const Rect hit = panel_look() ? Rect{row_.x, row_.y - T.chain_ruler_h, row_.w, row_.h + T.chain_ruler_h}   // the ruler too
                                      : row_.inset(0, -6);
        if (!has_chain(m) || !hit.contains(x, y)) return -1;
        const float lx = x - row_.x + scroll_.x * kPitch();
        const int i = int(std::floor(lx / kPitch()));
        if (i < 0 || i >= m.ev.chain_len || lx - float(i) * kPitch() > kBlockW) return -1;
        return i;
    }

    bool stage_open_ = false;
    int stage_slot_ = 0, stage_pattern_ = 0;
    double stage_confirm_ = -1;
    int fill_owner_ = -1;
    Rect fill_tab() const { return {return_.x + 136, return_.y, 136, return_.h}; }
    Rect stage_tab() const { return {return_.x, return_.y, 136, return_.h}; }

    void stage_draw(Frame& f) {
        Gfx& g = f.g;
        const auto& v = f.m.ev;
        if (!f.m.engine || v.version < 78) { song_return::draw(f, return_); return; }
        Rect remaining = return_;
        const Rect tab = remaining.take_left(stage_tab().w);
        const Rect fill = remaining.take_left(fill_tab().w);
        g.rect(fill.x, fill.y, fill.w, fill.h, hex(v.stage_fill ? T.queue : T.panel));
        g.legend(fill.cx(), fill.cy() - 6, v.stage_fill ? "FILL ACTIVE" : "HOLD FILL",
                 hex(v.stage_fill ? T.ink : T.text), NVG_ALIGN_CENTER);
        song_return::draw(f, remaining);
        g.rect(tab.x, tab.y, tab.w, tab.h, hex(stage_open_ ? T.text : T.panel));
        g.legend(tab.cx(), tab.cy() - 6, stage_open_ ? "CLOSE STAGE" : "STAGE",
                 hex(stage_open_ ? T.ink : T.text), NVG_ALIGN_CENTER);
        if (!stage_open_) return;
        if (!song_return::available(v))
            g.text_fit(remaining.x + 14, remaining.cy(), remaining.w - 24, kSansSemi, T.fs16,
                       NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2),
                       "SESSION ONLY     /     TRACK SELECT CHOOSES THE STRIP     /     EDIT THE SLOT SILENTLY, THEN RECALL OR LAUNCH");
        g.rect(proj_.x, proj_.y, proj_.w, proj_.h, hex(T.bg));
        const int n = stage_slot_;
        char pattern[16];
        pattern_label(pattern, sizeof pattern, stage_pattern_);
        const bool stored = v.stage_mask & (1 << n);
        for (int i = 0; i < 20; ++i) {
            const Rect r = stage_cell(proj_, i).inset(2);
            char label[80] = {};
            bool active = i == n;
            if (i < 4) {
                std::snprintf(label, sizeof label, "STAGE %d   %s", i + 1,
                    v.stage_pending == i + 1 ? "QUEUED" : v.stage_mask & (1 << i) ? "STORED" : "EMPTY");
            } else if (i < 8) {
                const char* labels[] = {stage_confirm_ > f.now ? "CONFIRM OVERWRITE" : "CAPTURE LIVE",
                    "RECALL AT LINE", v.stage_variation ? "LAUNCH 3 + GHOSTS" : "LAUNCH 3 NORMAL",
                    v.stage_gestures ? "ARR REC + MOVES" : "ARR REC SECTIONS"};
                active = (i == 6 && v.stage_variation) || (i == 7 && v.stage_gestures);
                std::snprintf(label, sizeof label, "%s", labels[i - 4]);
            } else if (i < 16) {
                const char* names[] = {"LEVEL", "DELAY", "REVERB"};
                const int j = (i - 8) / 2;
                if (!stored) std::snprintf(label, sizeof label, "CAPTURE FIRST");
                else if (j < 3) std::snprintf(label, sizeof label, "T%d  %s  %d%%  %c", v.selected_track + 1,
                                              names[j], v.stage_mix[n][j], i % 2 ? '+' : '-');
                else std::snprintf(label, sizeof label, "ENERGY  %+d  %c", v.stage_energy[n], i % 2 ? '+' : '-');
            } else if (i < 18) {
                char target[16];
                pattern_label(target, sizeof target, (stage_pattern_ + kPatternSlots + (i == 16 ? -1 : 1)) % kPatternSlots);
                std::snprintf(label, sizeof label, "%s  %s", i == 16 ? "PREVIOUS" : "NEXT", target);
            }
            else if (i == 18) std::snprintf(label, sizeof label, "LAUNCH %s + STAGE %d", pattern, n + 1);
            else std::snprintf(label, sizeof label, "%s", v.stage_ramping ? "STOP GLIDE" : "CANCEL LAUNCH");
            g.rect(r.x, r.y, r.w, r.h, hex(active ? T.text : T.panel));
            g.text_fit(r.x + 10, r.cy(), r.w - 20, kSansBold, T.fs16, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                       hex(active ? T.ink : T.text), label);
        }
        if (stage_confirm_ > f.now) f.keep_alive();
    }

    void stage_tap(Frame& f, int i) {
        if (i < 0 || i >= 20) return;
        const auto& v = f.m.ev;
        if (i == 4 && (v.stage_mask & (1 << stage_slot_)) && stage_confirm_ <= f.now) {
            stage_confirm_ = f.now + 2.0;
            return;
        }
        stage_confirm_ = -1;
        if (i < 4) { stage_slot_ = i; return; }
        if (i == 16 || i == 17) {
            stage_pattern_ = (stage_pattern_ + kPatternSlots + (i == 16 ? -1 : 1)) % kPatternSlots;
            return;
        }
        constexpr int op[] = {kStageStore, kStageRecall, kStageVariation, kStageGestures,
            kStageLevel, kStageLevel, kStageDelay, kStageDelay, kStageReverb, kStageReverb,
            kStageEnergy, kStageEnergy, 0, 0, kStageLaunch, kStageCancel};
        const int amount = i == 18 ? stage_pattern_ : (i % 2 ? 1 : -1) * (i >= 14 ? 8 : 5);
        f.act.cmd(Cmd::Stage, v.selected_track, 0, op[i - 4], stage_slot_, amount);
    }

    bool press(Frame& f, Pointer& p) override {
        if (f.m.engine && f.m.ev.version >= 78 && fill_tab().contains(p.x, p.y)) {
            if (fill_owner_ >= 0) return false;
            fill_owner_ = p.id;
            f.act.cmd(Cmd::Stage, 0, 0, kStageTouchFill, 1);
            return true;
        }
        if (f.m.engine && f.m.ev.version >= 78 && stage_tab().contains(p.x, p.y)) return true;
        if (stage_open_ && proj_.contains(p.x, p.y)) return true;
        if (song_return::button(return_).contains(p.x, p.y)) return song_return::available(f.m.ev);
        return block_at(f.m, p.x, p.y) >= 0 || tile_at(p.x, p.y) >= 0 || bank_tab_at(p.x, p.y) >= 0;
    }
    void release(Frame& f, Pointer& p) override {
        if (p.id == fill_owner_ && fill_owner_ >= 0) {
            fill_owner_ = -1;
            f.act.cmd(Cmd::Stage, 0, 0, kStageTouchFill, 0);
            return;
        }
        if (p.moved || p.long_fired) return;
        if (f.m.engine && f.m.ev.version >= 78 && stage_tab().contains(p.x0, p.y0)) {
            if (stage_tab().contains(p.x, p.y)) {
                stage_open_ = !stage_open_;
                stage_confirm_ = -1;
                if (stage_open_) stage_pattern_ = (int(f.m.ev.pattern) + 1) % kPatternSlots;
            }
            return;
        }
        if (stage_open_ && (proj_.contains(p.x0, p.y0) || proj_.contains(p.x, p.y))) {
            const int i = stage_hit(proj_, p.x0, p.y0);
            if (i == stage_hit(proj_, p.x, p.y)) stage_tap(f, i);
            return;
        }
        const Rect back = song_return::button(return_);
        if (back.contains(p.x0, p.y0)) {
            if (back.contains(p.x, p.y)) song_return::tap(f);
            return;
        }
        // A bank tab: in NAVIGATE the pads go there too (LEFT / RIGHT, as on the panel), elsewhere the
        // table alone shows it.
        if (const int bt = bank_tab_at(p.x, p.y); bt >= 0) {
            if (f.m.sv.peek == Mode::Navigate) {
                const int d = bt - int(f.m.sv.pattern_bank);
                for (int i = 0; i < (d < 0 ? -d : d); ++i) f.act.button(d > 0 ? Control::Right : Control::Left);
            }
            bank_ = bt;
            picked_ = true;
            return;
        }
        const int b = block_at(f.m, p.x, p.y);
        if (b >= 0) { f.act.cmd(Cmd::ChainJump, 0, 0, 0, b, 0); return; }
        const int t = tile_at(p.x, p.y);
        if (t >= 0) f.act.cmd(Cmd::QueuePattern, 0, 0, 0, t);
    }
    void long_press(Frame& f, Pointer& p) override {
        if (p.id == fill_owner_ || stage_tab().contains(p.x0, p.y0) || (stage_open_ && proj_.contains(p.x0, p.y0))) return;
        static char title[32];
        float ox, oy;
        origin(ox, oy);
        const int b = block_at(f.m, p.x, p.y);
        if (b >= 0) {
            const int pat = pattern_slot(f.m.ev.chain[b]);
            std::snprintf(title, sizeof title, "SLOT %02d  \xC2\xB7  %s", b + 1, f.m.pattern_name(pat));
            const MenuItem items[] = {
                {"Jump now", Command{Cmd::ChainJump, 0, 0, 0, int16_t(b), 1, 0}},
                {"Jump at the end", Command{Cmd::ChainJump, 0, 0, 0, int16_t(b), 0, 0}},
                {"Name and colour", Command{}, false, Local::PatternEdit, pat},
                // KS3 (SQ7): the slot's section takes the state now (EDIT + slot on the panel), or
                // becomes a plain slot again (repeats 1, nothing set).
                {"Section: the state now", Command{Cmd::SectionCapture, 0, 0, 0, int16_t(b), 0, 0}},
                {"Section: plain slot", Command{Cmd::SectionClear, 0, 0, 0, int16_t(b), 0, 0}},
                {"Delete slot", Command{Cmd::ChainDelete, 0, 0, 0, int16_t(b), 0, 0}, true},
            };
            f.act.menu(p.x + ox, p.y + oy, title, items, song_view::has_sections(f.m.ev) ? 6 : 4);
            return;
        }
        const int t = tile_at(p.x, p.y);
        if (t < 0) return;
        char lbl[8];
        pattern_label(lbl, sizeof lbl, t);
        std::snprintf(title, sizeof title, "%s (%s)", f.m.pattern_name(t), lbl);
        const MenuItem items[] = {
            {"Append to chain", Command{Cmd::ChainAppend, 0, 0, 0, int16_t(t), 0, 0}},
            {"Queue at the end", Command{Cmd::QueuePattern, 0, 0, 0, int16_t(t), 0, 0}},
            {"Switch now", Command{Cmd::SwitchPattern, 0, 0, 0, int16_t(t), 0, 0}},
            {"Name and colour", Command{}, false, Local::PatternEdit, t},
            {f.m.ev.chain_on ? "Chain off" : "Chain on", Command{Cmd::ChainEnable, 0, 0, 0, 2, 0, 0}},
            {f.m.ev.chain_end == kChainEndLoop ? "End: loop (tap: last)"
             : f.m.ev.chain_end == kChainEndLast ? "End: last pattern (tap: stop)" : "End: stop (tap: loop)",
             Command{Cmd::ChainEnable, 0, 0, 1, 3, 0, 0}},
        };
        f.act.menu(p.x + ox, p.y + oy, title, items, 6);
    }

private:
    // Fades into the well's colour (colour.recess).
    static void fade(NVGcontext* vg, float x, float y, float w, float h, bool left) {
        NVGpaint pt = nvgLinearGradient(vg, x, 0, x + w, 0, left ? hex(T.recess) : hex(T.recess, 0.f),
                                        left ? hex(T.recess, 0.f) : hex(T.recess));
        nvgBeginPath(vg);
        nvgRect(vg, x, y, w, h);
        nvgFillPaint(vg, pt);
        nvgFill(vg);
    }
    // Light outside a rounded rect only (the pad window): a box gradient with the shape cut out.
    static void halo(NVGcontext* vg, const Rect& r, float rad, float spread, NVGcolor c) {
        nvgSave(vg);
        nvgGlobalCompositeOperation(vg, NVG_LIGHTER);
        const NVGpaint pt = nvgBoxGradient(vg, r.x, r.y, r.w, r.h, rad, spread * 2, c, with_alpha(c, 0));
        nvgBeginPath(vg);
        nvgRect(vg, r.x - spread * 2, r.y - spread * 2, r.w + spread * 4, r.h + spread * 4);
        nvgRoundedRect(vg, r.x, r.y, r.w, r.h, rad);
        nvgPathWinding(vg, NVG_HOLE);
        nvgFillPaint(vg, pt);
        nvgFill(vg);
        nvgRestore(vg);
    }
    // A chain block at rest: Gfx::slab in fewer draws (one shadow, the face tinted with the
    // pattern's colour, the sheen only when lifted); there can be a dozen on screen, every frame.
    static void face(Gfx& g, float x, float y, float w, float h, float r, NVGcolor tint, float k, float lift) {
        NVGcontext* vg = g.vg;
        g.shadow(x, y, w, h, r, T.shadow_blur, T.shadow_dy, T.shadow_a);
        const NVGpaint pt = nvgLinearGradient(vg, x, y, x, y + h, mix(brighten(hex(T.slab_hi), 0.06f * lift), tint, k),
                                              mix(brighten(hex(T.slab_lo), 0.04f * lift), tint, k));
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, r);
        nvgFillPaint(vg, pt);
        nvgFill(vg);
        if (lift > 0) g.sheen(x, y, w, h, r, T.sheen * (1.f + lift));
    }
    // KS3: tokens joined by " · " in at most max_w; the ones that do not fit become "+n".
    static void fit_tokens(Gfx& g, Font f, float size, float max_w, const char* const* tok, int nt, char* out, size_t cap) {
        out[0] = 0;
        size_t n = 0;
        for (int i = 0; i < nt; ++i) {
            char more[16] = "";
            if (i + 1 < nt) std::snprintf(more, sizeof more, " +%d", (nt - i - 1) & 15);
            char cand[128];
            std::snprintf(cand, sizeof cand, "%s%s%s", out, n ? " \xC2\xB7 " : "", tok[i]);
            char with[136];
            std::snprintf(with, sizeof with, "%s%s", cand, more);
            if (g.measure(f, size, i + 1 < nt ? with : cand) > max_w && i > 0) {
                std::snprintf(out + n, cap - n, " +%d", (nt - i) & 15);
                return;
            }
            n = std::min(std::strlen(cand), cap - 1);
            std::memcpy(out, cand, n);
            out[n] = 0;
        }
    }
    // Width of a caps label (Gfx::label tracks it by type.tracking.label).
    static float label_w(Gfx& g, float size, const char* s) {
        return g.measure(kSansSemi, size, s) + size * T.track_label * float(std::strlen(s));
    }
    // A small play triangle (the playing pattern), pointing right, centred on (x, y).
    static void play_mark(NVGcontext* vg, float x, float y, NVGcolor c) {
        nvgBeginPath(vg);
        nvgMoveTo(vg, x - 3, y - 4);
        nvgLineTo(vg, x + 4, y);
        nvgLineTo(vg, x - 3, y + 4);
        nvgClosePath(vg);
        nvgFillColor(vg, c);
        nvgFill(vg);
    }

    Rect song_, top_, well_, row_, return_, proj_;
    Widget* lines_ = nullptr;   // SQ14a: the song's knob lines under the blocks
    Layer layer_;
    bool layer_timeline_ = false;   // the layer holds the timeline at rest (panel look)
    bool layer_pass_ = false;       // drawing into the layer: blocks as they rest (no land, no grow)
    uint64_t layer_key_ = 0;
    float layer_scale_ = 0;
    char win_txt_[56] = {};
    int pos_ = -1, len_ = -1;
    int bank_ = 0;                  // the bank of 16 the project's table shows (follow_bank)
    uint8_t nav_seen_ = 255;
    bool nav_was_ = false, picked_ = false;
    bool first_ = true;
    double land_t_ = -10, grow_t_ = -10;
    Spring scroll_{0, T.sp_scroll};
    Spring land_{1, T.sp_land_soft};
    Spring edit_{0, T.sp_ui};
};

}  // namespace

Widget* make_chain(Widget& parent) { return parent.add<ChainPage>(); }

}  // namespace kern::ui
