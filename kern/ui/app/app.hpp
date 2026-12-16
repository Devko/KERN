// KERN UI: the application: header, the four pages with their transitions, the Q-Link strip,
// overlays (SHIFT, toasts, Q-Link callout, context menu), and the actions touch sends.
#pragma once
#include <cstdint>
#include "ui/app/feedback_fx.hpp"
#include "ui/app/routing.hpp"
#include "ui/data/link.hpp"
#include "ui/data/model.hpp"
#include "ui/kit/anim.hpp"
#include "ui/kit/widget.hpp"

namespace kern::ui {

class App;

// Screen-local things a menu item can open instead of sending a command.
enum class Local : uint8_t { None, PatternEdit, TrackName, MenuPage };   // TrackName: arg = the track (24); MenuPage: arg = the row 1 / row 8 pad that opens a MENU page

struct MenuItem {
    const char* label;
    Command cmd;          // sent when chosen (Cmd::Nop: nothing)
    bool danger = false;  // drawn in red (clear, delete)
    Local local = Local::None;   // opened when chosen (arg: the pattern)
    int arg = 0;
};

// What widgets can do. Commands for touch edits, ControlEvents for on-screen equivalents of
// hardware controls, and screen-local requests.
class Actions {
public:
    Actions(Link& l, App& a) : link_(l), app_(a) {}
    void cmd(Cmd t, int track = 0, int step = 0, int param = 0, int a = 0, int b = 0, float f = 0);
    void send(const Command& c) { link_.send(c); }
    void control(Control c, EventKind k, int16_t v = 0) { link_.control(c, k, v); }
    bool history(uint8_t row, uint32_t generation) { return link_.control(history_event(row, generation)); }
    void button(Control c) { control(c, EventKind::Press, 127); control(c, EventKind::Release); }
    void toast(const char* text);
    // Mute / solo from the screen on the project's grid (EngineView.launch_quantize), like the
    // assign row: QueueMute / QueueSolo with b = -1 when quantized, else at once.
    void mute(int track, bool on);
    void solo(int track, bool on);
    void pin(Page p);
    void menu(float x, float y, const char* title, const MenuItem* items, int n);
    // A step touched on the screen goes through its pad (routing.hpp step_pad), Press on touch,
    // Release on lift, so the control map sees the panel's gesture (tap = toggle, hold = G1).
    void pad_down(int pad, int velocity = 100);
    // Release; not before `not_before` (seconds, App clock): a hold that began with a long press
    // must not read as a short tap to the control map (which would toggle the step off).
    void pad_up(int pad, double not_before = 0);
    // Fallback when no pad shows the step (NOTE mode, a MATRIX window elsewhere): the screen holds
    // it itself and the Q-Link strip sends NudgeLock commands for it.
    void hold_step(int track, int step);
    void release_step();
    App& app() { return app_; }

private:
    Link& link_;
    App& app_;
};

// Pages and panels are created by their own .cpp files.
Widget* make_header(Widget& parent);
Widget* make_perform(Widget& parent);
Widget* make_step(Widget& parent);
Widget* make_sound(Widget& parent);
Widget* make_mixer(Widget& parent);
Widget* make_master_view(Widget& parent);   // MIXER's MASTER view (master_view.cpp; mixer.cpp adds it)
Widget* make_capture_view(Widget& parent);   // MASTER's CAPTURE page: RESAMPLE and the input looper (capture_view.cpp)
Widget* make_group_view(Widget& parent);   // MIXER's GROUPS page (group_view.cpp; mixer.cpp adds it)
Widget* make_chain(Widget& parent);
Widget* make_projects(Widget& parent);   // projects.cpp
Widget* make_setlist(Widget& parent);    // setlist.cpp (LV23)
Widget* make_settings(Widget& parent);   // settings.cpp (docs/concept/23)
Widget* make_find(Widget& parent);       // find.cpp (MENU row 8, WM6)
Widget* make_menu_tabs(Widget& parent);   // menu_tabs.cpp (UI36): the MENU pages as tabs over PROJECTS, SET LIST, SETTINGS, FIND
Widget* make_strip(Widget& parent);
Widget* make_shift_overlay(Widget& parent);
Widget* make_callout(Widget& parent);
// The pad map: the 8 x 8 pads and what each does now (pad_overlay.cpp, pad_map.hpp; BACKLOG UI22).
Widget* make_pad_map(Widget& parent);
// The visualizer over the main area while SurfaceView.viz (viz_view.cpp, BACKLOG UI24).
Widget* make_viz(Widget& parent);
// The status chips: export, learn, ramp, lock, cue (status_chips.cpp, UIC2-UIC7).
Widget* make_status_chips(Widget& parent);
// The QUANTIZE / HUMANIZE sheet over STEP (quant_sheet.cpp, SQ17b).
Widget* make_quant_sheet(Widget& parent);
// The SAMPLE EDIT sheet over the main area while SHIFT + EDIT latches knob page 15 (sample_edit_view.cpp, ED3).
Widget* make_sample_edit(Widget& parent);
bool sample_edit_up(const Model& m);
// The MOD page over the main area while SHIFT + MIXER latches knob page 16 (mod_view.cpp, UI39).
Widget* make_mod_view(Widget& parent);
bool mod_view_up(const Model& m);
// NOTE / TEMPO / CLICK / ARP / RECORD / GEN pages over the main area while their Q-Link page is up (page_views.cpp, UI40).
Widget* make_page_view(Widget& parent);
bool page_view_up(const Model& m);
// The idle saver over the whole screen while SurfaceView.saver (saver_view.cpp, BACKLOG UI35).
Widget* make_saver(Widget& parent);
// The note grid over STEP while App::roll_up() (roll_view.cpp, BACKLOG SQ15).
Widget* make_roll(Widget& parent);
// The start card after power-on (overlays.cpp; 11-live-set-flow §4 item 10).
Widget* make_start_card(Widget& parent);
// The pattern sheet: rename (touch keyboard) and recolour (palette), long press on a pattern.
Widget* make_pattern_sheet(Widget& parent);
void open_pattern_sheet(Widget* sheet, const Model& m, int pattern);
void open_track_sheet(Widget* sheet, const Model& m, int track);   // the same sheet, a track's name
// The preset browser sheet over the main area while EngineView.preset_browsing (preset_sheet.cpp).
Widget* make_preset_sheet(Widget& parent);

class App {
public:
    App(Gfx& g, Link& link, bool demo);
    ~App();

