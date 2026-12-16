// KERN: undo and redo as a fixed ring of 256 edit records (no allocation; the ring lives in the
// engine). Each record holds the BEFORE and AFTER of what one edit touched, so undo and redo are
// both plain writes and never recompute. One command that touches several things (clear a
// pattern, copy a track) pushes several records with one group id; undo and redo take a whole
// group. Successive nudges of the same parameter within kMergeFrames merge into one record, so a
// knob turn is one undo step, not two hundred.
//
// Not undoable, by design: transport, mutes and solos, selection, performance moves (fill, repeat,
// crossfader, XY), save and load. Those are playing, not editing. Tempo is undoable since D5
// (11 §5): one undo step per tempo gesture (push_tempo). A project load is taken back by the
// engine itself (UNDO right after a load swaps the previous project back, D1), not by this ring.
//
// Each group carries a label (UndoLabel, set by begin_group), so UNDO's toast can name what came
// back ("Undo: clear pattern A4"); undo() and redo() report it in UndoInfo.
#pragma once
#include <cstdint>
#include "project.hpp"

namespace kern {

enum class UndoKind : uint8_t { None, Step, Param, Scene, TrackPat, Sound, SceneTrack, Chain, Tempo,
                                 Motion,     // LV34: one motion lane of one pattern (core/motion.hpp)
                                 Samples,    // 15 SP6: a SAMPLER track's zones (Track::smap); appended
                                 Kit,        // SQ10: the kit each pattern bank plays; appended
                                 Auto,       // SQ14: one song automation lane (core/songauto.hpp); appended
                                 Follow,     // LV37: a clip's follow action (TrackSlot::follow); appended
                                 Fx, KitPads };

// What a group of records was, for UNDO's toast. None: derived from the records' kind.
enum class UndoLabel : uint8_t {
    None, Step, CopyStep, Lock, StepField, Param, Length, Machine, ClearTrack, CopyTrack, ClearPattern,
    CopyPattern, SceneParam, SceneCapture, SceneClear, Chain, Record, Tempo,
    Preset,  // preset thread: a preset load (13 §4); appended
    Shape,   // SQ4: a track's speed or play mode (SetTrackSpeed, SetPlayMode); appended
    ClearLocks,   // LV34: ClearLocks (a track's recorded knob moves); appended
    ClearMotion,  // LV34: ClearMotion (a pattern's motion lanes); appended
    SampleAssign, // 15 SP6: SampleAssign (a file or a folder onto a SAMPLER track); appended
    SampleClear,  // 15 SP6: SampleClear; appended
    Mutate,       // 20: a MUTATE candidate kept (VaryEnd); appended
    Generate,     // 20: a GEN candidate kept; appended
    Kit,          // SQ10: KitSet (a bank's kit); appended
    Section,      // SQ7: SectionSet / SectionCapture / SectionClear (a slot's section); appended
    Capture,      // WM11: CapturePlayed (what was played, into the pattern); appended
    Auto,         // SQ14: a song automation lane recorded, edited or cleared; appended
    Follow,       // LV37: FollowSet (a clip's follow action); appended
    SampleEdit,   // SM25: SampleEdit (a sample edited, the zone plays the new file); appended
    Quantize,     // SQ17: Quantize, Humanize (a track's steps moved or shaken); appended
    Fx,           // FX4b: FxSet / FxPreset (an effect slot), MasteringSet, ChokeSet; appended
    Mastering,    // FX4b: the MASTERING / SIDECHAIN bytes; appended
    Clip,         // CL9: ClipCopy / ClipClear (one track's clip); appended
    RackPad,      // RK3: RackPad (one drum rack pad's tune, level, pan ...); edits in a row are one step; appended
    RackSplit     // RK6: a rack pad and its steps moved to a track of its own; appended
};
// What undo() / redo() took back or put again: the group's label and its newest record's target.
struct UndoInfo {
    UndoLabel label = UndoLabel::None;
    UndoKind kind = UndoKind::None;
    uint8_t pattern = 0, track = 0, stp = 0, param = 0, scene = 0;
    int records = 0;           // records in the group
    float value = 0.0f;        // Param, Scene, Tempo: the value now in the project
};

struct UndoStep { Step before, after; };
struct UndoVal { float before, after; uint8_t had_before, has_after; };   // Param, Scene
struct UndoTrackPat { TrackPattern before, after; };
// A track's sound, whole: machine, params and the preset's voice and name (core/presets.hpp).
struct SoundState {
    uint8_t machine;
    uint8_t nvoice;
    VoiceByte voice[kVoiceBytes];
    char preset[kPresetNameLen];
    float params[kTrackParams];
    mach::FxSlot fx[kTrackInserts];   // the track's inserts: a preset carries them (13 §8)
};
void sound_capture(const Track& t, SoundState& out);
void sound_restore(Track& t, const SoundState& s);
struct UndoSound { SoundState before, after; };
// One track of one scene, whole (capture, clear).
struct SceneTrack {
    uint32_t mask;
    uint8_t machine;
    float value[kTrackParams];
    uint16_t fx_mask;   // FX4b: the track's inserts' parameters (core/fx_addr.hpp), as Scene's
    uint8_t fx_type[kTrackInserts];
    uint8_t fx_val[kFxAddrs];
};
// A scene's track whole, and back (capture, clear, LOCK, undo). The struct is zeroed first (padding too: callers compare
// with memcmp).
void scene_track_read(const Scene& s, int t, SceneTrack& out);
void scene_track_write(Scene& s, int t, const SceneTrack& in);
// A capture's inserts (FX4b): for each insert of track t that holds a type, every parameter the type has and MIX, as
// `heard(address)` gives them (0..1); an OFF insert stores nothing. Bytes stored for another type are dropped.
template <class Heard>
void scene_capture_fx(const Project& p, int t, SceneTrack& st, Heard heard) {
    for (int k = 0; k < kTrackInserts; k++) {
        const mach::FxSlot& slot = p.tracks[t].fx[k];
        const uint16_t slot_bits = uint16_t(((1u << kFxFields) - 1u) << (k * kFxFields));
        st.fx_mask = uint16_t(st.fx_mask & ~slot_bits);
        for (int f = 0; f < kFxFields; f++) st.fx_val[k * kFxFields + f] = 0;
        st.fx_type[k] = 0;
        if (slot.type == 0) continue;
        st.fx_type[k] = slot.type;
        for (int f = 0; f < kFxFields; f++) {
            if (!fx_field_live(slot, f)) continue;
            st.fx_mask = uint16_t(st.fx_mask | (1u << (k * kFxFields + f)));
            st.fx_val[k * kFxFields + f] = fx_value_byte(heard(fx_addr(k, f)));
        }
    }
}
struct UndoSceneTrack { SceneTrack before, after; };
// The chain, whole (append, delete, clear, set), with its slots' song sections (SQ7).
struct ChainState { uint8_t len; uint8_t slots[kChainLen]; Section sections[kChainLen]; };
struct UndoChain { ChainState before, after; };
struct UndoMotion { MotionLaneData before, after; };   // r.param = the lane
struct UndoAuto { AutoLane before, after; };           // SQ14: r.param = the target
// A SAMPLER track's zones, whole (15 SP6). A zone names a file by its index in
// Project::sample_path, and an index whose file no track uses any more can be freed and taken by
// another file (project_samples_gc). So each zone's `serial` (always 0 in a project's map) holds a
// hash of its file's path here: on undo or redo a zone whose index no longer holds that file
// finds the file again by the hash, and is dropped when no index holds it any more.
struct UndoSamples { SampleMap before, after; };
// A recall adds two sparse sets of overrides to its Samples group. Split them
// across fixed records so an empty kit costs one record per side.
struct UndoPad { XpadEdit edit; uint32_t program, replacement; };
constexpr int kUndoPads = (sizeof(UndoSamples) - 4) / sizeof(UndoPad);
struct UndoKitPads { bool after; uint8_t count; UndoPad pads[kUndoPads]; };
static_assert(sizeof(UndoKitPads) <= sizeof(UndoSamples) && kUndoPads >= 3);
// SQ10: the kit each pattern bank plays. A kit made fresh by the edit stays in Project::kits.
struct UndoKitMap { uint8_t before[kKitBanks], after[kKitBanks]; };

struct UndoFollow { uint8_t before, after; };   // TrackSlot::follow of (pattern, track)

// FX4b: bytes of the project's routing, before and after one edit. UndoRec::param says which:
// 0-9 an effect slot as the panel numbers it (ipc/fx_panel.hpp: 0-1 the track's inserts, 2-5 RETURN A-D, 6-7 MASTER
// FX 1-2, 8-9 a group's inserts; track = the track, scene = the group 1-4 of 8-9), n = sizeof(FxSlot);
// kUndoFxMastering the 16 bytes Project::mastering + sidechain; kUndoFxChoke one byte, the track's choke group.
constexpr uint8_t kUndoFxMastering = 10, kUndoFxChoke = 11;
// Group buses (FX4b, GroupSet): kUndoFxGroup two bytes (level, mute) of group `scene` 1-4; kUndoFxGroupOf one byte, the
// track's group (0 none, 1-4).
constexpr uint8_t kUndoFxGroup = 12, kUndoFxGroupOf = 13;
struct UndoFx { uint8_t n; uint8_t before[16], after[16]; };

struct UndoRec {
    UndoKind kind;
    uint8_t pattern, track, stp, param, scene;
    UndoLabel label;           // the group's (begin_group)
    uint8_t kit;               // SQ10: the kit live when it was written. A Param, Sound or Samples
                               // record is applied to that kit's track, live or not (set_kit)
    uint16_t group;
    uint64_t frame;            // when last written, for merging
    union {
        UndoStep step;
        UndoVal val;
        UndoTrackPat tp;
        UndoSound snd;
        UndoSceneTrack sct;
        UndoChain chn;
        UndoMotion mot;
        UndoSamples smp;
        UndoKitPads pads;
        UndoKitMap kits;
        UndoAuto aut;
        UndoFollow fol;
        UndoFx fx;
    };
};

class UndoRing {
public:
    static constexpr int kSize = 256;
    static constexpr uint64_t kMergeFrames = 44100;   // 1 s at 44.1 kHz
    static constexpr uint8_t kLengthMark = 255;      // UndoRec.param of a length-knob TrackPat record

