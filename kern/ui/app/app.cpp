#include "ui/app/app.hpp"
#include "ui/app/fx_view.hpp"
#include "ui/app/menu_tabs.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ui/app/machines.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {

// ------------------------------------------------------------------------------------ Actions

void Actions::cmd(Cmd t, int track, int step, int param, int a, int b, float f) {
    Command c{};
    c.type = t;
    c.track = uint8_t(track);
    c.step = uint8_t(step);
    c.param = int16_t(param);
    c.a = int16_t(a);
    c.b = b;
    c.f = f;
    link_.send(c);
}
void Actions::toast(const char* text) { app_.toast(text); }
// b = -1: on the project's launch quantization (commands.hpp QueueMute), the grid the assign row
// uses too; the engine acts at once when it is "none" or the transport is stopped.
void Actions::mute(int track, bool on) {
    if (app_.model().ev.launch_quantize) cmd(Cmd::QueueMute, track, 0, 0, on, -1);
    else cmd(Cmd::SetMute, track, 0, 0, on);
}
void Actions::solo(int track, bool on) {
    if (app_.model().ev.launch_quantize) cmd(Cmd::QueueSolo, track, 0, 0, on, -1);
    else cmd(Cmd::SetSolo, track, 0, 0, on);
}
void Actions::pin(Page p) { app_.pin(p); }
void Actions::menu(float x, float y, const char* title, const MenuItem* items, int n) {
    app_.open_menu(x, y, title, items, n);
}
void Actions::hold_step(int track, int step) { app_.set_screen_hold(track, step); }
void Actions::pad_down(int pad, int velocity) {
    if (is_screen_step(pad)) control(Control::ScreenStep, EventKind::Press, int16_t(pad - kScreenStepPad));
    else control(Control(uint16_t(Control::Pad0) + pad), EventKind::Press, int16_t(velocity));
}
void Actions::pad_up(int pad, double not_before) {
    if (not_before > app_.now()) app_.queue_pad_release(pad, not_before);
    else app_.release_pad_now(pad);
}
void Actions::release_step() { app_.set_screen_hold(-1, -1); }

// ------------------------------------------------------------------------------------ App

