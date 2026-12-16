// KERN STEP: MENU (08 §4: project, settings, switch to Akai MPC). In the MVP only the
// project page works: the jog browses the project list (newest first), push loads (a second push
// within 3 s when the open project has unsaved edits), the pads show the list in each project's
// first pattern colour. SAVE saves, SHIFT + SAVE saves as the next "PROJECT nn" (naming is the
// screen's job, 08 §7), LOAD opens this page.
//
// AKAI MPC (page 4) stops KERN through `systemctl --no-block stop kern` after a confirm press: jog
// push or pad 4 twice within 3 s; the starter's unit then runs /data/kern/kern-exit.sh (ADR-0007).
// Greyed when the script is not there (desktop, no starter).
//
// Pads: row 1 = the menu pages (1 PROJECT, 2 unused, 3 SETTINGS (settings_page.cpp,
// docs/concept/23), 4 AKAI MPC, 5 SET LIST), 6 DEMO (opens the demo project as a new one), 7 recover (amber, when an autosave is on
// offer), 8 NEW (an empty project); rows 2-7 = projects 1-48 (press = point at it, press it again =
// load). Hold COPY + a project pad: it is appended to the set list. With templates on the card
// (KERN-DATA/Templates/, WM12) NEW acts on release: a tap is NEW as before; held, row 2 lights the
// templates (the OLEDs name them) and a press makes a new project from one (twice when the open
// one has unsaved edits); let go after a hold without one, nothing happens. OLEDs: the eight list rows
// around the cursor, the cursor inverted.
//
// SET LIST (page 5, LV23; core/setlist.hpp): rows 2-7 = the set's entries 1-48 in order (the list
// holds 64; the jog reaches the rest): the open project's entry bright and white-blended, the next
// entry steady brighter once it is read ahead (blinking slowly while it is read), pulsing on the
// beat while it waits for the line, missing entries dim red. Press = point, press it again = go to
// it at the launch line (SHIFT: now), and the pads go back to the previous mode; the waiting entry
// again cancels. Hold DELETE + an entry: removed. The jog moves the cursor, SHIFT + jog moves the
// pointed entry, push = go; Q-Link 1 changes the pointed entry's ending. OLEDs: the entries around
// the cursor (NOW, NEXT, READY / READING / FAILED / MISSING, the waiting bar), plus the ending. SHIFT + MENU in
// any mode = NEXT (bindings.cpp).
//
// D1 (11 §4 item 1): while playing, a load waits for the launch line (the engine reads it at once
// and swaps it in there); SHIFT + push (or SHIFT + the pad again) loads now. While one waits, the
// waiting project again, or the open one, cancels it; the pads go back to the previous mode either
// way, and the waiting project's pad pulses on the beat.
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
#include "../../core/setlist.hpp"
#include "../../ipc/palette.hpp"
#include "../../platform/platform.hpp"
#include "find.hpp"
#include "menu_pads.hpp"
#include "step_map.hpp"

namespace kern::step {

namespace {
constexpr int kProjPad0 = mpads::kListPad0;   // rows 2-7 (menu_pads.hpp: the layout the screen names)
constexpr int kPadSetList = mpads::kPadSetList, kPadDemo = mpads::kPadDemo, kPadRecover = mpads::kPadRecover,
              kPadNew = mpads::kPadNew;
using palette::Rgb8;

// The pad brightness curve of feedback.cpp (perceived level -> drive), kept in step with it.
Rgb light(Rgb8 c, float level) {
    if (level <= 0.f) return Rgb{0, 0, 0};
    if (level > 1.f) level = 1.f;
    const float k = 0.06f + 0.94f * std::pow(level, 2.2f);
    const Rgb8 t = palette::pad_tint(c);
    auto ch = [k](uint8_t v) { const float o = float(v) * k + 0.5f; return uint8_t(o > 255.f ? 255.f : o); };
    return Rgb{ch(t.r), ch(t.g), ch(t.b)};
}
Rgb8 blend(Rgb8 a, Rgb8 b, float t) {
    auto m = [t](uint8_t x, uint8_t y) { return uint8_t(float(x) + (float(y) - float(x)) * t + 0.5f); };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b)};
}
bool flash_on(uint64_t now, uint64_t half_ms) { return (now / (half_ms * kMs)) & 1; }

