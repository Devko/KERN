// KERN STEP: MENU's SETTINGS page (MENU, pad 3; docs/concept/23-settings.md §4, core/settings.hpp).
//
// Row 2 pads 1-7 = the sections (AUDIO .. SYSTEM): the open one full, the others dim, NETWORK in
// amber while the Force is not online. Q-Link n = row n of the section: a choice steps a value per
// two detents (clamped), a reading or an action does nothing. Touch shows the row (the jog's cursor
// moves to it). Jog = the cursor (SHIFT: the section). Push on a choice = the next value (round);
// on an action = arm, a second push within kArmS does it (AKAI MPC: as MENU page 4; RESET: every
// setting back to its default). OLED n = row n, its value large; NEXT for a next-start row that
// differs from what runs; the cursor's OLED inverted.
//
// PADS (WM9): Q1 CURVE and Q2 MIN VEL are rig settings like the others; Q3-Q6 read PAD TEST and
// Q7 CLEAR forgets it (one push: nothing to lose). While PADS is open, rows 3-8 are test pads: a
// hit is logged (the strike's velocity before the curve, what it plays at, its first pressure and
// how long after the strike that came, the highest pressure) and plays the selected track's note at
// the curved velocity, so the curve can be heard (not while recording: a test must not land in a
// pattern). Each test pad stays lit by its last strike, amber at 127: a pad that reads weaker than
// its neighbours shows.
//
// While the page is shown the map asks the engine for the system readings once a second
// (Cmd::Setting kWantReadings), so connman is asked only then. Surface thread: no I/O here.
#include <cstdio>
#include <cstring>
#include <cmath>
#include "../../core/midi_learn.hpp"
#include "../../core/settings.hpp"
#include "../../ipc/palette.hpp"
#include "../../platform/platform.hpp"
#include "menu_pads.hpp"
#include "oled_pages.hpp"
#include "step_map.hpp"