App::App(Gfx& g, Link& link, bool demo) : g_(g), link_(link), actions_(link, *this) {
    model_.demo = demo;
    set_machine_catalog(&model_.catalog);
    set_preset_index(&model_.preset_index);
    root_.rect = {0, 0, th::W, th::H};
    const Rect main{0, th::kMainY, th::W, th::kMainH};
    Widget* (*makers[])(Widget&) = {make_perform, make_step, make_sound, make_mixer, make_chain, make_projects, make_setlist, make_settings, make_find};
    static_assert(sizeof makers / sizeof makers[0] == size_t(Page::kCount), "one maker per page");
    for (int i = 0; i < int(Page::kCount); ++i) {
        Widget* slot = root_.add<Widget>();
        slot->rect = main;
        pages_[i] = makers[i](*slot);
        // The MENU pages (PROJECTS, SET LIST, SETTINGS, FIND) start below the tab row (menu_tabs.cpp).
        pages_[i]->rect = is_menu_page(Page(i)) ? Rect{main.x, main.y + T.menu_tabs_h, main.w, main.h - T.menu_tabs_h} : main;
        pages_[i]->layout();
        slide_[i] = Spring(i == 0 ? 0.f : 1.f, th::kNav);
        slide_dist_[i] = th::W;
        slot->visible = i == 0;
    }
    menu_tabs_ = make_menu_tabs(root_);   // UI36: over the pages' top row, which they leave free
    menu_tabs_->rect = {main.x, main.y, main.w, T.menu_tabs_h};
    menu_tabs_->layout();
    roll_ = make_roll(root_);   // SQ15: over the STEP page, under the strip and the overlays
    roll_->rect = main;
    roll_->layout();
    presets_ = make_preset_sheet(root_);   // over the pages, under the strip, header and overlays
    strip_ = make_strip(root_);
    strip_->rect = {0, th::H - th::kStripH, th::W, th::kStripH};
    strip_->layout();
    header_ = make_header(root_);
    header_->rect = {0, 0, th::W, th::kHeaderH};
    header_->layout();
    callout_ = make_callout(root_);
    callout_->rect = main;
    callout_->layout();
    chips_ = make_status_chips(root_);   // UIC2-UIC7: under the overlays
    chips_->rect = main;
    chips_->layout();
    shift_ = make_shift_overlay(root_);
    shift_->rect = main;
    shift_->layout();
    pad_map_ = make_pad_map(root_);   // over the pages and the SHIFT map, under the sheets
    pad_map_->rect = main;
    pad_map_->layout();
    viz_ = make_viz(root_);   // UI24: over the pages and the pad map, under the sheets
    viz_->rect = main;
    viz_->layout();
    sample_edit_ = make_sample_edit(root_);   // ED3: over the pages, under the sheets (SHIFT + EDIT's page)
    sample_edit_->rect = main;
    sample_edit_->visible = false;
    mod_view_ = make_mod_view(root_);   // UI39: SHIFT + MIXER's page, the same layer
    mod_view_->rect = main;
    mod_view_->visible = false;
    page_view_ = make_page_view(root_);   // UI40: the held / latched Q-Link pages without a screen of their own
    page_view_->rect = main;
    page_view_->visible = false;
    quant_ = make_quant_sheet(root_);   // SQ17b: over the pages, under the sheets
    quant_->rect = main;
    quant_->visible = false;
    sheet_ = make_pattern_sheet(root_);
    fx_sheet_ = make_fx_sheet(root_);
    start_card_ = make_start_card(root_);
    start_card_->rect = main;
    saver_ = make_saver(root_);   // UI35: over everything, the whole screen
    saver_->rect = {0, 0, th::W, th::H};
    saver_->layout();
}

App::~App() {
    if (machine_catalog_slot() == &model_.catalog) set_machine_catalog(nullptr);
    if (preset_index_slot() == &model_.preset_index) set_preset_index(nullptr);
}

Frame App::make_frame(bool* alive) {
    return Frame{g_, g_.vg, model_, actions_, now_, dt_, alive, px_scale_};
}

void App::pin(Page p) {
    pin_.pin(p, hw_page_, model_.sv);
    route_page();
}

void App::queue_pad_release(int pad, double at) {
    for (auto& p : pending_)
        if (p.pad < 0) { p.pad = pad; p.at = at; return; }
    release_pad_now(pad);   // full: release now
}

// A pad, or the screen's step (routing.hpp kScreenStepPad + step): Control::ScreenStep, value = step.
void App::release_pad_now(int pad) {
    if (is_screen_step(pad)) link_.control(Control::ScreenStep, EventKind::Release, int16_t(pad - kScreenStepPad));
    else link_.control(Control(uint16_t(Control::Pad0) + pad), EventKind::Release);
}

// Screen-made notices (touch actions) in the receipts' words: caps, like the hardware's labels.
void App::toast(const char* text) {
    char w[64];
    receipt_words(text, w, sizeof w);
    toasts_.push(w, hex(T.text2), now_);
}

void App::open_menu(float x, float y, const char* title, const MenuItem* items, int n) {
    menu_.open = true;
    menu_.x = x;
    menu_.y = y;
    menu_.title = title;
    menu_.n = std::min(n, 6);
    for (int i = 0; i < menu_.n; ++i) menu_.items[i] = items[i];
    menu_.k.snap(0);
    menu_.k.set(1);
}

void App::open_fx_sheet(int slot) { open_fx_sheet_widget(fx_sheet_, slot); }

