// KERN STEP: the control map at run time. Turns ControlEvents into engine Commands through the
// binding table (bindings.hpp), keeps the gesture state (modes, holds, modifiers), and renders the
// panel feedback (pads, LEDs, OLEDs) and the SurfaceView (feedback.cpp).
//
// Runs on the surface thread: no allocation, no locks, no I/O. Commands leave through a sink.
//
// Owner: surface agent.
#pragma once
#include <cstdint>
#include "../../ipc/commands.hpp"
#include "../../ipc/controls.hpp"
#include "../../ipc/surface_out.hpp"
#include "../../core/viz.hpp"
#include "../../core/mastering.hpp"
#include "../../core/params.hpp"
#include "../../core/sample_data.hpp"
#include "../../ipc/palette.hpp"
#include "../../ipc/views.hpp"
#include "accel.hpp"
#include "layouts.hpp"
#include "bindings.hpp"

namespace kern::step {

inline constexpr uint64_t kMs = 1000000ull;   // ns per ms
inline constexpr uint64_t kArmS = 3000 * kMs;  // MENU: a confirm press must follow within this
inline constexpr int kArmEarlier = 16;        // MENU arm code plus the earlier-save row
inline constexpr int kArmStageOpen = 64, kArmStageDiscard = 96;
inline constexpr uint64_t kGateNs = 500 * kMs;   // CLIP: a clip pad held this long is a gate (CL10): its release goes back

// The pad brightness curve (feedback.cpp): perceived level 0..1 of colour c to the pad's drive.
Rgb pad_light(palette::Rgb8 c, float level);

// SPECTRUM's pads: bass hits as rings from the middle of the pads (viz_panel.cpp). A ring's age in
// seconds (< 0: free), its strength and its column hue.
struct VizRings {
    static constexpr int kN = 3;
    float age[kN] = {-1.f, -1.f, -1.f};
    float strength[kN] = {};
    uint8_t hue[kN] = {};
};

struct CommandSink {
    void* user = nullptr;
    bool (*push)(void* user, const Command& c) = nullptr;
};

// CLIP's live layout (LV28): the MASTER pad (0-21: row 1 kills, JAM REC, loops; rows 2-3 the 14
// effects) that CLIP pad n plays, -1 for none. Columns 1-2 are patterns; columns 3-8: row 1 columns
// 3-5 the kills, row 2 columns 3-6 the loops, columns 7-8 rows 1-7 the effects in MASTER's order
// (column 7: MASTER pads 9-15, column 8: 16-22); row 3 columns 3-4 MUTATE and GEN (MASTER pads 23,
// 24: row 3 pads 7-8; docs/concept/20). JAM REC (MASTER pad 4) and XY are not here.
// Row 1 column 6 is THROW (WM16, index 24). The indices 0-24 name the performance functions; MASTER
// uses the same places (master_live_pad).
constexpr int kThrowPad = 24;
constexpr int kLockPad = 25, kLiveRndPad = 26, kEuclidPad = 27;   // the sequencer extras (41 §9)
constexpr int clip_master_pad(int n) {
    const int row = n / 8, col = n % 8;
    if (n < 0 || n >= 64 || col < 2) return -1;
    if (row == 0 && col <= 4) return col - 2;
    if (row == 0 && col == 5) return kThrowPad;   // THROW (WM16)
    if (row == 1 && col <= 5) return 4 + col - 2;
    if (row == 2 && (col == 2 || col == 3)) return 22 + col - 2;   // MUTATE, GEN (20)
    if (row == 2 && col == 4) return kLockPad;       // LOCK (SQ9a), row 3 column 5
    if (row == 2 && col == 5) return kLiveRndPad;    // LIVE RND (SQ9), row 3 column 6
    if (row == 4 && col == 2) return kEuclidPad;     // EUCLID (SQ5), row 5 column 3
    if (col >= 6 && row <= 6) return (col == 6 ? 8 : 15) + row;
    return -1;
}

// MASTER's pads (WM10, workflow review 2026-12-13): CLIP's live shape, so one hand serves both
// modes; row 1 column 1 is JAM REC (MASTER pad index 3), columns 1-2 otherwise dark.
constexpr int master_live_pad(int n) { return n == 0 ? 3 : clip_master_pad(n); }

// MASTER pads 9-22 (pad index 8-21, rows 2-3): the effect slot (core/perffx.hpp PerfFx, 1-based) each
// plays, in slot order with MORPH (13) left out: the crossfader is the morph.
constexpr int kPerfMorphSlot = 13;
constexpr int perf_slot_of_pad(int n) { return n - 8 < 12 ? n - 8 + 1 : n - 8 + 2; }
static_assert(perf_slot_of_pad(19) == kPerfMorphSlot - 1 && perf_slot_of_pad(20) == kPerfMorphSlot + 1,
              "the pads step over MORPH");

enum class KnobPage : uint8_t { Track = 0, Mixer = 1, Master = 2, NoteSettings = 3, Tempo = 4, Click = 5,
                                Trig = 6,   // steps held on bank TRIG: the step's fields (kTrigPage)
                                Arp = 7,    // ARP held: the selected track's arp (kArpPage)
                                Record = 8,     // SHIFT + REC: record quantize, count-in (latched)
                                Perform = 9,    // the PERFORM bank: 8 macros (the STRATA port)
                                Vary = 10,      // a MUTATE / GEN pad held: AMOUNT / DENSITY, EVOLVE (20)
                                Resample = 11,     // SHIFT + MASTER: RESAMPLE's settings (latched)
                                Settings = 12,     // MENU's SETTINGS page: the section's rows (23)
                                PerfFx = 13,       // an effect pad held: Q1 DEPTH, Q2 TIME of that effect
                                FxSlot = 14,       // a slot bank (25 §5, FX4; fx_panel.cpp): INSERT 1 / 2 past
                                                   // SOUND's TRIG, RETURN A-D and MASTER FX 1 / 2 past MASTER 2
                                SampleEdit = 15,   // SHIFT + EDIT: SAMPLE EDIT's Q1 EDIT, Q2 AMOUNT, Q3 CHOP BY (latched)
                                Mod = 16,          // SHIFT + MIXER: the track's two MOD LFOs (docs/concept/41 §5, latched)
                                Seq = 17,          // EUCLID / LIVE RND held, or a COPY RANGE made: its settings (41 §9)
                                Gen = 18 };        // the GEN panel (50): the eight dials, or HARMONY (gen_panel.cpp)
constexpr int kKnobPages = int(KnobPage::Gen) + 1;   // keep Gen the last page, or move this (tests/test_ui_coverage.cpp)
// MIXER: what the Q-Links and the pads address; KNOBS cycles them (08 §4).
enum class MixPage : uint8_t { Level = 0, Pan = 1, SendA = 2, SendB = 3, SendC = 4, SendD = 5, Group = 6, Choke = 7 };   // C, D: FX4; GROUP: FX11; CHOKE: SN11
constexpr int kMixPages = 8;

class StepMap {
public:
    StepMap();
    void set_sink(CommandSink s) { sink_ = s; }