// A project's pad colour: its first pattern with content, else pattern 1's colour.
Rgb8 project_hue(const ProjectEntry& e) {
    int p = 0;
    while (p < kPatterns && !(e.used_mask & (1u << p))) ++p;
    return palette::kTrack[e.colour[p < kPatterns ? p : 0] % palette::kCount];
}

// A set entry's colour: its project's, when the list (the 48 newest) has it; else a neutral grey.
Rgb8 set_hue(const EngineView& v, int i) {
    for (int k = 0; k < v.proj_count && k < kProjectListMax; ++k)
        if (std::strncmp(v.proj[k].name, v.setlist_name[i], kProjectNameLen) == 0) return project_hue(v.proj[k]);
    return Rgb8{150, 150, 160};
}

// The entry the waiting change brings (the set list asked for it), else -1.
int set_waiting(const EngineView& v) {
    if (!v.proj_queued || !v.proj_queued_setlist) return -1;
    if (v.setlist_next < v.setlist_count &&
        std::strncmp(v.setlist_name[v.setlist_next], v.proj_queued_name, kProjectNameLen) == 0)
        return v.setlist_next;
    for (int i = 0; i < v.setlist_count && i < kSetListMax; ++i)
        if (std::strncmp(v.setlist_name[i], v.proj_queued_name, kProjectNameLen) == 0) return i;
    return -1;
}

}  // namespace

void StepMap::menu_enter() {
    menu_page_ = 0;
    new_held_ = false;
    proj_armed_ = 0;
    earlier_name_[0] = 0;
    stage_history_ = false;
    mpc_ok_ = sys::mpc_switch_available();
    proj_cursor_ = view_.proj_current != 255 ? view_.proj_current : 0;
    send(Cmd::ProjectRescan, 0, 0, 0, 0);   // a copy onto the card since shows without a restart
}

bool StepMap::menu_earlier_ready() const {
    const auto& list = view_.project_earlier;
    return earlier_name_[0] && list.generation != earlier_base_ && std::strcmp(earlier_name_, list.name) == 0;
}

void StepMap::menu_earlier_request(int project) {
    if (project < 0 || project >= view_.proj_count || view_.project_busy) return;
    proj_cursor_ = project;
    proj_armed_ = 0;
    earlier_cursor_ = 0;
    stage_history_ = false;
    earlier_base_ = view_.project_earlier.generation;
    std::snprintf(earlier_name_, sizeof earlier_name_, "%s", view_.proj[project].name);
    send(Cmd::ProjectEarlier, 0, 0, 0, project, int32_t(view_.proj_gen));
}

void StepMap::menu_stage_enter() {
    if (view_.version < 75 || view_.project_busy) return;
    proj_armed_ = 0;
    earlier_cursor_ = 0;
    stage_history_ = true;
    send(Cmd::ProjectStageList);
}

void StepMap::menu_stage_action(int row, bool discard, uint64_t now) {
    const auto& list = view_.project_stage;
    if (!stage_history_ || view_.project_busy || view_.proj_queued || row < 0 || row >= list.count) return;
    if (earlier_cursor_ != row || earlier_armed_gen_ != list.generation) proj_armed_ = 0;
    earlier_cursor_ = row;
    earlier_armed_gen_ = list.generation;
    if (!menu_confirm((discard ? kArmStageDiscard : kArmStageOpen) + row, now)) return;
    send(discard ? Cmd::ProjectStageDiscard : Cmd::ProjectStageOpen, 0, 0, 0, row, int32_t(list.generation));
    if (!discard) {
        stage_history_ = false;
        earlier_name_[0] = 0;
        set_mode_now(menu_return_);
    }
}

