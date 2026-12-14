// KERN: the sequencer extras (docs/concept/41-sequencer-extras.md): EUCLID and COPY RANGE (SQ5,
// SQ8: pattern edits, one undo step each), the MOD slots' settings (SQ6), MUTE STATES, VARISPEED
// and LIVE RND (SQ9), and TEMPO RAMP (LV24). The lock random range and glide (SQ5) are in
// perform.cpp beside the locks, the MOD waves in engine.cpp's resolve_track.
#include <cmath>
#include <cstring>

#include "../core/euclid.hpp"
#include "engine.hpp"

namespace kern {

namespace {
int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
}  // namespace

void Engine::seq_extras_command(const Command& c) {
    Project& p = *live_;
    const int t = c.track;
    switch (c.type) {
        case Cmd::Euclid: {
            if (t >= p.track_count) return;
            TrackPattern& tp = tp_scratch_;
            track_get(p, edit_pat(t), t, tp);
            const TrackPattern before = tp;
            const int len = tp.length < 1 ? 1 : tp.length;
            const int n = c.b <= 0 ? len : clampi(c.b, 1, len);
            const int hits = clampi(c.a, 0, n);
            const bool add = c.step == 1;
            for (int i = 0; i < n; i++) {
                Step& s = tp.steps[i];
                if (euclid_hit(i, hits, n, c.param)) {
                    if (!s.trig()) {
                        const uint8_t keep = uint8_t(s.flags & ~(kStepTrig | kStepSlide | kStepAccent));   // glide and LOCK RND stay
                        step_make_trig(p, t, s);
                        s.flags = uint8_t(s.flags | keep);
                    }
                } else if (!add && s.trig()) {   // off the rhythm: the trig goes, a lock step's locks stay
                    Step k{};
                    k.nlocks = s.nlocks;
                    for (int l = 0; l < s.nlocks; l++) k.locks[l] = s.locks[l];
                    if (s.nlocks > 0) k.flags = uint8_t(s.flags & ~(kStepTrig | kStepSlide | kStepAccent));
                    s = k;
                }
            }
            if (std::memcmp(&before, &tp, sizeof tp) == 0) {
                toast("Euclid %d of %d: no change", hits, n);
                return;
            }
            if (!track_put(p, edit_pat(t), t, tp)) pool_full_toast();
            track_get(p, edit_pat(t), t, tp);   // what the pool held
            undo_->begin_group(UndoLabel::CopyTrack);
            undo_->push_track_pattern(edit_pat(t), t, before, tp);
            used_dirty_ = true;
            edited_ = true;
            ++edit_seq_;
            toast("Euclid %d of %d: UNDO takes it back", hits, n);
            return;
        }
        case Cmd::CopyRange: {
            const int dt = c.param < 0 ? t : c.param;
            if (t >= p.track_count || dt >= p.track_count) return;
            const int count = clampi(c.a, 1, kTrackSteps);
            const int from = c.step, to = copy_range_dst(c.b);
            const int semis = copy_range_transpose(c.b), nudge = copy_range_nudge(c.b);
            if (from >= kTrackSteps || to >= kTrackSteps) return;
            TrackPattern src{};
            track_get(p, edit_pat(t), t, src);
            TrackPattern& tp = tp_scratch_;
            track_get(p, edit_pat(dt), dt, tp);
            const TrackPattern before = tp;
            const int src_len = src.length < 1 ? 1 : src.length, dst_len = tp.length < 1 ? 1 : tp.length;
            for (int i = 0; i < count; i++) {
                const int sj = from + i, dj = to + i;
                if (sj >= src_len || dj >= dst_len) break;   // past either track's end
                Step x = src.steps[sj];
                if (x.trig()) {
                    x.note = uint8_t(clampi(int(x.note) + semis, 0, 127));
                    x.micro = int8_t(clampi(int(x.micro) + nudge, -23, 23));
                }
                tp.steps[dj] = x;
            }
            if (std::memcmp(&before, &tp, sizeof tp) == 0) {
                toast("Copy range: nothing to change");
                return;
            }
            if (!track_put(p, edit_pat(dt), dt, tp)) pool_full_toast();
            track_get(p, edit_pat(dt), dt, tp);
            undo_->begin_group(UndoLabel::CopyTrack);
            undo_->push_track_pattern(edit_pat(dt), dt, before, tp);
            used_dirty_ = true;
            edited_ = true;
            ++edit_seq_;
            toast("Copied %d steps%s: UNDO takes it back", count, semis ? " (transposed)" : "");
            return;
        }
        case Cmd::ModSet: {
            const int slot = (c.param >> 3) & 1, f = c.param & 7;
            if (t >= p.track_count || f >= int(ModField::Count) || !mod_field_exists(slot, ModField(f))) return;
            Mod& m = p.tracks[t].mod[slot];
            const Mod before = m;
            mod_field_assign(m, ModField(f), c.b == 1 ? mod_field_value(m, ModField(f)) + c.a : c.a);
            if (m == before) return;
            edited_ = true;
            ++edit_seq_;
            return;
        }
        case Cmd::MuteState: mute_state_command(c); return;
        case Cmd::Lock: lock_command(c); return;
        case Cmd::TempoRamp: {
            if (c.a <= 0 || !(c.f >= 30.0f)) {   // 0 bars (or NaN): stop where it is
                if (tramp_on_) toast("Tempo ramp stopped at %.1f", double(p.bpm));
                tempo_ramp_stop();
                return;
            }
            const float to = c.f > 300.0f ? 300.0f : c.f;
            if (to == p.bpm) {
                tempo_ramp_stop();
                return;
            }
            tramp_from_ = p.bpm;
            tramp_to_ = to;
            tramp_set_ = p.bpm;
            tramp_done_ = 0.0;
            tramp_total_ = double(c.a > 64 ? 64 : c.a) * bar_ticks();
            tramp_on_ = true;
            undo_->push_tempo(tramp_from_, tramp_to_, frame_, 0);
            hand_take(kSecTempo);   // WM3: a tempo the hand moved is the hand's
            edited_ = true;
            ++edit_seq_;
            toast("Tempo %.0f > %.0f over %d bars", double(tramp_from_), double(to), int(tramp_total_ / bar_ticks() + 0.5));
            return;
        }
        case Cmd::VariSpeed: {
            const int cur = vari_;
            int v = c.a == 2 ? 0 : (c.a == 1 ? cur + int(c.b) : int(c.b));
            vari_ = clampi(v, -kVariSpeedMax, kVariSpeedMax);
            vari_apply();
            return;
        }
        case Cmd::LiveRnd: {
            const int n = clampi(c.a, 0, kLiveRndMax);
            for (int i = 0; i < p.track_count; i++) {
                if (t != 255 && i != t) continue;
                if (n > 0) {
                    live_seed_[i] = uint32_t(rand());   // each arming is its own order
                    live_rnd_[i] = uint8_t(n);
                } else {
                    live_rnd_[i] = 0;
                }
            }
            return;
        }
        default: return;
    }
}

// The tempo ramp: LV24. Counted in ticks of the song, so it runs while playing and waits while
// stopped; a tempo set by hand or by UNDO (the project's tempo is not what the ramp last wrote)
// ends it, and so does following an external clock.
void Engine::tempo_ramp_tick(int frames) {
    if (!tramp_on_) return;
    Project& p = *live_;
    if (p.bpm != tramp_set_ || ((clk_mode_ & kClockFollow) && clock_arriving())) {
        tramp_on_ = false;
        return;
    }
    if (!playing_) return;
    tramp_done_ += double(frames) / double(tick_frames());
    const double u = tramp_done_ >= tramp_total_ ? 1.0 : tramp_done_ / tramp_total_;
    p.bpm = u >= 1.0 ? tramp_to_ : float(double(tramp_from_) + double(tramp_to_ - tramp_from_) * u);
    tramp_set_ = p.bpm;
    if (u >= 1.0) tramp_on_ = false;
}

void Engine::tempo_ramp_stop() { tramp_on_ = false; }

// VARISPEED: the tempo times 2^(v / 120) (tempo() reads the ratio) and every voice's pitch by
// v / 10 semitones (resolve loop: set_pitch_mod). Exactly 1 and 0 at rest.
void Engine::vari_apply() {
    vari_ratio_ = vari_ == 0 ? 1.0f : std::exp2(float(vari_) * (1.0f / 120.0f));
}

void Engine::seq_extras_reset() {
    vari_ = 0;
    vari_apply();
    std::memset(live_rnd_, 0, sizeof live_rnd_);
    tramp_on_ = false;
}

// MUTE STATES: store the mutes and solos as they are (a pending flip is not counted), recall them
// as queued flips at the project's launch quantize, clear a slot.
// LOCK (SQ9a): the sound of every track, machine and capturable knobs as a scene captures them,
// stashed in scene 8; with the stash full, the heard sound and the stash trade places. The sound
// the player hears is the tracks' own (a crossfader scene that overrides a knob keeps its say).
// Not restored: voice bytes of a machine kept, the inserts, VOLUME and PAN (as a scene).
void Engine::lock_command(const Command& c) {
    Project& p = *live_;
    const int sc = kLockScene;
    if (p.scene_ab[0] == sc || p.scene_ab[1] == sc) {
        toast("LOCK keeps its sound in scene 8: put another scene at A and B");
        return;
    }
    Scene& s = p.scenes[sc];
    if (c.a == 1) {
        if (scene_used(p, sc)) {
            scene_clear(sc);
            edited_ = true;
            ++edit_seq_;
            toast("LOCK cleared");
        }
        return;
    }
    if (!scene_used(p, sc)) {
        scene_capture(sc);   // its own undo step and toast
        edited_ = true;
        ++edit_seq_;
        toast("LOCK: sound kept. LOCK again swaps");
        return;
    }
    undo_->begin_group(UndoLabel::SceneCapture);
    for (int t = 0; t < p.track_count; t++) {
        Track& tr = p.tracks[t];
        SceneTrack st, now;   // the stash, and the sound now (what scene_capture would store)
        scene_track_read(s, t, st);
        std::memcpy(&now, &st, sizeof now);
        now.machine = uint8_t(int(tr.machine) + 1);
        for (int i = 0; i < kTrackParams; i++) {
            if (!param_capturable(i)) continue;
            now.mask |= 1u << i;
            now.value[i] = tr.params[i];
        }
        scene_capture_fx(p, t, now, [&](int a) { return track_value(p, t, a); });   // FX4b: the inserts' bytes
        if (st.machine == 0) continue;   // this track was not there when the sound was kept
        SoundState before, after;
        sound_capture(tr, before);
        const MachineId to = MachineId(st.machine - 1);
        const bool moved = to != MachineId(tr.machine);
        if (moved) track_set_machine(tr, to);
        for (int i = 0; i < kTrackParams; i++)
            if (param_capturable(i) && ((st.mask >> i) & 1u)) tr.params[i] = st.value[i];
        for (int k = 0; k < kTrackInserts; k++)   // FX4b: the stash's insert bytes where the slot still holds that type
            for (int f = 0; f < kFxFields; f++)
                if (((st.fx_mask >> (k * kFxFields + f)) & 1u) && st.fx_type[k] == tr.fx[k].type && fx_field_live(tr.fx[k], f))
                    fx_field_byte(tr.fx[k], f) = st.fx_val[k * kFxFields + f];
        sound_capture(tr, after);
        if (std::memcmp(&before, &after, sizeof before) != 0) undo_->push_sound(t, before, after);
        if (moved) apply_machine(t);
        SceneTrack prev = st;   // the stash is what was heard until now
        if (std::memcmp(&prev, &now, sizeof prev) != 0) {
            undo_->push_scene_track(sc, t, prev, now);
            scene_track_write(s, t, now);
        }
    }
    resolve_dirty();
    edited_ = true;
    ++edit_seq_;
    toast("LOCK: sound swapped. LOCK again swaps back");
}

void Engine::mute_state_command(const Command& c) {
    Project& p = *live_;
    const int slot = c.a;
    if (slot < 0 || slot >= kMuteStates) return;
    if (c.b == 0) {
        uint64_t m = 0, s = 0;
        for (int t = 0; t < p.track_count; t++) {
            if (p.tracks[t].mute) m |= 1ull << t;
            if (p.tracks[t].solo) s |= 1ull << t;
        }
        p.mute_state[slot][0] = m;
        p.mute_state[slot][1] = s;
        p.mute_state_set = uint8_t(p.mute_state_set | (1u << slot));
        edited_ = true;
        ++edit_seq_;
        toast("Mute state %d stored", slot + 1);
    } else if (c.b == 2) {
        if (!((p.mute_state_set >> slot) & 1u)) return;
        p.mute_state_set = uint8_t(p.mute_state_set & ~(1u << slot));
        p.mute_state[slot][0] = p.mute_state[slot][1] = 0;
        edited_ = true;
        ++edit_seq_;
        toast("Mute state %d cleared", slot + 1);
    } else {
        if (!((p.mute_state_set >> slot) & 1u)) {
            toast("Mute state %d is empty", slot + 1);
            return;
        }
        const uint64_t m = p.mute_state[slot][0], s = p.mute_state[slot][1];
        const int lq = int(p.launch_quantize);
        for (int t = 0; t < p.track_count; t++) {
            const bool wm = (m >> t) & 1u, ws = (s >> t) & 1u;
            // queue_flip makes the track's mute the hand's (WM3): only the tracks that change, or
            // have a flip waiting that the state cancels.
            if (bool(p.tracks[t].mute) != wm || ((pend_mute_ >> t) & 1u)) queue_flip(false, t, wm, lq);
            if (bool(p.tracks[t].solo) != ws || ((pend_solo_ >> t) & 1u)) queue_flip(true, t, ws, lq);
        }
        toast("Mute state %d", slot + 1);
    }
}

}  // namespace kern