    // A new engine view (the copy stays valid until the next call).
    void on_view(const EngineView& v, uint64_t now_ns);
    void on_event(const ControlEvent& e, uint64_t now_ns);
    // UI19: kern-ui touched the value on Q-Link q (0-7) of the current knob page (after the Touch event
    // went through on_event). The jog edits that value until the page, the track or the mode changes,
    // the jog is pushed, or kJogFocusNs pass without a touch or a jog turn.
    void screen_touch(int q, uint64_t now_ns);
    int jog_focus_q(uint64_t now_ns) const { return jog_focus(now_ns) ? jog_q_ : -1; }   // tests, UI
    // Writes the whole panel state and the surface view for time now_ns.
    void render(SurfaceOut& out, SurfaceView& sv, uint64_t now_ns);

    // Introspection for tests, the vsurface and the UI.
    Mode mode() const { return peek_; }
    Mode latched_mode() const { return latched_; }
    Assign assign() const { return assign_peek_; }
    int selected_track() const { return selected_; }
    int track_bank() const { return track_bank_; }
    int qlink_bank() const { return qlink_bank_; }
    uint64_t held_steps() const { return held_steps_; }   // bit n: step n (0-63) held
    KnobPage knob_page() const;
    // The mode the Q-Links and KNOBS follow. EDIT opens the SOUND page over any mode (G8), so while the
    // editor is open they address the track, not MIXER's or MASTER's pages behind it (the owner, 2026-12-15).
    Mode knob_mode() const { return edit_ ? Mode::StepSeq : peek_; }
    MixPage mix_page() const { return MixPage(mix_page_); }
    // The assign row's state as the player sees it: the target (where a pending flip goes) and
    // whether a quantized flip waits.
    bool mute_target(int t) const { return (mute_[t] != 0) != (((pend_mute_ >> t) & 1u) != 0); }
    bool solo_target(int t) const { return (solo_[t] != 0) != (((pend_solo_ >> t) & 1u) != 0); }
    uint64_t pending_mutes() const { return pend_mute_; }
    uint64_t pending_solos() const { return pend_solo_; }
    uint32_t dropped_commands() const { return dropped_; }
    const EngineView& view() const { return view_; }
    uint64_t trig_mirror(int track) const { return trig_[track]; }
    int step_page() const { return step_page_; }        // STEP SEQ: 0 steps 1-32, 1 steps 33-64
    // The bank of 16 patterns (16 n .. 16 n + 15): NAVIGATE's rows 5-6, CLIP's columns 1-2 (LV28).
    int nav_bank() const { return nav_bank_; }
    int clip_page() const { return nav_bank_ / 4; }     // the 64 the bank is in (SurfaceView.pattern_page)
    int trig_page() const { return trig_page_; }
    int held_pattern() const { return held_pattern_; }
    int held_slot() const { return held_slot_; }
    bool chain_edit() const { return mode_btn_ == Control::Navigate && peek_ == Mode::Navigate; }
    bool editor_open() const { return edit_; }
    bool rec_overdub() const { return rec_overdub_; }
    int note_layout() const { return note_layout_; }   // LV31: layouts.hpp NoteLayout (keys, drums, chords, 16 levels, progression, tonnetz)
    // FX4 (fx_panel.cpp): the panel slot (ipc/fx_panel.hpp) on the Q-Links, -1 none; whether Q1 is
    // held on it, so the pads are the type picker.
    int fx_bank() const {
        return knob_page() != KnobPage::FxSlot ? -1 : groups_bank() ? kFxPanelGroupsBank : mastering_bank() ? kFxPanelMasteringBank
               : sidechain_bank() ? kFxPanelSidechainBank : fx_panel_slot();
    }
    bool fx_picker() const { return knob_page() == KnobPage::FxSlot && fx_panel_slot() >= 0 && (touched_ & 1u) != 0; }
    // FX11: the GROUPS bank (MASTER: KNOBS past MASTER FX 2): Q1-Q4 the four groups' faders, touching
    // Q5-Q8 mutes G1-G4.
    bool groups_bank() const {
        return knob_page() == KnobPage::FxSlot && (knob_mode() == Mode::Master || knob_mode() == Mode::XyFx) && ret_bank_ == kRetGroups;
    }
    // SN10 / SN11: MASTER's last two banks, MASTERING (PSH, CLP, MNO, drum bus) and SIDECHAIN (duck source,
    // times, reverb duck): the engine's Project::mastering / sidechain bytes, no effect slot.
    bool mastering_bank() const {
        return knob_page() == KnobPage::FxSlot && (knob_mode() == Mode::Master || knob_mode() == Mode::XyFx) && ret_bank_ == kRetMastering;
    }
    bool sidechain_bank() const {
        return knob_page() == KnobPage::FxSlot && (knob_mode() == Mode::Master || knob_mode() == Mode::XyFx) && ret_bank_ == kRetSidechain;
    }
    bool chords_layout() const { return peek_ == Mode::Note && note_layout_ == 2; }
    // The layout the key pads have now: NOTE's choice in NOTE, KEYS elsewhere (STEP SEQ's keys).
    // Only the selected track publishes its program. Never send that pad map to
    // a different pinned recording target, even during a browser audition.
    int xpm_kind() const {
        return have_view_ && selected_ >= 0 && selected_ < kMaxTracks && view_.selected_track == selected_ && key_track() == selected_ &&
               view_.tracks[selected_].machine == uint8_t(MachineId::Sampler) ? view_.xpm_kind : 0;
    }
    bool xpm_preview() const { return xpm_kind() && (view_.xpm_preview || (browse_ && view_.xp_filter)); }
    int key_layout() const {
        return peek_ == Mode::Note && xpm_kind() != 1 && !xpm_preview() ? note_layout_ : 0;
    }
    bool slice_keys() const {
        return have_view_ && selected_ >= 0 && selected_ < kMaxTracks && key_track() == selected_ &&
               view_.sample_track == selected_ && view_.selected_track == selected_ &&
               view_.tracks[selected_].machine == uint8_t(MachineId::Sampler) &&
               !view_.xpm_kind && !view_.xpm_preview && view_.sample_slices &&
               key_layout() == 0 && param_byte(param_def(MachineId::Sampler, 2), view_.params[2].base) * 3 / 128 == 1;
    }
    bool xpm_upper() const {
        for (int i = 64; i < 128; ++i) if (view_.xpm_notes[i] < 128) return true;
        return false;
    }
    int xpm_page_ = 0;
    int xpm_pad(int rfb, int col) const {
        return program_slot(xpm_page_, rfb, col);
    }
    // LV39 / LV40: the notes the key pad (row from bottom, column) plays: out[0] is the pad's own note
    // (a progression's chord root), then the rest of its chord; returns the count (1 for most layouts).
    int pad_notes(int row_from_bottom, int col, int* out) const;
    // The visualizer (UI24, viz_panel.cpp): up, and the kind it shows. Up only while no picker owns
    // the pads (the machine browser, an effect slot's type picker).
    bool viz_on() const { return viz_ && !browse_ && !fx_picker(); }
    // The GEN panel (PS3, gen_panel.cpp): up from MASTER pad 58 until a mode button; not over a picker.
    bool gen_on() const { return gen_ && !browse_; }
    int gen_bank() const { return gen_bank_; }
    int viz_kind() const { return viz_kind_; }
    // The idle saver (UI35, saver_panel.cpp): up after the idle time without input with the transport
    // stopped; the first input wakes it and is swallowed (with the rest of its gesture).
    bool saver_on() const { return saver_; }
    int saver_kind() const { return saver_kind_; }
    bool settings_latched() const { return click_page_ || rec_page_ || arp_page_ || note_page_ || rs_page_ || ed_page_ || mod_page_; }
    // Pad dynamics (surface-map). Velocity: 0 = the pad's own Note On velocity, else that fixed value.
    int fixed_velocity() const { return vel_fixed_; }
    float pressure_amount(int t) const { return (t >= 0 && t < kMaxTracks) ? press_amt_[t] : 0.f; }

private:
    void panic_latches(uint64_t now);
    struct PadCtx {
        Act act = Act::None;
        uint8_t track = 0, step = 0, note = 0;
        uint8_t more[4] = {};      // a chord pad's other notes (LV40): released with the pad
        uint8_t nmore = 0;
        bool step_note = false;    // SQ16: a key pressed with steps held (it sets or joins their chord)
        bool active = false, was_on = false, used = false;
        uint64_t t_ns = 0;
        uint8_t pressure = 0;      // last poly aftertouch, 0..127
        bool has_pressure = false; // aftertouch seen since the press (it starts ~72 ms after it)
        bool roll = false;         // a key pressed with note repeat on: it rolls (Cmd::NoteRepeat)
        bool perf_edit = false;    // an effect pad pressed on the effect latched: a tap lets go, a turn keeps it
        int8_t test = -1;          // PAD TEST: this press's slot in pt_hits_ (pressure lands there)
    };