void StepMap::menu_jog(int d) {
    if (menu_page_ == 2) { settings_jog(d); return; }   // SETTINGS (settings_page.cpp)
    if (menu_page_ == mpads::kPageFind) {               // FIND (find.cpp): the function
        const int n = find::find_count(find_cat_);
        const int c = find_cursor_ + (d > 0 ? 1 : d < 0 ? -1 : 0);
        find_cursor_ = c < 0 ? 0 : c >= n ? n - 1 : c;
        return;
    }
    if (menu_page_ == 4) {   // SET LIST: the cursor; SHIFT: the pointed entry moves with it
        const int n = view_.setlist_count;
        if (n == 0) return;
        if (set_cursor_ >= n) set_cursor_ = n - 1;
        int c = set_cursor_ + (d > 0 ? 1 : d < 0 ? -1 : 0);
        c = c < 0 ? 0 : c >= n ? n - 1 : c;
        if (shift_ && c != set_cursor_) send(Cmd::SetListMove, 0, 0, 0, set_cursor_, c);
        set_cursor_ = c;
        return;
    }
    if (menu_page_ != 0) return;
    if (stage_history_) {
        if (view_.project_stage.count == 0) return;
        const int c = std::clamp(earlier_cursor_ + (d > 0 ? 1 : d < 0 ? -1 : 0), 0, int(view_.project_stage.count) - 1);
        if (c != earlier_cursor_) proj_armed_ = 0;
        earlier_cursor_ = c;
        return;
    }
    if (view_.proj_count == 0) return;
    if (earlier_name_[0]) {
        const int n = std::min(int(view_.project_earlier.count), kProjectEarlierMax);
        if (menu_earlier_ready() && n > 0) {
            const int c = std::clamp(earlier_cursor_ + (d > 0 ? 1 : d < 0 ? -1 : 0), 0, n - 1);
            if (c != earlier_cursor_) proj_armed_ = 0;
            earlier_cursor_ = c;
        }
        return;
    }
    int c = proj_cursor_ + (d > 0 ? 1 : d < 0 ? -1 : 0);
    c = c < 0 ? 0 : c >= view_.proj_count ? view_.proj_count - 1 : c;
    if (c != proj_cursor_) proj_armed_ = 0;
    proj_cursor_ = c;
}

void StepMap::menu_set_ending(int detents) {
    if (view_.version < 74 || set_cursor_ >= std::min(int(view_.setlist_count), kSetListMax)) return;
    const int row = set_cursor_;
    const int current = setlist_ending_choice(view_.setlist_end[row], view_.setlist_end_bars[row]);
    const int choice = std::clamp(current + detents, 0, kSetEndingChoiceCount - 1);
    if (choice == current) return;
    const SetEnding ending = kSetEndingChoices[choice];
    send(Cmd::SetListEnd, 0, ending.bars, ending.mode, row, int32_t(view_.setlist_gen));
}

// A press that changes the open project: at once when nothing is unsaved (or for recovery, which
// always asks), else armed, and the next press within kArmS does it.
bool StepMap::menu_confirm(int what, uint64_t now) {
    const bool ask = what == 3 || what == 4 || what >= kArmStageDiscard || view_.project_dirty;
    if (ask && !(proj_armed_ == what && now - proj_armed_t_ < kArmS)) {
        proj_armed_ = what;
        proj_armed_t_ = now;
        return false;
    }
    proj_armed_ = 0;
    return true;
}

// AKAI MPC: armed by the first press, the second within kArmS stops the kern unit (switch_to_mpc).
void StepMap::menu_mpc(uint64_t now) {
    if (!mpc_ok_ || !menu_confirm(4, now)) return;
    if (sys::switch_to_mpc()) flash(3, 4, now);
    else mpc_ok_ = false;
}

