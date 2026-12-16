// Effects on the panel (docs/concept/25-effects.md §5, FX4): the panel's eight slots in the view,
// laid out by ipc/fx_panel.hpp, and the returns as heard: the delay freeze and the send throw's
// feedback ride reach a slot on return A, and the freeze a SPACE's FREEZE on any return.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../ipc/fx_panel.hpp"
#include "../machines/buses.hpp"
#include "../machines/fx.hpp"
#include "../core/fx_budget.hpp"
#include "../core/fx_presets.hpp"
#include "engine.hpp"
#include "perfmix.hpp"
#include "track_rt.hpp"

namespace kern {

static_assert(kFxFieldType == int(mach::FxField::type) && kFxFieldBypass == int(mach::FxField::bypass) &&
                  kFxFieldMix == int(mach::FxField::mix) && kFxFieldP0 == int(mach::FxField::p0) &&
                  kFxFieldFeed == int(mach::FxField::feed),
              "ipc/fx_panel.hpp mirrors FxField");
static_assert(kFxStockDelayTime == kMDelayTime && kFxStockDelayFb == kMDelayFb &&
                  kFxStockReverbSize == kMReverbSize && kFxStockReverbTone == kMReverbTone,
              "ipc/fx_panel.hpp mirrors the master ids");
static_assert(mach::kFxTypes <= kFxTypesMax, "EngineView.fx_type_* holds every type");
static_assert(kFxPanelSlots == 2 + Project::kFxReturns + 2, "2 inserts, 4 returns, 2 master slots");
static_assert(kGroupBuses == kGroups && kGroups == mach::Mixer::kGroups, "one group count");
static_assert(kFxPanelAll == kFxPanelSlots + 2, "the group's two inserts");

namespace {

bool is_delay(mach::FxType t) {
    return t == mach::FxType::digital || t == mach::FxType::tape || t == mach::FxType::long_delay;
}

void set_text(char* dst, const char* src) { std::snprintf(dst, kNameLen, "%s", src); }

}  // namespace

void Engine::fx_return_heard(int k, mach::FxSlot& s) const {
    if (s.type == 0 || s.type >= mach::kFxTypes || s.bypass) return;
    const auto type = mach::FxType(s.type);
    const bool tape = type == mach::FxType::tape;
    if (perf_->plan().delay_freeze) {
        if (type == mach::FxType::space) {
            s.p[5] = 127;   // SPACE's own FREEZE
        } else if (mach::fx_has_hold(type)) {
            s.p[4] = 127;   // FREEZE on Q6, also available on A-C
        } else if (k == 0 && is_delay(type)) {
            // The loop held: its feed stops (a bypassed return rings out at its LEVEL) and the
            // feedback goes to the top; TAPE at 1.0, where its saturation holds the loop level.
            s.bypass = 1;
            s.p[1] = tape ? 121 : 127;
        }
        return;
    }
    const float ride = perf_->throw_feedback_ride();
    if (k == 0 && ride > 0.0f && is_delay(type)) {
        // WM16's ride towards PerfMix::kThrowFeedback (0.85), in the slot's own FDBK curve.
        const float target = tape ? 0.85f / 1.05f * 127.0f : 0.85f / 0.95f * 127.0f;
        const float now = float(s.p[1]);
        if (now < target) s.p[1] = uint8_t(now + (target - now) * ride + 0.5f);
    }
}

// GROUP BUSES (Cmd::GroupSet, 25-effects.md §10, FX11).
void Engine::group_command(const Command& c) {
    Project& p = *live_;
    if (c.param == kGrpAssign) {
        if (c.track >= p.track_count) return;
        const int now = p.track_group[c.track];
        const int want = c.b == 1 ? now + (c.a < 0 ? -1 : 1) : int(c.a);
        p.track_group[c.track] = uint8_t(want < 0 ? 0 : (want > kGroups ? kGroups : want));
        return;
    }
    if (c.track >= kGroups) return;
    Group& g = p.group[c.track];
    if (c.param == kGrpMute) {
        g.mute = c.a == 2 ? uint8_t(!g.mute) : uint8_t(c.a != 0);
    } else if (c.param == kGrpLevel) {
        int v = int(c.a);
        if (c.b == 2) {   // a Q-Link's turn: the detents' direction, |f| of the travel (at least a count)
            int d = (c.a < 0 ? -1 : 1) * int(std::fabs(c.f) * 127.0f + 0.5f);
            if (d == 0) d = c.a < 0 ? -1 : 1;
            v = int(g.level) + d;
        }
        g.level = uint8_t(v < 0 ? 0 : (v > 127 ? 127 : v));
    }
}

// One edit of a slot (Cmd::FxSet), held to the FX budget (25 §4, FX6): an edit that adds cost and
// takes the project past 20 % of the block, or past the pool of 4 heavy inserts, is undone and
// refused with a toast. A TYPE turn goes on to the next type the budget allows, so a refused
// reverb does not wall off the types beyond it.
// FX7: a factory preset into the slot. The type's cost is unchanged, so no budget check.
namespace {
// The combined list's index (factory presets, then the user's) whose bytes the slot holds, -1 for none.
int fx_preset_match_all(const FxUserLibrary& L, const mach::FxSlot& slot) {
    const int f = fx_preset_match(slot);
    if (f >= 0 || slot.type == 0 || slot.type >= kFxTypesMax) return f;
    const int nf = fx_preset_count(mach::FxType(slot.type));
    for (int i = 0; i < L.n[slot.type]; i++) {
        const FxUserEntry& e = L.e[slot.type][i];
        bool same = true;
        for (int k = 0; k < mach::kFxParams; k++) same = same && e.p[k] == slot.p[k];
        if (same) return nf + i;
    }
    return -1;
}
}  // namespace

void Engine::fx_preset_command(const Command& c, mach::FxSlot& slot, uint8_t where) {
    if (slot.type == 0 || slot.type >= mach::kFxTypes) return;
    const int nf = fx_preset_count(mach::FxType(slot.type));
    if (c.a >= nf) {   // FX7b: a user preset, the combined list's index past the factory ones
        FxUserEntry e;
        if (uint32_t(c.b) != fxu_->gen || !fx_user_entry(*fxu_, slot.type, c.a - nf, e)) {
            toast("List changed, try again");
            return;
        }
        for (int i = 0; i < mach::kFxParams; i++) slot.p[i] = e.p[i];
        if (where == mach::kFxInsert) slot.mix = e.mix;
        toast("%s %s", mach::fx_desc(slot.type).name, e.name);
        return;
    }
    const FxPreset* pr = fx_preset(mach::FxType(slot.type), c.a);
    if (pr == nullptr || !fx_preset_apply(slot, c.a, where == mach::kFxInsert)) return;
    toast("%s %s", mach::fx_desc(slot.type).name, pr->name);
}

void Engine::fx_slot_command(const Command& c, mach::FxSlot& slot, uint8_t where) {
    Project& p = *live_;
    const bool turn = c.b == 2;
    const mach::FxSlot orig = slot;
    const FxLoad before = fx_load(p);
    const auto apply = [&] {
        if (turn) mach::fx_slot_turn(slot, c.step, c.a, c.f, where);
        else mach::fx_slot_edit(slot, c.step, c.a, c.b == 0, where);
    };
    apply();
    if (slot == orig) return;
    FxLoad after = fx_load(p);
    const char* why = fx_over_budget(before, after, cpu_peak_);
    if (why != nullptr && turn && c.step == int(mach::FxField::type)) {
        for (int i = 0; i < mach::kFxTypes && why != nullptr; i++) {
            const mach::FxSlot prev = slot;
            apply();
            if (slot == prev) break;
            after = fx_load(p);
            why = fx_over_budget(before, after, cpu_peak_);
        }
    }
    if (why == nullptr) return;
    if (why[0] == 'h') toast("FX FULL: %d HEAVY INSERTS (REVERB, LONG)", kFxHeavyInserts);
    else if (why[0] == 'l') {   // the budget is not full, the Force is: its load now plus what this adds
        const int add = (after.bp - before.bp + 5) / 10, now = int(cpu_peak_ * 1000.0f + 0.5f);
        toast("FX FULL: CPU %d %% + %d.%d %% PAST %d %%", now / 10, add / 10, add % 10, int(kFxLiveGuard * 100.0f + 0.5f));
    } else toast("FX FULL: %d.%d %% OF %d %%", after.tenths() / 10, after.tenths() % 10, kFxBudgetBp / 100);
    slot = orig;
}

void Engine::fx_listen_clear() {
    if (fx_listen_slot_ >= 0) mixer_->clear_listen();
    fx_listen_slot_ = -1;
}

void Engine::fx_listen_command(const Command& c) {
    // Closing a sheet or a lost pointer must never strand the mix in audition.
    if (!c.a) {
        if (fx_listen_slot_ == c.param) {
            mixer_->listen_meter().release();
            fx_listen_frames_ = 0;
        }
        return;
    }
    const int slot = c.param, t = c.track;
    if (slot < 0 || slot >= kFxPanelAll || t >= live_->track_count || live_->selected != t) return;
    if (c.a == 2) {
        if (slot == fx_listen_slot_ && fx_listen_frames_ > 0) fx_listen_frames_ = int(rate_);
        return;
    }
    const int group = live_->track_group[t];
    if (fx_panel_is_group(slot) && (group < 1 || group > kGroups)) return;
    const auto& fx = slot < 2 ? live_->tracks[t].fx[slot] :
                     slot < 6 ? live_->fx_return[slot - 2] :
                     slot < 8 ? live_->fx_master[slot - 6] : live_->group[group - 1].fx[slot - 8];
    if (fx.bypass || (!fx.type && !fx_panel_has_stock(slot))) {
        toast("FX: enable this slot to compare");
        return;
    }
    fx_listen_slot_ = slot;
    fx_listen_track_ = t;
    fx_listen_group_ = group;
    fx_listen_frames_ = int(rate_);
    mixer_->listen_to(slot, t, group, rate_);
}

void Engine::fx_listen_tick(int frames) {
    fx_listen_frames_ -= frames;
    if (live_->selected != fx_listen_track_ ||
        (fx_panel_is_group(fx_listen_slot_) && live_->track_group[fx_listen_track_] != fx_listen_group_))
        fx_listen_frames_ = std::min(fx_listen_frames_, 0);
    if (fx_listen_frames_ <= 0) {
        mixer_->listen_meter().release();
        // An idle or muted track may skip its insert entirely.
        if (!mixer_->listen_meter().active() || fx_listen_frames_ < -int(.1f * rate_)) fx_listen_clear();
    }
}

void Engine::build_view_fx(EngineView& v) {
    v.fx_listen = uint8_t(fx_listen_slot_ + 1);
    v.fx_listen_ready = fx_listen_slot_ >= 0 && mixer_->listen_meter().ready();
    v.fx_listen_db = v.fx_listen_ready ? mixer_->listen_meter().db() : 0.f;
    const Project& p = *live_;
    const int sel = p.selected < p.track_count ? p.selected : 0;
    const float beat_s = 60.0f / tempo();
    const mach::FxSlot* slots[kFxPanelSlots] = {&p.tracks[sel].fx[0], &p.tracks[sel].fx[1], &p.fx_return[0],
                                                &p.fx_return[1], &p.fx_return[2], &p.fx_return[3],
                                                &p.fx_master[0], &p.fx_master[1]};
    const mach::FxUnit* units[kFxPanelSlots] = {&mixer_->insert(sel, 0), &mixer_->insert(sel, 1),
                                                &mixer_->return_slot(0), &mixer_->return_slot(1),
                                                &mixer_->return_slot(2), &mixer_->return_slot(3),
                                                &mixer_->master_fx(0), &mixer_->master_fx(1)};
    v.fx_bypass = 0;
    v.fx_refused = 0;
    // FX11: slots 8 and 9 are the INSERT 1 / 2 of the selected track's group (none: empty slots).
    const int grp = p.track_group[sel];
    v.group_edit = uint8_t(grp);
    v.group_fx_bypass = 0;
    v.group_fx_refused = 0;
    static const mach::FxSlot kNone{};
    static const mach::FxUnit kNoUnit{};
    for (int s = 0; s < kFxPanelAll; s++) {
        const bool in_group = s >= kFxPanelSlots;
        const int gk = s - kFxPanelSlots;
        const mach::FxSlot& slot = in_group ? (grp != 0 ? p.group[grp - 1].fx[gk] : kNone) : *slots[s];
        const mach::FxUnit& unit = in_group ? (grp != 0 ? mixer_->group_fx(grp - 1, gk) : kNoUnit) : *units[s];
        const uint8_t type = slot.type < mach::kFxTypes ? slot.type : 0;
        const mach::FxDesc& d = mach::fx_desc(type);
        const bool stock = type == 0 && fx_panel_has_stock(s);
        if (in_group) {
            v.group_fx_type[gk] = type;
            if (slot.bypass) v.group_fx_bypass = uint8_t(v.group_fx_bypass | (1u << gk));
            if (unit.refused()) v.group_fx_refused = uint8_t(v.group_fx_refused | (1u << gk));
        } else {
            v.fx_type[s] = type;
            if (slot.bypass) v.fx_bypass = uint8_t(v.fx_bypass | (1u << s));
            if (unit.refused()) v.fx_refused = uint8_t(v.fx_refused | (1u << s));
        }
        v.fx_preset_cur[s] = int8_t(type != 0 ? fx_preset_match_all(*fxu_, slot) : -1);   // FX7, FX7b
        for (int k = 0; k < 8; k++) {
            ParamView& pv = in_group ? v.group_fx_knob[gk][k] : v.fx_knob[s][k];
            std::memset(&pv, 0, sizeof pv);
            const FxKnob kn = fx_panel_knob(s, k, stock);
            if (in_group && grp == 0) {   // no group: TYPE says so, nothing else answers
                if (k == 0) {
                    set_text(pv.name, "TYPE");
                    set_text(pv.text, "NO GROUP");
                }
                continue;
            }
            if (kn.kind == FxKnobKind::Master) {   // STOCK: MASTER's own knob, under the type's name
                pv = v.master[kn.id & 7];
                static constexpr const char* kStockName[4] = {"TIME", "FDBK", "DECAY", "TONE"};
                set_text(pv.name, kStockName[(kn.id - kFxStockDelayTime) & 3]);
                continue;
            }
            if (kn.kind != FxKnobKind::Field) continue;
            const int f = kn.id;
            if (f == kFxFieldType) {
                set_text(pv.name, "TYPE");
                set_text(pv.text, stock ? "STOCK" : d.name);
                pv.value = pv.base = mach::kFxTypes > 1 ? float(type) / float(mach::kFxTypes - 1) : 0.0f;
                continue;
            }
            if (type == 0 && !stock) continue;   // OFF: TYPE alone
            uint8_t byte = 0, stored = 0;
            // FX4b: a track's insert parameter as heard (locks, scene, macros) or as the held step locks it.
            const auto heard = [&](int field, uint8_t own) -> uint8_t {
                if (in_group || s >= 2 || field < 0) return own;
                const int a = fx_addr(s, field);
                const int li = view_step_ != nullptr ? view_step_->find_lock(a) : -1;
                if (li >= 0) {
                    pv.locked_here = 1;
                    return fx_value_byte(lock_value(view_step_->locks[li]));
                }
                const int bit = s * kFxFields + field;   // a byte the locks, scene or macros hold; else the slot's own
                return ((tr_[sel].fx_over >> bit) & 1u) ? tr_[sel].fx_byte[bit] : own;
            };
            if (f == kFxFieldMix) {
                set_text(pv.name, fx_panel_is_return(s) ? "LEVEL" : "MIX");
                stored = slot.mix;
                byte = heard(kFxMixField, stored);
                std::snprintf(pv.text, sizeof pv.text, "%d%%", int(float(byte) * (100.0f / 127.0f) + 0.5f));
            } else if (f == kFxFieldFeed) {
                set_text(pv.name, "FEED");
                stored = byte = slot.feed;
                std::snprintf(pv.text, sizeof pv.text, "%d%%", int(float(byte) * (100.0f / 127.0f) + 0.5f));
            } else {
                const int i = f - kFxFieldP0;
                if (i < 0 || i >= d.nparams || !d.param[i][0]) continue;
                set_text(pv.name, d.param[i]);
                stored = slot.p[i];
                byte = heard(i, stored);
                mach::fx_param_text(d.field[i], byte, beat_s, pv.text, int(sizeof pv.text));
                pv.bipolar = mach::fx_field_bipolar(d.field[i]) ? 1 : 0;
            }
            pv.value = float(byte) * (1.0f / 127.0f);
            pv.base = float(stored) * (1.0f / 127.0f);
        }
    }
    // MASTER's set-up shortcuts (25 §5): DLY TIME and DLY FDBK follow a type on return A (its Q2,
    // Q3), REV SIZE and REV TONE one on return B (its Q2, Q4), under that effect's names.
    if (v.fx_type[kFxPanelReturnA] != 0) {
        v.master[kMDelayTime] = v.fx_knob[kFxPanelReturnA][1];
        v.master[kMDelayFb] = v.fx_knob[kFxPanelReturnA][2];
    }
    if (v.fx_type[kFxPanelReturnA + 1] != 0) {
        v.master[kMReverbSize] = v.fx_knob[kFxPanelReturnA + 1][1];
        v.master[kMReverbTone] = v.fx_knob[kFxPanelReturnA + 1][3];
    }
    for (int t = 0; t < kMaxTracks; t++) v.group_of[t] = t < p.track_count ? p.track_group[t] : 0;
    v.group_muted = 0;
    v.group_ins_bypass = 0;
    for (int g = 0; g < kGroups; g++) {
        for (int k = 0; k < kTrackInserts && k < 2; k++) {   // v50: every group's inserts for the MIXER list
            const mach::FxSlot& gs = p.group[g].fx[k];
            v.group_ins_type[g][k] = gs.type < mach::kFxTypes ? gs.type : 0;
            if (gs.bypass) v.group_ins_bypass = uint8_t(v.group_ins_bypass | (1u << (2 * g + k)));
        }
        v.group_level[g] = p.group[g].level;
        if (p.group[g].mute) v.group_muted = uint8_t(v.group_muted | (1u << g));
        const float gain = group_gain(p.group[g].level);
        if (gain <= 0.0f) std::snprintf(v.group_level_text[g], sizeof v.group_level_text[g], "-inf");
        else std::snprintf(v.group_level_text[g], sizeof v.group_level_text[g], "%+.1fdB", 20.0f * std::log10(gain));
    }
    // FX4b / D4: the selected track's insert knobs as saved (-1: none, or the slot held another type then).
    for (int s = 0; s < 2; s++)
        for (int k = 0; k < 8; k++) {
            v.fx_saved[s][k] = -1.0f;
            const int field = k >= 1 && k <= 6 ? k - 1 : (k == 7 ? kFxMixField : -1);
            if (field < 0 || p.tracks[sel].fx[s].type == 0 || !fx_field_live(p.tracks[sel].fx[s], field)) continue;
            bool def = false;
            const float sv = saved_fx_value(sel, fx_addr(s, field), &def);
            if (!def) v.fx_saved[s][k] = sv;
        }
    const FxLoad load = fx_load(p);   // FX6
    v.fx_cost_tenths = uint16_t(load.tenths());
    v.fx_heavy_inserts = uint8_t(load.heavy_inserts);
    v.fx_user_gen = fxu_->gen;
    // The picker's catalogue.
    v.fx_types = uint8_t(mach::kFxTypes);
    for (int t = 0; t < kFxTypesMax; t++) {
        const bool in = t < mach::kFxTypes;
        const mach::FxDesc& d = mach::fx_desc(in ? t : 0);
        const int cat = in ? mach::fx_category_index(mach::FxType(t)) : -1;
        v.fx_type_cat[t] = cat < 0 ? kFxNoCategory : uint8_t(cat);
        v.fx_type_where[t] = in ? d.where : 0;
        set_text(v.fx_type_name[t], in ? d.name : "");
        v.fx_preset_n[t] = in ? uint8_t(fx_preset_count(mach::FxType(t))) : 0;   // FX7
        v.fx_user_n[t] = in ? fxu_->n[t] : 0;   // FX7b
    }
    for (int t = 0; t < kMaxTracks; t++) {
        const float c = t < p.track_count ? *edit_slot(t, kPChorus) : 0.0f;
        v.send_cd[0][t] = uint8_t(c * 127.0f + 0.5f);
        v.send_cd[1][t] = t < p.track_count ? p.tracks[t].send_d : 0;
    }
}

}  // namespace kern