void App::open_local(Local what, int arg) {
    if (what == Local::PatternEdit) open_pattern_sheet(sheet_, model_, arg);
    else if (what == Local::TrackName) open_track_sheet(sheet_, model_, arg);
    else if (what == Local::MenuPage) {   // MENU's page by touch: the pad that opens it, pressed as the panel's is
        actions_.pad_down(arg);
        actions_.pad_up(arg, now_ + 0.06);
    }
}

void App::route_page() {
    hw_page_ = page_for(model_.sv);
    const Page p = pin_.resolve(hw_page_, model_.sv);
    if (p == page_) return;
    const Page prev = page_;
    const float dir = int(p) > int(prev) ? 1.f : -1.f;
    // A peek (mode button held, G3) is a glance: the page cross-fades over a short slide; a real
    // page change slides the full width.
    const float dist = light_slide_ ? th::W * T.peek_slide : th::W;
    Spring& in = slide_[int(p)];
    if (std::fabs(in.x) >= 0.999f) { in.snap(dir); slide_dist_[int(p)] = dist; }   // enter from the side of the gesture
    in.set(0);
    slide_[int(prev)].set(-dir);
    slide_dist_[int(prev)] = dist;
    page_ = p;
    if (screen_hold_step_ >= 0 && p != Page::Step && p != Page::Perform) set_screen_hold(-1, -1);
}

void App::adopt(const App& old) {
    model_ = old.model_;
    now_ = old.now_;
    start_ = old.start_;
    page_ = old.page_;
    hw_page_ = old.hw_page_;
    pin_ = old.pin_;
    oled_ = old.oled_;
    roll_up_ = old.roll_up_;
    roll_key_ = old.roll_key_;
    screen_hold_step_ = old.screen_hold_step_;
    screen_hold_track_ = old.screen_hold_track_;
    engine_toast_seq_ = old.engine_toast_seq_;
    start_card_seen_ = old.start_card_seen_;
    touch_t_ = old.touch_t_;
    toast_synced_ = old.toast_synced_;
    for (int i = 0; i < int(Page::kCount); ++i) slide_[i].snap(i == int(page_) ? 0.f : 1.f);
    mode_fx_.watch(model_.sv);
}