void StepMap::menu_push(uint64_t now) {
    if (menu_page_ == 2) { settings_push(now); return; }   // SETTINGS (settings_page.cpp)
    if (menu_page_ == mpads::kPageFind) { find_go(find_cursor_, now); return; }   // FIND: go there
    if (menu_page_ == 3) { menu_mpc(now); return; }
    if (menu_page_ == 4) {
        if (set_cursor_ < view_.setlist_count) menu_set_go(set_cursor_, now);
        return;
    }
    if (menu_page_ != 0) return;
    if (stage_history_) {
        if (shift_) {
            if (view_.proj_count) menu_earlier_request(std::min<int>(proj_cursor_, view_.proj_count - 1));
        } else menu_stage_action(std::min<int>(earlier_cursor_, int(view_.project_stage.count) - 1), del_, now);
        return;
    }
    if (shift_ && (earlier_name_[0] || view_.proj_count == 0)) {
        menu_stage_enter();
        return;
    }
    if (view_.proj_count == 0) return;
    if (earlier_name_[0]) {
        const auto& list = view_.project_earlier;
        if (!menu_earlier_ready() || view_.project_busy || view_.proj_queued || earlier_cursor_ >= list.count) return;
        if (earlier_armed_gen_ != list.generation) proj_armed_ = 0;
        earlier_armed_gen_ = list.generation;
        if (!menu_confirm(kArmEarlier + earlier_cursor_, now)) return;
        send(Cmd::ProjectEarlierOpen, 0, 0, 0, earlier_cursor_, int32_t(list.generation));
        earlier_name_[0] = 0;
        set_mode_now(menu_return_);
        return;
    }
    if (proj_cursor_ >= view_.proj_count) proj_cursor_ = view_.proj_count - 1;
    if (view_.proj_queued && !view_.proj_queued_back &&
        (proj_cursor_ == view_.proj_current ||
         std::strncmp(view_.proj[proj_cursor_].name, view_.proj_queued_name, kProjectNameLen) == 0)) {
        send(Cmd::ProjectCancel);   // the waiting one again, or the open one: cancels (D1), no confirm
        view_.proj_queued = 0;
        flash(kProjPad0 + proj_cursor_, 2, now);
        set_mode_now(menu_return_);
        return;
    }
    if (proj_cursor_ == view_.proj_current && !view_.project_dirty) {   // already open: back to play
        set_mode_now(menu_return_);
        return;
    }
    if (!menu_confirm(1, now)) return;
    // step 1: now (SHIFT); else at the launch line while playing (D1)
    send(Cmd::ProjectLoad, 0, shift_ ? 1 : 0, 0, proj_cursor_, int32_t(view_.proj_gen));
    flash(kProjPad0 + proj_cursor_, 2, now);
    set_mode_now(menu_return_);   // loaded: the pads go back to playing
}

void StepMap::menu_pad(int n, uint64_t now) {
    if (earlier_name_[0] || stage_history_) {
        earlier_name_[0] = 0;
        stage_history_ = false;
        proj_armed_ = 0;
        if (n >= kProjPad0 && n < mpads::kFindCatPad0) return;   // leaving the browser does not load a project
    }
    if (n == kPadSetList) {
        menu_page_ = 4;
        proj_armed_ = 0;
        send(Cmd::ProjectRescan, 0, 0, 0, 0);   // setlist.txt written on a PC since
        const EngineView& v = view_;
        set_cursor_ = v.setlist_pos != 255 ? v.setlist_pos : v.setlist_next != 255 ? v.setlist_next : 0;
        return;
    }
    if (menu_page_ == 4 && n >= kProjPad0 && n < mpads::kFindCatPad0) {   // row 8 stays FIND
        menu_set_pad(n - kProjPad0, now);
        return;
    }
    if (menu_page_ == 2 && n >= kProjPad0) {   // SETTINGS: row 2 the sections (settings_page.cpp)
        settings_pad(n, now);
        return;
    }
    if (!new_held_ && (n >= mpads::kFindCatPad0 || (menu_page_ == mpads::kPageFind && n >= kProjPad0))) {   // FIND (find.cpp)
        find_pad(n, now);
        return;
    }
    if (n == 1) return;   // the pad PERSONALITY had (dropped 2026-12-14)
    if (n < 4) {
        if (n == 3 && menu_page_ == 3) { menu_mpc(now); return; }
        menu_page_ = n;
        proj_armed_ = 0;
        if (n == 0) send(Cmd::ProjectRescan, 0, 0, 0, 0);   // PROJECTS again: read the card
        if (n == 3) mpc_ok_ = sys::mpc_switch_available();
        if (n == 2) settings_enter();
        return;
    }
    if (n == kPadRecover) {
        if (view_.recovery && menu_confirm(3, now)) {
            send(Cmd::ProjectRecover, 0, 0, 0, 1);
            flash(n, 2, now);
        }
        return;
    }
    if (new_held_ && n >= kProjPad0 && n < kProjPad0 + 8) {   // WM12: NEW held + a template
        const int i = n - kProjPad0;
        new_used_ = true;
        if (i >= view_.tmpl_count) return;
        if (menu_confirm(6 + i, now)) {
            send(Cmd::ProjectNew, 0, int(view_.proj_gen & 0xFF), 0, 2, i);
            flash(n, 2, now);
        }
        return;
    }
    if (n == kPadNew && view_.tmpl_count > 0 && !new_held_) {
        // WM12: with templates on the card NEW acts on release: a tap is NEW as before, held it
        // shows the templates on row 2 (menu_new_release).
        new_held_ = true;
        new_used_ = false;
        new_t_ = now;
        return;
    }
    if (n == kPadNew || n == kPadDemo) {   // 2 new (empty), 5 demo
        const int what = n == kPadNew ? 2 : 5;
        if (menu_confirm(what, now)) {
            send(Cmd::ProjectNew, 0, 0, 0, n == kPadDemo ? 1 : 0);
            flash(n, 2, now);
        }
        return;
    }
    const int i = n - kProjPad0;
    if (i < 0 || i >= view_.proj_count || i >= 48) return;
    menu_page_ = 0;
    if (i == proj_cursor_) {
        menu_push(now);
        return;
    }
    proj_cursor_ = i;
    proj_armed_ = 0;
}