    void dispatch(const Binding& b, const ControlEvent& e, uint64_t now);
    void release_pad(int pad, uint64_t now);
    void press_screen_step(int s, uint64_t now);    // Control::ScreenStep: a pad for the step
    void release_screen_step(int s, uint64_t now);
    void end_step_hold(PadCtx& p, uint64_t now);    // a step pad (or screen step) lifted
    void press_pad(const Binding& b, int pad, int vel, uint64_t now);
    void qlink_turn(Act a, int k, int detents, uint64_t now);
    void step_field_turn(int k, int detents, float d);   // Trig page
    void arp_turn(int k, int detents, float d);          // Arp page
    void swing_turn(int k, int detents);                 // SQ11: record settings Q7 grid, Q8 share
    // the sequencer extras (extras_panel.cpp, docs/concept/41 §9)
    void seq_turn(int k, int detents);                   // EUCLID / LIVE RND held, COPY RANGE made
    void mod_turn(int k, int detents);                   // the MOD page
    void tempo_turn(int k, int detents, float d);        // the tempo page's Q2-Q6: ramp target, bars, VARISPEED, METER beats, METER note
    void ext_pad_press(const Binding& b, int n, PadCtx& p, uint64_t now);
    void ext_pad_release(PadCtx& p, uint64_t now);
    bool ext_held() const;                               // an EUCLID or LIVE RND pad is held
    void nav_pad(Act a, int pad, uint64_t now);
    void mark_steps_used();
    void qlink_restore(int idx);   // SHIFT + touch, let go without a turn: back to the saved value
    void mode_press(Control c, Mode m, uint64_t now);
    void mode_release(Control c, uint64_t now);
    void mode_again();
    void set_mode_now(Mode m);
    void mark_used();                         // another control acted while a hold was down
    int collect_mods(Mod* out) const;
    void send(Cmd t, int track = 0, int step = 0, int param = 0, int a = 0, int b = 0, float f = 0.f);
    void mix_nudge(int t, float d);                 // MIXER Q-Link on track t, current page
    void assign_flip(int t);                        // MUTE / SOLO row press, with quantize
    void assign_flip(int t, bool solo);
    int banks() const;
    int note_for_key(int row_from_bottom, int col) const;
    void flash(int pad, uint8_t kind, uint64_t now);
    // pad pressure (surface-map): routes poly aftertouch, see on_pressure in step_map.cpp
    void on_pressure(int pad, int value, uint64_t now);
    void send_track_pressure(int track);
    void send_repeat_pressure();
    int pad_velocity(int hw) const;
    bool any_pad_held() const;