    void clear() { head_ = 0; depth_ = 0; redo_ = 0; }
    // A new undo step. `label` names it for UNDO's toast (None: derived from what it holds).
    void begin_group(UndoLabel label = UndoLabel::None) { group_++; label_ = label; }

    // Record an edit already applied. Merging: a Param or Scene record for the same target in the
    // same group-less gesture (within kMergeFrames of the last) keeps its BEFORE and takes the new AFTER.
    void push_step(int pattern, int track, int step, const Step& before, const Step& after, uint64_t frame);
    void push_param(int track, int param, float before, float after, uint64_t frame, bool merge = true);
    void push_scene(int scene, int track, int param, bool had_before, float before, bool has_after,
                    float after, uint64_t frame);
    void push_track_pattern(int pattern, int track, const TrackPattern& before, const TrackPattern& after);
    void push_sound(int track, const SoundState& before, const SoundState& after);
    // A preset load (13 §4): when the newest record is a Preset-labelled Sound record of `track`
    // written within `window` frames (any age: window 0 never merges; ~0ull always), it takes the
    // new AFTER and true is returned; else false (the caller pushes a new group).
    bool merge_sound(int track, const SoundState& after, uint64_t frame, uint64_t window);
    void mark_sound(uint64_t frame);   // the frame of the Sound record just pushed, for merge_sound
    // A cancelled browse leaves no step: when the newest record is a Preset-labelled Sound record
    // of `track` (nothing undone since), it is dropped and its BEFORE returned in `before`.
    bool drop_sound(int track, SoundState* before);
    void push_scene_track(int scene, int track, const SceneTrack& before, const SceneTrack& after);
    void push_chain(const ChainState& before, const ChainState& after);
    // SQ7: a section knob turn. When the newest record is a Section-labelled Chain record written
    // within `window` frames (nothing undone since), it takes the new AFTER and true is returned;
    // else false (the caller pushes a new group).
    bool merge_chain(const ChainState& after, uint64_t frame, uint64_t window);
    void mark_chain(uint64_t frame);   // the frame of the Chain record just pushed, for merge_chain
    // SQ10: the kit each bank plays before and after (Project::bank_kit, whole), for `bank`. A turn
    // of the same bank's kit within kMergeFrames of the last is the same undo step.
    void push_kit(int bank, const uint8_t* before, const uint8_t* after, uint64_t frame);
    // LV37: a clip's follow action (TrackSlot::follow of pattern / track) before and after. The newest
    // record being the same clip's within kMergeFrames takes the new AFTER (a knob turn is one step).
    // FX4b: see UndoFx. The newest record being the same target's within kMergeFrames (nothing undone since)
    // takes the new AFTER: a knob turn is one step.
    void push_fx(int what, int track, int group, const uint8_t* before, const uint8_t* after, int n, uint64_t frame);
    void push_follow(int pattern, int track, uint8_t before, uint8_t after, uint64_t frame, bool in_group = false);
    // in_group: part of the group begun by the caller (a pattern copy or clear): no merging, no new group.
    // SQ10: the kit live from now on; records pushed carry it (UndoRec::kit).
    void set_kit(int kit) { kit_ = uint8_t(kit); }
    // LV34: one motion lane of one pattern, whole. Live recording refreshes the AFTER of its pass's
    // record through group_motion, like group_track_pattern.
    void push_motion(int pattern, int lane, const MotionLaneData& before, const MotionLaneData& after);
    UndoRec* group_motion(uint16_t group, int pattern, int lane);
    // SQ14: one song automation lane (by its target) before and after an edit. A recorded move's
    // records join the pass's group like motion lanes do (group_auto).
    void push_auto(int target, const AutoLane& before, const AutoLane& after);
    UndoRec* group_auto(uint16_t group, int target);
    // 15 SP6: a SAMPLER track's zones before and after an assign or a clear. Call it while the
    // files of both maps are still in `p.sample_path` (right after the edit), for their hashes.
    void push_samples(const Project& p, int track, const SampleMap& before, const SampleMap& after);
    // RackPad edits in a row on one track (a knob turned) are one step: the newest Samples record, when it is
    // the track's RackPad within `window` frames, takes `after`. false: push a new one (then mark_samples).
    bool merge_samples(const Project& p, int track, const SampleMap& after, uint64_t frame, uint64_t window);
    void mark_samples(uint64_t frame);
    void push_kit_pads(const Project& p, int track, bool after);
    // A preset's samples arriving after its load (13 §3): when the newest record is a
    // Preset-labelled Sound record of `track` (nothing undone since), the zones join that step,
    // under the Sound record, so the next load of the same browse still merges (merge_sound) and
    // one UNDO takes back sound and samples together. False (nothing pushed) otherwise.
    bool push_samples_under_sound(const Project& p, int track, const SampleMap& before, const SampleMap& after);
    // The tempo (D5): one undo step per gesture. While the newest record is a Tempo record written
    // within `window` frames, it takes the new AFTER (a tap series, a jog or Q-Link turn); else a
    // new group starts (labelled Tempo). A first change that moves nothing pushes nothing.
    void push_tempo(float before, float after, uint64_t frame, uint64_t window);
    // A knob turn on a step field: when the last record is the same step within kMergeFrames,
    // take the new AFTER and return true (no new record, no new group); else false.
    bool merge_step(int pattern, int track, int step, const Step& after, uint64_t frame);
    // A knob turn on held steps (a lock, a step field): one undo step per gesture, however many
    // steps are held. `key` names what is turned (turn_key). While the newest group is this
    // gesture's and it was written within kMergeFrames, the step's record in that group takes the
    // new AFTER, or a step not yet in it joins the group; otherwise a new group starts.
    void push_step_turn(uint32_t key, int pattern, int track, int step, const Step& before, const Step& after,
                        uint64_t frame);
    static constexpr uint32_t turn_key(int kind, int track, int param) {
        return (uint32_t(kind) << 16) | (uint32_t(track & 0xFF) << 8) | uint32_t(param & 0xFF);
    }
    enum : int { kTurnLock = 1, kTurnField = 2 };
    // The track-length knob (STEPS): one undo step per turn. When the newest record is this
    // gesture's TrackPat record for (pattern, track) within kMergeFrames, it takes the new AFTER.
    bool merge_length(int pattern, int track, const TrackPattern& after, uint64_t frame);
    void mark_length(uint64_t frame);   // the TrackPat record just pushed is a length-knob record

