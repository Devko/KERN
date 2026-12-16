// KERN: live recording on the audio thread (03 §3, 08 §4): keys, pads and the ARP write trigs with
// velocity, gate and micro-timing; Q-Link moves become parameter locks on the steps the playhead
// passes (motion recording); DELETE + key erases a note as the playhead passes; REC clears the
// armed track for one cycle, then overdubs. No allocation: every table here is fixed size.
//
// Placement: a key's moment is the block start its NoteOn is handled at, which is also the frame
// it starts to sound at, so what is recorded is what was heard. That moment, in ticks of the
// pattern cycle, goes to the nearest step (swing included); the rest is the step's micro-timing,
// rounded to the tick (96 PPQN: the finest the Step stores), to 1/32 or to nothing by the record
// quantize setting.
//
// Not recorded, on purpose: beat repeat and retrigs played live. Beat repeat loops the master
// output (a sound effect after the mix, with no notes in it), and a retrig is a property of a
// step that already exists; writing either as steps would turn a momentary gesture into pattern
// content that then plays twice (the source steps still play). They stay performance moves, like
// FILL and the crossfader.
//
// Record To (rec_to_): keys, DELETE + key, REC's replace cycle and motion recording go to one
// track, the selected one by default or the one Record To names, whatever is selected meanwhile.
// The surface map sends the keys there while armed; here, Q-Link moves on any other track are
// plain edits, not motion. Record length (Project::rec_length): after that many bars of 16 steps,
// counted from the first grid line of the pass, the pass ends (punch-out) and the transport keeps
// playing what was recorded. Chosen over looping into overdub: on stage a take that ends by itself
// frees the hands, and nothing more is written into the pattern by keys played afterwards.
//
// Undo: one pass (arm to disarm or STOP) is one undo group. Each (pattern, track) the pass writes
// gets one TrackPat record with the BEFORE of its first write; every later write refreshes its
// AFTER. An edit made by hand during a pass is its own undo step; writes after it open a new group.
#include <cmath>
#include <cstring>

#include "../core/machines.hpp"
#include "../core/scales.hpp"
#include "engine.hpp"
#include <algorithm>
#include "track_rt.hpp"