    // viz_panel.cpp: the visualizer on the pads and Q8's OLED (UI24)
    void render_viz(SurfaceOut& out, uint64_t now);
    // gen_panel.cpp: the GEN panel's pads, its pads and Q-Links (PS3, docs/concept/50-gen-song.md)
    void render_gen(SurfaceOut& out, uint64_t now);
    void gen_pad(int pad);
    void gen_launch(int i);
    void gen_turn(int k, int detents, float d);
    // saver_panel.cpp: the idle saver (UI35)
    bool saver_gate(const ControlEvent& e, uint64_t now);   // true: the event is not for the map
    void saver_tick(uint64_t now);
    void render_saver(SurfaceOut& out, uint64_t now);
    // feedback.cpp
    void render_over(SurfaceOut& out, uint64_t now);   // LV42: the clip indicator's flash on the top right pad
    void render_pads(SurfaceOut& out, uint64_t now);
    void render_leds(SurfaceOut& out, uint64_t now);
    void render_oleds(SurfaceOut& out, uint64_t now);
    float beat_phase(uint64_t now) const;

    // menu.cpp: MENU with the project list
    void menu_enter();
    void menu_jog(int detents);
    void menu_set_ending(int detents);
    void menu_push(uint64_t now);
    void menu_mpc(uint64_t now);      // page 4: arm, then stop the kern unit (switch_to_mpc)
    void menu_pad(int pad, uint64_t now);
    bool menu_earlier_ready() const;
    void menu_earlier_request(int project);
    void menu_stage_enter();
    void menu_stage_action(int row, bool discard, uint64_t now);
    void menu_new_release(uint64_t now);   // WM12: NEW let go (menu.cpp)
    bool menu_confirm(int what, uint64_t now);
    bool del_confirm(int kind, int idx, int pad, uint64_t now);   // DELETE asks twice (D2)
    bool del_armed_live(uint64_t now) const { return del_armed_ && now - del_armed_t_ < kArmS; }
    void render_menu_pads(Rgb* px, uint64_t now);
    void render_menu_oled(int k, SurfaceOut& out, uint64_t now);
    // menu.cpp: the SET LIST page (LV23)
    void menu_set_pad(int entry, uint64_t now);
    void menu_set_go(int entry, uint64_t now);
    void menu_set_edit(Act a, int pad, uint64_t now);   // COPY + project pad, DELETE + entry pad
    void render_set_pads(Rgb* px, uint64_t now);
    void render_set_oled(int k, SurfaceOut& out, uint64_t now);
    // FIND (find.cpp, WM6): MENU row 8 = categories, rows 2-3 = the category's functions.
    void find_pad(int pad, uint64_t now);
    void find_go(int item, uint64_t now);
    void render_find_pads(Rgb* px, uint64_t now);
    void render_find_oled(int k, SurfaceOut& out, uint64_t now);
    // settings_page.cpp: MENU's SETTINGS page (docs/concept/23-settings.md)
    void settings_enter();
    void settings_pad(int pad, uint64_t now);       // row 2: the sections
    void settings_jog(int detents);
    void settings_push(uint64_t now);
    void settings_turn(int k, int detents, uint64_t now);
    void settings_touch(int k);
    // learn.cpp: MIDI learn (SM20). A Q-Link touched while MIDI LEARN is on names its knob for the
    // engine (or, with DELETE, takes its controller away). True: learn took the touch.
    bool learn_touch(int idx, bool unbind);
    void settings_on_view(uint64_t now);            // asks for the readings while shown
    int settings_value(int id, uint64_t now) const; // a choice as last sent, else as the view has it
    void render_settings_pads(Rgb* px, uint64_t now);
    void render_settings_oled(int k, SurfaceOut& out, uint64_t now);
    bool settings_shown() const { return peek_ == Mode::Menu && menu_page_ == 2; }
    // PAD TEST (WM9): SETTINGS' PADS section; its rows 3-8 are test pads.
    bool pad_test_on() const;
    void pad_test_press(PadCtx& p, int pad, uint64_t now);
    void pad_test_pressure(PadCtx& p, int value, uint64_t now);
    void pad_test_clear();
    // browse.cpp: the machine browser on the pads (browse_pads.hpp, 14 §7 MR6)
    int browse_tab() const;                   // the open row-1 tab (bpads::kTabFav ..)
    void browse_pad(int pad, uint64_t now);
    void render_browse_pads(Rgb* px, uint64_t now);
    // FX4: the effect slots on the panel (fx_panel.cpp)
    int fx_panel_slot() const;                       // the slot the bank shows (when FxSlot)
    int fx_lock_addr(int k) const;                   // FX4b: knob k's track address (core/fx_addr.hpp) on INSERT 1 / 2, -1 none
    void fx_turn(int k, int detents, float d);       // a Q-Link on a slot bank
    void fx_save();                                  // FX7b: Q1 held + SAVE: the slot as a user preset
    void fx_step(int dir);                           // FX7b: Q1 held + jog or - / +: the type's presets
    void fx_pick_pad(int pad);                       // a pad of the type picker
    void groups_turn(int k, int detents, float d);   // FX11: the GROUPS bank's faders, mutes
    void mastering_turn(int k, int detents, float d);   // SN10 / SN11: the MASTERING and SIDECHAIN banks
    bool fx_shortcut(int master_id, int detents, float d);   // MASTER 2's DLY / REV on a return's type
    void render_fx_pads(Rgb* px, uint64_t now);      // the type picker
    void render_fx_oled(int k, SurfaceOut& out, uint64_t now);
    void knobs_step(int dir);                        // KNOBS / previous: the page's next bank
    void knobs_pick(int idx);                        // hold KNOBS + touch Q-Link idx
    float mix_send_value(int t) const;               // MIXER's send pages: the track's send, 0..1
    // browse_samples.cpp: the browser's SAMPLES level on a sample machine's track (WM8, 15 SP7)
    bool smp_track() const;                   // the selected track's machine plays samples
    bool smp_one() const;                     // ... one file (LOOP, GRAIN)
    bool samples_level() const;               // the browser is open on the SAMPLES level
    int smp_count() const;
    void smp_open();                          // the browser opened / the machine changed: pick the level
    void smp_enter();
    void smp_stop();                          // an audition heard or loading stops
    void smp_on_view();
    void smp_jog(int detents);
    void smp_push(Control c);
    void smp_back();
    void smp_in();
    bool render_samples_oled(int k, SurfaceOut& out);