    // Apply to `p`. Return false when there is nothing to undo / redo. `touched_pattern` gets the
    // pattern of the last record (or 255), so the engine can show what changed.
    bool undo(Project& p, int& touched_track, UndoInfo* info = nullptr);
    bool redo(Project& p, int& touched_track, UndoInfo* info = nullptr);

    // Live recording (one pass = one group): the group of the newest undoable record (0 none),
    // the current group id, and the TrackPat record of `group` for (pattern, track) when that group
    // is on top of the ring (null otherwise). The engine updates that record's AFTER as it writes.
    uint16_t top_group() const;
    uint16_t group() const { return group_; }
    UndoRec* group_track_pattern(uint16_t group, int pattern, int track);

    // In edits (groups), not records: what the user can undo or redo.
    int depth() const;
    int redo_depth() const;
    // A/B is restricted to the very last take. Repeated A cannot undo an older pass.
    bool take_available(bool after) const {
        if (after ? redo_depth() != 1 : (redo_ != 0 || !depth_)) return false;
        const auto label = recs_[after ? head_ : (head_ + kSize - 1) % kSize].label;
        return label == UndoLabel::Record || label == UndoLabel::Capture;
    }

private:
    UndoRec& push(UndoKind kind);
    bool restore_kit_pads(Project& p, int first, int n, bool after) const;
    static void apply(Project& p, const UndoRec& r, bool forward);

    UndoRec recs_[kSize];
    int head_ = 0;     // next write position
    int depth_ = 0;    // records available to undo
    int redo_ = 0;     // records available to redo
    uint16_t group_ = 1;
    UndoLabel label_ = UndoLabel::None;
    uint8_t kit_ = 0;  // SQ10: the live kit, stamped on each record
    // push_step_turn's open gesture
    uint32_t turn_key_ = 0;
    uint16_t turn_group_ = 0;
    uint64_t turn_frame_ = 0;
};

}  // namespace kern