namespace kern::step {

namespace {
constexpr int kSectionPad0 = mpads::kSectionPad0;   // row 2 (menu_pads.hpp)
constexpr uint64_t kSentHoldNs = 400 * kMs;     // what was sent counts until the view has caught up
constexpr uint64_t kWantEveryNs = 1000 * kMs;
using palette::Rgb8;

Rgb light(Rgb8 c, float level) {   // menu.cpp's curve
    if (level <= 0.f) return Rgb{0, 0, 0};
    if (level > 1.f) level = 1.f;
    const float k = 0.06f + 0.94f * std::pow(level, 2.2f);
    const Rgb8 t = palette::pad_tint(c);
    auto ch = [k](uint8_t v) { const float o = float(v) * k + 0.5f; return uint8_t(o > 255.f ? 255.f : o); };
    return Rgb{ch(t.r), ch(t.g), ch(t.b)};
}
bool flash_on(uint64_t now, uint64_t half_ms) { return (now / (half_ms * kMs)) & 1; }

bool net_ok(const EngineView& v) {
    return v.sys.seq == 0 || v.sys.net_state == kNetOnline || v.sys.net_state == kNetConnected;
}
}  // namespace

void StepMap::settings_enter() {
    settings_armed_ = -1;
    settings_row_ = 0;
    mpc_ok_ = sys::mpc_switch_available();
    for (auto& a : settings_acc_) a = 0.f;
    settings_want_t_ = 0;   // ask at once
}

int StepMap::settings_value(int id, uint64_t now) const {
    const settings::Row& r = settings::row(settings::Id(id));
    if (r.section == settings_section_ && settings_sent_[r.q] >= 0 && now - settings_sent_t_[r.q] < kSentHoldNs)
        return settings_sent_[r.q];
    return settings::value(view_, settings::Id(id));
}

void StepMap::settings_on_view(uint64_t now) {
    // A finished update step moves the cursor to the next one (CHECK -> DOWNLOAD -> INSTALL), only if it
    // is still on the row that just ran, so a player who moved away is left alone.
    if (view_.version >= 70 && view_.sys.upd_state != settings_upd_seen_) {
        const uint8_t st = view_.sys.upd_state;
        if (settings_upd_seen_ != 254 && settings_section_ == settings::kCard) {
            const int check_q = settings::row(settings::kUpdCheck).q, get_q = settings::row(settings::kUpdGet).q,
                      inst_q = settings::row(settings::kUpdInstall).q;
            if (st == kUpdAvailable && settings_row_ == check_q) settings_row_ = get_q;
            else if (st == kUpdStaged && settings_row_ == get_q) settings_row_ = inst_q;
        }
        settings_upd_seen_ = st;
    }
    if (settings_want_t_ && now - settings_want_t_ < kWantEveryNs) return;
    settings_want_t_ = now ? now : 1;
    send(Cmd::Setting, 0, 0, 0, settings::kWantReadings);
}

void StepMap::settings_pad(int pad, uint64_t now) {
    (void)now;
    const int s = pad - kSectionPad0;
    if (s < 0 || s >= settings::kSections) return;
    if (s != settings_section_) {
        for (auto& p : pads_) if (p.active && p.test >= 0) p.test = -1;   // PAD TEST: a held pad leaves the test
        settings_section_ = s;
        settings_row_ = 0;
        settings_armed_ = -1;
        for (auto& a : settings_acc_) a = 0.f;
        for (auto& x : settings_sent_) x = -1;
    }
}

void StepMap::settings_jog(int d) {
    const int step = d > 0 ? 1 : d < 0 ? -1 : 0;
    if (shift_) {   // the section
        settings_pad(kSectionPad0 + (settings_section_ + step + settings::kSections) % settings::kSections, 0);
        return;
    }
    const int n = settings::rows_in(settings_section_);
    if (n == 0) return;
    int r = settings_row_ + step;
    r = r < 0 ? 0 : r >= n ? n - 1 : r;
    if (r != settings_row_) settings_armed_ = -1;
    settings_row_ = r;
}

void StepMap::settings_touch(int k) {
    if (settings::row_at(settings_section_, k)) {
        if (k != settings_row_) settings_armed_ = -1;
        settings_row_ = k;
    }
}

void StepMap::settings_push(uint64_t now) {
    if (del_ || copy_) return;
    const settings::Row* r = settings::row_at(settings_section_, settings_row_);
    if (!r) return;
    if (r->kind == settings::Kind::Choice) {
        const int v = settings::step(r->id, settings_value(r->id, now), 1, true);
        const Command c = settings::command(r->id, v);
        send(c.type, 0, 0, 0, c.a, c.b);
        settings_sent_[r->q] = int8_t(v);
        settings_sent_t_[r->q] = now;
        return;
    }
    if (r->kind != settings::Kind::Action) return;
    if (r->id == settings::kPadClear) {   // PAD TEST: one push, nothing to lose
        pad_test_clear();
        flash(kSectionPad0 + settings_section_, 1, now);
        return;
    }
    if (r->id == settings::kMpc && !mpc_ok_) return;   // no starter here (desktop)
    if (!(settings_armed_ == r->q && now - settings_armed_t_ < kArmS)) {   // first push: arm
        settings_armed_ = r->q;
        settings_armed_t_ = now;
        return;
    }
    settings_armed_ = -1;
    if (r->id == settings::kMpc) {
        if (sys::switch_to_mpc()) flash(kSectionPad0 + settings_section_, 2, now);
        else mpc_ok_ = false;
    } else if (r->id == settings::kReset) {
        send(Cmd::Setting, 0, 0, 0, settings::kReset);
        for (auto& x : settings_sent_) x = -1;
        flash(kSectionPad0 + settings_section_, 2, now);
    } else if (r->id == settings::kExGo) {   // EXPORT (33): start, or cancel the run; the engine decides
        send(Cmd::Setting, 0, 0, 0, settings::kExGo);
    } else if (r->id == settings::kMidiMapClear) {   // SM20: every learned controller forgotten
        send(Cmd::MidiLearn, 0, 0, 0, midi_learn::kOpClear);
        flash(kSectionPad0 + settings_section_, 2, now);
    } else if (r->id >= settings::kUpdCheck && r->id <= settings::kUpdLocal) {   // the card updater (52): the engine decides
        send(Cmd::Setting, 0, 0, 0, r->id);
        flash(kSectionPad0 + settings_section_, 2, now);
    }
}

void StepMap::settings_turn(int k, int detents, uint64_t now) {
    if (del_ || copy_) return;   // R3: with DELETE or COPY held the page's controls do nothing
    const settings::Row* r = settings::row_at(settings_section_, k);
    if (r && k != settings_row_) settings_armed_ = -1;
    if (r) settings_row_ = k;
    if (!r || r->kind != settings::Kind::Choice) return;
    settings_acc_[k] += float(detents) * 0.5f;   // a value per two detents, as every list knob
    const int steps = int(settings_acc_[k]);
    if (!steps) return;
    settings_acc_[k] -= float(steps);
    const int from = settings_value(r->id, now);
    const int v = settings::step(r->id, from, steps, false);
    if (v == from) return;
    const Command c = settings::command(r->id, v);
    send(c.type, 0, 0, 0, c.a, c.b);
    settings_sent_[k] = int8_t(v);
    settings_sent_t_[k] = now;
}

// ---------------------------------------------------------------- PAD TEST (WM9)

bool StepMap::pad_test_on() const { return settings_shown() && settings_section_ == settings::kPads; }

void StepMap::pad_test_press(PadCtx& p, int n, uint64_t now) {
    const int vel = hw_vel_ < 1 ? 1 : hw_vel_ > 127 ? 127 : hw_vel_;
    const int slot = pt_seq_ % settings::kPadHits;
    PadHit& h = pt_hits_[slot];
    h = PadHit{};
    h.pad = uint8_t(n);
    h.vel = uint8_t(vel);
    h.out = uint8_t(pad_velocity(vel));
    if (++pt_seq_ >= 0xFF00) pt_seq_ = uint16_t(pt_seq_ - 0xF000);   // keeps the ring's place, stays >= 16
    pt_last_[n] = uint8_t(vel);
    p.test = int8_t(slot);
    p.t_ns = now;
    if (view_.recording) return;   // heard only when nothing records (p.act stays MenuPad: no release)
    const int t = selected_;
    p.act = Act::DrumPad;   // the release sends the NoteOff
    p.track = uint8_t(t);
    p.note = uint8_t(view_.version >= 27 ? view_.pad_note[t] : 60);
    send(Cmd::NoteOn, t, 0, 0, p.note, h.out);
}

void StepMap::pad_test_pressure(PadCtx& p, int value, uint64_t now) {
    PadHit& h = pt_hits_[p.test % settings::kPadHits];
    if (value <= 0 || &pads_[h.pad] != &p) return;   // a release's zero, or the slot was reused
    const int v = value > 127 ? 127 : value;
    if (h.press_first == 0) {
        h.press_first = uint8_t(v);
        const uint64_t ms = (now - p.t_ns) / kMs;
        h.first_ms = uint16_t(ms > 60000 ? 60000 : ms);
    }
    if (v > h.press_max) h.press_max = uint8_t(v);
}

void StepMap::pad_test_clear() {
    pt_seq_ = 0;
    for (auto& h : pt_hits_) h = PadHit{};
    for (auto& v : pt_last_) v = 0;
    for (auto& p : pads_) p.test = -1;
}

void StepMap::render_settings_pads(Rgb* px, uint64_t now) {
    const Rgb8 hue = palette::kTrack[4];   // the menu's page colour
    for (int i = 0; i < 48; ++i) px[kSectionPad0 + i] = Rgb{0, 0, 0};
    if (settings_section_ == settings::kPads)   // PAD TEST: rows 3-8 lit by their last strike
        for (int n = mpads::kTestPad0; n < 64; ++n) {
            const int v = pt_last_[n];
            if (pads_[n].active) px[n] = light(Rgb8{255, 255, 255}, 1.f);
            else if (v == 0) px[n] = light(hue, 0.05f);
            else if (v >= 127) px[n] = light(Rgb8{255, 176, 32}, 1.f);   // amber: the top of the range
            else px[n] = light(hue, 0.1f + 0.9f * float(v) / 127.f);
        }
    for (int s = 0; s < settings::kSections; ++s) {
        Rgb8 h = hue;
        if (s == settings::kNetwork && !net_ok(view_)) h = Rgb8{255, 176, 32};   // amber: not online
        float level = s == settings_section_ ? 1.f : 0.3f;
        if (s == settings_section_ && settings_armed_ >= 0 && now - settings_armed_t_ < kArmS)
            level = flash_on(now, 62) ? 1.f : 0.3f;   // an action waits for its second push
        px[kSectionPad0 + s] = light(h, level);
    }
}

void StepMap::render_settings_oled(int k, SurfaceOut& out, uint64_t now) {
    Oled o(out, k);
    const settings::Row* r = settings::row_at(settings_section_, k);
    if (!r) {
        o.clear();
        if (k == settings::rows_in(settings_section_) && settings_section_ == settings::kNetwork) {
            o.text(fonts::small, oled_layout::kX, 6, "join networks in");
            o.text(fonts::small, oled_layout::kX, 18, "MPC: KERN reuses them");
        }
        return;
    }
    OledCard c;
    char value[48], tag[16], foot[32];
    c.name = r->name;
    std::snprintf(tag, sizeof tag, "%s", settings::section_name(settings_section_));
    c.tag = tag;
    c.inverse = k == settings_row_;
    if (r->kind == settings::Kind::Choice) {
        const int v = settings_value(r->id, now);
        std::snprintf(value, sizeof value, "%s", settings::value_name(r->id, v));
        c.value = value;
        c.bar = OledBar::Choice;
        c.choices = r->count;
        c.index = v;
        if (settings::pending(view_, r->id)) {   // stored for the next start; this one runs another
            c.chip = "NEXT";
            c.bar = OledBar::None;
            std::snprintf(foot, sizeof foot, "now %s", settings::value_name(r->id, settings::running(view_, r->id)));
            c.foot = foot;
        } else if (r->id == settings::kBuffer) {
            c.bar = OledBar::None;
            std::snprintf(foot, sizeof foot, "round trip %s", settings::detail::kBufferMs[v < settings::kBuffers ? v : 0]);
            c.foot = foot;
        }
    } else if (r->kind == settings::Kind::Reading && r->section == settings::kPads) {   // PAD TEST
        settings::pad_text(pt_hits_, pt_seq_, r->id, value, sizeof value, foot, sizeof foot);
        c.value = value;
        c.bar = OledBar::None;
        c.foot = foot;
    } else if (r->kind == settings::Kind::Reading) {
        settings::text(view_, r->id, value, sizeof value);
        c.value = value;
        c.bar = OledBar::None;
        if (r->id == settings::kNetStatus) c.foot = "join in MPC";
    } else if (r->id == settings::kPadClear) {
        c.value = "CLEAR";
        c.bar = OledBar::None;
        std::snprintf(foot, sizeof foot, "push: %u hits gone", unsigned(pt_seq_ < settings::kPadHits ? pt_seq_ : settings::kPadHits));
        c.foot = foot;
    } else {
        const bool armed = settings_armed_ == r->q && now - settings_armed_t_ < kArmS;
        const bool off = r->id == settings::kMpc && !mpc_ok_;
        const bool export_row = r->id == settings::kExGo;
        const bool running = export_row && view_.version >= settings::kExViewVersion && view_.ex_state == 1;
        const bool upd_row = r->id >= settings::kUpdCheck && r->id <= settings::kUpdLocal;
        static const char* const kUpdLabels[] = {"CHECK", "DOWNLOAD", "INSTALL", "PREVIOUS", "FROM STICK"};
        const char* upd_value = upd_row ? settings::update_action_text(view_.sys, r->id) : "";
        const bool upd_can = upd_row && !std::strcmp(upd_value, "PUSH TWICE");   // else the row says why not
        c.value = off ? "NOT HERE" : armed ? "PUSH AGAIN" : export_row ? (running ? "CANCEL" : "EXPORT")
                  : upd_row ? (upd_can ? kUpdLabels[r->id - settings::kUpdCheck] : upd_value)
                  : r->id == settings::kMpc ? "SWITCH" : r->id == settings::kMidiMapClear ? "CLEAR" : "DEFAULTS";
        c.bar = OledBar::None;
        c.foot = off ? "needs the starter" : armed ? (upd_row ? "push JOG again" : "push: go now") : export_row ? "stopped only, push twice"
                 : upd_row ? (r->id == settings::kUpdInstall || r->id == settings::kUpdPrev ? "stopped, push JOG x2"
                              : r->id == settings::kUpdCheck ? (view_.version >= 70 && view_.sys.upd_channel ? "DEV: push JOG x2" : "STABLE: push JOG x2")
                              : "push JOG twice")
                 : "jog here, push twice";
        if (r->id == settings::kMidiMapClear && !armed) {
            std::snprintf(foot, sizeof foot, "%u mapped, push twice", unsigned(view_.learn_maps));
            c.foot = foot;
        }
    }
    draw_card(o, c);
}

}  // namespace kern::step