    CommandSink sink_;
    EngineView view_;
    bool have_view_ = false;
    uint32_t dropped_ = 0;

    // modes
    Mode latched_ = Mode::StepSeq, peek_ = Mode::StepSeq;
    Control mode_btn_ = Control::kControlCount;
    uint64_t mode_btn_t_ = 0;
    bool mode_used_ = false;
    bool mode_again_ = false;   // this press is on the page that is already up (mode_release acts on a tap)
    Mode pending_mode_ = Mode::StepSeq;
    Mode menu_return_ = Mode::StepSeq;        // MENU again goes back here
    bool have_pending_mode_ = false;
    Assign assign_latched_ = Assign::Mute, assign_peek_ = Assign::Mute;
    Control assign_btn_ = Control::kControlCount;
    uint64_t assign_btn_t_ = 0;
    bool assign_used_ = false;

    // modifiers and holds
    bool shift_ = false, del_ = false, copy_ = false, select_ = false, edit_ = false;
    // presets: the browser is open (SHIFT + LOAD, or the screen's sheet: on_view follows the engine)
    bool browse_ = false, v_browsing_ = false;
    bool smp_level_ = false;                  // the browser's third level is SAMPLES (browse_samples.cpp)
    uint16_t xp_turn_ = 0, xp_push_ = 0;
    uint32_t xp_wheel_gen_ = 0;
    uint8_t xp_wheel_track_ = 0;
    int smp_cursor_ = 0;                      // the jog's entry in EngineView.sample[]
    int smp_machine_ = -1;                    // the track's machine when the level was picked
    char smp_dir_[kSampleDirLen] = {};        // the folder the cursor is in
    int browse_tab_ = -100;                   // the pads' open tab (14 §7); -100: the track's machine's
    int copy_src_ = -1;                       // step, track or pattern, by context
    int copy_src_track_ = -1;                 // a step's track (steps copy across tracks)
    PadCtx pads_[64];
    PadCtx screen_[kTrackSteps];              // steps the screen holds (Control::ScreenStep)
    bool click_page_ = false;                 // SHIFT + TAP TEMPO: tempo and click (latched)
    bool arp_page_ = false;                   // SHIFT + ARP: the arp page latched
    bool note_page_ = false;                  // SHIFT + NOTE / STEP SEQ: note settings latched
    bool new_held_ = false, new_used_ = false;   // WM12: MENU's NEW held (templates on row 2)
    uint64_t new_t_ = 0;
    static constexpr uint64_t kNewTapNs = 400 * kMs;   // shorter: a tap, NEW as before
    bool bars_page_ = false;                  // ... by SHIFT + STEP SEQ: Q5 is BARS, not PRESSURE (WM14)
    float bars_acc_ = 0.f;                    // BARS: one choice per two detents
    bool rec_overdub_ = true;                 // SHIFT + REC, Q3: choose REPLACE explicitly
    bool edit_held_ = false, edit_used_ = false;   // EDIT: tap toggles the editor, hold + target = settings
    uint64_t edit_t_ = 0;
    bool knobs_held_ = false;                 // KNOBS held: touch Q-Link n = bank n
    bool rec_page_ = false;                   // SHIFT + REC: the Q-Links set recording (KnobPage::Record)
    float rec_acc_[6] = {};   // Q1-Q6 of the record page
    bool rs_page_ = false;    // SHIFT + MASTER: RESAMPLE's settings (KnobPage::Resample)
    float rs_acc_[7] = {};    // Q1-Q3, Q5-Q7 of the resample page (Q5-Q7: the input looper, SM19)
    bool ed_page_ = false;    // SHIFT + EDIT: SAMPLE EDIT's settings (KnobPage::SampleEdit, 32 §4)
    float ed_acc_[3] = {};    // Q1-Q3 of the sample edit page
    // The sequencer extras (docs/concept/41 §9, SQ5a)
    bool mod_page_ = false;   // SHIFT + MIXER: the MOD page (KnobPage::Mod) latched
    float mod_acc_[8] = {};
    int held_ext_ = 0;        // 1 an EUCLID pad held, 2 a LIVE RND pad held (KnobPage::Seq)
    int ext_pads_ = 0;
    float ext_acc_[8] = {};
    int eu_hits_ = 4, eu_rot_ = 0, eu_steps_ = 0;   // EUCLID: hits, rotation, steps (0: the track's length)
    int copy_end_ = -1;       // COPY RANGE: the last step of the range (copy_src_ the first); -1 one step
    int copy_tr_ = 0, copy_nudge_ = 0;   // COPY RANGE: transpose (semitones) and nudge (ticks)
    float ramp_to_ = 0.f;     // TEMPO RAMP: the target bpm (0: not set, the tempo now)
    int ramp_bars_ = 4;       // ... over this many bars
    float tempo_acc_[6] = {};   // Q2-Q6 of the tempo page
    // Where keys play and record: while armed, the Record To track (EngineView.rec_to), else the
    // selected track.
    int key_track() const {
        return recording_ ? record_track() : selected_;
    }
    int record_track() const {
        const int n = view_.track_count ? view_.track_count : kBankTracks;
        return view_.rec_to > 0 && view_.rec_to <= n ? view_.rec_to - 1 : selected_;
    }
    // The drum rack (55): a RACK track's keys are its 16 pads, a 4 x 4 block of pads repeated over the grid
    // like 16 LEVELS (level_index), pad n playing note kRackFirstNote + n. rack_pad_ is the pad last struck:
    // the one SHIFT + EDIT's page edits.
    bool rack_track(int t) const {
        return have_view_ && t >= 0 && t < kMaxTracks && view_.tracks[t].machine == uint8_t(kern::MachineId::Rack);
    }
    int rack_pad_ = 0;
    // The drum input (55 §6): on a RACK track the step pads (STEP SEQ, and a step held in NOTE) are the lane of the
    // pad last struck: a press toggles that pad in the step (Cmd::RackStep). A step held while another pad is struck
    // toggles that pad too. The rack's trig LEDs: the lane's steps bright, steps with other pads dim.
    bool rack_lane(int t) const { return rack_track(t) && t == selected_; }
    int rack_lane_note() const { return kern::kRackFirstNote + (rack_pad_ & 15); }
    bool rack_step_has(int s, int note) const {   // the selected track's step s holds `note` (EngineView step_note64 / chord)
        if (!(view_.detail_flags & kDetailSteps) || s < 0 || s >= kTrackSteps) return false;
        if (view_.step_note64[s] == note) return true;
        for (int k = 0; k < kViewChordMax; ++k)
            if (view_.step_chord64[s][k] > 0 && view_.step_note64[s] + view_.step_chord64[s][k] == note) return true;
        return false;
    }
    float rack_acc_[8] = {};
    uint8_t rack_pad_field(int pad, int field) const;   // EngineView.rack_pad, 0 where there is none
    uint8_t rec_mode_ = 0, v_rec_mode_ = 0;   // 1 REC (replace), 2 OVERDUB; mirror of EngineView.rec_mode
    int8_t touch_param_[8] = {-1, -1, -1, -1, -1, -1, -1, -1};   // recording: the param a touch addresses
    int8_t touch_lane_[8] = {-1, -1, -1, -1, -1, -1, -1, -1};    // recording: the motion lane (LV34)
    int qlink_lane(int idx) const;               // the lane a MASTER / PERFORM Q-Link records, -1 none
    float click_acc_[8] = {};
    uint64_t held_steps_ = 0;
    int held_steps_track_ = -1;
    int held_track_ = -1;
    int held_track_btn_ = -1;   // 0..7: the track button that holds held_track_
    bool track_used_ = false;
    int held_scene_ = -1;
    int held_vary_ = 0;           // 20: 1 a MUTATE pad held, 2 a GEN pad held (Q-Links: their settings)
    int vary_pads_ = 0;           // how many MUTATE / GEN pads are held
    float evolve_acc_ = 0.f;      // EVOLVE: two detents a value
    float kind_acc_ = 0.f;        // MUTATE's kind: two detents a value
    int mutate_kind_ = 0;         // core/vary.hpp MutateKind (hold MUTATE + Q3), sent with each press
    uint32_t vary_seq_seen_ = 0;  // EngineView.vary_seq last seen (a new draw flashes the pad)
    uint64_t vary_flash_t_ = 0;
    int32_t gen_key() const;      // the NOTE pads' scale and root, as Cmd::Generate carries it
    bool scene_used_ = false;
    uint64_t scene_t_ = 0;
    bool length_hold_ = false, tap_held_ = false, note_held_ = false;
    bool tap_used_ = false;   // TAP held and another control acted (jog, Q-Link): no tap on release
    uint8_t held_launch_ = 0;
    uint8_t repeat_stack_[3] = {};   // the beat repeat buttons held, in press order (0-2: LAUNCH 6-8)
    uint8_t repeat_val_[3] = {};     // each one's division (4 .. 48), bit 7: pitched down
    bool roll_latched_ = false, roll_down_ = false, roll_used_ = false;   // note repeat (NOTE, LAUNCH 1)
    uint64_t roll_t_ = 0;
    bool roll_on() const { return roll_latched_ || roll_down_; }
    int repeat_n_ = 0;
    bool fill_latched_ = false;