namespace kern {

namespace {
// A Q-Link that is not touched (an encoder without touch, or kern-ui) stops motion recording
// this long after its last move; a touched one records until it is let go.
constexpr double kMotionHoldS = 0.25;

float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN comes out 0 (as core/params)

// The length index nearest to `steps` (by ratio: 0.3 steps is nearer 0.25 than 0.5).
int length_index(double steps) {
    if (steps < 0.01) steps = 0.01;
    int best = kDefaultLengthIndex;
    double bd = 1e9;
    for (int i = 0; i < kLengths; i++) {
        const float l = length_steps(i);
        if (l <= 0.0f) continue;
        const double d = std::fabs(std::log(double(l) / steps));
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}
}  // namespace

void Engine::rec_reset() {
    recording_ = false;
    rec_mode_ = 0;
    rec_to_ = -1;   // a session setting: a project that loads records into its selected track
    rec_end_pass();
}

int Engine::rec_target() const {
    const Project& p = *live_;
    if (rec_to_ >= 0 && rec_to_ < p.track_count) return rec_to_;
    return p.selected < p.track_count ? p.selected : 0;
}

// At each grid line while recording with a length: the step about to fire is recorded, or, with
// none left, the pass ends here.
void Engine::rec_length_step() {
    if (rec_len_left_ > 0) {
        rec_len_left_--;
        return;
    }
    rec_arm(false, 0);
    toast("Recorded %s", rec_length_name(live_->rec_length));
}

void Engine::rec_end_pass() {
    rec_group_ = 0;
    rec_replace_left_ = 0;
    rec_track_ = -1;
    rec_replace_pattern_ = -1;
    nmotion_ = 0;
    motion_touch_ = 0;
    rec_nerase_ = 0;
    rec_nopen_ = 0;
    rec_preskip_ = 0;
    rec_len_left_ = -1;
    capture_end_pass();   // the motion lanes being recorded (capture.cpp)
}

void Engine::rec_check_replace() {
    if (rec_mode_ != 1) return;
    const int track = rec_target();
    if (track != rec_track_ || edit_pat(track) != rec_replace_pattern_ || clip_ref_[track] == kClipRefStopped) {
        rec_mode_ = 2;
        rec_replace_left_ = 0;
    }
}

void Engine::rec_arm(bool on, int replace) {
    Project& p = *live_;
    if (!on) {
        recording_ = false;
        rec_mode_ = 0;
        countin_on_ = false;
        rec_end_pass();
        return;
    }
    const uint8_t mode = replace ? 1 : 2;
    const int sel = rec_target();
    const int len = track_slot(p, edit_pat(sel), sel).length;
    if (recording_) {   // the other record button: same pass, other mode
        if (mode == 1 && rec_mode_ != 1) {
            rec_track_ = sel;
            rec_replace_pattern_ = edit_pat(sel);
            rec_replace_left_ = len;
        }
        if (mode == 2) rec_replace_left_ = 0;
        rec_mode_ = mode;
        return;
    }
    recording_ = true;
    rec_mode_ = mode;
    rec_end_pass();
    std::memset(rec_written_, 0, sizeof rec_written_);
    for (int i = 0; i < kMaxTracks; i++) rec_written_pat_[i] = -1;   // CL2: each track's clip, taken at its first write
    rec_notes_ = 0;
    rec_last_step_ = 255;
    rec_track_ = sel;
    rec_replace_pattern_ = edit_pat(sel);
    rec_replace_left_ = mode == 1 ? len : 0;
    rec_len_left_ = p.rec_length ? bar16() * int(p.rec_length) : -1;
    if (!playing_ && p.count_in > 0 && !countin_on_) {
        // Count-in: clicks for count_in bars, then the transport starts from the top.
        countin_on_ = true;
        countin_left_ = meter_num_clamp(p.meter_num) * p.count_in;   // a click a beat (SQ13: 4 in 4/4)
        countin_wait_ = 0.0;
    }
}

void Engine::rec_command(const Command& c) {
    Project& p = *live_;
    const int t = c.track < p.track_count ? c.track : -1;
    switch (c.type) {
        case Cmd::SetRecQuantize:
            p.rec_quantize = uint8_t(c.a >= 0 && c.a <= 2 ? c.a : 1);
            toast("Record quantize: %s", p.rec_quantize == 0 ? "off" : (p.rec_quantize == 1 ? "1/16" : "1/32"));
            break;
        case Cmd::SetRecordTo: {
            const int to = c.a >= 0 && c.a < p.track_count ? c.a : -1;
            if (to == rec_to_) break;
            const int before = rec_target();
            rec_to_ = to;
            if (rec_target() != before) {   // motion recording on the old target ends
                nmotion_ = 0;
                motion_touch_ = 0;
            }
            if (to < 0) toast("Record to: selected track");
            else toast("Record to: %d %s", to + 1, track_shown(p, to).s);
            break;
        }
        case Cmd::SetRecLength:
            p.rec_length = kRecLengthBars[rec_length_index(c.a)];
            // While recording the new length counts from here; OFF records on until REC or STOP.
            if (recording_) rec_len_left_ = p.rec_length ? bar16() * int(p.rec_length) : -1;
            toast("Record length: %s", rec_length_name(p.rec_length));
            break;
        case Cmd::MotionTouch: {
            if (t < 0 || c.param < 0 || c.param >= kAddrs) break;
            if (c.a != 0 && t != rec_target()) break;   // not the Record To track: no motion there
            if (motion_track_ != t) {
                nmotion_ = 0;
                motion_touch_ = 0;
                motion_track_ = t;
            }
            const uint64_t bit = 1ull << c.param;
            int i = 0;
            if (c.a == 0) {   // let go: that knob's motion (or erase) ends at once
                motion_touch_ &= ~bit;
                for (int k = 0; k < nmotion_; k++)
                    if (motion_[k].param != c.param) motion_[i++] = motion_[k];
                nmotion_ = i;
                break;
            }
            motion_touch_ |= bit;
            for (int k = 0; k < nmotion_; k++)
                if (motion_[k].param == c.param) motion_[k].touched = 1;
            if (c.a == 2 && recording_) {
                for (int k = 0; k < nmotion_; k++)
                    if (motion_[k].param == c.param) motion_[k].erase = 1;
                bool have = false;
                for (int k = 0; k < nmotion_; k++) have = have || motion_[k].param == c.param;
                if (!have && nmotion_ < kMotion) motion_[nmotion_++] = Motion{int8_t(c.param), 1, 1, 0.0f, frame_};
            }
            break;
        }
        case Cmd::RecErase: {
            if (t < 0) break;
            const int16_t note = int16_t(c.a < 0 ? -1 : (c.a > 127 ? 127 : c.a));
            if (c.b != 0) {
                if (!recording_ || rec_nerase_ >= kRecErase) break;
                rec_erase_[rec_nerase_++] = RecErase{uint8_t(t), note};
            } else {
                for (int k = 0; k < rec_nerase_; ++k) {
                    if (rec_erase_[k].track != t || rec_erase_[k].note != note) continue;
                    for (int i = k + 1; i < rec_nerase_; ++i) rec_erase_[i - 1] = rec_erase_[i];
                    --rec_nerase_;
                    break;
                }
            }
            break;
        }
        default: break;
    }
}

// Per block: motion recording ends for knobs let go, and with the transport or the arm.
void Engine::rec_tick() {
    if (nmotion_ == 0) return;
    if (!recording_ || !playing_) {
        nmotion_ = 0;
        return;
    }
    const uint64_t hold = uint64_t(kMotionHoldS * double(rate_));
    int i = 0;
    for (int k = 0; k < nmotion_; k++) {
        const Motion& m = motion_[k];
        if (m.erase || m.touched || frame_ - m.last < hold) motion_[i++] = m;
    }
    nmotion_ = i;
}

// The step a moment `pos` (ticks of the current pattern cycle; may lie a little before 0 or past
// the end) records to, and its micro-timing.
Engine::RecPlace Engine::rec_place(int t, double pos) const {
    const Project& p = *live_;
    const int L = master_length();
    // SQ11: the track's own swing (its share of the playing pattern's, on its grid) moves the lines.
    const double depth = track_swing_depth(t);
    const int sg = p.patterns[p.pattern].swing_grid;
    auto grid = [&](int k) {
        if (k >= L) return double(L) * 24.0 + double(k - L) * 24.0 + swing_offset(double(k - L) * 24.0, depth, sg);
        return double(k) * 24.0 + swing_offset(double(k) * 24.0, depth, sg);
    };
    int k = int(std::floor(pos / 24.0));
    int best = k;
    double bd = 1e18;
    for (int c = k - 1; c <= k + 1; c++) {
        const double d = std::fabs(pos - grid(c));
        if (d < bd) {
            bd = d;
            best = c;
        }
    }
    k = best;
    // Past the cycle's end is the next cycle's first step, unless another pattern starts there.
    if (k >= L && boundary_target(nullptr) >= 0) k = L - 1;
    if (k > L) k = L;
    if (k < 0) k = 0;
    const double off = pos - grid(k);
    int micro = 0;
    if (p.rec_quantize == 0) micro = int(std::lround(off));
    else if (p.rec_quantize == 2) micro = int(std::lround(off / 12.0)) * 12;
    micro = micro < -23 ? -23 : (micro > 23 ? 23 : micro);
    RecPlace rp;
    rp.k = k;
    rp.micro = micro;
    rp.fired = k < next_step_;
    const TrackSlot& ts = track_slot(p, edit_pat(t), t);
    const int len = ts.length < 1 ? 1 : ts.length;
    const int sp = ts.speed < kSpeeds ? ts.speed : kSpeedX1;
    // CL2: a clip off the playing pattern's row counts its steps from where it began (fire_step).
    const int64_t cs0 = int64_t(cycle_step_) - int64_t(next_step_) - (clip_ref_[t] != 0 && clip_ref_[t] != kClipRefStopped ? int64_t(clip_t0_[t]) : 0);   // the sixteenth count at the cycle's top
    if (sp == kSpeedX1) {
        const int64_t cs = cs0 + int64_t(k);
        rp.track_step = track_play_step(len, ts.mode, uint64_t(cs < 0 ? 0 : cs), t);
        return rp;
    }
    // SQ4: the nearest of the track's own step lines (2X: every half sixteenth; 1/2X, 1/4X: every
    // second or fourth, on the global count as the sequencer plays them). SQ11: the micro-timing is
    // from the line as swing moves it, where the sequencer plays it.
    const double per = double(speed_per16(sp)) / double(speed_div(sp));   // track steps a sixteenth
    int64_t g = int64_t(std::llround((pos / 24.0 + double(cs0)) * per));
    auto line = [&](int64_t gg) { return (double(gg) / per - double(cs0)) * 24.0; };   // cycle ticks
    if (line(g) >= double(L) * 24.0 && boundary_target(nullptr) >= 0) g--;   // another pattern starts there
    if (g < 0) g = 0;
    const double at = line(g) + swing_offset(line(g), depth, sg);
    const int lim = sp == kSpeedX2 ? 11 : 23;
    const double moff = pos - at;
    int mi = 0;
    if (p.rec_quantize == 0) mi = int(std::lround(moff));
    else if (p.rec_quantize == 2 && sp != kSpeedX2) mi = int(std::lround(moff / 12.0)) * 12;
    rp.micro = mi < -lim ? -lim : (mi > lim ? lim : mi);
    rp.k = int(std::floor(line(g) / 24.0));   // the master line that plays it (straight)
    rp.fired = rp.k < next_step_;
    rp.track_step = track_play_step(len, ts.mode, uint64_t(g), t);
    return rp;
}

// The note a step stores for a key played now: playback adds the track's TRANSPOSE, a key does not.
int Engine::rec_stored_note(int t, int played) const {
    const Project& p = *live_;
    const MachineId m = MachineId(p.tracks[t].machine);
    const int transpose = param_index(param_def(m, kPTranspose), scene_morph(p, t, kPTranspose, xfade_)) - 24;
    const int n = played - transpose;
    return n < 0 ? 0 : (n > 127 ? 127 : n);
}

// NOTE's drum layout (LV31): a pad plays its track's own note, the one a new trig gets
// (step_make_trig: the NOTE parameter) with the track's TRANSPOSE parameter on top, so a hit sounds
// as the track's trigs do; rec_stored_note takes the TRANSPOSE off again when it is recorded.
// WM1: with the project IN KEY (or CLOSE), a melodic track's column (BASS, SYNTH, POLY: a pitch,
// not a drum's tuning or a sample's slice) plays that note moved down into the key when it is
// outside it, so a bass or stab hit lands in the song's key; FREE plays the note as it is.
int Engine::pad_note(int t) const {
    const Project& p = *live_;
    const MachineId m = MachineId(p.tracks[t].machine);
    const int note = param_index(param_def(m, kPNote), scene_morph(p, t, kPNote, xfade_));
    const int transpose = param_index(param_def(m, kPTranspose), scene_morph(p, t, kPTranspose, xfade_)) - 24;
    int n = note + transpose;
    const MachineCategory c = machine_desc(m).category;
    if (key_in(p.key_follow) && p.key_scale != kScaleChromatic &&
        (c == MachineCategory::Bass || c == MachineCategory::Synth || c == MachineCategory::Poly))
        n -= key_degree(p.key_root, p.key_scale, n).offset;
    return n < 0 ? 0 : (n > 127 ? 127 : n);
}

void Engine::rec_touch(int t) {
    Project& p = *live_;
    rec_group_open();   // capture.cpp
    if (undo_->group_track_pattern(rec_group_, edit_pat(t), t) == nullptr) {
        TrackPattern& tp = tp_scratch_;
        track_get(p, edit_pat(t), t, tp);
        undo_->push_track_pattern(edit_pat(t), t, tp, tp);
    }
}

void Engine::rec_commit(int t) {
    Project& p = *live_;
    UndoRec* r = undo_->group_track_pattern(rec_group_, edit_pat(t), t);
    if (r != nullptr) track_get(p, edit_pat(t), t, r->tp.after);
    used_dirty_ = true;
    edited_ = true;   // autosave, and the project shows unsaved changes
    ++edit_seq_;
}

void Engine::rec_mark(int t, int s) {
    if (rec_written_pat_[t] != edit_pat(t)) {   // CL2: the track's clip changed under the pass
        rec_written_[t] = 0;
        rec_written_pat_[t] = int16_t(edit_pat(t));
    }
    rec_written_[t] |= 1ull << s;
    if (t == rec_target()) rec_last_step_ = uint8_t(s);
    rec_seq_++;
}

int Engine::rec_write(int t, uint8_t note, uint8_t velocity, double pos, bool sounding, int length) {
    Project& p = *live_;
    RecPlace rp = rec_place(t, pos);
    if (!playing_) {   // the count-in's last half step: the first step, and not again at the start
        rp.k = 0;
        rp.track_step = 0;
        rp.fired = true;
        rec_preskip_ |= 1ull << t;
    }
    const int s = rp.track_step;
    rec_touch(t);
    Step& st = step_at(p, edit_pat(t), t, s);
    if (&st == &p.pool.sink) {   // the step pool is full: the note is not recorded
        pool_full_toast();
        return s;
    }
    // SQ16: notes struck together (within kChordMs of the last one, on the same step) are one chord;
    // anything else replaces what the step held, as before.
    const int stored = rec_stored_note(t, note);
    const bool together = st.trig() && rec_chord_step_[t] == s + 1 && rec_chord_pat_[t] == edit_pat(t) &&
                          frame_ - rec_chord_frame_[t] < uint64_t(kChordMs * 0.001f * rate_);
    rec_chord_step_[t] = int16_t(s + 1);
    rec_chord_pat_[t] = int16_t(edit_pat(t));
    rec_chord_frame_[t] = frame_;
    if (together) {   // the first note's velocity, micro-timing and length stand; a sixth note is dropped
        step_chord_edit(st, stored, 1);
        rec_commit(t);
        rec_mark(t, s);
        if (rec_notes_ < 65535) rec_notes_++;
        if (sounding && !rp.fired) tr_[t].skip_step = s;
        return s;
    }
    if (!st.trig()) step_make_trig(p, t, st);
    step_set_notes(st, &stored, 1);   // one note: a chord the step held goes
    st.velocity = velocity < 1 ? 1 : (velocity > 127 ? 127 : velocity);
    st.micro = int8_t(rp.micro);
    if (length >= 0) st.length = uint8_t(length);
    // A Q-Link moving now locks the new trig too.
    if (t == motion_track_)
        for (int k = 0; k < nmotion_; k++)
            if (!motion_[k].erase) step_set_lock(st, motion_[k].param, motion_[k].value);
    rec_commit(t);
    rec_mark(t, s);
    if (rec_notes_ < 65535) rec_notes_++;
    // Sounding already (a key, an arp note): the step must not play it again when it comes.
    if (sounding && !rp.fired) tr_[t].skip_step = s;
    return s;
}

void Engine::rec_note_on(int t, uint8_t note, uint8_t velocity) {
    if (!recording_) return;
    double pos;
    if (playing_) {
        pos = tick_;
    } else if (countin_on_ && countin_left_ == 0 && countin_wait_ <= 12.0 * double(tick_frames())) {
        pos = -countin_wait_ / double(tick_frames());
    } else {
        return;
    }
    const int s = rec_write(t, note, velocity, pos, true, -1);
    // Remember the key for its gate.
    if (rec_nopen_ >= kRecOpen) {
        for (int k = 0; k + 1 < rec_nopen_; k++) rec_open_[k] = rec_open_[k + 1];
        rec_nopen_--;
    }
    rec_open_[rec_nopen_++] = RecOpen{uint8_t(t), note, uint8_t(edit_pat(t)), uint8_t(s), double(frame_)};
}

void Engine::rec_note_off(int t, uint8_t note) {
    Project& p = *live_;
    for (int k = 0; k < rec_nopen_; k++) {
        const RecOpen o = rec_open_[k];
        if (o.track != t || o.note != note) continue;
        for (int i = k; i + 1 < rec_nopen_; i++) rec_open_[i] = rec_open_[i + 1];
        rec_nopen_--;
        if (o.pattern != edit_pat(t)) return;
        const Step& cur = step_get(p, edit_pat(t), t, o.step);
        if (!cur.trig() || !step_has_note(cur, rec_stored_note(t, note))) return;   // erased or played over since
        // The held length in the track's own steps (SQ4: a 1/4X step is a beat).
        const int sp = track_slot(p, edit_pat(t), t).speed;
        const double steps = (double(frame_) - o.start) / double(step_frames()) * 24.0 / double(speed_ticks(sp < kSpeeds ? sp : 0));
        const int li = length_index(steps);
        if (cur.length == li) return;
        rec_touch(t);
        step_at(p, edit_pat(t), t, o.step).length = uint8_t(li);   // a trig: its page is there
        rec_commit(t);
        return;
    }
}

void Engine::rec_arp_note(int t, uint8_t note, uint8_t velocity, double pos, uint32_t gate) {
    rec_write(t, note, velocity, pos, true, length_index(double(gate) / double(step_frames())));
}

// At step `ts` of track t, before it plays: REC's clearing, DELETE + key, motion locks.
void Engine::rec_pass_step(int t, int ts) {
    const bool rep = rec_mode_ == 1 && t == rec_track_ && rec_replace_left_ > 0;
    bool erase = false;
    for (int k = 0; k < rec_nerase_; k++) erase = erase || rec_erase_[k].track == t;
    const bool motion = t == motion_track_ && nmotion_ > 0;
    if (!rep && !erase && !motion) return;
    Project& p = *live_;
    const Step before = step_get(p, edit_pat(t), t, ts);
    Step st = before;
    const bool written = rec_written_pat_[t] == edit_pat(t) && ((rec_written_[t] >> ts) & 1u);
    if (rep) {
        if (!written) st = Step{};
        if (--rec_replace_left_ == 0) rec_mode_ = 2;   // one cycle replaced: from here it overdubs
    }
    if (erase && st.trig()) {
        const bool drum = machine_is_drum(MachineId(p.tracks[t].machine));
        for (int k = 0; k < rec_nerase_; k++) {
            const RecErase& e = rec_erase_[k];
            if (e.track != t) continue;
            if (drum || e.note < 0) {
                st = Step{};
                break;
            }
            if (step_has_note(st, rec_stored_note(t, e.note))) {   // SQ16: one note of a chord goes, the rest stay
                if (step_chord_size(st) == 0 || !step_chord_edit(st, rec_stored_note(t, e.note), 2)) st = Step{};
                if (!st.trig()) break;
            }
        }
    }
    if (motion) {
        for (int k = 0; k < nmotion_; k++) {
            const Motion& m = motion_[k];
            // Every step passed takes the lock, trig or not (LV34): a step with locks and no trig
            // moves the sound that rings (fire_step), so a sweep over one long note is heard.
            if (m.erase) step_clear_lock(st, m.param);
            else if (!step_set_lock(st, m.param, m.value)) toast("Step %d: %d locks max", ts + 1, kMaxLocks);
        }
    }
    if (std::memcmp(&before, &st, sizeof st) == 0) return;
    rec_touch(t);   // the undo record takes the step as it was
    if (!step_write(t, ts, st)) return;
    rec_commit(t);
    rec_mark(t, ts);
}

// The next step's trig is decided one step early when its micro-timing is negative; not when this
// pass is about to clear it.
bool Engine::rec_blocks_early(int t, int npat, int nts, const Step& ns) const {
    const Project& p = *live_;
    if (npat != edit_pat(t)) return false;
    const bool written = rec_written_pat_[t] == edit_pat(t) && ((rec_written_[t] >> nts) & 1u);
    if (rec_mode_ == 1 && t == rec_track_ && rec_replace_left_ > 0 && !written) return true;
    const bool drum = machine_is_drum(MachineId(p.tracks[t].machine));
    for (int k = 0; k < rec_nerase_; k++) {
        const RecErase& e = rec_erase_[k];
        if (e.track == t && (drum || e.note < 0 || step_has_note(ns, rec_stored_note(t, e.note)))) return true;
    }
    return false;
}

// A Q-Link move on the Record To track while recording and playing: the recorded value moves (and
// is heard at once); the track's own value stays. Returns false when this is a plain edit.
bool Engine::rec_motion_turn(int t, int param, float v, bool absolute) {
    const Project& p = *live_;
    if (!recording_ || !playing_ || t != rec_target()) return false;
    if (param < 0 || param >= kAddrs || param == kPSteps || step_field_param(param)) return false;
    if (motion_track_ != t) {
        nmotion_ = 0;
        motion_touch_ = 0;
        motion_track_ = t;
    }
    int i = -1;
    for (int k = 0; k < nmotion_; k++)
        if (motion_[k].param == param) i = k;
    if (i >= 0 && motion_[i].erase) return true;   // SHIFT + touch erases; the turn waits
    if (i < 0) {
        if (nmotion_ >= kMotion) return false;
        const TrackRt& r = tr_[t];
        const float heard = ((r.lock_mask >> param) & 1u) ? r.lock_val[param] : scene_morph(p, t, param, xfade_);
        i = nmotion_++;
        motion_[i] = Motion{int8_t(param), 0, uint8_t((motion_touch_ >> param) & 1u), heard, frame_};
    }
    motion_[i].value = clamp01(absolute ? v : motion_[i].value + v);
    motion_[i].last = frame_;
    return true;
}

// FX4b: the same for an insert's parameter, turned as the panel turns it (a = detents, size the knob's travel): the
// recorded byte steps on a copy of the slot, so a TIME moves by divisions and a mode by choices.
bool Engine::rec_motion_fx_turn(int t, int addr, int detents, float size) {
    if (!addr_is_fx(addr) || !rec_motion_turn(t, addr, 0.0f, false)) return false;
    for (int k = 0; k < nmotion_; k++) {
        Motion& m = motion_[k];
        if (m.param != addr || m.erase) continue;
        const int field = fx_addr_field(addr);
        mach::FxSlot tmp = live_->tracks[t].fx[fx_addr_slot(addr)];
        if (!fx_field_live(tmp, field)) return true;
        fx_field_byte(tmp, field) = fx_value_byte(m.value);
        mach::fx_slot_turn(tmp, fx_cmd_field(field), detents, size, mach::kFxInsert);
        m.value = fx_byte_value(fx_field_byte(tmp, field));
    }
    return true;
}

void Engine::rec_override(int t, float* v) const {
    if (t != motion_track_) return;
    for (int k = 0; k < nmotion_; k++)
        if (!motion_[k].erase) v[motion_[k].param] = motion_[k].value;
}

void Engine::build_view_rec(EngineView& v, int /*selected*/) {
    const Project& p = *live_;
    const int sel = rec_target();   // what the view calls rec_track
    v.rec_mode = recording_ ? (rec_mode_ ? rec_mode_ : 2) : 0;
    v.rec_quantize = p.rec_quantize;
    v.rec_track = uint8_t(sel);
    const int left = recording_ && rec_mode_ == 1 && rec_track_ == sel ? rec_replace_left_ : 0;
    v.rec_replace_left = uint8_t(left > 255 ? 255 : left);
    v.rec_motion = v.rec_motion_erase = 0;
    v.rec_motion_fx = v.rec_motion_fx_erase = 0;
    if (motion_track_ == sel)
        for (int k = 0; k < nmotion_; k++) {
            const int a = motion_[k].param;
            if (addr_is_fx(a)) {   // FX4b: the inserts' knobs have their own bits
                const uint16_t bit = uint16_t(1u << (a - kFxAddrBase));
                if (motion_[k].erase) v.rec_motion_fx_erase = uint16_t(v.rec_motion_fx_erase | bit);
                else v.rec_motion_fx = uint16_t(v.rec_motion_fx | bit);
            } else if (motion_[k].erase) v.rec_motion_erase |= 1u << a;
            else v.rec_motion |= 1u << a;
        }
    v.rec_written64 = recording_ && rec_written_pat_[sel] == edit_pat(sel) ? rec_written_[sel] : 0;
    v.rec_written = uint32_t(v.rec_written64);   // steps 1-32
    v.rec_pass_notes = rec_notes_;
    v.rec_last_step = recording_ ? rec_last_step_ : 255;
    v.rec_erase_count = 0;
    v.rec_erase_tracks = 0;
    std::memset(v.rec_erase_notes, 0, sizeof v.rec_erase_notes);
    for (int k = 0; k < rec_nerase_; ++k) {
        const auto& held = rec_erase_[k];
        if (held.track >= p.track_count || clip_ref_[held.track] == kClipRefStopped) continue;
        v.rec_erase_tracks |= uint64_t(1) << held.track;
        const uint8_t note = machine_is_drum(MachineId(p.tracks[held.track].machine)) || held.note < 0
            ? 255 : uint8_t(held.note);
        auto* end = v.rec_erase_notes + v.rec_erase_count;
        if (std::find(v.rec_erase_notes, end, note) == end) v.rec_erase_notes[v.rec_erase_count++] = note;
    }
    v.rec_seq = rec_seq_;
    v.rec_to = uint8_t(rec_to_ >= 0 && rec_to_ < p.track_count ? rec_to_ + 1 : 0);
    v.rec_length = p.rec_length;
    v.rec_length_left = uint8_t(recording_ && rec_len_left_ > 0 ? (rec_len_left_ > 255 ? 255 : rec_len_left_) : 0);
    build_capture_hint(v);
}

// --- CAPTURE (WM11) ------------------------------------------------------------------------------
// The notes played while REC is off are kept, so an idea played before REC is not lost: COPY + REC
// writes them into the playing pattern, as REC would have. Kept: keys and drum pads (NoteOn), the
// ARP's notes (not its keys), note repeat's hits; at the moment they sound (`pos`, ticks of the
// pattern cycle, as rec_write takes it), counted from play (song_step_), so a cycle's wrap and a
// pattern switch are told apart: only the notes since the playing pattern started are written.
//
// Length: from the bar line before the first note to the bar of the last, rounded up to 1, 2, 4
// or 8 bars (at most 8 are kept back). A track shorter than that is lengthened to it, its steps
// repeating into the new bars, so what it played goes on as before; a longer track keeps its
// length and gets the notes where they were played. A track's steps are 64 at most: a 2X track
// takes the last 2 bars, a 1X track the last 4. Placement as rec_place: the nearest of the track's
// own step lines (swing included), the rest micro-timing by the record quantize; the note without
// the track's TRANSPOSE; held length from the key's release (or the ARP's / repeat's gate). Notes
// are added (overdub): steps already there stay unless a note lands on them. One undo step.
void Engine::retro_note(int t, uint8_t note, uint8_t velocity, double pos, double held16, bool open) {
    const double at16 = double(song_step_) - double(next_step_) + pos / 24.0;
    Retro& r = retro_[retro_head_];
    r = Retro{at16, float(held16), uint8_t(t), note, velocity, uint8_t(open ? 1 : 0), frame_};
    retro_head_ = (retro_head_ + 1) % kRetro;
    if (retro_n_ < kRetro) retro_n_++;
}

void Engine::retro_note_off(int t, uint8_t note) {
    // The newest open note of that key: its held length. A key down longer than 64 notes played
    // since keeps the length it had (a step at most), as a lost release would.
    for (int k = 1; k <= retro_n_ && k <= 64; k++) {
        Retro& r = retro_[(retro_head_ - k + kRetro) % kRetro];
        if (!r.open || r.track != t || r.note != note) continue;
        r.open = 0;
        r.held16 = float(double(frame_ - r.start) / double(step_frames()));
        return;
    }
}

Engine::RetroWindow Engine::retro_window() const {
    RetroWindow w;
    w.now = retro_now16();
    w.top = double(song_step_) - double(cycle_step_);
    w.from = std::max(w.now - double(8 * bar16()), w.top) - .5;
    w.first = 1 << 30;
    for (int k = retro_n_; k >= 1; --k) {
        const Retro& r = retro_[(retro_head_ - k + kRetro) % kRetro];
        if (r.at16 < w.from || r.at16 > w.now + .5 || r.track >= live_->track_count) continue;
        const int s = int(std::floor(r.at16 - w.top + .5));
        w.first = std::min(w.first, s);
        w.last = std::max(w.last, s);
        ++w.n;
    }
    if (!w.n) return w;
    w.first = std::max(0, w.first);
    w.last_bar = w.last / bar16();
    w.b0 = std::max(w.first / bar16(), w.last_bar - 7);
    const int span = w.last_bar - w.b0 + 1;
    w.bars = span <= 1 ? 1 : span <= 2 ? 2 : span <= 4 ? 4 : 8;
    return w;
}

void Engine::retro_track_window(const RetroWindow& w, int t, int& bars, int& start, int& need) const {
    const TrackSlot& ts = track_slot(*live_, live_->pattern, t);
    const int sp = ts.speed < kSpeeds ? ts.speed : kSpeedX1;
    const double per = double(speed_per16(sp)) / double(speed_div(sp));
    bars = w.bars;
    while (bars > 1 && double(bars * bar16()) * per > kTrackSteps) bars /= 2;
    start = std::max(w.b0, w.last_bar + 1 - bars) * bar16();
    need = int(double(bars * bar16()) * per + .5);
}

void Engine::build_capture_hint(EngineView& v) {
    v.capture_notes = 0;
    v.capture_tracks = 0;
    v.capture_bars = v.capture_min_bars = 0;
    if (recording_ || !retro_n_) return;
    const RetroWindow w = retro_window();
    if (!w.n) return;
    // Two bounded passes over at most 512 events; no prospective pattern copies.
    int bars[kMaxTracks] = {}, start[kMaxTracks] = {}, need[kMaxTracks] = {};
    for (int t = 0; t < live_->track_count; ++t) retro_track_window(w, t, bars[t], start[t], need[t]);
    int minimum = 8;
    for (int k = retro_n_; k >= 1; --k) {
        const Retro& r = retro_[(retro_head_ - k + kRetro) % kRetro];
        if (r.track >= live_->track_count || r.at16 < w.from || r.at16 > w.now + .5 || r.at16 - w.top < start[r.track] - .5) continue;
        ++v.capture_notes;
        v.capture_tracks |= uint64_t(1) << r.track;
        v.capture_bars = uint8_t(std::max(int(v.capture_bars), bars[r.track]));
        minimum = std::min(minimum, need[r.track] > kTrackSteps ? 0 : bars[r.track]);
    }
    if (v.capture_notes) v.capture_min_bars = uint8_t(minimum);
}

void Engine::retro_capture() {
    Project& p = *live_;
    if (recording_) {
        toast("REC is on: notes go in as played");
        return;
    }
    const int pat = p.pattern;
    const RetroWindow window = retro_window();
    const double now = window.now, top = window.top, from = window.from;
    if (window.n == 0) {
        toast("CAPTURE: nothing played to keep");
        return;
    }
    const int L = master_length();
    const int sg = p.patterns[pat].swing_grid;
    int notes = 0, tracks = 0, bars_max = 0;
    bool grouped = false;
    for (int t = 0; t < p.track_count; t++) {
        const TrackSlot& ts = track_slot(p, pat, t);
        const int sp = ts.speed < kSpeeds ? ts.speed : kSpeedX1;
        const double per = double(speed_per16(sp)) / double(speed_div(sp));   // track steps a sixteenth
        int tb = 0, w0 = 0, need = 0;
        retro_track_window(window, t, tb, w0, need);
        const double depth = track_swing_depth(t);
        TrackPattern& tp = tp_scratch_;
        bool touched = false;
        int tn = 0;
        int chord_step = -1;   // SQ16: notes of one step struck within kChordMs of each other are a chord
        double chord_at = -1e9;
        const double chord_win = double(kChordMs) * 0.001 * double(tempo()) / 60.0 * 4.0;   // sixteenths
        for (int k = retro_n_; k >= 1; k--) {
            const Retro& r = retro_[(retro_head_ - k + kRetro) % kRetro];
            if (r.track != t || r.at16 < from || r.at16 > now + 0.5) continue;
            const double g16 = r.at16 - top;
            if (g16 < double(w0) - 0.5) continue;
            if (!touched) {
                track_get(p, pat, t, retro_before_);
                tp = retro_before_;
                const int old = tp.length < 1 ? 1 : tp.length;
                if (need > old) {   // lengthened: what it played goes on in the new bars
                    for (int s = old; s < need && s < kTrackSteps; s++) tp.steps[s] = tp.steps[s % old];
                    tp.length = uint8_t(need > kTrackSteps ? kTrackSteps : need);
                }
                touched = true;
            }
            // The nearest of the track's step lines, as the sequencer plays them (swing on).
            const double pos = g16 * 24.0;
            const int64_t g = int64_t(std::floor(g16 * per));
            int64_t best = g;
            double bd = 1e18, at_best = 0.0;
            for (int64_t c = g - 1; c <= g + 1; c++) {
                if (c < 0) continue;
                const double line = double(c) / per * 24.0;
                const double at = line + swing_offset(std::fmod(line, double(L) * 24.0), depth, sg);
                const double d = std::fabs(pos - at);
                if (d < bd) {
                    bd = d;
                    best = c;
                    at_best = at;
                }
            }
            const int lim = sp == kSpeedX2 ? 11 : 23;
            const double off = pos - at_best;
            int micro = 0;
            if (p.rec_quantize == 0) micro = int(std::lround(off));
            else if (p.rec_quantize == 2 && sp != kSpeedX2) micro = int(std::lround(off / 12.0)) * 12;
            micro = micro < -lim ? -lim : (micro > lim ? lim : micro);
            const int s = track_play_step(tp.length, ts.mode, uint64_t(best), t);
            Step& st = tp.steps[s];
            const bool together = st.trig() && s == chord_step && std::fabs(r.at16 - chord_at) < chord_win;
            chord_step = s;
            chord_at = r.at16;
            if (together) {
                step_chord_edit(st, rec_stored_note(t, r.note), 1);
                tn++;
                continue;
            }
            if (!st.trig()) step_make_trig(p, t, st);
            const int stored = rec_stored_note(t, r.note);
            step_set_notes(st, &stored, 1);
            st.velocity = r.velocity < 1 ? 1 : (r.velocity > 127 ? 127 : r.velocity);
            st.micro = int8_t(micro);
            const double held = r.open ? double(frame_ - r.start) / double(step_frames()) : double(r.held16);
            st.length = uint8_t(length_index(held * 24.0 / double(speed_ticks(sp))));
            tn++;
        }
        if (!touched) continue;
        if (std::memcmp(&tp, &retro_before_, sizeof tp) == 0) {   // captured already: nothing new
            notes += tn;
            continue;
        }
        if (!track_put(p, pat, t, tp)) pool_full_toast();
        track_get(p, pat, t, tp);   // what the pool held
        if (!grouped) undo_->begin_group(UndoLabel::Capture);
        grouped = true;
        undo_->push_track_pattern(pat, t, retro_before_, tp);
        notes += tn;
        tracks++;
        bars_max = tb > bars_max ? tb : bars_max;
    }
    used_dirty_ = true;
    if (tracks == 0) {
        toast("CAPTURE: in the pattern already");
        return;
    }
    toast("Captured %d note%s, %d bar%s, %d track%s", notes, notes == 1 ? "" : "s", bars_max, bars_max == 1 ? "" : "s",
          tracks, tracks == 1 ? "" : "s");
}

}  // namespace kern