    // One frame: advance state and animations from the model. Returns true while anything moves
    // (the caller keeps rendering at vsync); false = the screen is still, sleep until input or data.
    bool update(double now, bool data_changed);
    void draw(NVGcontext* vg);
    // Re-renders offscreen layers; call before the main NanoVG frame. scale: device px per logical px.
    void prepare(NVGcontext* vg, float scale);

    void pointer_down(int id, float x, float y);
    void pointer_move(int id, float x, float y);
    void pointer_up(int id, float x, float y);

    Model& model() { return model_; }
    Actions& actions() { return actions_; }

    // State shared between widgets.
    Page page() const { return page_; }
    Page hw_page() const { return hw_page_; }
    void pin(Page p);
    void toast(const char* text);
    void open_menu(float x, float y, const char* title, const MenuItem* items, int n);
    void open_local(Local what, int arg);
    void open_fx_sheet(int slot);   // the effect type sheet on panel slot `slot` (fx_view.cpp, FX5)
    int screen_held_step() const { return screen_hold_step_; }
    int screen_held_track() const { return screen_hold_track_; }
    void set_screen_hold(int track, int step) { screen_hold_track_ = track; screen_hold_step_ = step; }
    // Effective held step: the hardware's (G1, also a screen touch routed through a pad) or the
    // screen's own fallback hold.
    int held_step() const {
        return model_.sv.held_step != 255 ? int(model_.sv.held_step) : screen_hold_step_;
    }
    int held_track() const {
        const SurfaceView& sv = model_.sv;
        if (sv.held_steps_track != 255 && sv.held_steps64) return sv.held_steps_track;
        if (sv.held_step != 255) return model_.ev.selected_track;   // a publisher without held_steps
        return screen_hold_track_;
    }
    // Bit n: step n of track t is held (all of G1's targets), steps 1-64 (SQ3: held_steps64).
    uint64_t held_mask(int t) const {
        const SurfaceView& sv = model_.sv;
        if (sv.held_steps64 && sv.held_steps_track == t) return sv.held_steps64;
        if (!sv.held_steps64 && sv.held_step != 255 && sv.held_step < kTrackSteps && model_.ev.selected_track == t)
            return 1ull << sv.held_step;
        if (screen_hold_track_ == t && screen_hold_step_ >= 0 && screen_hold_step_ < kTrackSteps) return 1ull << screen_hold_step_;
        return 0;
    }
    void queue_pad_release(int pad, double at);
    void release_pad_now(int pad);
    // Q-Link strip shows the eight OLED bitmaps instead of rings (--oled, KERN_UI_OLED=1, key O).
    bool oled_mirror() const { return oled_; }
    void set_oled_mirror(bool on) { oled_ = on; }
    // How far the knob card covers the page tabs (0..1): the header fades its tabs under it.
    float card() const { return card_; }
    void set_card(float k) { card_ = k; }
    float page_x(Page p) const { return slide_[int(p)].x; }
    // The start card: when the app started (the splash), the last touch on the screen, and whether
    // the card has had its moment (kept over a theme reload, so a restyle does not show it again).
    double started() const { return start_; }
    double touch_t() const { return touch_t_; }
    bool start_card_seen() const { return start_card_seen_; }
    void set_start_card_seen() { start_card_seen_ = true; }
    // The pad map (pad_overlay.cpp): whether it is up (the SHIFT / DELETE ... overlays stay away
    // then: the map shows the held layer on the pads itself), and the header's MODE cell, which
    // pins it or puts it away (a count: the map acts on each new tap).
    // The note grid (roll_view.cpp): STEP's ROLL key opens it, its STEP key closes it. It shows only
    // on the STEP page; the choice stays across page changes.
    bool roll_up() const { return roll_up_; }
    void set_roll_up(bool up) { roll_up_ = up; }
    bool quant_up() const { return quant_up_; }   // the QUANT key on STEP opens the sheet
    void set_quant_up(bool up) { quant_up_ = up; }
    bool pad_map_up() const { return pad_map_up_; }
    void set_pad_map_up(bool up) { pad_map_up_ = up; }
    void toggle_pad_map() { ++pad_map_taps_; }
    uint32_t pad_map_taps() const { return pad_map_taps_; }
    // Action receipts the pages draw at their targets (feedback_fx.hpp).
    const Feedback& fx() const { return fx_; }
    double now() const { return now_; }
    // Theme hot reload: a fresh App (widgets laid out and springs set from the new theme) takes
    // over the old one's data and screen state, so a restyle does not replay the splash or lose
    // the page.
    void adopt(const App& old);

private:
    friend class Actions;
    Frame make_frame(bool* alive);
    float px_scale_ = 1.f;
    void route_page();
    void draw_toast(Frame& f);
    void draw_menu(Frame& f);
    int menu_item_at(float x, float y) const;
    void menu_release(float x, float y);
    void draw_offline(Frame& f);
    void draw_splash(Frame& f);
    // The instrument panel (look.panel): the same, as ruled plates on the ground (app.cpp).
    void draw_splash_panel(Frame& f, float t);
    void draw_offline_panel(Frame& f, float k);
    void draw_toasts_panel(Frame& f);
    void draw_menu_panel(Frame& f);