bool App::update(double now, bool data_changed) {
    dt_ = float(std::clamp(now - now_, 0.0, 0.1));
    if (start_ < 0) { start_ = now; dt_ = 1.f / 60; }
    now_ = now;
    // Machine names on every page come from this App's model (a theme reload replaces the App).
    set_machine_catalog(&model_.catalog);
    set_preset_index(&model_.preset_index);
    bool alive = false;
    Frame f = make_frame(&alive);

    for (auto& p : pending_) {
        if (p.pad < 0) continue;
        if (now_ >= p.at) { release_pad_now(p.pad); p.pad = -1; }
        else alive = true;
    }
    // The note grid's panel key (NG1): STEP SEQ pressed again opens it on the STEP page, once more
    // closes it and the page goes back to what the pads do; any other page button puts it away.
    switch (roll_key_.update(model_.sv)) {
    case RollOpenKey::Toggle:
        if (roll_up_ && page_ == Page::Step) {
            roll_up_ = false;
            pin_.active = false;
        } else {
            pin(Page::Step);
            roll_up_ = true;
        }
        break;
    case RollOpenKey::Leave: roll_up_ = false; break;
    default: break;
    }
    // A mode change that keeps the page (STEP SEQ -> CLIP) settles the page; one that changes it
    // slides; a peek does either lightly.
    const ModeFx::Change mc = model_.engine ? mode_fx_.watch(model_.sv) : ModeFx::NoChange;
    const Page before = page_;
    light_slide_ = mc == ModeFx::PeekChange;
    route_page();
    light_slide_ = false;
    if (page_ == before) mode_fx_.start(mc, now_);
    alive |= mode_fx_.active(now_);
    // Action receipts: detected from the views; those whose target is not on screen are toasts.
    fx_.update(model_, page_, now_);
    alive |= fx_.active(now_);
    {
        char text[64];
        NVGcolor mark;
        while (fx_.pop_toast(text, sizeof text, mark)) toasts_.push(text, mark, now_);
    }
    // Engine toasts: a new sequence number shows the text; the first view after (re)attaching only
    // adopts the number, so an old notice is not replayed when the UI restarts. A pattern copy whose
    // destination is on screen lands there instead.
    if (!model_.engine) toast_synced_ = false;
    else if (!toast_synced_) { engine_toast_seq_ = model_.ev.toast_seq; toast_synced_ = true; }
    else if (model_.ev.toast_seq != engine_toast_seq_) {
        char text[64];
        if (model_.ev.toast[0] && fx_.engine_toast(model_.ev.toast, model_, page_, now_, text, sizeof text))
            toasts_.push(text, hex(T.ok), now_);
        engine_toast_seq_ = model_.ev.toast_seq;
    }
    alive |= toasts_.update(now_, dt_);
    if (menu_.open) alive |= menu_.k.step(dt_);
    offline_.set(model_.engine ? 0.f : 1.f);
    alive |= offline_.step(dt_);

    router_.tick(f);
    for (int i = 0; i < int(Page::kCount); ++i) {
        alive |= slide_[i].step(dt_);
        Widget* slot = pages_[i]->parent();
        slot->visible = std::fabs(slide_[i].x) < 0.999f;
        slot->inert = i != int(page_);   // a leaving page under its veil takes no touch
        slot->ox = slide_[i].x * slide_dist_[i];
        if (slot->visible) pages_[i]->update(f);
    }
    presets_->update(f);
    menu_tabs_->update(f);
    header_->update(f);
    strip_->update(f);
    callout_->update(f);
    chips_->update(f);
    shift_->update(f);
    pad_map_->update(f);
    roll_->update(f);
    viz_->update(f);
    sample_edit_->visible = sample_edit_up(model_);
    if (sample_edit_->visible) sample_edit_->update(f);
    mod_view_->visible = mod_view_up(model_);
    if (mod_view_->visible) mod_view_->update(f);
    page_view_->visible = page_view_up(model_);
    page_view_->update(f);   // also while a held page waits out its dwell (keep_alive)
    quant_->visible = quant_up_;
    if (quant_->visible) quant_->update(f);
    sheet_->update(f);
    fx_sheet_->update(f);
    start_card_->update(f);
    saver_->update(f);
    if (model_.ev.playing) alive = true;   // the playhead moves
    if (now_ - start_ < 1.2) alive = true;   // splash
    (void)data_changed;
    return alive;
}

void App::prepare(NVGcontext*, float scale) {
    px_scale_ = scale;
    bool alive = false;
    Frame f = make_frame(&alive);
    for (int i = 0; i < int(Page::kCount); ++i)
        if (pages_[i]->parent()->visible) pages_[i]->prepare(f);
}

