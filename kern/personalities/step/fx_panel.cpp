// KERN STEP: the effect slots on the panel (docs/concept/25-effects.md §5, FX4).
//
//   SOUND (the track page)   KNOBS past TRIG: INSERT 1, INSERT 2 of the selected track
//   MASTER, XYFX             KNOBS past MASTER 2: RETURN A, B, C, D, MASTER FX 1, MASTER FX 2, then
//                            (FX11) GROUPS (the four faders, touch Q5-Q8 to mute) and the INSERT 1 / 2
//                            of the selected track's group
//   MIXER                    KNOBS: LEVEL, PAN, SEND A, B, C, D
//
// On a slot bank, Q1 is TYPE (two detents a type, OFF / STOCK fully left), Q2-Q7 the type's
// parameters (FEED on Q7 of RETURN A-C), Q8 MIX or LEVEL; ipc/fx_panel.hpp lays the knobs out and
// the engine's view names and values them (engine/fx_engine.cpp). Q1 held makes the pads the type
// picker (fx_pick.hpp). On MASTER 2, DLY TIME / FDBK and REV SIZE / TONE turn a type on return A /
// B where one is set (the shortcuts of 25 §5).
#include <cmath>
#include <cstdio>

#include "../../core/fx_addr.hpp"
#include "../../core/params.hpp"
#include "../../ipc/fx_panel.hpp"
#include "../../ipc/palette.hpp"
#include "fx_pick.hpp"
#include "oled_pages.hpp"
#include "step_map.hpp"