// WM12: NEW let go. A tap is NEW as it always was; a hold let go without a template does nothing
// (looking at the templates is not asking for an empty project).
void StepMap::menu_new_release(uint64_t now) {
    if (!new_held_) return;
    new_held_ = false;
    if (new_used_ || now - new_t_ >= kNewTapNs) return;
    if (menu_confirm(2, now)) {
        send(Cmd::ProjectNew, 0, 0, 0, 0);
        flash(kPadNew, 2, now);
    }
}

void StepMap::render_menu_pads(Rgb* px, uint64_t now) {
    const EngineView& v = view_;
    const Rgb8 page_hue = palette::kTrack[4];
    for (int p = 0; p < 4; ++p) {
        if (p == 1) continue;   // unused
        const bool usable = p == 0 || p == 2 || (p == 3 && mpc_ok_);
        float level = p == menu_page_ ? 1.f : usable ? 0.4f : 0.12f;
        if (p == 3 && proj_armed_ == 4) level = flash_on(now, 62) ? 1.f : 0.3f;
        px[p] = light(p == 3 && mpc_ok_ ? Rgb8{255, 64, 48} : usable ? page_hue : Rgb8{120, 120, 120}, level);
    }
    px[kPadSetList] = light(page_hue, menu_page_ == 4 ? 1.f : 0.4f);
    if (v.recovery)
        px[kPadRecover] = light(Rgb8{255, 176, 32}, proj_armed_ == 3 ? (flash_on(now, 62) ? 1.f : 0.3f)
                                                                     : (flash_on(now, 400) ? 0.9f : 0.35f));
    px[kPadNew] = light(palette::kTrack[2], proj_armed_ == 2 ? (flash_on(now, 62) ? 1.f : 0.3f) : 0.4f);
    px[kPadDemo] = light(palette::kTrack[8], proj_armed_ == 5 ? (flash_on(now, 62) ? 1.f : 0.3f) : 0.25f);
    if (new_held_) {   // WM12: NEW held: row 2 the templates, the rest dark
        px[kPadNew] = light(palette::kTrack[2], 1.f);
        for (int i = 0; i < 48; ++i) px[kProjPad0 + i] = Rgb{0, 0, 0};
        for (int i = 0; i < view_.tmpl_count && i < 8; ++i) {
            const bool armed = proj_armed_ == 6 + i;
            px[kProjPad0 + i] = light(palette::kTrack[(2 + 3 * i) % palette::kCount],
                                      armed ? (flash_on(now, 62) ? 1.f : 0.3f) : 0.7f);
        }
        return;
    }
    if (menu_page_ != 2) render_find_pads(px, now);   // row 8 (and FIND's rows 2-4): find.cpp
    if (menu_page_ == 4) {
        render_set_pads(px, now);
        return;
    }
    if (menu_page_ == 2) {   // SETTINGS (settings_page.cpp)
        render_settings_pads(px, now);
        return;
    }
    if (menu_page_ == mpads::kPageFind) return;   // FIND: rows 2-4 drawn above
    // The list's room: empty rows glow faintly, like the ghost steps that show a track's length.
    for (int i = v.proj_count; i < 48; ++i) px[kProjPad0 + i] = light(Rgb8{90, 96, 104}, 0.02f);
    for (int i = 0; i < v.proj_count && i < 48; ++i) {
        Rgb8 hue = project_hue(v.proj[i]);
        float level = 0.3f;
        if (i == v.proj_current) {
            hue = blend(hue, Rgb8{255, 255, 255}, 0.35f);
            level = 0.6f;
        }
        if (i == proj_cursor_ && menu_page_ == 0) level = proj_armed_ == 1 ? (flash_on(now, 62) ? 1.f : 0.3f) : 1.f;
        if (v.proj_queued && std::strncmp(v.proj[i].name, v.proj_queued_name, kProjectNameLen) == 0)
            level = beat_phase(now) < 0.25f ? 1.f : 0.35f;   // waiting for the line (D1): pulses on the beat
        px[kProjPad0 + i] = light(hue, level);
    }
}