void App::draw(NVGcontext* vg) {
    bool alive = false;
    Frame f = make_frame(&alive);
    g_.ground(th::W, th::H);
    // Pages, clipped to the main area. A leaving page fades under a veil of the ground (pages set
    // their own nvgGlobalAlpha inside, so a veil is the only fade that reaches all of a page; it
    // matters for a peek's short slide, where the pages overlap); the arriving page on top. A mode
    // change on the same page: the page dips (the same veil) and settles.
    const float ma = mode_fx_.alpha(now_), my = mode_fx_.dy(now_);
    auto veil = [&](float k) {
        if (k < 0.005f) return;
        nvgSave(vg);
        nvgScissor(vg, 0, th::kMainY, th::W, th::kMainH);
        nvgGlobalAlpha(vg, std::min(k, 1.f));
        g_.ground(th::W, th::H);
        nvgRestore(vg);
    };
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < int(Page::kCount); ++i) {
            Widget* slot = pages_[i]->parent();
            if (!slot->visible || (i == int(page_)) != (pass == 1)) continue;
            const float a = std::clamp(1.f - std::fabs(slide_[i].x) * 1.4f, 0.f, 1.f);
            if (pass == 0 && a < 0.01f) continue;
            nvgSave(vg);
            nvgScissor(vg, 0, th::kMainY, th::W, th::kMainH);
            if (pass == 1) nvgGlobalAlpha(vg, a);
            nvgTranslate(vg, slot->ox, my);
            pages_[i]->draw(f);
            nvgRestore(vg);
            if (pass == 0) veil(1.f - a);
        }
    }
    veil(1.f - ma);
    menu_tabs_->draw(f);
    roll_->draw(f);
    presets_->draw(f);
    strip_->draw(f);
    header_->draw(f);
    callout_->draw(f);
    chips_->draw(f);
    shift_->draw(f);
    pad_map_->draw(f);
    viz_->draw(f);
    if (sample_edit_->visible) sample_edit_->draw(f);
    if (mod_view_->visible) mod_view_->draw(f);
    if (page_view_->visible) page_view_->draw(f);
    if (quant_->visible) quant_->draw(f);
    sheet_->draw(f);
    fx_sheet_->draw(f);
    draw_offline(f);
    start_card_->draw(f);
    draw_toast(f);
    draw_menu(f);
    draw_splash(f);
    saver_->draw(f);   // UI35: over everything while the idle saver is up
}

// Start-up: the wordmark first (within the first frame, 02 §7), then the screen fades in.
void App::draw_splash(Frame& f) {
    const float t = float(now_ - start_);
    if (t > 1.1f) return;
    if (panel_look()) { draw_splash_panel(f, t); return; }
    const float k = 1.f - smoothstep(0.55f, 1.05f, t);
    Gfx& g = f.g;
    NVGcontext* vg = f.vg;
    g.rect(0, 0, th::W, th::H, hex(T.bg, k));
    const float in = smoothstep(0.f, 0.35f, t);
    nvgSave(vg);
    nvgGlobalAlpha(vg, k * in);
    nvgFontFaceId(vg, g.font[kSansBold]);
    nvgFontSize(vg, T.fs72);
    nvgTextLetterSpacing(vg, T.track_splash - 10 * in);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, hex(T.text));
    nvgText(vg, th::W / 2 + 14, th::H / 2 - 10, "KERN", nullptr);
    nvgTextLetterSpacing(vg, 0);
    g.rrect(th::W / 2 - 60, th::H / 2 + 44, 120 * in, 3, T.r1_5, hex(T.text3));
    nvgRestore(vg);
    f.keep_alive();
}

void App::draw_offline(Frame& f) {
    const float k = offline_.x;
    if (k < 0.01f) return;
    if (panel_look()) { draw_offline_panel(f, k); return; }
    Gfx& g = f.g;
    g.rect(0, th::kMainY, th::W, th::kMainH, hex(T.bg, 0.78f * k));
    const float pulse = 0.6f + 0.4f * float(std::sin(now_ * 3.0));
    g.text(th::W / 2, th::kMainY + th::kMainH / 2 - 14, kSansBold, T.fs28, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
           hex(T.text, k), "WAITING FOR ENGINE");
    g.text(th::W / 2, th::kMainY + th::kMainH / 2 + 22, kSans, T.fs16, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
           hex(T.text2, k * pulse), "kern-engine is not running or is still starting");
}

void App::draw_toast(Frame& f) {
    if (panel_look()) draw_toasts_panel(f);
    else toasts_.draw(f.g, now_);
}