namespace kern::step {

static_assert(kFxStockDelayTime == kMDelayTime && kFxStockDelayFb == kMDelayFb &&
                  kFxStockReverbSize == kMReverbSize && kFxStockReverbTone == kMReverbTone,
              "ipc/fx_panel.hpp mirrors the master ids");

namespace {
using palette::Rgb8;

// The pad brightness curve of feedback.cpp (perceived level -> drive), as browse.cpp keeps it.
Rgb light(Rgb8 c, float level) {
    if (level <= 0.f) return Rgb{0, 0, 0};
    if (level > 1.f) level = 1.f;
    const float k = 0.06f + 0.94f * std::pow(level, 2.2f);
    const Rgb8 t = palette::pad_tint(c);
    auto ch = [k](uint8_t v) { const float o = float(v) * k + 0.5f; return uint8_t(o > 255.f ? 255.f : o); };
    return Rgb{ch(t.r), ch(t.g), ch(t.b)};
}

// A colour a category (red stays recording's and DELETE's).
constexpr Rgb8 kCatHue[kFxCategories] = {
    palette::kTrack[8],    // DELAY blue
    palette::kTrack[10],   // REVERB violet
    palette::kTrack[4],    // MOD green
    palette::kTrack[0],    // DRIVE orange
    palette::kTrack[2],    // FILTER yellow
    palette::kTrack[15],   // DYNAMICS ice
    palette::kTrack[13],   // SPECIAL pink
};
constexpr Rgb8 kWhite{255, 255, 255};
constexpr Rgb8 kAmber{255, 150, 20};   // BYPASS on: the slot waits, as a queued pad does

constexpr bool blink(uint64_t now, uint64_t ms) { return (now / (ms * kMs)) % 2 == 0; }
}  // namespace

int StepMap::fx_panel_slot() const {
    if (knob_mode() == Mode::Master || knob_mode() == Mode::XyFx) {
        if (ret_bank_ < 0 || ret_bank_ == kRetGroups || ret_bank_ >= kRetMastering) return -1;   // GROUPS, MASTERING, SIDECHAIN: no slot
        return ret_bank_ < kRetGroups ? kFxPanelReturnA + ret_bank_ : kFxPanelGroup1 + ret_bank_ - kRetGroups - 1;
    }
    return ins_bank_;
}

// KNOBS (dir 1) and the previous bank (-1): MIXER's six pages; MASTER, MASTER 2, RETURN A-D, MASTER
// FX 1-2; on the track page SOUND, FILTER, FX, TRIG, INSERT 1, INSERT 2. Each wraps.
void StepMap::knobs_step(int dir) {
    if (knob_page() == KnobPage::Mixer) {
        mix_page_ = (mix_page_ + dir + kMixPages) % kMixPages;
        return;
    }
    if (knob_mode() == Mode::Master || knob_mode() == Mode::XyFx) {
        constexpr int n = kMasterBanks + kRetBanks;
        int m = ret_bank_ >= 0 ? kMasterBanks + ret_bank_ : master_bank_;
        m = (m + dir + n) % n;
        if (m < kMasterBanks) { master_bank_ = m; ret_bank_ = -1; }
        else ret_bank_ = m - kMasterBanks;
        return;
    }
    constexpr int n = kQlinkBanks + 2;
    int b = ins_bank_ >= 0 ? kQlinkBanks + ins_bank_ : qlink_bank_;
    b = (b + dir + n) % n;
    if (b < kQlinkBanks) {
        qlink_bank_ = b;
        ins_bank_ = -1;
        trig_page_ = dir < 0 && b == 3 && held_steps_ ? 1 : 0;   // back into TRIG: its second page first
    } else {
        ins_bank_ = b - kQlinkBanks;
        trig_page_ = 0;
    }
}

// Hold KNOBS + touch Q-Link idx (0-6; 7 is PERFORM): that bank.
void StepMap::knobs_pick(int idx) {
    if (knob_page() == KnobPage::Mixer) { mix_page_ = idx % kMixPages; return; }
    if (knob_mode() == Mode::Master || knob_mode() == Mode::XyFx) {
        if (idx < kMasterBanks) { master_bank_ = idx; ret_bank_ = -1; }
        else if (idx < kMasterBanks + kRetGroups) ret_bank_ = idx - kMasterBanks;
        return;
    }
    const int b = idx % (kQlinkBanks + 2);
    if (b < kQlinkBanks) { qlink_bank_ = b; ins_bank_ = -1; }
    else ins_bank_ = b - kQlinkBanks;
    trig_page_ = 0;
}

float StepMap::mix_send_value(int t) const {
    if (t < 0 || t >= kMaxTracks) return 0.f;
    switch (mix_page()) {
    case MixPage::SendA: return view_.send[0][t];
    case MixPage::SendB: return view_.send[1][t];
    case MixPage::SendC: return view_.version >= 45 ? float(view_.send_cd[0][t]) / 127.f : 0.f;
    case MixPage::SendD: return view_.version >= 45 ? float(view_.send_cd[1][t]) / 127.f : 0.f;
    default: return 0.f;
    }
}

// FX11: Q1-Q4 the faders of G1-G4 (a turn, by the knob's travel), Q5-Q8 a switch: right mutes, left
// plays. Touching Q5-Q8 toggles (the touch handler), which is the live gesture.
void StepMap::groups_turn(int k, int detents, float d) {
    if (view_.version < 47 || k < 0 || k >= 8) return;
    if (k < kGroupBuses) send(Cmd::GroupSet, k, 0, kGrpLevel, detents, 2, d);
    else send(Cmd::GroupSet, k - kGroupBuses, 0, kGrpMute, detents > 0 ? 1 : 0);
}

// SN10 / SN11: the MASTERING and SIDECHAIN banks: a turn is the engine's (Cmd::MasteringSet, b = 2).
void StepMap::mastering_turn(int k, int detents, float d) {
    if (view_.version < 60 || k < 0 || k >= 8) return;
    const int bank = sidechain_bank() ? kMgBankSidechain : kMgBankMastering;
    if (!view_.mg_knob[bank][k].name[0]) return;
    send(Cmd::MasteringSet, 0, k, bank, detents, 2, d);
}

// FX4b: the address of the insert parameter Q-Link k turns on INSERT 1 / 2 (not TYPE, not a knob the type lacks).
int StepMap::fx_lock_addr(int k) const {
    const int s = fx_panel_slot();
    if (s < 0 || s > 1 || view_.version < 69 || k < 1 || k > 7) return -1;
    const FxKnob kn = fx_panel_knob(s, k, false);
    if (kn.kind != FxKnobKind::Field || !view_.fx_knob[s][k].name[0]) return -1;
    const int field = fx_field_of_cmd(kn.id);
    return field < 0 ? -1 : fx_addr(s, field);
}

void StepMap::fx_turn(int k, int detents, float d) {
    if (groups_bank()) { groups_turn(k, detents, d); return; }
    if (mastering_bank() || sidechain_bank()) { mastering_turn(k, detents, d); return; }
    const int s = fx_panel_slot();
    if (s < 0 || view_.version < 45 || k < 0 || k >= 8) return;
    if (fx_panel_is_group(s) && (view_.version < 47 || view_.group_edit == 0)) return;   // no group to edit
    const bool stock = fx_panel_has_stock(s) && fx_type_at(view_, s) == 0;
    const FxKnob kn = fx_panel_knob(s, k, stock);
    if (kn.kind == FxKnobKind::Master) {   // a STOCK return: MASTER's own delay or reverb knob
        send(Cmd::MasterNudge, 0, 0, kn.id, 0, 0, d);
        return;
    }
    if (kn.kind != FxKnobKind::Field) return;
    if (kn.id == kFxFieldType) {   // two detents a type, as every choice on the Q-Links
        fx_type_acc_ += float(detents) * 0.5f;
        const int steps = int(fx_type_acc_);
        if (!steps) return;
        fx_type_acc_ -= float(steps);
        send(Cmd::FxSet, selected_, kFxFieldType, fx_panel_target(s), steps, 2, 0.f);
        return;
    }
    send(Cmd::FxSet, selected_, kn.id, fx_panel_target(s), detents, 2, d);
}

// MASTER 2's DLY TIME / FDBK and REV SIZE / TONE: the type on return A or B, at its Q2 / Q3 (A) or
// Q2 / Q4 (B), where one is set. False: STOCK, MASTER's own knob as before.
bool StepMap::fx_shortcut(int master_id, int detents, float d) {
    if (view_.version < 45) return false;
    int s = -1, knob = -1;
    if (master_id == kMDelayTime || master_id == kMDelayFb) {
        s = kFxPanelReturnA;
        knob = master_id == kMDelayTime ? 1 : 2;
    } else if (master_id == kMReverbSize || master_id == kMReverbTone) {
        s = kFxPanelReturnA + 1;
        knob = master_id == kMReverbSize ? 1 : 3;
    }
    if (s < 0 || view_.fx_type[s] == 0) return false;
    const FxKnob kn = fx_panel_knob(s, knob, false);
    send(Cmd::FxSet, selected_, kn.id, fx_panel_target(s), detents, 2, d);
    return true;
}

void StepMap::fx_pick_pad(int pad) {
    const int s = fx_panel_slot();
    if (s < 0 || pad < 0 || pad >= 64 || view_.version < 45) return;
    const int tgt = fx_panel_target(s);
    if (pad == kFxPickBypassPad) {
        if (fx_type_at(view_, s) != 0 || fx_panel_has_stock(s)) send(Cmd::FxSet, selected_, kFxFieldBypass, tgt, 1, 1);
        return;
    }
    if (pad == kFxPickOffPad) {
        send(Cmd::FxSet, selected_, kFxFieldType, tgt, 0, 0);
        return;
    }
    if (pad >= kFxPickPreset0 && pad < kFxPickPreset0 + kFxPickPresets) {   // FX7, FX7b: a preset of the type held
        const int type_now = fx_type_at(view_, s);
        const int k = pad - kFxPickPreset0;
        if (type_now <= 0 || type_now >= kFxTypesMax || view_.version < 60) return;
        const int nf = view_.fx_preset_n[type_now];
        const int nu = view_.version >= 69 ? view_.fx_user_n[type_now] : 0;
        if (k >= nf + nu) return;
        if (del_) {   // DELETE + a pad of yours: to the card's Trash; the factory presets stay
            if (k >= nf) send(Cmd::FxUser, selected_, kFxUserDelete, tgt, k - nf, int(view_.fx_user_gen));
            return;
        }
        send(Cmd::FxPreset, selected_, 0, tgt, k, int(view_.fx_user_gen));
        return;
    }
    const int type = fxpick::type_of_pad(view_, pad);
    if (fxpick::allowed(view_, s, type)) send(Cmd::FxSet, selected_, kFxFieldType, tgt, type, 0);
}

void StepMap::render_fx_pads(Rgb* px, uint64_t now) {
    const int s = fx_panel_slot();
    for (int i = 0; i < 64; ++i) px[i] = Rgb{0, 0, 0};
    if (s < 0 || view_.version < 45) return;
    const int cur = fx_type_at(view_, s);
    const bool refused = fx_refused_at(view_, s);
    for (int pad = 0; pad < 56; ++pad) {
        const int type = fxpick::type_of_pad(view_, pad);
        if (type < 0 || !fxpick::allowed(view_, s, type)) continue;
        const Rgb8 hue = kCatHue[(pad / 8) % kFxCategories];
        if (type == cur) px[pad] = refused && !blink(now, 125) ? Rgb{0, 0, 0} : light(hue, 1.f);   // a spent pool: flashing
        else px[pad] = light(hue, 0.35f);
    }
    const bool bypassed = fx_bypass_at(view_, s);
    if (cur != 0 || fx_panel_has_stock(s)) px[kFxPickBypassPad] = bypassed ? light(kAmber, 1.f) : light(kAmber, 0.2f);
    px[kFxPickOffPad] = light(kWhite, cur == 0 ? 1.f : 0.25f);
    if (cur > 0 && cur < kFxTypesMax && view_.version >= 60) {   // FX7: the presets of the type, the matching one lit
        const int match = s < kFxPanelAll ? view_.fx_preset_cur[s] : -1;
        const int nf = view_.fx_preset_n[cur];
        const int nu = view_.version >= 69 ? view_.fx_user_n[cur] : 0;
        const Rgb8 hue = kCatHue[(fxpick::pad_of_type(view_, cur) / 8) % kFxCategories];
        for (int k = 0; k < kFxPickPresets && k < nf + nu; ++k)   // yours (FX7b) in white
            px[kFxPickPreset0 + k] = light(k < nf ? hue : kWhite, k == match ? 1.f : 0.18f);
    }
}

// FX7b: SAVE with Q1 held on a slot bank: the slot's settings as a user preset, named "<TYPE> n".
void StepMap::fx_save() {
    const int s = fx_panel_slot();
    if (s < 0 || view_.version < 69) return;
    const int type = fx_type_at(view_, s);
    if (type <= 0 || type >= kFxTypesMax) return;
    send(Cmd::FxUser, selected_, kFxUserSave, fx_panel_target(s), 0, 0);
}

// FX7b: the jog or - / + with Q1 held: the type's presets, the factory ones then yours, one step.
void StepMap::fx_step(int dir) {
    const int s = fx_panel_slot();
    if (s < 0 || view_.version < 69 || s >= kFxPanelAll) return;
    const int type = fx_type_at(view_, s);
    if (type <= 0 || type >= kFxTypesMax) return;
    const int total = view_.fx_preset_n[type] + view_.fx_user_n[type];
    if (total <= 0) return;
    const int cur = view_.fx_preset_cur[s];
    int next = cur < 0 ? (dir > 0 ? 0 : total - 1) : cur + dir;
    next = next < 0 ? 0 : next >= total ? total - 1 : next;
    if (next == cur) return;
    send(Cmd::FxPreset, selected_, 0, fx_panel_target(s), next, int(view_.fx_user_gen));
}

void StepMap::render_fx_oled(int k, SurfaceOut& out, uint64_t now) {
    (void)now;
    Oled o(out, k);
    OledCard c;
    const int s = fx_panel_slot();
    c.touched = (touched_ & (1u << k)) != 0;
    if (groups_bank() && view_.version >= 47) {   // FX11: GROUPS
        char name[16];
        c.tag = "GROUPS";
        if (k < kGroupBuses) {
            std::snprintf(name, sizeof name, "G%c", char('1' + (k & 3)));
            c.name = name;
            c.value = view_.group_level_text[k];
            c.val = float(view_.group_level[k]) / 127.f;
            c.bar = OledBar::Unipolar;
            if ((view_.group_muted >> k) & 1u) c.chip = "MUTE";
        } else {
            const int g = k - kGroupBuses;
            std::snprintf(name, sizeof name, "MUTE G%c", char('1' + (g & 3)));
            c.name = name;
            c.value = ((view_.group_muted >> g) & 1u) ? "MUTED" : "ON";
            c.bar = OledBar::None;
            if (k == kGroupBuses) c.foot = "TOUCH: MUTE";
        }
        draw_card(o, c);
        return;
    }
    if ((mastering_bank() || sidechain_bank()) && view_.version >= 60) {   // SN10 / SN11
        const int bank = sidechain_bank() ? kMgBankSidechain : kMgBankMastering;
        const ParamView& mp = view_.mg_knob[bank][k & 7];
        c.tag = bank == kMgBankSidechain ? "SIDECHAIN" : "MASTERING";
        if (mp.name[0]) {
            c.name = mp.name;
            c.value = mp.text;
            c.val = mp.value;
            c.bar = OledBar::Unipolar;
        }
        draw_card(o, c);
        return;
    }
    if (s < 0 || view_.version < 45) {
        draw_card(o, c);
        return;
    }
    const ParamView& p = fx_knob_at(view_, s, k);
    c.tag = fx_panel_name(s);
    if (!p.name[0]) {   // nothing on this knob: a dash
        draw_card(o, c);
        return;
    }
    c.name = p.name;
    c.value = p.text;
    c.val = p.value;
    c.bar = p.bipolar ? OledBar::Bipolar : OledBar::Unipolar;
    if (k > 0 && s < 2 && view_.version >= 69) {   // FX4b: an insert's knob: the held step's lock, the stored value, D4's mark
        if (p.locked_here) c.chip = "LOCK";
        if (std::fabs(p.base - p.value) > 0.005f) c.base = p.base;
        if (view_.fx_saved[s][k] >= 0.f) c.saved = view_.fx_saved[s][k];
    }
    if (k == 0) {
        c.bar = OledBar::None;
        if (fx_refused_at(view_, s)) c.chip = "FULL";   // the type's pool is spent: silent (25 §4)
        else if (fx_bypass_at(view_, s)) c.chip = "BYP";
        if (fx_picker()) c.foot = "PADS: TYPE / PRESET";
        else c.foot = "HOLD: TYPES ON PADS";
    }
    draw_card(o, c);
}

}  // namespace kern::step