    Gfx& g_;
    Link& link_;
    Model model_;
    Actions actions_;
    PointerRouter router_;
    Widget root_;
    Widget* pages_[int(Page::kCount)] = {};
    Widget* header_ = nullptr;
    Widget* strip_ = nullptr;
    Widget* shift_ = nullptr;
    Widget* callout_ = nullptr;
    Widget* sheet_ = nullptr;
    Widget* fx_sheet_ = nullptr;   // fx_view.cpp
    Widget* presets_ = nullptr;
    Widget* start_card_ = nullptr;
    Widget* pad_map_ = nullptr;
    Widget* chips_ = nullptr;   // status_chips.cpp
    Widget* menu_tabs_ = nullptr;   // menu_tabs.cpp (UI36)
    Widget* quant_ = nullptr;   // quant_sheet.cpp
    Widget* viz_ = nullptr;   // viz_view.cpp (UI24)
    Widget* sample_edit_ = nullptr;   // sample_edit_view.cpp (ED3)
    Widget* mod_view_ = nullptr;      // mod_view.cpp (UI39)
    Widget* page_view_ = nullptr;     // page_views.cpp (UI40)
    Widget* saver_ = nullptr;   // saver_view.cpp (UI35)
    Widget* roll_ = nullptr;  // roll_view.cpp (SQ15)
    bool roll_up_ = false;
    bool quant_up_ = false;
    RollOpenKey roll_key_;   // STEP SEQ twice opens the note grid (NG1)
    bool pad_map_up_ = false;
    uint32_t pad_map_taps_ = 0;

    double now_ = 0, start_ = -1, touch_t_ = -100;
    int touches_down_ = 0;   // fingers on the screen: the first sends Control::ScreenTouch (UI35)
    bool start_card_seen_ = false;
    float dt_ = 1.f / 60;
    Page page_ = Page::Perform, hw_page_ = Page::Perform;
    PagePin pin_;
    Spring slide_[int(Page::kCount)];
    int screen_hold_step_ = -1, screen_hold_track_ = -1;
    bool oled_ = false;
    float card_ = 0;
    struct PendingRelease { int pad = -1; double at = 0; } pending_[8];

    // Toasts: receipts for actions whose target is not on screen, at most two (feedback_fx.hpp).
    ToastStack toasts_;
    uint32_t engine_toast_seq_ = 0;
    bool toast_synced_ = false;
    Feedback fx_;
    ModeFx mode_fx_;
    float slide_dist_[int(Page::kCount)] = {};   // px a page slides: the page width, less for a peek
    bool light_slide_ = false;                   // the next page change comes from a peek

    // Context menu.
    struct Menu {
        bool open = false;
        float x = 0, y = 0;
        const char* title = "";
        MenuItem items[6];
        int n = 0;
        Spring k{0, T.sp_panel};
    } menu_;
    int menu_pointer_ = -1;   // the finger on the open menu
    int menu_down_ = -1;      // the row it went down on, -1 none
    Spring offline_{0, T.sp_offline};
};

}  // namespace kern::ui