void App::draw_menu(Frame& f) {
    if (!menu_.open) return;
    if (panel_look()) { draw_menu_panel(f); return; }
    Gfx& g = f.g;
    NVGcontext* vg = f.vg;
    const float k = std::clamp(menu_.k.x, 0.f, 1.2f);
    g.rect(0, 0, th::W, th::H, hex(T.shadow, 0.45f * std::min(k, 1.f)));
    const float w = 300, ih = 64, h = 52 + ih * float(menu_.n);
    const float x = std::clamp(menu_.x - w / 2, 12.f, th::W - w - 12);
    const float y = std::clamp(menu_.y - 30, 12.f, th::H - h - 12);
    nvgSave(vg);
    nvgTranslate(vg, x + w / 2, y);
    nvgScale(vg, 0.92f + 0.08f * k, 0.92f + 0.08f * k);
    nvgTranslate(vg, -(x + w / 2), -y);
    nvgGlobalAlpha(vg, std::min(1.f, k));
    g.float_panel(x, y, w, h, T.r14);
    g.text(x + 20, y + 28, kSansBold, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), menu_.title);
    for (int i = 0; i < menu_.n; ++i) {
        const float iy = y + 52 + ih * float(i);
        g.line(x + 16, iy, x + w - 16, iy, T.sw1, hex(T.line));
        g.text(x + 20, iy + ih / 2, kSansSemi, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
               hex(menu_.items[i].danger ? T.rec : T.text), menu_.items[i].label);
    }
    nvgRestore(vg);
}

// ---------------------------------------------------------------- the instrument panel (look.panel)

namespace {
bool same_rgb(NVGcolor a, NVGcolor b) {
    return std::fabs(a.r - b.r) < 1e-3f && std::fabs(a.g - b.g) < 1e-3f && std::fabs(a.b - b.b) < 1e-3f;
}
// Width of a caps label (Gfx::label: kLegend, tracked by type.tracking.label).
float label_w(Gfx& g, float size, const char* s, const char* end = nullptr) {
    const std::size_t n = end ? std::size_t(end - s) : std::strlen(s);
    return g.measure(kLegend, size, s, end) + float(n) * size * T.track_label;
}
}  // namespace

// The wordmark set as on the header, a hairline drawn out under it; the screen fades in.
void App::draw_splash_panel(Frame& f, float t) {
    const float k = 1.f - smoothstep(0.55f, 1.05f, t);
    Gfx& g = f.g;
    NVGcontext* vg = f.vg;
    g.rect(0, 0, th::W, th::H, hex(T.bg, k));
    const float in = smoothstep(0.f, 0.35f, t);
    nvgSave(vg);
    nvgGlobalAlpha(vg, k * in);
    nvgFontFaceId(vg, g.font[kSansBold]);
    nvgFontSize(vg, T.fs72);
    nvgTextLetterSpacing(vg, T.track_splash - 10 * in);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_BASELINE);
    nvgFillColor(vg, hex(T.text));
    const float base = Gfx::snap(th::H / 2 + T.fs72 * T.cap_h * .5f);
    nvgText(vg, th::W / 2 + 14, base, "KERN", nullptr);
    nvgTextLetterSpacing(vg, 0);
    const float rw = Gfx::snap(2 * T.grid_module * in);
    g.rect(Gfx::snap(th::W / 2 - rw / 2), base + 3 * T.grid_unit, rw, T.rule_w, hex(T.text3));
    nvgRestore(vg);
    f.keep_alive();
}

