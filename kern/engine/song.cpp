// KERN: kits per pattern bank (SQ10) and song sections (SQ7) on the audio thread
// (docs/concept/21-kits-and-sections.md; the model in core/song.hpp).
//
// A kit swap is a pattern switch: when the pattern that starts is in a bank playing another kit,
// the tracks' sounds change at that line. A track whose machine changes goes through apply_machine
// (its old voices cut with the machine's short fade, as a machine pick); a track whose machine
// stays keeps its voices, which take the new kit's parameters from the next block. The send FX,
// the master, the looper and the click run on: the delay and reverb of the old song ring into the
// new one. A trig the new pattern pulls early (negative micro-timing on its first step) plays on
// the line instead, with the new kit (fire_step), rather than early with the old one.
//
// A section is applied when the chain starts its slot: at the pattern's end (or a chain jump at
// the end, SHIFT: now; PLAY from the top). Scenes, ENERGY, TRANSPOSE and the mutes are performance
// state, so a section sets them as the performer would; the tempo jumps at the line (TEMPO GLIDE is
// for project changes). While a MIDI clock is followed the tempo field is ignored.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../core/energy.hpp"
#include "../core/song.hpp"
#include "engine.hpp"
#include "track_rt.hpp"

namespace kern {

namespace {
constexpr uint64_t kSectionGesture = 44100;   // knob turns on one field within 1 s: one undo step
}  // namespace

// --- kits ----------------------------------------------------------------------------------------

void Engine::kit_sync() {
    Project& p = *live_;
    const int want = pattern_kit(p, p.pattern);
    if (want == p.kit_live % kKits) {
        undo_->set_kit(want);
        return;
    }
    if (preset_browsing_) preset_browse_end(true);   // the browse belonged to the other kit's sound
    const uint64_t changed = kit_switch(p, want, p.track_count);
    undo_->set_kit(want);
    saved_kit_follow();
    resolve_dirty();
    for (int t = 0; t < p.track_count; t++) {
        tr_[t].rc.valid = false;
        if (((changed >> t) & 1u) || tr_[t].machine != morph_machine(p, t, machine_xf())) apply_machine(t);
    }
    used_dirty_ = true;
}

void Engine::kit_command(const Command& c) {
    Project& p = *live_;
    const int bank = c.a;
    if (bank < 0 || bank >= kKitBanks) return;
    const int from = bank_kit(p, bank);
    int k = c.param == 1 ? from + int(c.b) : int(c.b);
    k = k < 0 ? 0 : (k >= kKits ? kKits - 1 : k);
    if (k == from) return;
    const bool fresh = !kit_used(p, k);
    uint8_t before[kKitBanks];
    std::memcpy(before, p.bank_kit, sizeof before);
    if (!kit_assign(p, bank, k)) return;
    undo_->push_kit(bank, before, p.bank_kit, frame_);
    kit_sync();   // the playing bank's kit: heard now
    int shared = 0;
    for (int b = 0; b < kKitBanks; b++) shared += b != bank && bank_kit(p, b) == k;
    if (fresh) toast("Bank %c: kit %d (new, a copy of kit %d)", 'A' + bank, k + 1, from + 1);
    else if (shared > 0) toast("Bank %c: kit %d (shared with %d bank%s)", 'A' + bank, k + 1, shared, shared == 1 ? "" : "s");
    else toast("Bank %c: kit %d", 'A' + bank, k + 1);
}

void Engine::saved_kit_follow() {
    SavedSound& s = *saved_;
    const int k = live_->kit_live % kKits;
    if (s.kit == k) return;
    if ((s.kits >> k) & 1u) {
        std::memcpy(s.machine, s.kit_machine[k], sizeof s.machine);
        std::memcpy(s.params, s.kit_params[k], sizeof s.params);
    } else {   // a kit made after the save: nothing saved, SHIFT + touch goes to the defaults
        std::memset(s.machine, 0xFF, sizeof s.machine);
    }
    s.kit = uint8_t(k);
}

// --- sections ------------------------------------------------------------------------------------

void Engine::section_capture(Section& s) const {
    const Project& p = *live_;
    s.set = kSecAll;
    s.scene_a = uint8_t(scene_slot(p, 0));
    s.scene_b = uint8_t(scene_slot(p, 1));
    const float x = xfade_ < 0.0f ? 0.0f : (xfade_ > 1.0f ? 1.0f : xfade_);
    s.morph = uint8_t(std::lround(x * 100.0f));
    s.energy = energy_;
    s.transpose = transpose_;
    s.bpm = p.bpm;
    s.mutes = 0;
    for (int t = 0; t < p.track_count; t++)
        if (p.tracks[t].mute) s.mutes |= 1ull << t;
}

void Engine::section_enter(int slot) {
    Project& p = *live_;
    if (slot < 0 || slot >= p.chain_len) {
        chain_rep_left_ = 0;
        ramp_on_ = 0;
        return;
    }
    const Section& s = p.section[slot];
    chain_rep_left_ = section_repeats(s) - 1;
    slot_start_ = song_step_;
    slot_steps_ = uint32_t(master_length()) * uint32_t(section_repeats(s));
    section_apply(s, s.ramp ? slot_steps_ : 0);
}

// WM3: the section sets what the hand does not hold. MORPH and ENERGY land at once, or with a ramp
// (ramp_steps > 0) glide there from where they are over that many sixteenths.
void Engine::section_apply(const Section& s, uint32_t ramp_steps) {
    Project& p = *live_;
    ramp_on_ = 0;
    const uint8_t set = uint8_t(s.set & ~hand_set_);
    if (set == 0) return;
    resolve_dirty();
    if (set & kSecSceneA) {   // as ScenePick: a scene already at the other end swaps over
        const uint8_t a = uint8_t(s.scene_a % kSceneSlots);
        if (p.scene_ab[1] == a) p.scene_ab[1] = p.scene_ab[0];
        p.scene_ab[0] = a;
    }
    if (set & kSecSceneB) {
        const uint8_t b = uint8_t(s.scene_b % kSceneSlots);
        if (p.scene_ab[0] == b) p.scene_ab[0] = p.scene_ab[1];
        p.scene_ab[1] = b;
    }
    // The section's scenes win over a pick waiting for the line, unless the hand holds its side.
    if (pick_side_ >= 0 && (set & (pick_side_ == 0 ? kSecSceneA : kSecSceneB))) pick_side_ = pick_slot_ = -1;
    if (set & kSecMorph) {
        const float to = float(s.morph > 100 ? 100 : s.morph) / 100.0f;
        if (ramp_steps > 0) {
            ramp_on_ |= kSecMorph;
            ramp_morph_[0] = xfade_;
            ramp_morph_[1] = to;
        } else {
            snap_xfade(to);
        }
        scene_pending_ = -1;
    }
    if (set & kSecEnergy) {
        const int to = s.energy < -kEnergyRange ? -kEnergyRange : (s.energy > kEnergyRange ? kEnergyRange : s.energy);
        if (ramp_steps > 0) {
            ramp_on_ |= kSecEnergy;
            ramp_energy_[0] = energy_;
            ramp_energy_[1] = to;
        } else {
            energy_ = int8_t(to);
        }
    }
    if (ramp_on_) {
        ramp_start_ = song_step_;
        ramp_steps_ = ramp_steps;
    }
    if (set & kSecTranspose) transpose_ = s.transpose < -12 ? int8_t(-12) : (s.transpose > 12 ? int8_t(12) : s.transpose);
    if ((set & kSecTempo) && !((clk_mode_ & kClockFollow) && clock_arriving()))
        p.bpm = s.bpm >= 30.0f && s.bpm <= 300.0f ? s.bpm : p.bpm;
    if (set & kSecMutes) {   // the tracks whose mute the hand holds keep it, a quantized one too
        for (int t = 0; t < p.track_count; t++)
            if (!((hand_mutes_ >> t) & 1u)) p.tracks[t].mute = uint8_t((s.mutes >> t) & 1u);
        pend_mute_ &= hand_mutes_;
    }
}

// --- performing the song (WM3-WM5) -----------------------------------------------------------------
//
// The hand wins (WM3). A field the player moves while the chain plays (a mute, a scene pick, the
// crossfader or a scene recall, ENERGY, TRANSPOSE, tempo) is the hand's from then on: later sections
// leave it as the hand left it, a ramp stops where the hand took over. BACK TO SONG gives every field
// back at the launch line (the playing slot's section applies again, a ramp glides over what is
// left of the slot); RESET PERFORM gives back ENERGY and TRANSPOSE; PLAY from the top gives back all.
// A move made with the transport stopped or the chain off is set-up, not performance: not held.
//
// HOLD and NEXT (WM4) steer the chain from CLIP: HOLD repeats the playing slot (its REPEAT is not
// counted) until HOLD again; NEXT lands the next slot at the launch line.
//
// ARR REC (WM5) writes the chain by playing: armed, the next pattern start begins the take. The
// chain is put aside (off, emptied); each pattern start adds a slot, or counts a repeat of the last
// one when the pattern and the state are what that slot set; the state at each start (scenes,
// MORPH, ENERGY, TRANSPOSE, tempo, mutes) is the slot's section. A change heard only between two
// pattern starts lands on the next start. STOP, ARR REC again or a full chain ends the take: fields
// the take never changed go back to KEEP, the chain is on, and UNDO takes the whole take back.

bool Engine::song_live() const { return playing_ && live_->chain_on && live_->chain_len > 0 && arr_state_ != 2; }

void Engine::hand_take(uint8_t fields) {
    if (!song_live()) return;
    hand_set_ = uint8_t(hand_set_ | (fields & ~kSecMutes));
    ramp_on_ = uint8_t(ramp_on_ & ~fields);   // a ramp stops where the hand took over
}

void Engine::hand_mute(int t) {
    if (t >= 0 && t < kMaxTracks && song_live()) hand_mutes_ |= 1ull << t;
}

void Engine::hand_clear() {
    hand_set_ = 0;
    hand_mutes_ = 0;
    song_hold_ = false;
    song_back_pending_ = false;
    hand_lanes_ = 0;   // SQ14: the song's lines play again
}

void Engine::chain_land(int slot) {
    chain_pos_ = slot;
    song_hold_ = false;
    section_enter(slot);   // SQ7
}

void Engine::song_back_now() {
    song_back_pending_ = false;
    const bool held = hand_set_ != 0 || hand_mutes_ != 0 || song_hold_ || hand_lanes_ != 0;
    hand_set_ = 0;
    hand_mutes_ = 0;
    hand_lanes_ = 0;
    song_hold_ = false;
    const Project& p = *live_;
    if (p.chain_on && chain_pos_ >= 0 && chain_pos_ < p.chain_len) {
        const Section& s = p.section[chain_pos_];
        const uint64_t end = slot_start_ + slot_steps_;
        const uint32_t left = end > song_step_ ? uint32_t(end - song_step_) : 0;
        section_apply(s, s.ramp ? left : 0);
    }
    toast(held ? "Back to the song" : "Back to the song: nothing was held");
}

void Engine::ramp_step() {
    if (!ramp_on_) return;
    const uint64_t done = song_step_ - ramp_start_;
    const float x = ramp_steps_ == 0 || done >= ramp_steps_ ? 1.0f : float(done) / float(ramp_steps_);
    if (ramp_on_ & kSecMorph) {   // as snap_xfade, step by step: a physical fader elsewhere waits to pick up
        const float v = ramp_morph_[0] + (ramp_morph_[1] - ramp_morph_[0]) * x;
        xfade_ = v;
        xside_ = v >= 0.5f;
        if (!fader_held_off_ && fader_pos_ >= 0.0f && std::fabs(fader_pos_ - v) > kFaderPickup) {
            fader_held_off_ = true;
            fader_hint_ = false;
        }
    }
    if (ramp_on_ & kSecEnergy)
        energy_ = int8_t(std::lround(float(ramp_energy_[0]) + float(ramp_energy_[1] - ramp_energy_[0]) * x));
    if (x >= 1.0f) ramp_on_ = 0;
}

void Engine::song_command(const Command& c) {
    Project& p = *live_;
    const bool chain = p.chain_on && p.chain_len > 0;
    switch (c.param) {
        case kSongHold: {
            const bool on = c.a == 2 ? !song_hold_ : c.a != 0;
            if (on && !chain) {
                toast("HOLD: the chain is off");
                break;
            }
            if (on == song_hold_) break;
            song_hold_ = on;
            if (on && chain_pos_ >= 0) toast("Hold: slot %d plays on", chain_pos_ + 1);
            else if (on) toast("Hold: the next slot plays on");
            else toast("Hold off: the song goes on");
            break;
        }
        case kSongNext: {
            const bool waiting = chain_jump_ >= 0 && chain_jump_line_;
            if (c.a == 0 || (c.a == 2 && waiting && c.b != 1)) {
                if (waiting) {
                    queued_ = 255;
                    chain_jump_ = -1;
                    chain_jump_line_ = false;
                    toast("Next cancelled");
                }
                break;
            }
            if (!chain) {
                toast("NEXT: the chain is off");
                break;
            }
            const int next = chain_pos_ < 0 ? 0 : (chain_pos_ + 1) % p.chain_len;
            if (!playing_ || c.b == 1) {
                switch_pattern(p.chain[next]);
                if (!playing_) cycle_step_ = cycle_start_ = 0;
                chain_land(next);
                toast("Slot %d", next + 1);
            } else {
                queued_ = p.chain[next];
                chain_jump_ = next;
                chain_jump_line_ = true;
                toast("Next: slot %d at the line", next + 1);
            }
            break;
        }
        case kSongBack:
            if (c.a == 0 || (c.a == 2 && song_back_pending_ && c.b != 1)) {
                if (song_back_pending_) toast("Back to the song cancelled");
                song_back_pending_ = false;
                break;
            }
            if (c.b == 1 || !playing_ || launch_quantize_steps() <= 1) song_back_now();
            else song_back_pending_ = true;
            break;
        case kSongArrRec: {
            const bool on = c.a == 2 ? arr_state_ == 0 : c.a != 0;
            if (on && arr_state_ == 0) {
                arr_state_ = 1;
                toast(playing_ ? "ARR REC: the take starts with the next pattern" : "ARR REC: the take starts with PLAY");
            } else if (!on && arr_state_ != 0) {
                if (arr_state_ == 2) arr_end();
                else toast("ARR REC off");
                arr_state_ = 0;
            }
            break;
        }
        default: auto_command(c); break;   // SQ14: AUTO REC and the lines' points (songauto.cpp)
    }
}

namespace {
bool arr_same(const Section& a, const Section& b) {
    return a.scene_a == b.scene_a && a.scene_b == b.scene_b && a.morph == b.morph && a.energy == b.energy &&
           a.transpose == b.transpose && std::fabs(a.bpm - b.bpm) < 0.05f && a.mutes == b.mutes;
}
}  // namespace

void Engine::arr_cycle() {
    Project& p = *live_;
    Section now{};
    section_capture(now);
    now.repeats = 1;
    if (arr_state_ == 1) {   // the take begins: the chain is put aside, kept for UNDO
        chain_state_get(p, arr_before_);
        stage_.take = {};
        p.chain_on = 0;
        p.chain_len = 0;
        std::memset(p.chain, 0, sizeof p.chain);
        chain_sections_clear(p);
        chain_pos_ = -1;
        chain_jump_ = -1;
        chain_jump_line_ = false;
        chain_rep_left_ = 0;
        song_hold_ = false;
        ramp_on_ = 0;
        arr_state_ = 2;
        hand_clear();
        toast("ARR REC: taking");
    } else if (arr_state_ == 2 && p.chain_len > 0) {
        Section& last = p.section[p.chain_len - 1];
        if (!stage_.gestures && p.chain[p.chain_len - 1] == p.pattern && arr_same(arr_ref_, now)) {
            if (section_repeats(last) < kSectionRepeats) {   // the same again: one more play
                last.repeats = uint8_t(section_repeats(last) + 1);
                return;
            }
            section_default(now);   // a 17th play: a slot that changes nothing
        }
    } else if (arr_state_ != 2) {
        return;
    }
    if (p.chain_len >= kChainLen) {
        toast("ARR REC: the chain is full (%d slots)", kChainLen);
        arr_end();
        return;
    }
    p.chain[p.chain_len] = p.pattern;
    p.section[p.chain_len] = now;
    stage_.start = song_step_;
    p.chain_len++;
    if (now.set) arr_ref_ = now;
}

void Engine::arr_end() {
    Project& p = *live_;
    arr_state_ = 0;
    if (p.chain_len == 0) return;
    // A field no slot changed is left to the hand (KEEP): the song sets only what the take moved.
    const uint8_t bits[] = {kSecSceneA, kSecSceneB, kSecMorph, kSecEnergy, kSecTempo, kSecTranspose, kSecMutes};
    const Section& first = p.section[0];
    for (uint8_t bit : bits) {
        bool same = true;
        for (int i = 1; i < p.chain_len && same; i++) {
            const Section& s = p.section[i];
            if (!(s.set & bit)) continue;
            switch (bit) {
                case kSecSceneA: same = s.scene_a == first.scene_a; break;
                case kSecSceneB: same = s.scene_b == first.scene_b; break;
                case kSecMorph: same = s.morph == first.morph; break;
                case kSecEnergy: same = s.energy == first.energy; break;
                case kSecTempo: same = std::fabs(s.bpm - first.bpm) < 0.05f; break;
                case kSecTranspose: same = s.transpose == first.transpose; break;
                default: same = s.mutes == first.mutes; break;
            }
        }
        if (same)
            for (int i = 0; i < p.chain_len; i++) p.section[i].set = uint8_t(p.section[i].set & ~bit);
    }
    p.chain_on = 1;
    chain_pos_ = p.chain_len - 1;   // the take's last slot plays: the song goes on from its top
    chain_rep_left_ = 0;
    slot_start_ = song_step_;
    slot_steps_ = 0;
    ChainState after;
    chain_state_get(p, after);
    undo_->begin_group(UndoLabel::Chain);
    undo_->push_chain(arr_before_, after);
    // Append only new targets. Existing hand-edited song lines are never replaced.
    for (const auto& line : stage_.take.lane) {
        if (!line.used() || !line.n) continue;
        const int target = line.target1 - 1;
        if (auto_find(p.song_auto, target)) continue;
        if (auto_lane_put(p.song_auto, target, line))
            undo_->push_auto(target, AutoLane{}, line);
    }
    undo_->mark_chain(frame_);
    edited_ = true;
    ++edit_seq_;
    toast("ARR REC: %d slot%s written", p.chain_len, p.chain_len == 1 ? "" : "s");
}

void Engine::build_view_hand(EngineView& v) {
    v.hand_set = uint8_t(hand_set_ | (hand_mutes_ ? kSecMutes : 0));
    v.hand_mutes = hand_mutes_;
    uint8_t f = 0;
    if (song_hold_) f |= kSongFlagHold;
    if (chain_jump_ >= 0 && chain_jump_line_) f |= kSongFlagNext;
    if (song_back_pending_) f |= kSongFlagBack;
    if (arr_state_ == 1) f |= kSongFlagArmed;
    if (arr_state_ == 2) f |= kSongFlagTaking;
    if (ramp_on_) f |= kSongFlagRamp;
    v.song_flags = f;
    build_view_auto(v);   // SQ14: the lines, AUTO REC
    v.arr_slots = uint8_t(arr_state_ == 2 ? live_->chain_len : 0);
}

void Engine::section_command(const Command& c) {
    Project& p = *live_;
    const int slot = c.a;
    if (slot < 0 || slot >= p.chain_len) return;
    ChainState before;
    chain_state_get(p, before);
    Section& s = p.section[slot];
    switch (c.type) {
        case Cmd::SectionSet: {
            if (c.param < 0 || c.param >= kSectionFields) return;
            const SectionField f = SectionField(c.param);
            const int keep = section_field_keep(f);
            int v = int(c.b);
            if (c.step == 1) {   // a turn; from KEEP it starts at the state now
                const int cur = section_field_value(s, f);
                if (f != SectionField::Repeats && f != SectionField::Ramp && cur == keep) {
                    if (c.b <= 0) return;
                    Section now{};
                    section_capture(now);
                    v = section_field_value(now, f);
                } else {
                    v = cur + int(c.b);
                }
            }
            if (f == SectionField::Mutes && v > keep) {   // MUTES: the mutes as they are now
                Section now{};
                section_capture(now);
                s.mutes = now.mutes;
            }
            section_field_assign(s, f, v);
            break;
        }
        case Cmd::SectionCapture: {
            const uint8_t reps = s.repeats;
            section_capture(s);
            s.repeats = reps;
            break;
        }
        case Cmd::SectionClear: section_default(s); break;
        default: return;
    }
    ChainState after;
    chain_state_get(p, after);
    if (std::memcmp(&before, &after, sizeof before) == 0) return;
    if (c.type != Cmd::SectionSet || !undo_->merge_chain(after, frame_, kSectionGesture)) {
        undo_->begin_group(UndoLabel::Section);
        undo_->push_chain(before, after);
        undo_->mark_chain(frame_);
    }
    if (slot == chain_pos_ && c.type == Cmd::SectionSet && c.param == int(SectionField::Repeats)) {
        // the slot playing: its plays still to come follow the new count
        const int done = section_repeats(before.sections[slot]) - 1 - chain_rep_left_;
        const int left = section_repeats(s) - 1 - done;
        chain_rep_left_ = left > 0 ? left : 0;
    }
    char text[16];
    if (c.type == Cmd::SectionSet) {
        const SectionField f = SectionField(c.param);
        section_field_text(s, f, text, sizeof text);
        toast("Section %d %s %s", slot + 1, section_field_name(f), text);
    } else {
        toast(c.type == Cmd::SectionCapture ? "Section %d: the state now" : "Section %d: plain slot", slot + 1);
    }
}

// --- the view ------------------------------------------------------------------------------------

void Engine::build_view_song(EngineView& v) {
    const Project& p = *live_;
    v.kit_live = uint8_t(p.kit_live % kKits);
    v.kits_used = kits_used_mask(p);
    std::memcpy(v.bank_kit, p.bank_kit, sizeof v.bank_kit);
    v.chain_rep_left = uint8_t(chain_pos_ >= 0 && chain_rep_left_ > 0 ? (chain_rep_left_ > 255 ? 255 : chain_rep_left_) : 0);
    std::memcpy(v.section, p.section, sizeof v.section);
}

}  // namespace kern