// --- the SET LIST page (LV23) ---------------------------------------------------------------------

void StepMap::menu_set_pad(int i, uint64_t now) {
    if (i < 0 || i >= view_.setlist_count || i >= 48) return;
    if (i == set_cursor_) {
        menu_set_go(i, now);
        return;
    }
    set_cursor_ = i;
}

// The entry at the launch line (SHIFT: now); the waiting entry again cancels (the engine decides),
// the open one again just goes back to playing. The pads return to the previous mode, as after a
// load from the PROJECT page.
void StepMap::menu_set_go(int i, uint64_t now) {
    const EngineView& v = view_;
    if (i == v.setlist_pos && !v.proj_queued) {
        set_mode_now(menu_return_);
        return;
    }
    send(Cmd::SetListGo, 0, shift_ ? 1 : 0, 0, i, int32_t(view_.setlist_gen));
    if (i < 48) flash(kProjPad0 + i, 2, now);
    set_mode_now(menu_return_);
}

void StepMap::menu_set_edit(Act a, int pad, uint64_t now) {
    const int i = pad - kProjPad0;
    if (a == Act::SetListAdd) {   // PROJECT page: COPY + a project
        if (menu_page_ != 0 || i < 0 || i >= view_.proj_count || i >= 48) return;
        send(Cmd::SetListAppend, 0, 0, 0, i, int32_t(view_.proj_gen));
        flash(pad, 2, now);
        return;
    }
    if (menu_page_ != 4 || i < 0 || i >= view_.setlist_count || i >= 48) return;   // DELETE + an entry
    send(Cmd::SetListRemove, 0, 0, 0, i);
    flash(pad, 1, now);
    if (set_cursor_ > i || set_cursor_ >= view_.setlist_count - 1) set_cursor_ = set_cursor_ > 0 ? set_cursor_ - 1 : 0;
}

void StepMap::render_set_pads(Rgb* px, uint64_t now) {
    const EngineView& v = view_;
    const int n = v.setlist_count < 48 ? v.setlist_count : 48;
    for (int i = n; i < 48; ++i) px[kProjPad0 + i] = light(Rgb8{90, 96, 104}, 0.02f);
    const int waiting = set_waiting(v);
    for (int i = 0; i < n; ++i) {
        Rgb8 hue = set_hue(v, i);
        float level = 0.3f;
        if ((v.setlist_missing >> i) & 1u) {
            hue = Rgb8{255, 40, 32};
            level = 0.12f;
        }
        if (i == v.setlist_pos) {
            hue = blend(hue, Rgb8{255, 255, 255}, 0.35f);
            level = 0.6f;
        } else if (i == v.setlist_next) {   // read ahead: steady; being read: a slow blink
            if (v.setlist_preload == 2) level = 0.55f;
            else if (v.setlist_preload == 1) level = flash_on(now, 400) ? 0.55f : 0.3f;
        }
        if (i == set_cursor_ && menu_page_ == 4) level = 1.f;
        if (i == waiting) level = beat_phase(now) < 0.25f ? 1.f : 0.35f;   // waits for the line: on the beat
        px[kProjPad0 + i] = light(hue, level);
    }
}

// render_set_oled, render_menu_oled: oled_pages.cpp.

}  // namespace kern::step
