// Host test: the Q-Link OLED pages (personalities/step/oled_pages.cpp). Checks the card grammar
// pixel by pixel (header, value, chip, bar, caret, scene marks, choices, unused dash, touched frame,
// held band), drives the STEP control map into every Q-Link page against a view built from the
// engine's own parameter tables, and checks that rendering does not allocate.
//
// With KERN_OLED_SHOTS=DIR set it also writes, per page, DIR/oled-<page>.png (the eight OLEDs at 4x)
// and the contact sheets DIR/oled-sheet.png (2x) and DIR/oled-sheet-1x.png (real size).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/params.hpp"
#include "core/sample_edit.hpp"
#include "personalities/step/oled_pages.hpp"
#include "personalities/step/step_map.hpp"
#include "vsurface/png_write.cpp"   // the vsurface's PNG writer, compiled into this test only

namespace {
bool g_forbid = false;
int g_allocs = 0;
int g_fail = 0;
}  // namespace

void* operator new(std::size_t n) {
    if (g_forbid) g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
// The nothrow forms too (PerfMix::init uses them): else libstdc++'s allocates and ours frees.
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    if (g_forbid) g_allocs++;
    return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using namespace kern;
using namespace kern::step;
using namespace kern::step::oled_layout;

namespace {

// ---------------------------------------------------------------- helpers

bool px(const SurfaceOut& s, int n, int x, int y) { return s.oled[n][y][x >> 3] & (0x80u >> (x & 7)); }
int lit(const SurfaceOut& s, int n, int x0 = 0, int y0 = 0, int w = kOledW, int h = kOledH) {
    int c = 0;
    for (int y = y0; y < y0 + h; ++y)
        for (int x = x0; x < x0 + w; ++x) c += px(s, n, x, y);
    return c;
}
// Text placement: the glyphs' ink rows (caps: 2..10 of the large cell, 0..5 of the small) match
// the text drawn alone at (x, y) in colour `on` on the other colour. Large text with the cards'
// 1 px gap.
bool text_at(const SurfaceOut& s, int n, const BitmapFont& f, int x, int y, const char* t, bool on = true) {
    static SurfaceOut ref;
    std::memset(&ref, 0, sizeof ref);
    Oled r(ref, 0);
    const int sp = f.h == fonts::large.h ? kLargeGap : 0;
    const int w = Oled::text_width(f, t, 64, sp);
    if (!on) r.fill(x, y, w, f.h);
    r.text(f, x, y, t, on, 64, sp);
    const int j0 = f.h == fonts::large.h ? 2 : 0, j1 = f.h == fonts::large.h ? 10 : 5;
    for (int j = y + j0; j <= y + j1; ++j)
        for (int i = x; i < x + w; ++i)
            if (unsigned(i) < unsigned(kOledW) && unsigned(j) < unsigned(kOledH) && px(s, n, i, j) != px(ref, 0, i, j))
                return false;
    return true;
}
int bx(float v) { return kBarX + int(v * float(kBarW - 2) + 0.5f); }

// ---------------------------------------------------------------- primitives

void test_primitives() {
    static SurfaceOut s;
    std::memset(&s, 0, sizeof s);
    Oled o(s, 2);
    o.dotted_hline(10, 5, 9, 2);
    for (int x = 10; x < 19; ++x) CHECK(o.get(x, 5) == ((x - 10) % 2 == 0));
    CHECK(s.oled_dirty & (1u << 2));
    o.dither(20, 10, 4, 2);
    CHECK(o.get(20, 10) && !o.get(21, 10) && !o.get(20, 11) && o.get(21, 11));
    o.fill(40, 0, 1, 1);
    CHECK(o.get(40, 0) && !o.get(41, 0) && !o.get(-1, 0) && !o.get(0, 32));
    const int end = o.chip(fonts::small, 50, 20, "AB", 2);
    CHECK(end == 50 + 10 + 4);
    CHECK(o.get(50, 19) && o.get(63, 26));           // the box: 1 row above the cell, to its last row
    CHECK(!o.get(52 + 1, 20));                       // 'A' row 0 = .##.. : column 1 is a glyph pixel (cleared)
    CHECK(o.get(52, 20));                            // column 0 is not
}

// ---------------------------------------------------------------- the card grammar

void test_card() {
    static SurfaceOut s;
    Oled o(s, 0);

    OledCard c;                                      // unused: a dash and nothing else
    draw_card(o, c);
    CHECK(lit(s, 0) == 8);
    CHECK(lit(s, 0, 0, kOledH / 2, kOledW, 1) == 8);

    c.name = "CUTOFF";
    c.value = "2.4kHz";
    c.tag = "FILTER/AMP";
    c.val = 0.5f;
    draw_card(o, c);
    CHECK(text_at(s, 0, fonts::large, kX, kNameY, "CUTOFF"));
    CHECK(text_at(s, 0, fonts::large, kX, kValueY, "2.4kHz"));
    const int tag_x = kRight - 1 - Oled::text_width(fonts::small, "FILTER/AMP");
    CHECK(text_at(s, 0, fonts::small, tag_x, kTagY, "FILTER/AMP"));
    CHECK(!px(s, 0, 0, 0) && !px(s, 0, 0, 16));      // not touched: no frame
    const int p = bx(0.5f);
    for (int y = kBarY; y < kBarY + kBarH; ++y) CHECK(px(s, 0, p, y) && px(s, 0, p + 1, y));   // the cap
    CHECK(px(s, 0, kBarX, kBarY + 2) && px(s, 0, p - 5, kBarY + 3));                           // the fill
    CHECK(!px(s, 0, p + 6, kBarY + 1));                                                      // empty right
    CHECK(px(s, 0, p + 4, kBarY + 3) != px(s, 0, p + 5, kBarY + 3));                           // dotted rail
    CHECK(lit(s, 0, 0, kCaretY, kOledW, 2) == 0);    // base not set: no caret

    c.base = 0.8f;                                   // stored value differs: caret above the bar
    draw_card(o, c);
    CHECK(px(s, 0, bx(0.8f), kCaretY) && px(s, 0, bx(0.8f), kCaretY + 1));
    c.base = 0.5f;                                   // the same: no caret
    draw_card(o, c);
    CHECK(lit(s, 0, 0, kCaretY, kOledW, 2) == 0);

    c.saved = 0.25f;                                 // D4: the saved value differs: a hollow box in the bar
    draw_card(o, c);
    const int sb = bx(0.25f);
    CHECK(px(s, 0, sb - 1, kBarY) && px(s, 0, sb + 2, kBarY + kBarH - 1) && px(s, 0, sb - 1, kBarY + 3));
    CHECK(!px(s, 0, sb, kBarY + 2) && !px(s, 0, sb + 1, kBarY + 3));   // hollow, inside the fill
    c.saved = 0.5f;                                  // the same as the value: no box
    draw_card(o, c);
    CHECK(px(s, 0, sb, kBarY + 2) && px(s, 0, sb + 1, kBarY + 3));
    c.saved = -1.f;

    c.bar = OledBar::Bipolar;                        // from the centre
    c.val = 0.25f;
    draw_card(o, c);
    const int mid = bx(0.5f), q = bx(0.25f);
    CHECK(!px(s, 0, kBarX + 2, kBarY + 2) && px(s, 0, (q + mid) / 2, kBarY + 2) && !px(s, 0, mid + 6, kBarY + 2));
    CHECK(px(s, 0, mid, kBarY) && px(s, 0, mid, kBarY + kBarH - 1));   // centre notches

    c.held = true;                                   // G1: the header band inverts
    c.touched = true;                                // G9: the frame
    draw_card(o, c);
    CHECK(px(s, 0, 1, 1) && px(s, 0, kOledW - 2, kHeaderH - 1));
    CHECK(text_at(s, 0, fonts::large, kX, kNameY, "CUTOFF", false));
    CHECK(px(s, 0, 0, 20) && px(s, 0, kOledW - 1, 20) && px(s, 0, 60, kOledH - 1));
    CHECK(text_at(s, 0, fonts::small, tag_x, kTagY, "FILTER/AMP", true));   // touched in a held band: tag lit again

    c = OledCard{};                                  // the LOCK chip
    c.name = "CUTOFF"; c.value = "800Hz"; c.chip = "LOCK"; c.val = 0.2f; c.base = 0.6f;
    draw_card(o, c);
    const int cw = Oled::text_width(fonts::small, "LOCK") + 4;
    CHECK(text_at(s, 0, fonts::small, kRight - cw + 2, kChipY + 1, "LOCK", false));
    CHECK(px(s, 0, kRight - cw, kChipY) && px(s, 0, kRight - 1, kChipY + 7));
    c.chip_outline = true;                           // outline: a lock plays now
    draw_card(o, c);
    CHECK(text_at(s, 0, fonts::small, kRight - cw + 2, kChipY + 1, "LOCK", true));

    c = OledCard{};                                  // scene marks: a letter box in the colour under it
    c.name = "CUTOFF"; c.value = "1kHz"; c.val = 0.6f; c.scene[0] = 0.2f; c.scene[1] = 0.9f;
    draw_card(o, c);
    const int a = bx(0.2f), b = bx(0.9f);
    CHECK(px(s, 0, a - 1, kBarY + 3) && !px(s, 0, a + 1, kBarY + 1));   // A inside the fill: lit box, dark letter
    CHECK(!px(s, 0, b - 1, kBarY + 3) && px(s, 0, b, kBarY + 2));       // B on the rail: dark box, lit letter

    c = OledCard{};                                  // a list: the current choice inverted
    c.name = "REC MODE"; c.value = "OVERDUB"; c.bar = OledBar::Choice; c.choices = 2; c.index = 1;
    c.choice_name = [](int i) { return i ? "OVERDUB" : "REPLACE"; };
    draw_card(o, c);
    const int slot = kBarW / 2, w = Oled::text_width(fonts::small, "OVERDUB");
    CHECK(text_at(s, 0, fonts::small, kBarX + slot + (slot - w) / 2, kBarY + 1, "OVERDUB", false));
    CHECK(text_at(s, 0, fonts::small, kBarX + (slot - w) / 2, kBarY + 1, "REPLACE", true));

    c.choices = 9; c.index = 4; c.choice_name = nullptr;   // pips: the current tall
    draw_card(o, c);
    CHECK(px(s, 0, kOledW / 2, kBarY) && px(s, 0, kOledW / 2, kBarY + kBarH - 1));
    CHECK(!px(s, 0, kBarX + 4, kBarY) && px(s, 0, kBarX + 4, kBarY + 4));

    c = OledCard{};                                  // greyed fill (muted)
    c.name = "BASS"; c.value = "0.0dB"; c.val = 0.7f; c.greyed = true; c.chip = "MUTE";
    draw_card(o, c);
    CHECK(px(s, 0, 20, kBarY + 2) != px(s, 0, 21, kBarY + 2));
}

// ---------------------------------------------------------------- the pages, through the control map

void name_param(ParamView& pv, MachineId m, int id, float v) {
    const ParamDef& d = param_def(m, id);
    std::snprintf(pv.name, sizeof pv.name, "%s", d.name);
    param_text(m, id, v, pv.text, sizeof pv.text);
    pv.value = pv.base = v;
    pv.bipolar = d.bipolar;
    pv.locked_here = 0;
}

struct Rig {
    StepMap m;
    EngineView v;
    SurfaceOut out;
    SurfaceView sv;
    uint64_t t = 1000 * 1000000ull;
    MachineId mach = MachineId::Va;

    Rig() {
        std::memset(&v, 0, sizeof v);
        std::memset(&out, 0, sizeof out);
        m.set_sink({nullptr, [](void*, const Command&) { return true; }});
        static const char* const names[8] = {"KICK", "SNARE", "HAT", "PERC", "BASS", "LEAD", "CHORDS", "FX"};
        static const uint8_t mach_of[8] = {0, 1, 2, 3, 4, 4, 5, 3};
        v.track_count = 8;
        v.selected_track = 4;
        v.bpm = 122.f;
        v.selected_track = 4;
        for (int t = 0; t < 8; ++t) {
            TrackView& tv = v.tracks[t];
            std::snprintf(tv.name, sizeof tv.name, "%s", names[t]);
            tv.colour = uint8_t(t);
            tv.machine = mach_of[t];
            tv.length = 16;
            tv.playing_step = 255;
            tv.level = 0.55f + 0.05f * float(t % 4);
            tv.meter = 0.1f * float(t + 1);
            v.pan[t] = 0.5f + 0.1f * float(t - 4);
            v.send[0][t] = 0.1f * float(t);
            v.send[1][t] = 0.05f * float(8 - t);
        }
        v.tracks[4].level = 0.7071f;   // unity
        for (int i = 0; i < kTrackParams; ++i) name_param(v.params[i], mach, i, param_def(mach, i).def);
        name_param(v.params[4], mach, 4, 0.62f);
        v.params[4].base = 0.48f;      // CUTOFF (SOUND, Q5): heard differs from stored (morph)
        for (int i = 0; i < 8; ++i) {
            ParamView& pv = v.master[i];
            std::snprintf(pv.name, sizeof pv.name, "%s", master_def(i).name);
            pv.value = pv.base = master_def(i).def;
            pv.bipolar = master_def(i).bipolar;
            master_text(i, pv.value, pv.text, sizeof pv.text);
        }
        v.detail_flags = kDetailScenes | kDetailSteps | kDetailTrig;
        for (int sc = 0; sc < kScenes; ++sc)
            for (int i = 0; i < kTrackParams; ++i) v.scene_value[sc][i] = -1.f;
        v.scene_value[0][4] = 0.3f;    // scene A and B store CUTOFF, B also RESO
        v.scene_value[1][4] = 0.85f;
        v.scene_value[1][5] = 0.7f;
        v.scene_used = 3;
        v.crossfader = 0.5f;
        for (int s = 0; s < kMaxSteps; ++s) {
            for (int l = 0; l < kMaxLocks; ++l) { v.lock_param[s][l] = -1; v.lock_value[s][l] = 0.f; }
            v.step_note[s] = 48;
            v.step_prob[s] = 100;
            v.step_length[s] = 4;
        }
        v.lock_param[2][0] = 4;        // step 3 locks CUTOFF
        v.lock_value[2][0] = 0.2f;
        v.step_cond[2] = 7;            // 1:2
        v.step_retrig[2] = 4;
        v.step_retrig_rate[2] = 2;
        v.step_micro[2] = -6;
        v.step_retrig_ramp[2] = 1;
        v.tracks[4].trig_mask = 0x1111u | (1u << 2);
        v.arp_mode = 2; v.arp_rate = 3; v.arp_octaves = 2; v.arp_gate = 60; v.arp_latch = 1;
        v.click_level = 0.6f;
        v.rec_quantize = 1;
        v.launch_quantize = 4;
        sync();
    }
    void sync() { m.on_view(v, t); }
    void ev(Control c, EventKind k, int val = 127) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(val);
        e.time_ns = t;
        m.on_event(e, t);
        t += 30 * 1000000ull;
        sync();
    }
    void press(Control c) { ev(c, EventKind::Press); }
    void release(Control c) { ev(c, EventKind::Release, 0); }
    void tap(Control c) { press(c); release(c); }
    void hold(Control c) { press(c); t += 600 * 1000000ull; sync(); }   // past the tap time: a hold
    const SurfaceOut& frame() {
        m.render(out, sv, t);
        return out;
    }
};

// ---------------------------------------------------------------- PNG dumps

struct Shot { char name[32]; uint8_t oled[kOledCount][kOledH][kOledW / 8]; };
std::vector<Shot>* g_shots = nullptr;
const char* g_dir = nullptr;

void keep(const char* name, const SurfaceOut& s) {
    if (!g_shots) return;
    Shot sh;
    std::snprintf(sh.name, sizeof sh.name, "%s", name);
    std::memcpy(sh.oled, s.oled, sizeof sh.oled);
    g_shots->push_back(sh);
}

struct Img {
    int w, h;
    std::vector<uint8_t> px;
    Img(int w_, int h_) : w(w_), h(h_), px(size_t(w_) * size_t(h_) * 4) {
        for (size_t i = 0; i < px.size(); i += 4) { px[i] = 28; px[i + 1] = 28; px[i + 2] = 30; px[i + 3] = 255; }
    }
    void set(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        uint8_t* p = &px[(size_t(y) * size_t(w) + size_t(x)) * 4];
        p[0] = r; p[1] = g; p[2] = b;
    }
    void rect(int x, int y, int rw, int rh, uint8_t r, uint8_t g, uint8_t b) {
        for (int j = y; j < y + rh; ++j)
            for (int i = x; i < x + rw; ++i) set(i, j, r, g, b);
    }
    // One OLED at scale `sc`: lit pixels white.
    void oled(int x0, int y0, const uint8_t (&o)[kOledH][kOledW / 8], int sc) {
        rect(x0, y0, kOledW * sc, kOledH * sc, 4, 4, 6);
        const int dot = sc;
        for (int y = 0; y < kOledH; ++y)
            for (int x = 0; x < kOledW; ++x)
                if (o[y][x >> 3] & (0x80u >> (x & 7))) rect(x0 + x * sc, y0 + y * sc, dot, dot, 236, 240, 244);
    }
    void label(int x, int y, const char* s, int sc) {
        const BitmapFont& f = fonts::large;
        for (int k = 0; s[k]; ++k) {
            const uint8_t* g = f.rows + (uint8_t(s[k]) - 32) * f.h;
            for (int j = 0; j < f.h; ++j)
                for (int i = 0; i < f.w; ++i)
                    if (g[j] & (0x80u >> i)) rect(x + (k * f.w + i) * sc, y + j * sc, sc, sc, 150, 160, 175);
        }
    }
    bool write(const char* path) const { return vs::write_png(path, px.data(), w, h); }
};

void write_shots() {
    if (!g_shots || g_shots->empty()) return;
    char path[512];
    // Per page: the eight OLEDs at 4x, two rows of four (Q1-Q4, Q5-Q8), as on the panel's order.
    for (const Shot& sh : *g_shots) {
        const int sc = 4, gap = 12, ow = kOledW * sc, oh = kOledH * sc;
        Img im(4 * ow + 5 * gap, 2 * oh + 3 * gap + 13 * 2 + gap);
        im.label(gap, gap, sh.name, 2);
        for (int k = 0; k < 8; ++k)
            im.oled(gap + (k % 4) * (ow + gap), 2 * gap + 26 + (k / 4) * (oh + gap), sh.oled[k], sc);
        std::snprintf(path, sizeof path, "%s/oled-%s.png", g_dir, sh.name);
        CHECK(im.write(path));
    }
    // Contact sheets: one page per row, eight OLEDs side by side, at 2x and at real size.
    for (int sc : {2, 1}) {
        const int gap = 4 * sc, ow = kOledW * sc, oh = kOledH * sc, lab = 13 * sc;
        const int rows = int(g_shots->size());
        Img im(8 * ow + 9 * gap, rows * (oh + lab + 2 * gap) + gap);
        for (int r = 0; r < rows; ++r) {
            const Shot& sh = (*g_shots)[size_t(r)];
            const int y = gap + r * (oh + lab + 2 * gap);
            im.label(gap, y, sh.name, sc);
            for (int k = 0; k < 8; ++k) im.oled(gap + k * (ow + gap), y + lab + gap / 2, sh.oled[k], sc);
        }
        std::snprintf(path, sizeof path, "%s/oled-sheet%s.png", g_dir, sc == 1 ? "-1x" : "");
        CHECK(im.write(path));
    }
}

void test_pages() {
    {
        Rig r;                                           // bank SOUND, nothing held
        const SurfaceOut& s = r.frame();
        CHECK(text_at(s, 0, fonts::large, kX, kNameY, r.v.params[0].name));
        CHECK(text_at(s, 0, fonts::small, kRight - 1 - Oled::text_width(fonts::small, "SOUND"), kTagY, "SOUND"));
        for (int k = 0; k < 8; ++k) CHECK(!px(s, k, 1, 1));   // no band: nothing held
        CHECK(text_at(s, 4, fonts::large, kX, kNameY, "CUTOFF"));   // heard != stored: caret
        CHECK(lit(s, 4, 0, kCaretY, kOledW, 2) > 0);
        keep("sound", s);
        r.ev(qlink(4), EventKind::Touch);                // G9 touch: frame
        const SurfaceOut& tch = r.frame();
        CHECK(px(tch, 4, 0, 16) && !px(tch, 3, 0, 16));
        keep("touched", tch);
        r.ev(qlink(4), EventKind::Untouch);
        r.tap(Control::Knobs);                           // FILTER / AMP
        keep("filter-amp", r.frame());
        r.tap(Control::Knobs);
        keep("fx-sends", r.frame());
        r.tap(Control::Knobs);
        keep("trig-defaults", r.frame());
    }
    {
        Rig r;                                           // a step held (pad 3 in STEP SEQ): locks
        r.hold(pad(0, 2));
        const SurfaceOut& s = r.frame();
        for (int k = 0; k < 8; ++k) CHECK(px(s, k, 1, 1));  // held: every band inverted
        CHECK(text_at(s, 4, fonts::small, kRight - Oled::text_width(fonts::small, "LOCK") - 4 + 2, kChipY + 1, "LOCK", false));
        // The engine, once it sees the hold, formats the lock and flags it (engine.cpp): the picture
        // the player gets after the first frame.
        r.v.params[4].locked_here = 1;
        r.v.params[4].value = 0.2f;
        param_text(r.mach, 4, 0.2f, r.v.params[4].text, sizeof r.v.params[4].text);
        r.sync();
        const SurfaceOut& s2 = r.frame();
        CHECK(text_at(s2, 4, fonts::large, kX, kValueY, r.v.params[4].text));
        keep("step-lock", s2);
        r.release(pad(0, 2));
        r.tap(Control::Knobs); r.tap(Control::Knobs); r.tap(Control::Knobs);    // bank TRIG + step held: the step's fields
        r.hold(pad(0, 2));
        const SurfaceOut& tr = r.frame();
        CHECK(r.m.knob_page() == KnobPage::Trig);
        CHECK(text_at(tr, 4, fonts::large, kX, kNameY, "COND", false));
        CHECK(text_at(tr, 4, fonts::large, kX, kValueY, "1:2"));
        keep("trig-step", tr);
        r.tap(Control::Knobs);                           // page 2: SLIDE ACCENT RTRG RAMP, then dashes
        const SurfaceOut& t2 = r.frame();
        CHECK(lit(t2, 7) == 8);
        keep("trig-step-2", t2);
        r.release(pad(0, 2));
    }
    {
        Rig r;                                           // scene A held: its values; grey where A sets nothing
        r.hold(launch(3));
        const SurfaceOut& s = r.frame();
        CHECK(px(s, 0, 1, 1));
        CHECK(px(s, 3, kBarX + 10, kBarY + 2) != px(s, 3, kBarX + 11, kBarY + 2));   // SUB: dithered
        keep("scene-a-held", s);
        r.release(launch(3));
        r.hold(track_sel(1));                            // a track held: its values
        keep("track-held", r.frame());
        r.release(track_sel(1));
    }
    {
        Rig r;                                           // MIXER pages, a muted and a soloed track
        r.v.tracks[1].mute = 1;
        r.v.tracks[6].solo = 1;
        r.sync();
        r.tap(Control::Mixer);
        const SurfaceOut& s = r.frame();
        CHECK(text_at(s, 4, fonts::large, kX, kValueY, "0.0dB"));
        CHECK(text_at(s, 1, fonts::small, kRight - Oled::text_width(fonts::small, "MUTE") - 4 + 2, kChipY + 1, "MUTE", false));
        keep("mixer-level", s);
        r.tap(Control::Knobs);
        keep("mixer-pan", r.frame());
        r.tap(Control::Knobs);
        keep("mixer-send-a", r.frame());
        r.tap(Control::Knobs);
        keep("mixer-send-b", r.frame());
        r.tap(Control::Master);
        keep("master", r.frame());
    }
    {
        Rig r;
        r.hold(Control::Note);                           // NOTE held: note settings
        const SurfaceOut& s = r.frame();
        CHECK(r.m.knob_page() == KnobPage::NoteSettings);
        CHECK(text_at(s, 5, fonts::large, kX, kNameY, "SPEED", false));   // SQ4: Q6 SPEED, Q7 PLAY
        CHECK(text_at(s, 5, fonts::large, kX, kValueY, "1X"));
        CHECK(text_at(s, 6, fonts::large, kX, kNameY, "PLAY", false));
        CHECK(text_at(s, 7, fonts::large, kX, kNameY, "LAYOUT", false));   // LV31: Q8 KEYS / DRUMS
        CHECK(text_at(s, 7, fonts::large, kX, kValueY, "KEYS"));
        keep("note-settings", s);
        r.release(Control::Note);
        r.hold(Control::TapTempo);                       // TAP held: tempo
        const SurfaceOut& tp = r.frame();
        CHECK(text_at(tp, 0, fonts::large, kX, kValueY, "122.0 BPM"));
        for (int k = 1; k < 6; ++k) CHECK(lit(tp, k) != 8);   // LV24 RAMP TO, OVER; SQ9 VARISPEED (41 §9); SQ13 METER, BEAT
        CHECK(text_at(tp, 1, fonts::large, kX, kNameY, "RAMP TO", false));
        CHECK(text_at(tp, 3, fonts::large, kX, kNameY, "VARISPEED", false));
        CHECK(text_at(tp, 4, fonts::large, kX, kNameY, "METER", false));   // SQ13 (48 §5)
        CHECK(text_at(tp, 4, fonts::large, kX, kValueY, "4/4"));
        CHECK(text_at(tp, 5, fonts::large, kX, kNameY, "BEAT", false));
        CHECK(text_at(tp, 5, fonts::large, kX, kValueY, "1/4"));
        for (int k = 6; k < 8; ++k) CHECK(lit(tp, k) == 8);
        keep("tempo", tp);
        r.release(Control::TapTempo);
        {   // SHIFT + MIXER: the MOD page (41 §5)
            Rig m;
            m.press(Control::Shift); m.tap(Control::Mixer); m.release(Control::Shift);
            CHECK(m.m.knob_page() == KnobPage::Mod);
            const SurfaceOut& ms = m.frame();
            CHECK(text_at(ms, 0, fonts::large, kX, kNameY, "SHAPE", false));
            CHECK(text_at(ms, 3, fonts::large, kX, kNameY, "RATE", false));
            CHECK(text_at(ms, 6, fonts::large, kX, kNameY, "DEPTH", false));
            CHECK(text_at(ms, 7, fonts::large, kX, kNameY, "DEST", false));
        }
        r.press(Control::Shift); r.tap(Control::TapTempo); r.release(Control::Shift);   // click page
        CHECK(r.m.knob_page() == KnobPage::Click);
        CHECK(text_at(r.frame(), 6, fonts::large, kX, kNameY, "CLICK OUT", false));   // Q7 (LV26), held: inverted
        CHECK(text_at(r.frame(), 7, fonts::large, kX, kNameY, "TEMPO GLIDE", false));   // Q8 (LV29)
        CHECK(text_at(r.frame(), 7, fonts::large, kX, kValueY, "OFF"));
        keep("click", r.frame());
        r.press(Control::Shift); r.tap(Control::TapTempo); r.release(Control::Shift);
        r.press(Control::Shift); r.tap(Control::Rec); r.release(Control::Shift);        // record settings
        CHECK(r.m.knob_page() == KnobPage::Record);
        const SurfaceOut& rc = r.frame();
        CHECK(text_at(rc, 5, fonts::large, kX, kNameY, "MOTION RES", false));   // LV34: Q6
        CHECK(text_at(rc, 6, fonts::large, kX, kNameY, "SWING GRID", false));   // SQ11: Q7
        CHECK(text_at(rc, 6, fonts::large, kX, kValueY, "1/16"));
        CHECK(text_at(rc, 7, fonts::large, kX, kNameY, "SWING", false));        // SQ11: Q8 the track's share
        const int slot = kBarW / 3, w = Oled::text_width(fonts::small, "1/16");
        CHECK(text_at(rc, 0, fonts::small, kBarX + slot + (slot - w) / 2, kBarY + 1, "1/16", false));
        keep("record", rc);
        r.press(Control::Shift); r.tap(Control::Rec); r.release(Control::Shift);
        r.v.ed_op = uint8_t(SampleEditOp::Chop);                     // SAMPLE EDIT (SM25, 32 §4)
        r.v.ed_chop = uint8_t(ChopMode::Beats);
        r.v.ed_amount = 3;
        std::snprintf(r.v.ed_text, sizeof r.v.ed_text, "128.0 BPM");
        r.sync();
        r.press(Control::Shift); r.tap(Control::Edit); r.release(Control::Shift);
        CHECK(r.m.knob_page() == KnobPage::SampleEdit);
        const SurfaceOut& ed = r.frame();
        CHECK(text_at(ed, 0, fonts::large, kX, kNameY, "EDIT", false));
        CHECK(text_at(ed, 0, fonts::large, kX, kValueY, "CHOP"));
        CHECK(text_at(ed, 1, fonts::large, kX, kNameY, "NOTE", false));          // the AMOUNT is named for CHOP BY BEATS
        CHECK(text_at(ed, 1, fonts::large, kX, kValueY, "1/8"));
        CHECK(text_at(ed, 2, fonts::large, kX, kNameY, "CHOP BY", false));
        CHECK(text_at(ed, 3, fonts::large, kX, kValueY, "128.0 BPM"));
        CHECK(text_at(ed, 7, fonts::large, kX, kValueY, "PUSH JOG"));
        keep("sample-edit", ed);
        r.press(Control::Shift); r.tap(Control::Edit); r.release(Control::Shift);
        r.hold(Control::Arp);                            // ARP held
        CHECK(r.m.knob_page() == KnobPage::Arp);
        keep("arp", r.frame());
        r.release(Control::Arp);
    }
    {
        Rig r;                                           // D4: saved values (view v13)
        r.v.version = 13;
        r.v.saved_bpm = 122.f;
        for (int i = 0; i < kTrackParams; ++i) r.v.saved_value[i] = r.v.params[i].value;
        r.v.saved_value[1] = r.v.params[1].value < 0.5f ? 0.9f : 0.1f;   // Q2 moved since the save
        r.sync();
        const SurfaceOut& s = r.frame();
        const int sb = bx(r.v.saved_value[1]);
        CHECK(px(s, 1, sb - 1, kBarY) && px(s, 1, sb + 2, kBarY + kBarH - 1) && !px(s, 1, sb, kBarY + 3));
        keep("saved-mark", s);
        // SHIFT + touch Q2: the engine restores it (restore_seq moves): SAVED in the chip, then gone.
        r.v.params[1].value = r.v.params[1].base = r.v.saved_value[1];
        r.v.restore_seq = 1; r.v.restore_kind = 1; r.v.restore_track = r.v.selected_track; r.v.restore_param = 1;
        r.sync();
        const SurfaceOut& rx = r.frame();
        const int cw = Oled::text_width(fonts::small, "SAVED") + 4;
        CHECK(text_at(rx, 1, fonts::small, kRight - cw + 2, kChipY + 1, "SAVED", false));
        CHECK(px(rx, 1, sb, kBarY + 3) && px(rx, 1, sb + 1, kBarY + 3));   // the cap, no hollow box: at the saved value
        keep("saved-receipt", rx);
        r.t += 2000 * 1000000ull;
        r.sync();
        const SurfaceOut& later = r.frame();
        CHECK(lit(later, 1, kRight - cw, kChipY, cw, kChipH - 1) == 0);
    }
    {
        Rig r;                                           // motion recording on the track bank
        r.v.recording = 1; r.v.playing = 1; r.v.rec_motion = 1u << 1; r.v.rec_motion_erase = 1u << 3;
        r.v.params[2].locked_here = 1;                   // a lock on the playing step
        r.sync();
        keep("recording", r.frame());
    }
    {
        // UI12: the LIVE card on Q8 after a change of the live state (EngineView v14+): what
        // changed, its state, everything away from rest on the foot; it yields to Q8 and goes.
        Rig r;
        r.v.version = kViewVersion;
        r.v.macro_learn = -1;
        r.sync();
        const SurfaceOut& rest = r.frame();
        CHECK(text_at(rest, 7, fonts::large, kX, kNameY, r.v.params[7].name));   // nothing changed: Q8's own card
        r.v.perf_fx = 4; r.v.perf_amount = 127; r.v.perf_target_fx = 4; r.v.perf_target_amount = 127;
        r.v.kills = 5; r.v.energy = 24; r.v.clock_mode = 2; r.v.clock_in = 1;
        r.sync();
        const SurfaceOut& s = r.frame();
        CHECK(text_at(s, 7, fonts::large, kX, kNameY, "PERF FX"));
        CHECK(text_at(s, 7, fonts::large, kX, kValueY, "ECHO RISER"));
        CHECK(text_at(s, 7, fonts::small, kRight - 1 - Oled::text_width(fonts::small, "LIVE"), kTagY, "LIVE"));
        CHECK(text_at(s, 7, fonts::small, kX, kBarY, "ECHO KILL LH E+24 MIDI"));
        CHECK(text_at(s, 6, fonts::large, kX, kNameY, r.v.params[6].name));      // the other knobs keep theirs
        keep("live-fx", s);
        r.t += 500 * 1000000ull;                         // a glide to GATE: the target, GLIDE outlined
        r.v.perf_target_fx = 14;
        r.sync();
        const SurfaceOut& gl = r.frame();
        CHECK(text_at(gl, 7, fonts::large, kX, kValueY, "GATE"));
        CHECK(text_at(gl, 7, fonts::small, kX, kBarY, "ECHO>GATE KILL LH E+24"));
        r.v.looper_state = 1; r.v.looper_bars = 1;       // the loop armed: its card
        r.sync();
        const SurfaceOut& lp = r.frame();
        CHECK(text_at(lp, 7, fonts::large, kX, kNameY, "LOOPER") && text_at(lp, 7, fonts::large, kX, kValueY, "1 BAR"));
        keep("live-loop", lp);
        r.ev(qlink(7), EventKind::Touch);                // Q8 touched: its own card at once
        CHECK(text_at(r.frame(), 7, fonts::large, kX, kNameY, r.v.params[7].name));
        r.ev(qlink(7), EventKind::Untouch);
        r.t += 2100 * 1000000ull;                        // the card's time is up
        r.sync();
        CHECK(text_at(r.frame(), 7, fonts::large, kX, kNameY, r.v.params[7].name));
        r.v.perf_fx = r.v.perf_amount = r.v.perf_target_fx = r.v.perf_target_amount = 0;   // all back to neutral
        r.v.kills = 0; r.v.energy = 0; r.v.looper_state = 0; r.v.looper_bars = 0; r.v.clock_mode = 0; r.v.clock_in = 0;
        r.sync();
        const SurfaceOut& neutral = r.frame();
        CHECK(text_at(neutral, 7, fonts::small, kX, kBarY, "ALL AT REST"));
        keep("live-rest", neutral);
        r.hold(pad(0, 2));                               // a step held: the knobs are the step's, no card
        r.v.energy = 10;
        r.sync();
        CHECK(!text_at(r.frame(), 7, fonts::large, kX, kNameY, "ENERGY"));
        r.release(pad(0, 2));
        r.t += 2100 * 1000000ull;
        r.sync();
        r.frame();
        r.tap(Control::Master);                          // MASTER: ENERGY is on Q3's own card (WM7)
        r.v.energy = 20;
        r.sync();
        CHECK(!text_at(r.frame(), 7, fonts::large, kX, kNameY, "ENERGY"));
    }
    {
        // KS3 (SQ7): a chain slot held in NAVIGATE: each OLED its section field, the band inverted,
        // tag SLOT nn; KEEP fields with no bar; the playing slot's REPEAT says which play this is.
        Rig r;
        r.v.version = kViewVersion;
        r.v.macro_learn = -1;
        r.v.chain_len = 3;
        r.v.chain[0] = 0; r.v.chain[1] = 1; r.v.chain[2] = 16;
        for (Section& sec : r.v.section) { std::memset(&sec, 0, sizeof sec); sec.repeats = 1; sec.bpm = 124.f; }
        Section& s = r.v.section[1];
        s.repeats = 4;
        s.set = kSecSceneA | kSecSceneB | kSecMorph | kSecEnergy | kSecTempo | kSecMutes;
        s.scene_a = 1; s.scene_b = 4; s.morph = 50; s.energy = 20; s.bpm = 128.f; s.mutes = (1u << 0) | (1u << 5);
        r.v.chain_pos = 1; r.v.chain_rep_left = 2; r.v.playing = 1; r.v.chain_on = 1;
        r.sync();
        r.tap(Control::Navigate);
        r.press(pad(0, 1));                              // slot 2 held
        const SurfaceOut& o = r.frame();
        CHECK(r.sv.held_slot == 1);
        for (int k = 0; k < 8; ++k) CHECK(px(o, k, 1, 1));   // held: every band inverted
        CHECK(text_at(o, 0, fonts::large, kX, kNameY, "REPEAT", false));
        CHECK(text_at(o, 0, fonts::small, kRight - 1 - Oled::text_width(fonts::small, "SLOT 02"), kTagY, "SLOT 02", false));
        CHECK(text_at(o, 0, fonts::large, kX, kValueY, "x4"));
        const int cw = Oled::text_width(fonts::small, "2 OF 4") + 4;
        CHECK(text_at(o, 0, fonts::small, kRight - cw + 2, kChipY + 1, "2 OF 4"));
        CHECK(text_at(o, 1, fonts::large, kX, kNameY, "SCN A", false));
        CHECK(text_at(o, 1, fonts::large, kX, kValueY, "2"));
        CHECK(text_at(o, 3, fonts::large, kX, kValueY, "50%"));
        CHECK(text_at(o, 4, fonts::large, kX, kValueY, "+20"));
        CHECK(text_at(o, 5, fonts::large, kX, kValueY, "128.0 BPM"));
        CHECK(text_at(o, 6, fonts::large, kX, kNameY, "TRANSP", false));
        CHECK(text_at(o, 6, fonts::large, kX, kValueY, "KEEP"));
        CHECK(text_at(o, 6, fonts::small, kX, kBarY, "AS LEFT"));
        CHECK(text_at(o, 7, fonts::large, kX, kValueY, "2 OFF"));
        CHECK(text_at(o, 7, fonts::small, kX, kBarY, "1 6"));
        keep("section-held", o);
        r.ev(qlink(3), EventKind::Touch);                // MORPH touched: the frame
        CHECK(px(r.frame(), 3, 0, 16));
        r.ev(qlink(3), EventKind::Untouch);
        r.release(pad(0, 1));
        const SurfaceOut& after = r.frame();             // let go: the track's knobs again
        CHECK(r.sv.held_slot == 255);
        CHECK(text_at(after, 0, fonts::large, kX, kNameY, r.v.params[0].name));
        // A plain slot held: REPEAT x1, the rest KEEP.
        r.press(pad(0, 0));
        const SurfaceOut& pl = r.frame();
        CHECK(text_at(pl, 0, fonts::large, kX, kValueY, "x1"));
        for (int k = 1; k < 8; ++k) CHECK(text_at(pl, k, fonts::large, kX, kValueY, "KEEP"));
        keep("section-plain", pl);
        r.release(pad(0, 0));
        // KS3 (SQ10): a pattern pad held (NAVIGATE row 6 col 1 is B1... row 5 col 1 A1): Q1 is the
        // bank's kit, HEARD while it is the kit playing; the other knobs keep theirs.
        r.v.bank_kit[0] = 0; r.v.bank_kit[2] = 1; r.v.kits_used = 3; r.v.kit_live = 0;
        r.sync();
        r.press(pad(4, 0));                              // A1
        const SurfaceOut& k1 = r.frame();
        CHECK(text_at(k1, 0, fonts::large, kX, kNameY, "KIT", false));
        CHECK(text_at(k1, 0, fonts::large, kX, kValueY, "KIT 1"));
        CHECK(text_at(k1, 0, fonts::small, kRight - 1 - Oled::text_width(fonts::small, "BANK A"), kTagY, "BANK A", false));
        const int hw = Oled::text_width(fonts::small, "HEARD") + 4;
        CHECK(text_at(k1, 0, fonts::small, kRight - hw + 2, kChipY + 1, "HEARD"));
        // LV37: Q-Links 2 and 3 are the selected track's clip's follow action; the others keep theirs.
        CHECK(text_at(k1, 1, fonts::large, kX, kNameY, "FOLLOW", false));
        CHECK(text_at(k1, 1, fonts::large, kX, kValueY, "OFF"));
        CHECK(text_at(k1, 2, fonts::large, kX, kNameY, "AFTER", false));
        CHECK(text_at(k1, 2, fonts::large, kX, kValueY, "--"));
        CHECK(text_at(k1, 3, fonts::large, kX, kNameY, r.v.params[3].name));
        keep("kit-held", k1);
        r.release(pad(4, 0));
    }
    {
        Rig r;                                           // MENU: the project list
        r.v.proj_count = 10; r.v.proj_total = 10; r.v.proj_current = 1; r.v.project_dirty = 1;
        static const char* const pn[10] = {"SUNDAY SET", "DUB TECHNO 3", "PROJECT 07", "ACID JAM", "LIVE 2026-12",
                                           "BROKEN BEAT", "GRANULAR", "TEST", "SKETCH 9", "OLD"};
        for (int i = 0; i < 10; ++i) {
            std::snprintf(r.v.proj[i].name, sizeof r.v.proj[i].name, "%s", pn[i]);
            r.v.proj[i].bpm = 90.f + float(i * 7);
            r.v.proj[i].track_count = uint8_t(8 + (i % 3) * 8);
        }
        r.v.proj[6].flags = kProjBroken;
        r.sync();
        r.tap(Control::Menu);
        const SurfaceOut& s = r.frame();
        CHECK(r.m.mode() == Mode::Menu);
        CHECK(px(s, 1, 1, 30));                          // the cursor (the open project) inverted
        keep("menu", s);
    }
}

void test_no_alloc() {
    Rig r;
    r.hold(pad(0, 2));
    g_forbid = true;
    for (int i = 0; i < 4; ++i) r.frame();
    g_forbid = false;
    CHECK(g_allocs == 0);
}

}  // namespace

int main() {
    g_dir = std::getenv("KERN_OLED_SHOTS");
    std::vector<Shot> shots;
    if (g_dir && g_dir[0]) g_shots = &shots;
    test_primitives();
    test_card();
    test_pages();
    test_no_alloc();
    write_shots();
    if (g_fail) {
        std::fprintf(stderr, "test_surface_oled_pages: %d checks failed\n", g_fail);
        return 1;
    }
    std::printf("test_surface_oled_pages: ok (%d pages%s)\n", int(shots.size()), g_shots ? ", PNGs written" : "");
    return 0;
}