    // navigation and pages
    int selected_ = 0;
    int track_bank_ = 0, qlink_bank_ = 0, step_window_ = 0, step_page_ = 0;
    int nav_bank_ = 0;                        // SQ3 / LV28: the bank of 16 NAVIGATE and CLIP show
    int pending_bank_ = -1;                   // jump here once AddBank shows in the view
    int octave_ = 3, scale_ = 0, root_ = 0;
    int v_key_root_ = -1, v_key_scale_ = -1;   // WM1: the project key as last seen in the view
    int harmony_ = 1, v_harmony_ = -1;          // FREE 0 / IN KEY 1 / CLOSE 2 (core/scales.hpp), and the view's
    void key_set();                              // root_ / scale_ to the project (Cmd::KeySet)
    float note_acc_[4] = {};   // Q1-Q4: scale, root, octave, fixed velocity
    float shape_acc_[2] = {};  // Q6 SPEED, Q7 PLAY (SQ4): one value per two detents
    float swing_acc_ = 0.f;    // SQ11: the swing grid, one value per two detents
    uint8_t touched_ = 0;
    // SHIFT + touch (G9, D4) waits for the lift: a knob touched with SHIFT and then turned is a fine
    // turn (G10), not a reset. Bit k: Q-Link k was touched with SHIFT and not turned since; the
    // second mask: steps were held at the touch (the lift clears their locks, or nothing once they
    // are let go).
    uint8_t reset_armed_ = 0, reset_on_steps_ = 0;
    KnobAccel knob_accel_[8];   // turn speed per Q-Link (accel.hpp)
    uint64_t knob_last_turn_[8] = {};
    // UI19: the on-screen value the jog edits (the Q-Link of the page the screen touched last)
    static constexpr uint64_t kJogFocusNs = 6000 * kMs;
    int jog_q_ = -1;
    uint64_t jog_sig_ = 0, jog_t_ = 0;
    uint64_t knob_sig() const;               // what the Q-Links mean now: page, banks, track, mode
    bool jog_focus(uint64_t now) const;