// The engine is not there (not started yet, or restarting after a crash): the page under a veil
// of the ground, a ruled plate with the state, and four cells taking turns (time passes, the UI is
// alive) like the header's BEAT cells.
void App::draw_offline_panel(Frame& f, float k) {
    Gfx& g = f.g;
    const float U = T.grid_unit, M = T.grid_module;
    g.rect(0, th::kMainY, th::W, th::kMainH, hex(T.bg, 0.82f * k));
    const float w = 6 * M, h = 15 * U, x = (th::W - w) / 2, y = Gfx::snap(th::kMainY + (th::kMainH - h) / 2);
    g.rect(x, y, w, h, hex(T.bg, k));
    g.frame(x, y, w, h, T.rule_w, hex(T.rule, k));
    g.legend(x + 2 * U, y + 2 * U, "ENGINE", hex(T.text3, k));
    g.text_cap(x + 2 * U, y + 5 * U, kSansBold, T.fs_ovp_title, NVG_ALIGN_LEFT, hex(T.text, k), "WAITING FOR ENGINE");
    g.text_cap(x + 2 * U, y + 11 * U, kSans, T.fs16, NVG_ALIGN_LEFT, hex(T.text2, k), "kern-engine is not running or is still starting");
    const int on = int(std::fmod(now_ * 2.0, 4.0));
    const float cw = 2 * U, cx = x + w - 2 * U - 4 * cw - 3 * (U / 2);
    for (int i = 0; i < 4; ++i)
        g.rect(cx + float(i) * (cw + U / 2), y + 2 * U, cw, 2 * U, hex(i == on ? T.text2 : T.field, k));
    f.keep_alive();
}

// Toasts as receipt lines: a ruled plate under the header, the mark in its own cell (the track's ID
// swatch for mutes and solos, a red block for clears, an amber frame for cancels, ink for copies
// and the engine's confirmations), the words in caps. UNDO / REDO from the engine set the key as a
// reversed cap and name what came back after it. The frame prints in ink as the receipt arrives.
void App::draw_toasts_panel(Frame& f) {
    Gfx& g = f.g;
    NVGcontext* vg = f.vg;
    const float U = T.grid_unit, h = T.toast_h, mw = 5 * U, fs = T.fs_toast;
    nvgSave(vg);
    nvgScissor(vg, 0, T.header_h, th::W, th::H - T.header_h);   // they come out from under the header
    for (int i = ToastStack::kStore - 1; i >= 0; --i) {
        const ToastStack::Entry& e = toasts_.entry(i);
        if (!e.live) continue;
        // "UNDO · CLEAR PATTERN A4": the key, then what came back.
        const char* text = e.text;
        char key[8] = {};
        for (const char* k : {"UNDO", "REDO"}) {
            const std::size_t n = std::strlen(k);
            if (!std::strncmp(text, k, n) && !std::strncmp(text + n, " \xC2\xB7 ", 4)) {
                std::snprintf(key, sizeof key, "%s", k);
                text += n + 4;
            }
        }
        const float kw = key[0] ? std::ceil((label_w(g, fs, key) + 4 * U) / U) * U : mw;
        const float tw = label_w(g, fs, text);
        const float w = std::ceil((kw + tw + 4 * U) / U) * U, x = Gfx::snap((th::W - w) / 2 / U) * U;
        const float y = Gfx::snap(e.y.x);
        if (y + h < T.header_h) continue;
        const float fade = e.gone_t >= 0 ? decay(float(now_ - e.gone_t), T.rx_flash) : 1.f;
        const float fresh = decay(float(now_ - e.t0), T.rx_flash);
        nvgGlobalAlpha(vg, fade);
        g.rect(x, y, w, h, hex(T.bg));
        g.frame(x, y, w, h, T.rule_w, mix(hex(T.rule), hex(T.text), fresh));
        const float cy = y + h * .5f, base = Gfx::snap(cy + fs * T.cap_h * .5f);
        if (key[0]) {
            g.reversed(x, y, kw, h);
            g.label(x + kw * .5f, base, fs, NVG_ALIGN_CENTER | NVG_ALIGN_BASELINE, hex(T.ink), key);
        } else {
            g.vrule(x + kw, y, h);
            const float m = T.toast_mark, mx = Gfx::snap(x + (kw - m) * .5f), my = Gfx::snap(cy - m * .5f);
            if (same_rgb(e.mark, hex(T.queue))) g.frame(mx, my, m, m, T.rule_heavy, e.mark);   // a cancel: amber, never a fill
            else g.rect(mx, my, m, m, e.mark);
        }
        g.label(x + kw + 2 * U, base, fs, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), text);
    }
    nvgRestore(vg);
}