    // LV28: EngineView.start_clip opens CLIP once, at start-up; any mode press or a turn of the
    // setting first means the player has taken over.
    bool start_mode_done_ = false;
    // LV31: NOTE's pads, 0 keys, 1 drums (Q-Link 8 LAYOUT of the note settings)
    int note_layout_ = 0;
    float layout_acc_ = 0.f;
    // SQ10 / SQ7: kits and song sections
    int held_slot_ = -1;                      // NAVIGATE: the chain slot pad held (its section on the Q-Links)
    float kit_acc_ = 0.f;                     // HoldPattern + Q1: one kit per two detents
    float follow_acc_[2] = {};                // HoldPattern + Q2 / Q3: one value per two detents (LV37)
    // LV37: a track plays another row's clip, or is stopped (EngineView v48): tapping the playing pattern
    // then brings them home instead of cancelling a queue.
    bool clips_away() const {
        if (view_.version < 48) return false;
        for (int t = 0; t < kMaxTracks; ++t) if (view_.clip_pat[t] != kClipOwn) return true;
        return false;
    }
    float section_acc_[8] = {};               // a held slot's fields
    // LV30: EngineView.perf_reset_seq last seen (a new value: RESET PERFORM landed)
    uint32_t perf_reset_seen_ = 0;
    bool have_reset_seen_ = false;
    uint64_t panic_wait_until_ = 0;   // 0: no panic being followed (panic_latches)

    // XY
    bool xy_latched_ = false;
    // MASTER pads (the STRATA port): the kill bands latched with SHIFT, and the effect a pad
    // holds or latches (PerfFx slot, -1 none). The engine's view has what is heard.
    uint8_t kill_latch_ = 0;
    int perf_active_ = -1, perf_latched_ = -1;
    // An effect pad held (MASTER rows 2-3, CLIP columns 7-8): its slot, 0 none. The Q-Links are its
    // DEPTH and TIME then (KnobPage::PerfFx); TIME moves one value per two detents.
    int held_perf_ = 0;
    int perf_pads_ = 0;   // how many effect pads are held
    int throw_track_ = -1;   // THROW held (WM16): the track it throws, for the pad's light
    float perf_time_acc_ = 0.f;
    float glide_acc_ = 0.f;   // MASTER bank 2, Q6: FX GLIDE, one value per two detents
    float transpose_acc_ = 0.f;   // MASTER bank 2, Q8: TRANSPOSE, a semitone per two detents
    bool perform_ = false;        // the Q-Links address the PERFORM bank (KnobPage::Perform), any mode
    int perform_macro_ = 0;       // the PERFORM macro last touched or turned: SHIFT + KNOBS learns it
    // The banks before KNOBS' press advanced them: hold KNOBS + touch Q-Link 8 (PERFORM) puts them
    // back, so leaving PERFORM returns to the bank the press left.
    int8_t knobs_from_[6] = {-1, 0, 0, 0, -1, -1};   // qlink_bank_, trig_page_, mix_page_, master_bank_,
                                                       // ins_bank_, ret_bank_
    // FX4: past the track page's four banks, INSERT 1 / 2 (0, 1; -1: a track bank); past MASTER's
    // two, RETURN A-D and MASTER FX 1 / 2 (0-5; -1: a master bank).
    // FX11: and past those, GROUPS (6), then the group's INSERT 1 / 2 (7, 8: panel slots 8, 9).
    static constexpr int kRetGroups = 6, kRetMastering = 9, kRetSidechain = 10, kRetBanks = 11;   // SN10 / SN11: 9, 10
    int ins_bank_ = -1, ret_bank_ = -1;
    float fx_type_acc_ = 0.f;   // Q1 TYPE: a type per two detents
    float group_acc_[8] = {};   // MIXER GROUP page: a group per two detents, per knob
    int xy_pad_ = -1, xy_held_ = 0;
    uint64_t xy_t_ = 0;

    // mixer page (KNOBS in MIXER)
    int mix_page_ = 0;
    // master page bank (KNOBS in MASTER / XYFX): 0 the eight master knobs, 1 bank 2 (WARMTH)
    static constexpr int kMasterBanks = 2;
    int master_bank_ = 0;

    // performance depth
    int trig_page_ = 0;                       // Trig page: 0 main, 1 SLIDE ACCENT RAMP
    float field_acc_[8] = {};
    bool arp_held_ = false, arp_used_ = false;
    uint64_t arp_t_ = 0;
    float arp_acc_[8] = {};
    int held_pattern_ = -1;                   // CLIP / NAVIGATE: a pattern pad held
    int chain_scroll_ = 0;                    // NAVIGATE: first slot on the pads (0 or 32)

    // pad dynamics (surface-map)
    int vel_fixed_ = 0;                       // 0 = pad velocity (default, see pad_velocity)
    float press_amt_[kMaxTracks];             // mirror of the engine's pressure amounts
    int16_t press_sent_[kMaxTracks];          // last PadPressure per track, -1 = at rest
    int16_t rep_press_sent_ = -1;             // last repeat-level pressure, -1 = none (full loop)