// A context menu: a ruled plate (same place and rows as the touch targets), the title as a legend,
// one ruled row per item, a clear or delete in red.
void App::draw_menu_panel(Frame& f) {
    Gfx& g = f.g;
    NVGcontext* vg = f.vg;
    const float k = std::clamp(menu_.k.x, 0.f, 1.f);
    g.rect(0, 0, th::W, th::H, hex(T.overlay_scrim, T.overlay_dim_compact * k));
    const float w = 300, ih = 64, h = 52 + ih * float(menu_.n), U = T.grid_unit;
    const float x = Gfx::snap(std::clamp(menu_.x - w / 2, 12.f, th::W - w - 12));
    const float y = Gfx::snap(std::clamp(menu_.y - 30, 12.f, th::H - h - 12));
    nvgSave(vg);
    nvgGlobalAlpha(vg, k);
    g.rect(x, y, w, h, hex(T.bg));
    g.frame(x, y, w, h, T.rule_w, hex(T.rule));
    char title[64];
    std::snprintf(title, sizeof title, "%s", menu_.title);
    for (char* p = title; *p; ++p) *p = char(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    g.legend(x + 2 * U, y + 2 * U + 2, title);
    for (int i = 0; i < menu_.n; ++i) {
        const float iy = y + 52 + ih * float(i);
        g.hrule(x, iy, w);
        g.text_cap(x + 2 * U, iy + (ih - T.fs22 * T.cap_h) * .5f, kSansSemi, T.fs22, NVG_ALIGN_LEFT,
                   hex(menu_.items[i].danger ? T.rec : T.text), menu_.items[i].label);
    }
    nvgRestore(vg);
}

// The menu row under (px, py), -1 none. An item commits on the lift over the row it went down on
// (Clear track, Delete slot must not fire on a touch-down); a lift elsewhere cancels.
int App::menu_item_at(float px, float py) const {
    const float w = 300, ih = 64, h = 52 + ih * float(menu_.n);
    const float x = std::clamp(menu_.x - w / 2, 12.f, th::W - w - 12);
    const float y = std::clamp(menu_.y - 30, 12.f, th::H - h - 12);
    if (px < x || px >= x + w || py < y + 52 || py >= y + h) return -1;
    const int i = int((py - y - 52) / ih);
    return i >= 0 && i < menu_.n ? i : -1;
}

void App::menu_release(float px, float py) {
    const int i = menu_item_at(px, py);
    if (i >= 0 && i == menu_down_) {
        if (menu_.items[i].cmd.type != Cmd::Nop) link_.send(menu_.items[i].cmd);
        if (menu_.items[i].local != Local::None) open_local(menu_.items[i].local, menu_.items[i].arg);
    }
    menu_.open = false;
    menu_down_ = -1;
}

void App::pointer_down(int id, float x, float y) {
    touch_t_ = now_;   // a touch ends the start card
    if (++touches_down_ == 1) actions_.control(Control::ScreenTouch, EventKind::Press, 127);   // UI35: input to the idle saver
    if (menu_.open) {
        if (menu_pointer_ < 0) { menu_pointer_ = id; menu_down_ = menu_item_at(x, y); }
        return;
    }
    bool alive = false;
    Frame f = make_frame(&alive);
    router_.down(f, &root_, id, x, y);
}

void App::pointer_move(int id, float x, float y) {
    if (id == menu_pointer_) return;
    bool alive = false;
    Frame f = make_frame(&alive);
    router_.move(f, id, x, y);
}

void App::pointer_up(int id, float x, float y) {
    if (touches_down_ > 0 && --touches_down_ == 0) actions_.control(Control::ScreenTouch, EventKind::Release);
    if (id == menu_pointer_) {
        menu_pointer_ = -1;
        if (menu_.open) menu_release(x, y);
        return;
    }
    bool alive = false;
    Frame f = make_frame(&alive);
    router_.up(f, id, x, y);
}

}  // namespace kern::ui