    // menu
    int menu_armed_ = -1;
    uint64_t menu_armed_t_ = 0;
    // MENU, projects (menu.cpp)
    int menu_page_ = 0;                       // 0 projects; 1 greyed (not in the MVP); 2 SETTINGS (23);
                                              // 3 AKAI MPC; 4 the set list (LV23); 5 FIND (WM6)
    int set_cursor_ = 0;                      // SET LIST: the entry the jog points at
    int find_cat_ = 0, find_cursor_ = 0;      // FIND (find.cpp, WM6): the category, the function
    // SETTINGS (settings_page.cpp, 23): the open section, the jog's row, an action waiting for its
    // second push, the Q-Links' two-detent steps, and what was last sent (the view lags a frame).
    int settings_section_ = 0;
    int settings_row_ = 0;
    int settings_armed_ = -1;
    uint64_t settings_armed_t_ = 0;
    float settings_acc_[8] = {};
    int8_t settings_sent_[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    uint64_t settings_sent_t_[8] = {};
    uint64_t settings_want_t_ = 0;   // Cmd::Setting kWantReadings last sent
    uint8_t settings_upd_seen_ = 254;   // the updater's state last seen: the cursor moves on when a step finishes
    // PAD TEST (WM9, settings_page.cpp): the last hits (SurfaceView.pad_hits), each test pad's last
    // strike for its light, and the strike's velocity as the surface sent it (before the curve).
    PadHit pt_hits_[16] = {};
    uint16_t pt_seq_ = 0;
    uint8_t pt_last_[64] = {};
    int hw_vel_ = 127;
    int proj_cursor_ = 0;                     // the list row the jog points at
    int proj_armed_ = 0;                      // 1 load, 2 new, 3 recover, 4 MPC, 5 demo: waiting for the confirm press
    bool mpc_ok_ = false;                     // the starter's kern-exit.sh is there (menu page 4)
    uint64_t proj_armed_t_ = 0;
    uint32_t earlier_base_ = 0, earlier_armed_gen_ = 0;
    int earlier_cursor_ = 0;
    char earlier_name_[kProjectNameLen]{};
    bool stage_history_ = false;
    // DELETE + pattern pad / track select / chain pad: the first press arms, a second within kArmS
    // clears (11 §4 item 2, D2). Released DELETE drops the arm.
    int del_armed_ = 0;                       // 0 none, 1 pattern, 2 track, 3 chain, 4 a track's clip (CL9)
    int del_armed_idx_ = 0;
    int del_armed_pad_ = -1;                  // the pad that flashes, -1 none (track: its LED)
    uint64_t del_armed_t_ = 0;
    // SurfaceView.last_control / press_seq: every press, for overlays that flash the pressed key
    uint16_t last_control_ = uint16_t(Control::kControlCount);
    uint32_t press_seq_ = 0;

    // mirrors: what we last told the engine, until the view says otherwise (optimistic feedback)
    uint64_t trig_[kMaxTracks] = {};
    uint8_t mute_[kMaxTracks] = {}, solo_[kMaxTracks] = {}, length_[kMaxTracks] = {};
    uint8_t clipstop_[kMaxTracks] = {};
    uint64_t pend_mute_ = 0, pend_solo_ = 0, v_pend_mute_ = 0, v_pend_solo_ = 0;
    int count_in_ = 0;
    uint64_t v_trig_[kMaxTracks] = {};
    uint8_t v_mute_[kMaxTracks] = {}, v_solo_[kMaxTracks] = {}, v_length_[kMaxTracks] = {};
    int v_selected_ = -1, v_pattern_ = -1;
    bool recording_ = false, playing_ = false, metronome_ = false;

    // animation
    uint32_t restore_seen_ = 0;               // D4: EngineView.restore_seq last seen (oled_pages.cpp)
    bool restore_init_ = false;
    uint64_t restore_t_ = 0;                  // when it moved: SAVED on the restored knob's OLED
    // UI12: the LIVE card (oled_pages.cpp): the live state as last seen (perf FX, kills, looper,
    // ENERGY, TRANSPOSE, clock, JAM REC), when it last changed and what changed.
    uint8_t live_prev_[12] = {};
    bool live_init_ = false;
    uint64_t live_t_ = 0;
    uint8_t live_what_ = 0;
    uint64_t flash_t_[64] = {};
    uint8_t flash_kind_[64] = {};             // 1 delete (red), 2 copy/confirm (white)
    uint32_t last_trig_frame_[kMaxTracks] = {};
    uint64_t trig_seen_t_[kMaxTracks] = {};
    uint32_t last_sixteenth_ = 0;
    uint64_t sixteenth_t_ = 0;
    // the GEN panel (PS3, gen_panel.cpp)
    bool gen_ = false;
    uint8_t gen_bank_ = 0;                    // 0 SHAPE (the dials), 1 HARMONY
    float gen_acc_[8] = {};                   // half-detents of the discrete knobs
    // the visualizer (UI24, viz_panel.cpp)
    bool viz_ = false;
    uint8_t viz_kind_ = 0;                    // core/viz.hpp viz::Kind
    viz::State viz_state_;                    // its ballistics at the panel's frame rate
    VizRings viz_rings_;                      // SPECTRUM's pads
    uint64_t viz_t_ = 0;                      // the last frame it stepped
    uint8_t viz_kind_seen_ = 255;             // the kind the OLED last named (255: name it)
    uint64_t viz_kind_t_ = 0;                 // when the kind changed: its name on the OLED
    // the idle saver (UI35, saver_panel.cpp)
    bool saver_ = false;
    uint8_t saver_kind_ = 0;                  // core/viz.hpp viz::SaverKind of the running one
    uint8_t saver_next_ = 0;                  // the kind the next start shows (each start the next)
    uint64_t saver_input_ = 0;                // the last input, or the transport running (0: not yet seen)
    uint64_t saver_t0_ = 0;                   // when it started
    uint64_t saver_swallow_[3] = {};          // bit per Control: pressed or touched to wake it, until its release
};

}  // namespace kern::step
