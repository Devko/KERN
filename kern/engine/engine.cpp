#include "../core/song.hpp"
#include "engine.hpp"
#include "../core/bars.hpp"
#include "../core/copy_capacity.hpp"
#include "../core/scales.hpp"

#include "../core/machines.hpp"
#include "../core/presets.hpp"
#include "../core/project_samples.hpp"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "../platform/platform.hpp"
#include "track_rt.hpp"
#include "input_looper.hpp"
#include "machine_bank.hpp"
#include "pressure.hpp"
#include "jamrec.hpp"
#include "resample.hpp"
#include "perfmix.hpp"
#include "../core/macros.hpp"
#include "../core/xy_layout.hpp"
#include "../core/fx_budget.hpp"

namespace kern {

namespace {

// NaN-safe: a NaN fails every comparison and comes out 0, not NaN.
float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }

// Whole step widths in acc, moved out of it. Bounded: a huge or odd delta cannot spin the audio
// thread (a float minus w can equal itself, so a subtraction loop may never end).
int take_steps(float& acc, float w) {
    if (!(acc == acc)) acc = 0.0f;
    const float q = acc / w;
    constexpr float kMax = 4096.0f;   // more positions than any field has
    const int k = int(q >= kMax ? kMax : (q <= -kMax ? -kMax : q));
    acc = q >= kMax || q <= -kMax ? 0.0f : acc - float(k) * w;
    return k;
}
float absf(float v) { return v < 0.0f ? -v : v; }

// The bytes a machine reads that KERN does not put on a knob: STRATA's factory voicing for them
// (core/presets.cpp hidden_byte_default), then the track's preset voice over them when the track
// plays its own machine (a scene's other machine gets that machine's defaults).
void hidden_bytes(MachineId m, const Track& tr, mach::TrackParams& b) {
    for (int i = 0; i < mach::kTrackParams; i++) b.v[i] = hidden_byte_default(m, i);
    if (MachineId(tr.machine) != m) return;
    for (int k = 0; k < tr.nvoice && k < kVoiceBytes; k++)
        if (tr.voice[k].index < mach::kTrackParams && voice_byte_allowed(m, tr.voice[k].index))
            b.v[tr.voice[k].index] = tr.voice[k].value;
}

// Flush denormals to zero on this thread: decaying filters and reverbs otherwise crawl.
void flush_denormals() {
#if defined(__x86_64__) || defined(__i386__)
    unsigned csr;
    __asm__ volatile("stmxcsr %0" : "=m"(csr));
    csr |= 0x8040u;   // FTZ | DAZ
    __asm__ volatile("ldmxcsr %0" : : "m"(csr));
#elif defined(__arm__) && defined(__ARM_FP)
    unsigned fpscr;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
    fpscr |= 1u << 24;   // FZ
    __asm__ volatile("vmsr fpscr, %0" : : "r"(fpscr));
#elif defined(__aarch64__)
    uint64_t fpcr;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    fpcr |= 1u << 24;
    __asm__ volatile("msr fpcr, %0" : : "r"(fpcr));
#endif
}

char pattern_letter(int pat) { return char('A' + (pat / 8) % 16); }   // A..P, as default_pattern_name

}  // namespace

// The MIDI machines' output (machines/midi.hpp): a message into midi_out for the surface thread.
// Full: dropped and counted, never waited for (the audio thread).
struct Engine::MidiPort final : mach::MidiSink {
    Engine* eng = nullptr;
    uint32_t dropped = 0;
    void send(uint8_t dest, uint8_t b0, uint8_t b1, uint8_t b2, uint8_t n) override {
        eng->midi_emit(MidiMsg{{b0, b1, b2}, n, dest}, kMidiStreamNotes);   // waits MIDI DELAY (midi_delay.cpp)
    }
};
static_assert(mach::kMidiOutDin == kMidiDestDin && mach::kMidiOutUsb == kMidiDestUsb &&
                  mach::kMidiOutBoth == kMidiDestBoth,
              "machines/midi.hpp and ipc/commands.hpp name the MIDI outputs alike");

void Engine::midi_push(const MidiMsg& m) {
    if (!midi_out.push(m) && midi_port_ != nullptr) ++midi_port_->dropped;
}

uint32_t Engine::midi_dropped() const { return midi_port_ != nullptr ? midi_port_->dropped : 0; }

void Engine::midi_panic() {
    midi_release(~uint64_t(0));   // nothing delayed may start after the panic marker
    midi_out.panic();
    midi_kill_all();
}

// A Note Off for every note a MIDI track holds, now: after what still waits for its delay, without
// waiting itself. An idle track sends nothing.
void Engine::midi_kill_all() {
    midi_bypass_ = true;
    for (int t = 0; t < kMaxTracks; t++) bank_->track(t).midi.kill_all();
    midi_bypass_ = false;
}

Engine::Engine() = default;

Engine::~Engine() {
    delete stage_project_;
    delete[] tr_;
    delete[] pend_;
    delete mixer_;
    delete spectrum_;
    delete bank_;   // werk_pool_ and sub_pool_ are its
    delete midi_port_;
    delete werk_presets_;
    delete sub_presets_;
    delete repeat_;
    delete pressure_;
    delete perf_;
    delete il_;
    delete vary_;
    delete spine_;
    delete jam_;
    delete take_;
    delete[] rs_tap_;
    delete[] freeze_audio_;
    delete[] outs_;
    delete[] lanes_;
    delete click_;
    delete click_low_;
    delete undo_;
    delete saved_;
    delete plist_;
    delete plist_tmp_;
    delete fxu_;
    delete fxu_tmp_;
    delete slist_;
    delete slist_tmp_;
    delete pv_preset_;
    delete alt_saved_;
    delete live_;
    delete storage_;
    delete preload_;
}

bool Engine::init(float rate) {
    stage_project_ = new Project;
    rate_ = rate > 1.0f ? rate : 44100.0f;
    live_ = new Project;
    storage_ = new Project;
    preload_ = new Project;   // the set list's next song, read ahead (LV23): a third Project
    project_init(*live_);
    project_init(*storage_);
    project_init(*preload_);
    undo_ = new UndoRing;
    undo_->clear();
    saved_ = new SavedSound;
    plist_ = new PresetListData();
    slist_ = new SampleListData();
    slist_tmp_ = new SampleListData();
    plist_tmp_ = new PresetListData();
    fxu_ = new FxUserLibrary();   // FX7b
    fxu_tmp_ = new FxUserLibrary();
    pv_preset_ = new Preset();
    plist_->machine = 255;   // no list until the storage thread's first scan
    favourites_clear(fav_);   // FAV and RECENT: empty until Storage reads Favourites.txt
    alt_saved_ = new SavedSound;
    capture_saved(*live_, *saved_);
    capture_saved(*live_, *alt_saved_);
    swing_reset();   // SQ11
    tr_ = new TrackRt[kMaxTracks];
    bank_ = new MachineBank;
    midi_port_ = new MidiPort;
    midi_port_->eng = this;
    bank_->init(rate_, kMaxTracks, midi_port_);   // every machine's instances and the Werk pools (machine_bank.hpp)
    werk_pool_ = &bank_->werk_pool();
    sub_pool_ = &bank_->sub_pool();
    pend_ = new Pend[kMaxPend];
    npend_ = 0;
    werk_presets_ = new mach::PolyWerkPresets;
    sub_presets_ = new mach::SubWerkPresets;
    mixer_ = new mach::Mixer;
    mixer_->init(rate_);
    spectrum_ = new Spectrum;   // UI24: the visualizer's analysis
    spectrum_->init(rate_);
    mixer_->set_duck(0.002f, 0.020f, 0.160f);
    repeat_ = new mach::BeatRepeat;
    repeat_->init(rate_);
    pressure_ = new PadPressure;
    pressure_->init(rate_, kBlock);
    perf_ = new PerfMix;
    if (!perf_->init(rate_)) return false;
    vary_ = new VaryStash;   // MUTATE and GEN (vary.cpp)
    spine_ = new SpineState;   // GEN (spine.cpp)
    jam_ = new JamRing;
    if (!jam_->init()) return false;
    take_ = new TakeRing;
    if (!take_->init()) return false;
    il_ = new InputLooper;   // the input looper's layers (a missing pool only leaves it unavailable)
    if (!il_->init(kInLoopPoolFrames, uint32_t(rate_))) { delete il_; il_ = nullptr; }
    rs_tap_ = new float[2 * kBlock]();
    freeze_init();
    outs_ = new mach::TrackOut[kMaxTracks]();   // AU6: the tracks' chain outputs
    lanes_ = new RenderLane[RenderPool::kLanes]();
    click_ = new mach::Click;
    click_->init(rate_);
    // LOW: the same click initialised for a 1.5x rate sounds a fifth lower (667 / 1067 Hz) with a
    // 1.5x longer decay; still under -30 dB at the click's fixed length. mach::Click has no pitch
    // setting of its own (machines/ belongs to the sound side).
    click_low_ = new mach::Click;
    click_low_->init(rate_ * 1.5f);
    for (int t = 0; t < kMaxTracks; t++) apply_machine(t);
    return true;
}

void Engine::set_project(const Project& p) {
    ++sample_project_;
    stage_reset();
    preset_preview_clear();
    ++preset_sample_token_;
    preview_gain_ = preview_target_ = 1.f;
    preview_gain_track_ = -1;
    preset_browsing_ = false;
    browse_track_ = -1;
    psample_track_ = audition_wait_ = -1;
    if (rs_phase_) rs_destination_ = kTakeChanged;
    fx_listen_clear();
    xp_cancel();
    swap_note_ = -1;
    kit_invalid_ = true;
    for (auto& pads : pad_cache_) pads.kit = -1;
    stage_clear();
    mix_reference_clear();
    freeze_clear();
    resolve_dirty();
    *live_ = p;
    swing_reset();   // SQ11: the knob takes the playing pattern's swing
    capture_saved(*live_, *saved_);   // start-up: the project as it opened is "as saved" (D4)
    alt_ = false;                     // nothing to go back to (D1)
    pq_state_ = 0;
    pq_cancel_ = pq_back_ = switch_back_ = false;
    for (int t = 0; t < kMaxTracks; t++) {
        cut_now(t);
        tr_[t].m->kill_all();
        tr_[t].lock_mask = 0;
        apply_machine(t);
    }
    undo_->clear();
    vary_mask_ = 0;   // a candidate belongs to the project it played in (vary.cpp)
    vary_kind_ = 0;
    spine_cand_ = spine_have_ = false;   // likewise GEN's (spine.cpp)
    spine_->orig_valid = 0;
    spine_->nhist = 0;
    queued_ = 255;
    stop_all_pending_ = all_stopped_ = false;
    scene_pending_ = -1;
    pick_side_ = pick_slot_ = -1;
    learn_reset();
    roll_panic();
    pressure_->reset();
    pend_mute_ = pend_solo_ = 0;
    cue_mask_ = 0;   // a cue belongs to the set that was playing (AU9)
    countin_on_ = false;
    rec_reset();
    clear_pending();
    chain_pos_ = chain_jump_ = -1;
    chain_jump_line_ = false;
    hand_clear();
    ramp_on_ = 0;
    arr_state_ = 0;
    for (int t = 0; t < kMaxTracks; t++) {
        tr_[t].ndown = tr_[t].nlatched = 0;
        tr_[t].arp_next = -1.0;
    }
    used_dirty_ = true;
}

float Engine::effective(int t, int param) const {
    if (t < 0 || t >= kMaxTracks || param < 0 || param >= kTrackParams) return 0.0f;
    return tr_[t].eff[param];
}

// clk_trim_: following a MIDI clock, the phase's nudge (midiclock.cpp); 1 otherwise.
float Engine::tick_frames() const { return rate_ * 60.0f / (tempo() * 96.0f * clk_trim_); }

uint32_t Engine::rand() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return rng_;
}

void Engine::toast(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(toast_, sizeof toast_, fmt, ap);
    va_end(ap);
    toast_seq_++;
}

void Engine::apply_machine(int t) {
    TrackRt& r = tr_[t];
    TrackMachines& mm = bank_->track(t);
    const MachineId m = morph_machine(*live_, t, machine_xf());   // a scene may play another machine
    mach::Machine* next = bank_->instance(m, t);
    if (m == MachineId::PolyWerk && mm.werk.synth() == nullptr) {
        mm.werk.set_tables(werk_tables_);
        mm.werk.attach(werk_pool_->acquire());
        if (mm.werk.synth() == nullptr)   // the track stays silent until a synth is free
            toast("POLYWERK: all %d in use", int(mach::PolyWerkPool::kSize));
    }
    if (m == MachineId::SubWerk && mm.sub.synth() == nullptr) {
        mm.sub.attach(sub_pool_->acquire());
        if (mm.sub.synth() == nullptr)   // the track stays silent until a synth is free
            toast("SUBWERK: all %d in use", int(mach::SubWerkPool::kSize));
    }
    if (r.m != nullptr && r.m != next && r.fading == next) {
        // Back to the machine still fading: the fades swap. The one left fades from full, the one
        // returned to rises from where its fade got (it jumped to full: +18.6 dB, AU-4).
        r.rise_gain = r.fade_gain;
        r.fading = r.m;
        r.fade_gain = 1.0f;
    } else {
        if (r.m != nullptr && r.m != next) cut(t, r.m);
        if (r.fading == next) r.fading = nullptr;
    }
    // A track taking the MIDI machine (a pick, a project opened) sends its program, bend and lanes
    // again at the next prepare: the instrument's state is unknown.
    if (next == &mm.midi) mm.midi.forget();
    r.m = next;
    r.machine = m;
    r.prepared_valid = false;
    r.chain_valid = false;
    r.m->set_tick_frames(tick_frames());
    werk_idle(t);
    sub_idle(t);
    uint64_t mask = 0;
    for (int i = 0; i < kMaxTracks; i++)
        if (machine_is_drum(morph_machine(*live_, i, machine_xf()))) mask |= 1ull << i;
    drum_mask_ = mask;
    mixer_->set_drum_bus(drum_mask_, 55.0f);
}

// UNDO's toast names what came back (11 §4 item 2): "Undo: clear pattern A4", "Redo: CUTOFF 420Hz".
void Engine::undo_toast(bool undo, const UndoInfo& i) {
    const char* w = undo ? "Undo" : "Redo";
    const Project& p = *live_;
    const int t = i.track, pat = i.pattern;
    const char bank = pattern_letter(pat);
    const int slot = pat % 8 + 1;
    UndoLabel l = i.label;
    if (l == UndoLabel::None) {   // a group with no label: what its records hold
        switch (i.kind) {
            case UndoKind::Step: l = UndoLabel::Step; break;
            case UndoKind::Param: l = UndoLabel::Param; break;
            case UndoKind::Scene: l = UndoLabel::SceneParam; break;
            case UndoKind::TrackPat: l = UndoLabel::ClearTrack; break;
            case UndoKind::Sound: l = UndoLabel::Machine; break;
            case UndoKind::SceneTrack: l = UndoLabel::SceneCapture; break;
            case UndoKind::Chain: l = UndoLabel::Chain; break;
            case UndoKind::Tempo: l = UndoLabel::Tempo; break;
            case UndoKind::Motion: l = UndoLabel::ClearMotion; break;
            case UndoKind::KitPads:
            case UndoKind::Samples: l = UndoLabel::SampleAssign; break;
            case UndoKind::Kit: l = UndoLabel::Kit; break;
            case UndoKind::Auto: l = UndoLabel::Auto; break;
            case UndoKind::Follow: l = UndoLabel::Follow; break;
            case UndoKind::Fx: l = i.param == kUndoFxMastering ? UndoLabel::Mastering : UndoLabel::Fx; break;
            case UndoKind::None: break;
        }
    }
    if (l == UndoLabel::Param && i.kind == UndoKind::Scene) l = UndoLabel::SceneParam;
    char text[kNameLen] = {};
    const char* pname = "";
    if (t < kMaxTracks && i.param < kTrackParams) {
        const MachineId m = track_machine(p, t);
        pname = param_def(m, i.param).name;
        param_text(m, i.param, i.value, text, sizeof text);
    }
    switch (l) {
        case UndoLabel::Step: toast("%s: step %d, track %d", w, i.stp + 1, t + 1); break;
        case UndoLabel::CopyStep: toast("%s: paste step %d, track %d", w, i.stp + 1, t + 1); break;
        case UndoLabel::Lock: toast("%s: %s lock, track %d", w, pname, t + 1); break;
        case UndoLabel::StepField: toast("%s: step edit, track %d", w, t + 1); break;
        case UndoLabel::Param: toast("%s: T%d %s %s", w, t + 1, pname, text); break;
        case UndoLabel::Length: toast("%s: track %d length", w, t + 1); break;
        case UndoLabel::Machine: toast("%s: track %d machine", w, t + 1); break;
        case UndoLabel::ClearTrack: toast("%s: clear track %d", w, t + 1); break;
        case UndoLabel::CopyTrack: toast("%s: copy to track %d", w, t + 1); break;
        case UndoLabel::ClearPattern: toast("%s: clear pattern %c%d", w, bank, slot); break;
        case UndoLabel::CopyPattern: toast("%s: copy to pattern %c%d", w, bank, slot); break;
        case UndoLabel::SceneParam: toast("%s: scene %d T%d %s", w, i.scene + 1, t + 1, pname); break;
        case UndoLabel::SceneCapture: toast("%s: scene %d capture", w, i.scene + 1); break;
        case UndoLabel::SceneClear: toast("%s: scene %d clear", w, i.scene + 1); break;
        case UndoLabel::Chain: toast("%s: chain edit", w); break;
        case UndoLabel::Record: toast("%s: recording pass", w); break;
        case UndoLabel::Preset: toast("%s: track %d preset", w, t + 1); break;
        case UndoLabel::Tempo: toast("%s: tempo %.1f BPM", w, double(i.value)); break;
        case UndoLabel::Shape: toast("%s: track %d speed / play mode", w, t + 1); break;
        case UndoLabel::ClearLocks: toast("%s: clear track %d locks", w, t + 1); break;
        case UndoLabel::ClearMotion: toast("%s: recorded moves, pattern %c%d", w, bank, slot); break;
        case UndoLabel::SampleAssign: toast("%s: track %d samples", w, t + 1); break;
        case UndoLabel::SampleEdit: toast("%s: track %d sample edit", w, t + 1); break;
        case UndoLabel::RackPad: toast("%s: track %d rack pad", w, t + 1); break;
        case UndoLabel::RackSplit: toast("%s: pad split off track %d", w, t + 1); break;
        case UndoLabel::SampleClear: toast("%s: clear track %d samples", w, t + 1); break;
        case UndoLabel::Mutate: toast("%s: MUTATE %c%d", w, bank, slot); break;
        case UndoLabel::Generate: toast("%s: GEN %c%d", w, bank, slot); break;
        case UndoLabel::Kit: toast("%s: bank %c kit", w, bank); break;
        case UndoLabel::Section: toast("%s: section edit", w); break;
        case UndoLabel::Capture: toast("%s: CAPTURE %c%d", w, bank, slot); break;
        case UndoLabel::Quantize: toast("%s: quantize / humanize %c%d", w, bank, slot); break;
        case UndoLabel::Auto: toast("%s: song automation", w); break;
        case UndoLabel::Follow: toast("%s: track %d follow action, %c%d", w, t + 1, bank, slot); break;
        case UndoLabel::Fx:
            if (i.param == kUndoFxChoke) toast("%s: track %d choke group", w, t + 1);
            else if (i.param == kUndoFxGroup) toast("%s: group %d", w, int(i.scene));
            else if (i.param == kUndoFxGroupOf) toast("%s: track %d group", w, t + 1);
            else toast("%s: effect", w);
            break;
        case UndoLabel::Mastering: toast("%s: mastering", w); break;
        case UndoLabel::Clip: toast("%s: clip %c%d, track %d", w, bank, slot, t + 1); break;
        case UndoLabel::None: toast("%s", w); break;
    }
}

// --- commands ---------------------------------------------------------------------------------

void Engine::command(const Command& c) {
    // Once the updater can write a boot request, no new project edits may miss the checkpoint.
    if (upd_committing_ && c.type != Cmd::NoteOff && c.type != Cmd::Panic && c.type != Cmd::Stop) return;
    // A NaN or inf from the UI (or a bug) would stay in a glide, filter or the tempo for good, and
    // the master would be silent until a restart. The name commands carry bytes in f, not a value.
    if (!std::isfinite(c.f) && c.type != Cmd::SetPatternName && c.type != Cmd::ProjectName && c.type != Cmd::SetTrackName) return;
    if (c.type == Cmd::MidiIn) {         // a keyboard or controller (midi_in.cpp): plays through the commands below
        midi_in_command(c);
        return;
    }
    if (c.type == Cmd::MidiLearn) {      // MIDI learn (midi_learn.cpp, SM20)
        midi_learn_command(c);
        return;
    }
    if (c.type == Cmd::Expansion && c.param == kXpKeep) { xp_command(c); return; }
    // Touch and wheel cursors are independent. Check the audible choice here,
    // before cancelling its lease or invalidating an outstanding preview load.
    if (hear_.track >= 0 && slist_->filter) {
        if (c.type == Cmd::SampleAudition) return;
        if (c.type == Cmd::SampleAssign &&
            (hear_.track != c.track || hear_.entry != c.param || hear_.gen != uint32_t(c.b) ||
             hear_.gen != slist_->gen || !hear_.serial)) {
            toast("Check the preview before assigning");
            return;
        }
    }
    if ((c.type == Cmd::PresetBrowse && c.a != 1) || c.type == Cmd::Panic || c.type == Cmd::SampleClear ||
        c.type == Cmd::SampleAssign || c.type == Cmd::SampleAudition ||
        (c.type == Cmd::SampleBrowse && c.a != 9 && c.a != 0)) xp_cancel();
    if (c.type == Cmd::FxListen) { fx_listen_command(c); return; }
    // Editing an isolated stage slot must not thaw a frozen instrument.
    if (c.type == Cmd::Stage && c.param != kStageLaunch && c.param != kStageRecall) {
        stage_command(c);
        return;
    }
    if (c.type == Cmd::MusicCreate && c.param == kMusicCopyGroove) { music_create(c); return; }
    if (clock_refuses(c)) return;        // following a MIDI clock: its transport and tempo
    const bool preserve_freeze = freeze_state_ != kFreezeIdle &&
        freeze_edit_seq_ == edit_seq_ && freeze_command_keeps_cache(c);
    if (freeze_state_ != kFreezeIdle && !preserve_freeze) freeze_clear("source or transport changed");
    if (pressure_->command(c)) return;   // live pad pressure: not an edit, no undo
    // Every command may change what a track resolves to (TrackRt::Resolved), except these
    // performance moves: notes, the crossfader (part of the key itself), the XY pad, the
    // performance mixer, the beat repeat and note repeat, MIDI clock ticks, which never reach a track's resolve
    // inputs. A new command is a resolve input until it is added here.
    switch (c.type) {
        case Cmd::Nop: case Cmd::NoteOn: case Cmd::NoteOff: case Cmd::Crossfader: case Cmd::XyFx:
        case Cmd::PerfFx: case Cmd::PerfLooper: case Cmd::KillEq: case Cmd::PerfGlide: case Cmd::PerfShape:
        case Cmd::SendThrow: case Cmd::OverClear:
        case Cmd::BeatRepeat: case Cmd::NoteRepeat: case Cmd::RepeatRate: case Cmd::MidiClockIn:
        case Cmd::ClickOut: case Cmd::StartInClip: case Cmd::TempoGlide: case Cmd::SampleAudition:
        case Cmd::FavMachine: case Cmd::FavPreset: break;
        case Cmd::Resample: case Cmd::ResampleSet: case Cmd::SetTrackName: case Cmd::TrackFreeze: break;
        case Cmd::SampleEdit: case Cmd::SampleEditSet: break;   // the result marks its own edit (sample_edit.cpp)
        case Cmd::SampleDelete: case Cmd::SampleRename: break;   // WG1: a file of the card, not the project
        case Cmd::Song: break;   // WM3-WM5: what it changes (a pattern, a section) dirties on its own
        case Cmd::ClipLaunch: case Cmd::FollowSet: break;   // LV37: no track's resolve input
        default: resolve_dirty(); break;
    }
    handle(c);
    rec_check_replace();
    if (preserve_freeze && freeze_state_ != kFreezeIdle) freeze_edit_seq_ = edit_seq_;
}

// A knob moves what is heard: the scene the crossfader is nearer to when that scene stores the
// parameter, else the track's own value. Without this, a captured scene would mute every knob.
float* Engine::edit_slot(int t, int param, int* scene_out) {
    const int sc = edit_scene(*live_, t, param, xfade_);
    if (scene_out) *scene_out = sc;
    return sc >= 0 ? &live_->scenes[sc].value[t][param] : &live_->tracks[t].params[param];
}

// Mixer moves (level, pan, sends) are playing, not editing: no undo record.
void Engine::mix_edit(int t, int param, float v, bool absolute) {
    mix_ref_ramping_ &= ~(uint64_t(1) << t);   // a hand on this strip wins the recall
    float* slot = edit_slot(t, param);
    *slot = clamp01(absolute ? v : *slot + v);
}

void Engine::edit_param(int t, int param, float v, bool absolute) {
    if (param == kPVolume || param == kPPan || param == kPDelay || param == kPReverb || param == kPChorus)
        mix_ref_ramping_ &= ~(uint64_t(1) << t);
    Track& tr = live_->tracks[t];
    if (param != kPSteps) {
        int sc = -1;
        float* slot = edit_slot(t, param, &sc);
        if (sc >= 0) {
            const float before = *slot, after = clamp01(absolute ? v : before + v);
            if (after == before) return;
            *slot = after;
            undo_->push_scene(sc, t, param, true, before, true, after, frame_);
            return;
        }
    }
    if (param == kPSteps) {
        const int len = track_slot(*live_, edit_pat(t), t).length;
        if (absolute) {
            set_track_length(t, param_index(param_def(MachineId(tr.machine), kPSteps), v) + 1);
            return;
        }
        TrackRt& r = tr_[t];
        r.steps_acc += v;
        const float step = 1.0f / 32.0f;   // a step per 1/32 of the knob's range, as before SQ3's 64
        const int d = take_steps(r.steps_acc, step);
        if (d != 0) set_track_length(t, len + d, true);
        return;
    }
    const float before = tr.params[param];
    const float after = clamp01(absolute ? v : before + v);
    if (after == before) return;
    tr.params[param] = after;
    undo_->push_param(t, param, before, after, frame_, !absolute || set_merges_);   // a knob turn merges, a set does not (a controller's moves do: midi_in.cpp)
}

void Engine::set_track_length(int t, int len, bool turn) {
    len = len < 1 ? 1 : (len > kTrackSteps ? kTrackSteps : len);
    set_track_shape(t, len, -1, -1, turn);
}

// The track's length, speed or play mode in the current pattern (-1: unchanged). One undo step
// per knob gesture (turn), as the length always had.
void Engine::set_track_shape(int t, int len, int speed, int mode, bool turn) {
    if (((vary_mask_ >> t) & 1u) && edit_pat(t) == vary_pat_) vary_end(true);   // the length knob (vary.cpp)
    TrackSlot& ts = track_slot(*live_, edit_pat(t), t);
    const uint8_t nl = len < 0 ? ts.length : uint8_t(len);
    const uint8_t ns = speed < 0 ? ts.speed : uint8_t(speed);
    const uint8_t nm = mode < 0 ? ts.mode : uint8_t(mode);
    if (ts.length == nl && ts.speed == ns && ts.mode == nm) return;
    TrackPattern& tp = tp_scratch_;
    track_get(*live_, edit_pat(t), t, tp);
    const TrackPattern before = tp;
    tp.length = ts.length = nl;
    tp.speed = ts.speed = ns;
    tp.mode = ts.mode = nm;
    if (turn && undo_->merge_length(edit_pat(t), t, tp, frame_)) return;   // a knob turn: one undo step
    undo_->push_track_pattern(edit_pat(t), t, before, tp);
    if (turn) undo_->mark_length(frame_);
}

// BARS (WM14, core/bars.hpp): steps and speed as one value, the old cycle copied into new bars.
// One undo step per knob gesture, as the length.
void Engine::set_track_bars(int t, int value, bool turn) {
    if (((vary_mask_ >> t) & 1u) && edit_pat(t) == vary_pat_) vary_end(true);
    TrackPattern& tp = tp_scratch_;
    track_get(*live_, edit_pat(t), t, tp);
    int bars = value;
    if (turn) {
        const TrackSlot& ts = track_slot(*live_, edit_pat(t), t);
        const int b16 = bar16();
        int i = bars_choice(ts, b16);
        const int t16 = track_time16(ts);
        // From a length between two choices, the first detent lands on the next choice that way.
        if (t16 < b16) i += value > 0 ? value - 1 : 0;
        else i += value < 0 && t16 != kBarsList[i] * b16 ? value + 1 : value;
        bars = kBarsList[i < 0 ? 0 : (i >= kBarsChoices ? kBarsChoices - 1 : i)];
    }
    const TrackPattern before = tp;
    TrackPattern& after = tp_bars_;
    const BarsResult r = track_set_bars(before, bars, after, bar16());
    if (!r.changed) return;
    if (!track_put(*live_, edit_pat(t), t, after)) pool_full_toast();
    undo_->begin_group(UndoLabel::Length);
    if (!(turn && undo_->merge_length(edit_pat(t), t, after, frame_))) {
        undo_->push_track_pattern(edit_pat(t), t, before, after);
        if (turn) undo_->mark_length(frame_);
    }
    const ShownName n = track_shown(*live_, t);
    if (r.merged > 0)
        toast("%s: %d %s at %s, %d trig%s merged", n.s, bars, bars == 1 ? "bar" : "bars", speed_name(after.speed),
              r.merged, r.merged == 1 ? "" : "s");
    else
        toast("%s: %d %s at %s", n.s, bars, bars == 1 ? "bar" : "bars", speed_name(after.speed));
}

void Engine::shape_command(const Command& c) {
    const TrackSlot& ts = track_slot(*live_, edit_pat(c.track), c.track);
    if (c.type == Cmd::SetTrackSpeed) {
        int sp = c.a;
        if (c.b == 1) {   // a turn along the knob order, 1/4X .. 2X
            int i = 0;
            while (i < kSpeeds - 1 && kSpeedOrder[i] != ts.speed) i++;
            i += c.a;
            sp = kSpeedOrder[i < 0 ? 0 : (i >= kSpeeds ? kSpeeds - 1 : i)];
        }
        if (sp < 0 || sp >= kSpeeds) return;
        undo_->begin_group(UndoLabel::Shape);   // a turn merges into its gesture's record (set_track_shape)
        set_track_shape(c.track, -1, sp, -1, c.b == 1);
    } else {
        int mode = c.b == 1 ? ts.mode + c.a : c.a;
        if (c.b == 1) mode = mode < 0 ? 0 : (mode >= kPlayModes ? kPlayModes - 1 : mode);
        if (mode < 0 || mode >= kPlayModes) return;
        undo_->begin_group(UndoLabel::Shape);
        set_track_shape(c.track, -1, -1, mode, c.b == 1);
    }
}

bool Engine::step_write(int t, int s, const Step& v) {
    Project& p = *live_;
    if (v.empty() && step_get(p, edit_pat(t), t, s).empty()) return true;   // nothing there, nothing to take
    Step& d = step_at(p, edit_pat(t), t, s);
    if (&d == &p.pool.sink) {
        pool_full_toast();
        return false;
    }
    d = v;
    return true;
}

// WM15: the limiter's meter and warning (engine/gr_meter.hpp), once a block.
// LV42: the clip indicator's detection (over_flags.hpp), once a block: the tracks' chain peaks the
// mixer's loop measured, the group buses', and the master's gain reduction.
void Engine::over_block() {
    for (int k = 0; k < njobs_; k++) {
        const int t = job_track_[k];
        if (outs_[t].peak > OverFlags::kLevel) over_.track(t, frame_);
    }
    for (int g = 0; g < mach::Mixer::kGroups; g++)
        if (mixer_->group_peak(g) > OverFlags::kLevel) over_.group(g, frame_);
    if (mixer_->gain_reduction_db() >= OverFlags::kMasterGrDb) over_.master_over(frame_);
}

void Engine::gain_reduction(int frames) {
    gr_.update(mixer_->gain_reduction_db(), frames, rate_, bar_ticks() * double(tick_frames()), playing_);
}

void Engine::pool_full_toast() { toast("Pattern memory full: clear a pattern"); }

void Engine::switch_pattern(int pattern) {
    if (vary_mask_ != 0 && pattern % kPatternSlots != vary_pat_) vary_end(true);   // moving on keeps (vary.cpp)
    resolve_dirty();
    live_->pattern = uint8_t(pattern % kPatternSlots);
    all_stopped_ = false;   // a launch ends STOP ALL
    stop_all_pending_ = false;
    for (int t = 0; t < kMaxTracks; t++) tr_[t].clip_stopped = false;
    clips_clear();   // LV37: a pattern launch brings every track back to its row
    queued_ = 255;
    chain_jump_ = -1;
    chain_jump_line_ = false;
    cycle_step_ = uint32_t(next_step_);
    cycle_start_ = cycle_step_;
    for (int t = 0; t < kMaxTracks; t++) tr_[t].early_pat = -1;
    for (int t = 0; t < kMaxTracks; t++)   // pad pressure outlives a pattern only under a held key
        if (tr_[t].ndown == 0) pressure_->release(t);
    used_dirty_ = true;
    kit_sync();   // SQ10: a bank with another kit brings its sound in at this line
}

void Engine::all_notes(bool kill) {
    for (int t = 0; t < kMaxTracks; t++) {
        if (kill) cut(t, tr_[t].m);
        else tr_[t].m->release_all();
    }
    if (kill) { click_->stop(); click_low_->stop(); }
}

void Engine::cut(int t, mach::Machine* m) {
    TrackRt& r = tr_[t];
    // Nothing to hear: pending trigs and envelopes go at once. The MIDI machine makes no sound to
    // fade, and its Note Offs should not wait for a fade's end.
    if (!m->active() || m == &bank_->track(t).midi) {
        m->kill_all();
        return;
    }
    if (r.fading == m) return;               // already on its way out
    if (r.fading != nullptr) cut_now(t);     // one fade a track: the older one ends here
    r.fading = m;
    r.fade_gain = 1.0f;
}

void Engine::cut_now(int t) {
    TrackRt& r = tr_[t];
    r.rise_gain = 1.0f;
    if (r.fading != nullptr) r.fading->kill_all();
    r.fading = nullptr;
    werk_idle(t);
    sub_idle(t);
}

void Engine::werk_idle(int t) {
    TrackRt& r = tr_[t];
    mach::PolyWerk& werk = bank_->track(t).werk;
    if (werk.synth() == nullptr || r.m == &werk || r.fading == &werk) return;
    werk_pool_->give_back(werk.detach());
}

// apply_machine takes a synth from the pool only once; a project switch applies the tracks in
// order, so track 1 could find the pool full while tracks 5-8 still held theirs and stay silent
// for good (review WK-1). Asked again every block until one is free.
void Engine::werk_retry(int t) {
    TrackRt& r = tr_[t];
    TrackMachines& mm = bank_->track(t);
    if (r.m == &mm.werk && mm.werk.synth() == nullptr) {
        if (auto* s = werk_pool_->acquire()) {
            mm.werk.set_tables(werk_tables_);
            mm.werk.attach(s);
            mm.werk.set_tick_frames(tick_frames());
            r.prepared_valid = false;
        }
    } else if (r.m == &mm.sub && mm.sub.synth() == nullptr) {
        if (auto* s = sub_pool_->acquire()) {
            mm.sub.attach(s);
            mm.sub.set_tick_frames(tick_frames());
            r.prepared_valid = false;
        }
    }
}

void Engine::sub_idle(int t) {
    TrackRt& r = tr_[t];
    mach::SubWerk& sub = bank_->track(t).sub;
    if (sub.synth() == nullptr || r.m == &sub || r.fading == &sub) return;
    sub_pool_->give_back(sub.detach());
}

void Engine::set_werk_tables(const mach::PolyWerkTables* tables) {
    werk_tables_ = tables;
    for (int t = 0; t < kMaxTracks; t++) {
        bank_->track(t).werk.set_tables(tables);
        tr_[t].prepared_valid = false;   // a WAVE table already chosen is looked up again
    }
}

namespace {
// The machine's stereo render, when it has one this block: VA POLY, WAVE POLY and FM4 with WID up,
// POLYWERK, SAMPLER, LOOP, GRAIN, E-PIANO, ORGAN and STRINGS always.
mach::PolyMachine* wide_of(TrackMachines& r, mach::Machine* m) {
    if (m == nullptr) return nullptr;
    if (m == &r.poly && r.poly.stereo()) return &r.poly;
    if (m == &r.wpoly && r.wpoly.stereo()) return &r.wpoly;
    if (m == &r.fm4 && r.fm4.stereo()) return &r.fm4;
    if (m == &r.pluck && r.pluck.stereo()) return &r.pluck;   // PLUCK and SUPER, as FM4 (53)
    if (m == &r.super && r.super.stereo()) return &r.super;
    if (m == &r.noise) return &r.noise;                        // NOISE always: its two sides are decorrelated noise
    if (m == &r.epiano) return &r.epiano;     // the keys always render stereo: tremolo, rotary, ensemble (27)
    if (m == &r.organ) return &r.organ;
    if (m == &r.strings) return &r.strings;
    if (m == &r.werk) return &r.werk;
    if (m == &r.sampler) return &r.sampler;   // a stereo sample keeps its image
    if (m == &r.loop) return &r.loop;
    if (m == &r.grain) return &r.grain;
    if (m == &r.rack) return &r.rack;         // the drum rack, the SAMPLER's voice (55)
    return nullptr;
}
}  // namespace

// The fading machine's block, scaled by a linear ramp to zero, added into the track's block
// (both sides of a stereo track); when it is the track's own machine its output is already in
// the block and is scaled in place.
// The track's own machine, back from a fade (apply_machine): up to full over kCutFrames.
void Engine::fade_rise(TrackRt& r, float* l, float* rr, int frames) {
    const float step = 1.0f / float(kCutFrames);
    float g = r.rise_gain;
    for (int i = 0; i < frames; i++) {
        g = g + step < 1.0f ? g + step : 1.0f;
        l[i] *= g;
        if (rr) rr[i] *= g;
    }
    r.rise_gain = g;
}

void Engine::fade_cut(int t, float* l, float* rr, int frames, float* sl, float* sr) {
    TrackRt& r = tr_[t];
    const float step = 1.0f / float(kCutFrames);
    float g = r.fade_gain;
    if (r.fading == r.m) {
        for (int i = 0; i < frames; i++) {
            g = g > step ? g - step : 0.0f;
            l[i] *= g;
            if (rr) rr[i] *= g;
        }
    } else if (mach::PolyMachine* w = rr != nullptr ? wide_of(bank_->track(t), r.fading) : nullptr) {
        std::memset(sl, 0, sizeof(float) * size_t(frames));
        std::memset(sr, 0, sizeof(float) * size_t(frames));
        w->render_add_stereo(sl, sr, frames);
        for (int i = 0; i < frames; i++) {
            g = g > step ? g - step : 0.0f;
            l[i] += g * sl[i];
            rr[i] += g * sr[i];
        }
    } else {
        std::memset(sl, 0, sizeof(float) * size_t(frames));
        r.fading->render_add(sl, frames);
        for (int i = 0; i < frames; i++) {
            g = g > step ? g - step : 0.0f;
            const float v = g * sl[i];
            l[i] += v;
            if (rr) rr[i] += v;
        }
    }
    r.fade_gain = g;
    // The cut gives a Werk synth back to the shared pool: the audio thread does that after the jobs.
    if (g <= 0.0f) job_flags_[t] = uint8_t(job_flags_[t] | kJobCut);
}

void Engine::handle(const Command& c) {
    if (c.type == Cmd::XyLayout) { xy_edit(c); return; }
    if (xy_learning_ && xy_learn_turn(c)) return;
    Project& p = *live_;
    // MUTATE and GEN (vary.cpp): UNDO while a candidate plays is REVERT; an edit of steps, REC, a
    // save keep it first, so the undo ring holds the steps in the order they were heard.
    // GEN's candidate (spine.cpp) ends the same ways: UNDO reverts, a jog push keeps, an edit keeps it first.
    if (spine_cand_) {
        if (c.type == Cmd::Undo) {
            spine_end(false);
            return;
        }
        if (c.type == Cmd::VaryEnd) {
            spine_end(c.a != 0);
            return;
        }
        if (vary_settles(c.type) || c.type == Cmd::Mutate || c.type == Cmd::Generate) spine_end(true);
    }
    if (vary_mask_ != 0) {
        if (c.type == Cmd::Undo) {
            vary_end(false);
            edited_ = true;
            ++edit_seq_;
            return;
        }
        if (vary_settles(c.type)) vary_end(true);
    }
    // D1: UNDO again while UNDO's swap back waits for the line cancels it; UNDO right after a
    // project switch swaps the previous project back (storage_engine.cpp). Neither is an edit.
    if (c.type == Cmd::Undo) {
        if (pq_back_ && pq_state_ >= 2) {
            project_cancel(false);
            return;
        }
        if (project_undo_back()) return;
    }
    switch (c.type) {   // what is worth an autosave: everything but transport and performance moves
        case Cmd::Nop: case Cmd::Play: case Cmd::PlayFromTop: case Cmd::Stop: case Cmd::NoteOn:
        case Cmd::NoteOff: case Cmd::Fill: case Cmd::BeatRepeat: case Cmd::XyFx: case Cmd::Crossfader:
        case Cmd::Save: case Cmd::Load: case Cmd::RecordArm: case Cmd::ClipStop: case Cmd::SceneRecall:
        case Cmd::ClipCopy: case Cmd::ClipClear: case Cmd::CopyTrack: case Cmd::CopyPattern:
            break;   // mark edits only after capacity checks
        case Cmd::SetRecordTo: break;   // a session setting, not saved
        case Cmd::Stage: stage_command(c); return;
        case Cmd::Expansion: xp_command(c); return;
        case Cmd::MusicCreate: music_create(c); return;
        case Cmd::MixReference: mix_reference_command(c); return;
        case Cmd::TrackFreeze: freeze_command(c); return;
        case Cmd::InputMonitor: input_monitor_command(c); return;
        case Cmd::PerfFx: case Cmd::PerfLooper: case Cmd::KillEq: case Cmd::PerfGlide: case Cmd::PerfShape:
            if (const char* t = perf_->command(c, tempo(), float(bar_ticks()) * tick_frames())) toast("%s", t);
            if (c.type == Cmd::PerfFx) lane_perf_moved();   // a recording pass writes it (capture.cpp)
            return;   // live state (engine/perfmix.hpp): not saved, not an edit
        case Cmd::SendThrow:   // WM16: live state, as the performance mixer
            if (c.track < live_->track_count) perf_->send_throw(c.track, c.a != 0);
            return;
        case Cmd::OverClear:   // LV42: live state, nothing saved, no undo
            over_.clear(uint8_t(c.param), c.param == kOverGroup ? int(c.a) : int(c.track));
            return;
        case Cmd::LaneTouch: capture_command(c); return;   // a Q-Link held: not an edit
        case Cmd::Energy: case Cmd::Transpose: moves_command(c); return;   // likewise (moves.cpp)
        case Cmd::Euclid: case Cmd::CopyRange: case Cmd::ModSet: case Cmd::MuteState: case Cmd::TempoRamp:
        case Cmd::VariSpeed: case Cmd::LiveRnd: case Cmd::Lock:
            seq_extras_command(c); return;   // sequencer extras (seqextras.cpp): marks its own edits
        case Cmd::Mutate: case Cmd::Generate: case Cmd::VaryEnd: case Cmd::VarySet:
            vary_command(c); return;   // MUTATE and GEN (vary.cpp): marks its own edits
        case Cmd::Spine: spine_command(c); return;   // GEN SONG (spine.cpp): marks its own edits
        case Cmd::PerformReset: perform_reset_command(c); return;   // likewise (moves.cpp, LV30)
        case Cmd::Song: song_command(c); return;   // HOLD, NEXT, BACK TO SONG, ARR REC (song.cpp)
        case Cmd::ClipLaunch: clip_command(c); return;   // live state (clips.cpp, LV37): not saved, not an edit
        case Cmd::FollowSet: follow_command(c); return;   // a clip's follow action (clips.cpp): marks its own edit
        case Cmd::NoteRepeat: case Cmd::RepeatRate: roll_command(c); return;   // likewise (rolls.cpp)
        case Cmd::JamRec: jam_command(c); return;   // a recording of the set (jamrec.cpp)
        case Cmd::Resample: case Cmd::ResampleSet: resample_command(c); return;   // resample.cpp
        case Cmd::InLooper: case Cmd::InLooperSet: il_command(c); return;   // input_looper_engine.cpp
        case Cmd::MidiClockMode: case Cmd::MidiClockIn: clock_command(c); return;   // midiclock.cpp
        case Cmd::TempoGlide:   // likewise the rig's (LV29)
            set_tempo_glide(c.a);
            if (pq_state_ == 2) glide_plan();   // a change already waiting glides from here
            toast("Tempo glide: %s", tempo_glide_name(glide_));
            return;
        case Cmd::ClickOut:   // the rig's setting (session.cfg), not the project's: not an edit
            set_click_out(c.a);
            toast(out_channels_ < 4 ? "Click out: %s (no outputs 3/4 here: MAIN)" : "Click out: %s",
                  click_out_name(click_out_));
            return;
        case Cmd::Setting: settings_command(c); return;   // SETTINGS (settings_engine.cpp, 23)
        case Cmd::XfSide: case Cmd::Cue: case Cmd::SoloCue:
            xf_cue_command(c); return;   // the crossfader's sides, the cue (crossfade.cpp): sides are edits there
        case Cmd::StartInClip:   // the rig's setting (session.cfg), like CLICK OUT (LV28)
            set_start_clip(c.a != 0);
            toast("Start in: %s", start_clip_ ? "CLIP" : "STEP SEQ");
            return;
        case Cmd::ProjectName: case Cmd::ProjectSave: case Cmd::ProjectSaveAs: case Cmd::ProjectLoad:
        case Cmd::ProjectNew: case Cmd::ProjectDuplicate: case Cmd::ProjectDelete: case Cmd::ProjectRename: case Cmd::ProjectRecover:
        case Cmd::ProjectEarlier: case Cmd::ProjectEarlierOpen:
        case Cmd::ProjectStageList: case Cmd::ProjectStageOpen: case Cmd::ProjectStageDiscard:
        case Cmd::ProjectRescan: case Cmd::ProjectCancel:   // (ProjectCancel reached no one before LV23)
            project_command(c); return;   // projects (storage_engine.cpp)
        case Cmd::SetListNext: case Cmd::SetListGo: case Cmd::SetListAppend: case Cmd::SetListRemove:
        case Cmd::SetListMove: case Cmd::SetListClear: case Cmd::SetListEnd: setlist_command(c); return;   // the set list (LV23)
        case Cmd::Panic:
            if (stage_.pending >= 0 && queued_ == stage_.pattern && chain_jump_ < 0) queued_ = 255;
            stage_.pending = -1;
            stage_.left = 0;
            stage_.touch_fill = false;
            panic_play(); return;   // SHIFT + STOP ALL: playing on (panic.cpp); not an edit
        case Cmd::PresetPreview: preset_preview_command(c); return;
        case Cmd::PresetBrowse: case Cmd::PresetLoad: case Cmd::PresetStep: case Cmd::PresetName:
        case Cmd::PresetSave: case Cmd::PresetRename: case Cmd::PresetDelete: case Cmd::PresetRescan:
            preset_command(c); return;   // presets (storage_presets.cpp): marks its own edits
        case Cmd::SampleBrowse: case Cmd::SampleAssign: case Cmd::SampleClear: case Cmd::SampleAudition: case Cmd::RackPad: case Cmd::RackSplit:
        case Cmd::SampleDelete: case Cmd::SampleRename:
            sample_command(c); return;   // samples (samples_engine.cpp): marks its own edits
        case Cmd::SampleEdit: case Cmd::SampleEditSet: sample_edit_command(c); return;   // sample_edit.cpp
        case Cmd::BrowseMachine:   // the machine browser (storage_presets.cpp, 14 MR6): marks its own edits
            if (c.track < p.track_count) browse_machine(c.track, c.a, c.b);
            return;
        case Cmd::FavMachine: case Cmd::FavPreset: fav_command(c); return;   // the card's, not an edit
        case Cmd::FxUser: fx_user_command(c); return;   // the user effect presets (fx_user.cpp): the card's, not an edit
        case Cmd::Undo: case Cmd::Redo:
            if (preset_browsing_) preset_browse_end(true);   // the browse is kept, then taken back
            edited_ = true; ++edit_seq_; break;
        default: edited_ = true; ++edit_seq_; break;
    }
    const int t = c.track < p.track_count ? c.track : -1;
    const bool edit_track = t >= 0;
    switch (c.type) {
        case Cmd::Nop: break;
        // transport
        case Cmd::Play:
            countin_on_ = false;
            if (!playing_) {
                playing_ = true;
                if (queued_ != 255) {
                    const int jump = chain_jump_;
                    switch_pattern(queued_);
                    if (jump >= 0) chain_land(jump);   // SQ7
                }
                if (arr_state_ == 1) arr_cycle();   // ARR REC (WM5): the take starts with PLAY
                arp_resync(song_ticks_);
            }
            break;
        case Cmd::PlayFromTop: {
            countin_on_ = false;
            hand_clear();   // WM3: the song from the top, as written
            next_step_ = 0;   // the slot's length (section_enter) counts from the top
            song_step_ = 0;
            const int jump = chain_jump_;
            if (queued_ != 255) {
                p.pattern = uint8_t(queued_);
                queued_ = 255;
                chain_jump_ = -1;
                chain_jump_line_ = false;
                if (jump >= 0) chain_land(jump);   // SQ7
            } else if (p.chain_on && p.chain_len > 0) {   // the song from its first slot
                p.pattern = p.chain[0];
                chain_land(0);   // SQ7
            }
            kit_sync();   // SQ10: the pattern's bank's kit
            used_dirty_ = true;
            clear_pending();
            cycle_start_ = 0;
            arp_resync(0.0);
            playing_ = true;
            clk_top_ = true;   // MIDI clock out: START (midiclock.cpp)
            tick_ = 0.0;
            song_ticks_ = 0.0;
            next_step_ = 0;
            cycle_step_ = 0;
            song_step_ = 0;
            retro_clear();   // CAPTURE's positions count from play
            for (int i = 0; i < kMaxTracks; i++) tr_[i].skip_step = -1;
            if (arr_state_ == 1) arr_cycle();   // ARR REC (WM5): the take starts at the top
            break;
        }
        case Cmd::Stop:
            if (stage_.pending >= 0 && queued_ == stage_.pattern && chain_jump_ < 0) queued_ = 255;
            stage_.pending = -1;
            stage_.left = 0;
            stage_.touch_fill = false;
            countin_on_ = false;
            if (recording_) rec_arm(false, 0);   // STOP ends the pass (one undo step) and disarms
            apply_pending(true);   // a quantized mute waiting for a bar that will not come
            if (scene_pending_ >= 0) snap_xfade(float(scene_pending_));   // a scene recall, likewise
            scene_pending_ = -1;
            if (pick_side_ >= 0) scene_pick_now(pick_side_, pick_slot_);   // and a scene pick
            if (perf_reset_pending_) perform_reset_now();   // and RESET PERFORM (LV30)
            if (song_back_pending_) song_back_now();   // and BACK TO SONG (WM3)
            if (arr_state_ == 2) arr_end();   // STOP ends an ARR REC take (WM5)
            pressure_->reset();    // notes are released: no pressure rides into the next play
            playing_ = false;
            clips_home();   // LV37: STOP puts the tracks back on their row (a launch made stopped stays queued)
            stop_all_pending_ = all_stopped_ = false;   // STOP ALL ends with the transport
            clear_pending();
            if (c.a == 1) { arp_panic(); roll_panic(); midi_panic(); }   // STOP twice / panic: arps, rolls, MIDI out
            all_notes(c.a == 1);
            for (int i = 0; i < kMaxTracks; i++) tr_[i].lock_mask = 0;   // knobs show the track again
            if (c.a == 1) {
                tick_ = 0.0;
                song_ticks_ = 0.0;
                next_step_ = 0;
                cycle_step_ = 0;
                cycle_start_ = 0;
                song_step_ = 0;
                clips_clear();
                retro_clear();
                for (int i = 0; i < kMaxTracks; i++) tr_[i].playing_step = 255;
                panic();   // and the tails and the perf FX that feed them (panic.cpp)
            }
            break;
        case Cmd::SetTempo:
        case Cmd::NudgeTempo: {   // one undo step per gesture (D5): turns and sets within kTempoGesture
            const float before = p.bpm;
            const float b = c.type == Cmd::SetTempo ? c.f : p.bpm + c.f;
            p.bpm = b > 30.0f ? (b < 300.0f ? b : 300.0f) : 30.0f;   // NaN-safe
            undo_->push_tempo(before, p.bpm, frame_, kTempoGesture);
            hand_take(kSecTempo);   // WM3
            break;
        }
        case Cmd::Metronome: p.metronome = c.a ? 1 : 0; break;
        // tracks
        case Cmd::AddBank:
            if (cpu_peak_ > kCpuGuard) {   // the CPU guard (09 §1): no new tracks near the block's limit
                toast("CPU at %d%%: no new bank", int(cpu_peak_ * 100.0f + 0.5f));
            } else if (p.track_count + kBankTracks <= kMaxTracks) {
                p.track_count = uint8_t(p.track_count + kBankTracks);
                toast("Bank %d added: tracks %d-%d", p.track_count / kBankTracks, p.track_count - 7, p.track_count);
            } else {
                toast("All %d tracks in use", kMaxTracks);
            }
            break;
        case Cmd::SelectTrack: if (edit_track) p.selected = uint8_t(t); break;
        case Cmd::SetMachine:
            if (edit_track && c.a >= 0 && c.a < kMachineCount && c.a != p.tracks[t].machine) {
                Track& tr = p.tracks[t];
                SoundState before, after;
                sound_capture(tr, before);
                track_set_machine(tr, MachineId(c.a));
                sound_capture(tr, after);
                undo_->begin_group(UndoLabel::Machine);
                undo_->push_sound(t, before, after);
                if (preset_browsing_ && browse_track_ == t) preset_browsing_ = false;   // another machine: kept
                apply_machine(t);
                if (fav_recent_touch(fav_, c.a)) fav_publish();   // RECENT (14 §7)
            }
            break;
        case Cmd::SetMute:
            if (edit_track) {
                p.tracks[t].mute = c.a ? 1 : 0;
                pend_mute_ &= ~(1ull << t);
                hand_mute(t);   // WM3: the hand's from now on
            }
            break;
        case Cmd::SetSolo:
            if (edit_track) {
                p.tracks[t].solo = c.a ? 1 : 0;
                pend_solo_ &= ~(1ull << t);
            }
            break;
        case Cmd::SetTrackLength:
            if (edit_track) {
                undo_->begin_group(UndoLabel::Length);
                set_track_length(t, c.a);
            }
            break;
        case Cmd::SetTrackSpeed:
        case Cmd::SetPlayMode:
            if (edit_track) shape_command(c);
            break;
        case Cmd::SetTrackBars:
            if (edit_track) set_track_bars(t, c.a, c.b == 1);
            break;
        case Cmd::SetSwingGrid: {   // SQ11: the playing pattern's
            Pattern& pt = p.patterns[p.pattern];
            int g = c.b == 1 ? int(pt.swing_grid) + c.a : int(c.a);
            g = g < 0 ? 0 : (g >= kSwingGrids ? kSwingGrids - 1 : g);
            pt.swing_grid = uint8_t(g);
            toast("Swing grid %s: pattern %c%d", swing_grid_name(g), pattern_letter(p.pattern), p.pattern % 8 + 1);
            break;
        }
        case Cmd::SetTrackSwing:    // SQ11: the track's share of the pattern's swing
            if (edit_track) {
                int a = c.b == 1 ? int(p.tracks[t].swing) + c.a : int(c.a);
                a = a < 0 ? 0 : (a > 100 ? 100 : a);
                p.tracks[t].swing = uint8_t(a);
            }
            break;
        case Cmd::ClearTrack:
            if (edit_track) {
                TrackPattern& tp = tp_scratch_;
                track_get(p, edit_pat(t), t, tp);
                const TrackPattern before = tp;
                const uint8_t len = tp.length, sp = tp.speed, mode = tp.mode;
                track_pattern_clear(tp);
                tp.length = len;   // the track's shape stays: only its steps go
                tp.speed = sp;
                tp.mode = mode;
                track_put(p, edit_pat(t), t, tp);
                undo_->begin_group(UndoLabel::ClearTrack);
                undo_->push_track_pattern(edit_pat(t), t, before, tp);
                used_dirty_ = true;
                toast("Track %d cleared: UNDO restores", t + 1);
            }
            break;
        case Cmd::CopyTrack:
            if (edit_track && c.a >= 0 && c.a < p.track_count && c.a != t) {
                TrackPattern& tp = tp_scratch_;
                if (!CopyCapacity{}.fits(p, edit_pat(t), t, edit_pat(c.a), c.a)) {
                    pool_full_toast();
                    break;
                }
                edited_ = true;
                ++edit_seq_;
                track_get(p, edit_pat(c.a), c.a, tp);
                const TrackPattern before = tp;
                track_get(p, edit_pat(t), t, tp);
                track_put(p, edit_pat(c.a), c.a, tp);
                undo_->begin_group(UndoLabel::CopyTrack);
                undo_->push_track_pattern(edit_pat(c.a), c.a, before, tp);
                used_dirty_ = true;
            }
            break;
        // steps
        case Cmd::ToggleStep:
        case Cmd::SetStep:
        case Cmd::ClearStep:
        case Cmd::SetStepNote:
        case Cmd::StepChord:
        case Cmd::RackStep: {
            if (!edit_track || c.step >= kTrackSteps) break;
            const Step before = step_get(p, edit_pat(t), t, c.step);
            Step st = before;
            bool on = c.type == Cmd::ToggleStep ? !st.trig() : (c.type == Cmd::SetStep ? c.a != 0 : false);
            if (c.type == Cmd::RackStep) {   // the drum input (55 §6): a pad on or off in the step
                const int pad = c.param;
                if (MachineId(p.tracks[t].machine) != MachineId::Rack || pad < kRackFirstNote || pad >= kRackFirstNote + kRackPads) break;
                if (!st.trig()) {
                    step_make_trig(p, t, st);
                    step_set_notes(st, &pad, 1);
                } else if (!step_has_note(st, pad)) {
                    if (!step_chord_edit(st, pad, 1)) {
                        toast("A step holds 5 pads");
                        break;
                    }
                } else if (step_chord_size(st) == 0) {
                    st = Step{};   // the last pad: the trig goes with its locks
                } else {
                    step_chord_edit(st, pad, 2);
                }
            } else if (c.type == Cmd::StepChord) {
                if (!st.trig() || !step_chord_edit(st, c.a, c.b)) break;
            } else if (c.type == Cmd::SetStepNote) {
                if (!st.trig()) step_make_trig(p, t, st);
                const int one = c.a < 0 ? 0 : (c.a > 127 ? 127 : c.a);
                step_set_notes(st, &one, 1);   // one note: a chord on the step goes (SQ16)
            } else if (on) {
                if (!st.trig()) step_make_trig(p, t, st);
            } else {
                st = Step{};   // a trig removed takes its locks with it
            }
            if (std::memcmp(&before, &st, sizeof st) != 0) {
                if (!step_write(t, c.step, st)) break;
                undo_->begin_group(UndoLabel::Step);
                undo_->push_step(edit_pat(t), t, c.step, before, st, frame_);
                used_dirty_ = true;
            }
            break;
        }
        case Cmd::CopyStep:
            if (edit_track && c.step < kTrackSteps && c.a >= 0 && c.a < kTrackSteps && c.a != c.step) {
                const Step before = step_get(p, edit_pat(t), t, c.a);
                const Step src = step_get(p, edit_pat(t), t, c.step);
                if (!step_write(t, c.a, src)) break;
                undo_->begin_group(UndoLabel::CopyStep);
                undo_->push_step(edit_pat(t), t, c.a, before, src, frame_);
                used_dirty_ = true;
            }
            break;
        // parameters
        case Cmd::NudgeParam:
        case Cmd::SetParam:
        case Cmd::ResetParam:
            if (edit_track && c.param >= 0 && c.param < kTrackParams) {
                // Recording: a Q-Link move on the selected track is motion, recorded as locks.
                if (c.type != Cmd::ResetParam && rec_motion_turn(t, c.param, c.f, c.type == Cmd::SetParam)) break;
                // A macro learning (perform_bank.cpp): the turn is heard, not undone, and goes back
                // when the learning ends.
                if (learn_macro_ >= 0 && c.type != Cmd::ResetParam && param_sceneable(c.param)) {
                    if (learn_touch(uint8_t(t), uint8_t(c.param), *edit_slot(t, c.param)))
                        mix_edit(t, c.param, c.f, c.type == Cmd::SetParam);
                    break;
                }
                // step = 1 on a SetParam: the same undo step as the SetParam before it (the sample sheet's START and
                // LENGTH are one gesture); only while that one's record is the last.
                const bool join = c.type == Cmd::SetParam && c.step == 1 && param_join_ != 0 && undo_->top_group() == param_join_;
                if (!join) undo_->begin_group(UndoLabel::Param);
                if (c.type == Cmd::SetParam) param_join_ = c.step == 0 ? undo_->group() : 0;
                const int sc = edit_scene(p, t, c.param, xfade_);
                const float def = param_def(sc >= 0 ? scene_machine(p, sc, t) : track_machine(p, t), c.param).def;
                if (c.type == Cmd::ResetParam) edit_param(t, c.param, def, true);
                else edit_param(t, c.param, c.f, c.type == Cmd::SetParam);
            }
            break;
        case Cmd::NudgeLock:
            if (edit_track && c.step < kTrackSteps && c.param >= 0 && c.param < kAddrs && c.param != kPSteps) {
                const Step before = step_get(p, edit_pat(t), t, c.step);
                Step st = before;
                TrackRt& r = tr_[t];
                if (addr_is_fx(c.param)) {
                    // FX4b: a lock on an insert's parameter. The turn is the panel's (a = detents, f = the knob's
                    // travel) done on a copy of the slot with the byte the step holds, so a TIME steps its
                    // divisions and a mode its choices as the unlocked knob does.
                    const int slot = fx_addr_slot(c.param), field = fx_addr_field(c.param);
                    mach::FxSlot tmp = p.tracks[t].fx[slot];
                    if (!fx_field_live(tmp, field)) break;
                    const int i = st.find_lock(c.param);
                    const float from = i >= 0 ? lock_value(st.locks[i]) : scene_morph(p, t, c.param, xfade_);
                    fx_field_byte(tmp, field) = fx_value_byte(from);
                    const int det = c.a == 0 ? (c.f < 0.0f ? -1 : 1) : int(c.a);
                    mach::fx_slot_turn(tmp, fx_cmd_field(field), det, std::fabs(c.f), mach::kFxInsert);
                    if (!step_set_lock(st, c.param, fx_byte_value(fx_field_byte(tmp, field)))) {
                        toast("Step %d: %d locks max", c.step + 1, kMaxLocks);
                        break;
                    }
                } else if (step_field_param(c.param)) {
                    if (!st.trig()) break;
                    // Discrete fields move one position per accumulated step width.
                    const ParamDef& d = param_def(track_machine(p, t), c.param);
                    r.steps_acc += c.f;
                    const float w = 1.0f / float(d.steps);
                    const int k = take_steps(r.steps_acc, w);
                    if (k == 0) break;
                    const int idx = param_index(d, step_field_get(st, c.param)) + k;
                    step_field_set(st, c.param, param_value_of_index(d, idx < 0 ? 0 : idx));
                } else {
                    const int i = st.find_lock(c.param);
                    const float from = i >= 0 ? lock_value(st.locks[i]) : scene_morph(p, t, c.param, xfade_);
                    if (!step_set_lock(st, c.param, clamp01(from + c.f))) {
                        toast("Step %d: %d locks max", c.step + 1, kMaxLocks);
                        break;
                    }
                }
                if (std::memcmp(&before, &st, sizeof st) != 0) {   // a turn on held steps: one undo step
                    if (!step_write(t, c.step, st)) break;
                    undo_->push_step_turn(UndoRing::turn_key(UndoRing::kTurnLock, t, c.param), edit_pat(t), t, c.step,
                                          before, st, frame_);
                    used_dirty_ = true;
                }
            }
            break;
        case Cmd::ClearLock:
            if (edit_track && c.step < kTrackSteps) {
                const Step before = step_get(p, edit_pat(t), t, c.step);
                Step st = before;
                step_clear_lock(st, c.param);
                if (std::memcmp(&before, &st, sizeof st) != 0) {
                    step_write(t, c.step, st);   // fewer locks: the step's page is there
                    undo_->begin_group(UndoLabel::Lock);
                    undo_->push_step(edit_pat(t), t, c.step, before, st, frame_);
                }
            }
            break;
        // patterns
        case Cmd::QueuePattern:
            if (c.a >= 0 && c.a < kPatternSlots) {
                chain_jump_ = -1;
                // Playing: it lands on the next launch-quantize line (sequence()), from its top.
                // The playing pattern: cancels a queue; after STOP ALL it starts again at the line.
                if (!playing_) switch_pattern(c.a);
                else if (c.a == p.pattern && !all_stopped_ && !stop_all_pending_ && !clips_away()) queued_ = 255;   // LV37: with a clip off the row, it brings them home
                else queued_ = (c.a == queued_) ? 255 : c.a;
            }
            break;
        case Cmd::SwitchPattern:
            if (c.a >= 0 && c.a < kPatternSlots) switch_pattern(c.a);
            break;
        case Cmd::ClipCopy:
        case Cmd::ClipClear: clip_edit_command(c); break;   // CL9: one track's clip
        case Cmd::ClearPattern:
        case Cmd::CopyPattern: {
            const int src = c.a, dst = c.type == Cmd::ClearPattern ? c.a : int(c.b);
            if (src < 0 || src >= kPatternSlots || dst < 0 || dst >= kPatternSlots) break;
            CopyCapacity plan;
            if (c.type == Cmd::CopyPattern) {
                if (src == dst) break;
                if (CopyCapacity::motion_pages(p, src) > motion_free_pages(p) + CopyCapacity::motion_pages(p, dst)) {
                    toast("Motion memory full: clear a lane");
                    break;
                }
                if (!plan.fits(p, src, 0, dst, 0, p.track_count)) {
                    pool_full_toast();
                    break;
                }
                edited_ = true;
                ++edit_seq_;
            }
            undo_->begin_group(c.type == Cmd::ClearPattern ? UndoLabel::ClearPattern : UndoLabel::CopyPattern);
            for (int k = 0; k < p.track_count; ++k) {
                const int i = c.type == Cmd::ClearPattern ? k : plan.order[k];
                TrackPattern& tp = tp_scratch_;
                track_get(p, dst, i, tp);
                const TrackPattern before = tp;
                if (c.type == Cmd::ClearPattern) track_pattern_clear(tp);
                else track_get(p, src, i, tp);
                if (std::memcmp(&before, &tp, sizeof tp) == 0) continue;
                track_put(p, dst, i, tp);
                undo_->push_track_pattern(dst, i, before, tp);
            }
            for (int i = 0; i < p.track_count; i++) {   // LV37: the clips' follow actions go or come with it
                TrackSlot& d = p.patterns[dst].tracks[i];
                const uint8_t f = c.type == Cmd::ClearPattern ? uint8_t(0) : p.patterns[src].tracks[i].follow;
                if (d.follow == f) continue;
                undo_->push_follow(dst, i, d.follow, f, frame_, true);
                d.follow = f;
            }
            // Record removal then addition within one undo group. Both undo and
            // redo thus release old lane slots and pages before taking new ones.
            static constexpr MotionLaneData empty{};
            const auto old_lanes = motion_lanes(p, dst);
            for (int lane = 0; lane < kMotionLanes; ++lane) {
                if (!((old_lanes >> lane) & 1u)) continue;
                motion_lane_get(p, dst, lane, lane_scratch_);
                undo_->push_motion(dst, lane, lane_scratch_, empty);
            }
            if (c.type == Cmd::ClearPattern) motion_pattern_clear(p, dst);
            else {
                motion_pattern_copy(p, src, dst);
                const auto new_lanes = motion_lanes(p, dst);
                for (int lane = 0; lane < kMotionLanes; ++lane) {
                    if (!((new_lanes >> lane) & 1u)) continue;
                    motion_lane_get(p, dst, lane, lane_scratch_);
                    undo_->push_motion(dst, lane, empty, lane_scratch_);
                }
            }
            if (c.type == Cmd::CopyPattern) {   // SQ11: its groove goes with it (not undoable, as the knob)
                p.patterns[dst].swing = p.patterns[src].swing;
                p.patterns[dst].swing_grid = p.patterns[src].swing_grid;
            }
            used_dirty_ = true;
            if (c.type == Cmd::CopyPattern)
                toast("Pattern %c%d copied to %c%d", pattern_letter(src), src % 8 + 1, pattern_letter(dst), dst % 8 + 1);
            else
                toast("Pattern %c%d cleared: UNDO restores", pattern_letter(dst), dst % 8 + 1);
            break;
        }
        // pattern identity (not undoable: like a track's name, it is not musical content)
        case Cmd::SetPatternColour:
            if (c.a >= 0 && c.a < kPatternSlots) p.pattern_colour[c.a] = uint8_t(uint32_t(c.b) % kTrackColours);
            break;
        case Cmd::SetPatternName:
            if (c.a >= 0 && c.a < kPatternSlots) {
                char name[kPatternNameLen] = {};
                const uint32_t lo = uint32_t(c.b);
                uint32_t hi;
                std::memcpy(&hi, &c.f, 4);
                for (int i = 0; i < 4; i++) {
                    name[i] = char((lo >> (8 * i)) & 0xFF);
                    name[4 + i] = char((hi >> (8 * i)) & 0xFF);
                }
                pattern_set_name(p, c.a, name);
            }
            break;
        case Cmd::KeySet:   // WM1: the project key, or TRANSPOSE's mode
            if (c.param == 1) {
                p.key_follow = key_follow_of(c.a);   // a = 0 FREE, 1 IN KEY, 2 CLOSE
                static constexpr const char* kSay[3] = {"free (semitones, fixed chords)", "in key (transpose, chords)",
                                                        "in key, close voicing"};
                toast("Harmony: %s", kSay[key_follow_step(p.key_follow)]);
            } else {
                p.key_root = uint8_t(((c.a % 12) + 12) % 12);
                p.key_scale = uint8_t(c.b >= 0 && c.b < kScaleCount ? c.b : 0);
                toast("Key: %s %s", kNoteNames[p.key_root], kScales[p.key_scale].name);
            }
            break;
        case Cmd::FxSet: case Cmd::FxPreset: {   // an effect slot (25-effects.md, FX1; b = 2 a Q-Link's turn, FX4; FX7: a preset)
            const bool absolute = c.b == 0;
            const bool turn = c.b == 2;
            if (c.param == kFxTgtSendD) {
                if (edit_track) mix_ref_ramping_ &= ~(uint64_t(1) << t);
                if (edit_track && c.type == Cmd::FxSet) {
                    int d = turn ? (c.a < 0 ? -1 : 1) * int(std::fabs(c.f) * 127.0f + 0.5f) : int(c.a);
                    if (turn && d == 0) d = c.a < 0 ? -1 : 1;
                    const int v = absolute ? int(c.a) : int(p.tracks[t].send_d) + d;
                    p.tracks[t].send_d = uint8_t(v < 0 ? 0 : (v > 127 ? 127 : v));
                }
                break;
            }
            mach::FxSlot* slot = nullptr;
            uint8_t where = 0;
            int panel = -1, group = 0;   // FX4b: the slot's undo address (UndoFx)
            if ((c.param == kFxTgtInsert1 || c.param == kFxTgtInsert2) && edit_track) {
                slot = &p.tracks[t].fx[c.param - kFxTgtInsert1];
                where = mach::kFxInsert;
                panel = c.param - kFxTgtInsert1;
            } else if ((c.param == kFxTgtGroup1 || c.param == kFxTgtGroup2) && edit_track &&
                       p.track_group[t] != 0) {   // FX11: the group the track is in
                slot = &p.group[p.track_group[t] - 1].fx[c.param - kFxTgtGroup1];
                where = mach::kFxInsert;
                panel = kFxPanelGroup1 + c.param - kFxTgtGroup1;
                group = p.track_group[t];
            } else if (c.param == kFxTgtReturnD) {
                slot = &p.fx_return[3];
                where = mach::kFxReturn;
                panel = kFxPanelReturnA + 3;
            } else if (c.param >= kFxTgtReturnA && c.param <= kFxTgtReturnC) {
                slot = &p.fx_return[c.param - kFxTgtReturnA];
                where = mach::kFxReturn;
                panel = kFxPanelReturnA + c.param - kFxTgtReturnA;
            } else if (c.param == kFxTgtMaster1 || c.param == kFxTgtMaster2) {
                slot = &p.fx_master[c.param - kFxTgtMaster1];
                where = mach::kFxMaster;
                panel = kFxPanelMaster1 + c.param - kFxTgtMaster1;
            }
            bool learning_fx = false;   // an insert's parameter turned while a macro learns: heard, not undone
            if (slot != nullptr && panel < 2 && c.type == Cmd::FxSet && (c.b == 0 || c.b == 2)) {
                // FX4b: an insert's parameter while REC plays on the Record To track is motion (locks on the
                // steps passed), while a macro learns it is a target (the edit itself is heard and undone
                // when the learning ends).
                const int field = fx_field_of_cmd(c.step);
                const int addr = field >= 0 ? fx_addr(panel, field) : -1;
                if (addr >= 0 && fx_field_live(*slot, field)) {
                    if (learn_macro_ >= 0) {
                        if (!learn_touch(uint8_t(t), uint8_t(addr), fx_byte_value(fx_field_byte(*slot, field)))) break;
                        learning_fx = true;
                    } else if (c.b == 2 ? rec_motion_fx_turn(t, addr, int(c.a), std::fabs(c.f))
                                        : rec_motion_turn(t, addr, fx_byte_value(uint8_t(c.a < 0 ? 0 : c.a > 127 ? 127 : c.a)), true)) {
                        break;
                    }
                }
            }
            if (slot != nullptr) {
                const mach::FxSlot orig = *slot;
                if (c.type == Cmd::FxPreset) {
                    fx_preset_command(c, *slot, where);
                    if (!(*slot == orig)) preset_audition(p.selected);   // SN14b: hear it with the transport stopped
                } else {
                    fx_slot_command(c, *slot, where);
                }
                if (panel >= 0 && !learning_fx)   // FX4b: undone as one step a knob turn
                    undo_->push_fx(panel, panel < 2 ? t : 0, group, reinterpret_cast<const uint8_t*>(&orig),
                                   reinterpret_cast<const uint8_t*>(slot), int(sizeof orig), frame_);
            }
            break;
        }
        case Cmd::GroupSet: {   // FX11: group buses; FX4b: undone (a fader turn merges within a second)
            const int gi = c.param == kGrpAssign ? -1 : (c.track < kGroups ? int(c.track) : -1);
            uint8_t before[2] = {}, after[2] = {};
            const uint8_t of_before = c.track < kMaxTracks ? p.track_group[c.track] : 0;
            if (gi >= 0) { before[0] = p.group[gi].level; before[1] = p.group[gi].mute; }
            group_command(c);
            if (gi >= 0) {
                after[0] = p.group[gi].level;
                after[1] = p.group[gi].mute;
                undo_->push_fx(kUndoFxGroup, 0, gi + 1, before, after, 2, frame_);
            } else if (c.param == kGrpAssign && c.track < kMaxTracks) {
                const uint8_t of_after = p.track_group[c.track];
                undo_->push_fx(kUndoFxGroupOf, c.track, 0, &of_before, &of_after, 1, frame_);
            }
            break;
        }
        case Cmd::MasteringSet: {   // SN10 / SN11 (mastering_engine.cpp); FX4b: undone
            uint8_t before[16], after[16];
            std::memcpy(before, p.mastering, 8);
            std::memcpy(before + 8, p.sidechain, 8);
            mastering_command(c);
            std::memcpy(after, p.mastering, 8);
            std::memcpy(after + 8, p.sidechain, 8);
            undo_->push_fx(kUndoFxMastering, 0, 0, before, after, 16, frame_);
            break;
        }
        case Cmd::ChokeSet: {
            const uint8_t before = c.track < kMaxTracks ? p.choke_group[c.track] : 0;
            choke_command(c);
            const uint8_t after = c.track < kMaxTracks ? p.choke_group[c.track] : 0;
            undo_->push_fx(kUndoFxChoke, c.track, 0, &before, &after, 1, frame_);
            break;
        }
        case Cmd::SetTrackName:   // 24-track-names.md: the live kit's track
            if (c.track < p.track_count) {
                char name[kNameLen];
                track_name_of(c, name);
                track_set_name(p.tracks[c.track], name);
            }
            break;
        // the click
        case Cmd::SetClickLevel:
        case Cmd::NudgeClickLevel: {
            const float v = c.type == Cmd::SetClickLevel ? c.f : p.click_level + c.f;
            p.click_level = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
            break;
        }
        case Cmd::SetClickSound:
            if ((c.a != 0) != (p.click_sound != 0)) {
                click()->stop();
                p.click_sound = c.a != 0 ? 1 : 0;
            }
            break;
        // live play
        case Cmd::NoteOn:
            if (edit_track && c.a >= 0 && c.a <= 127) last_pad_[t] = uint8_t(c.a);
            if (edit_track)   // the arp plays the held keys (and knows them when it is turned on)
                arp_key(t, uint8_t(c.a < 0 ? 0 : (c.a > 127 ? 127 : c.a)), uint8_t(c.b < 1 ? 1 : (c.b > 127 ? 127 : c.b)), true);
            if (edit_track && !p.tracks[t].arp_on && nevents_ < kMaxEvents) {
                const uint8_t note = uint8_t(c.a < 0 ? 0 : (c.a > 127 ? 127 : c.a));
                const uint8_t vel = uint8_t(c.b < 1 ? 1 : (c.b > 127 ? 127 : c.b));
                // The live TRANSPOSE (moves.cpp), remembered for the key's release; the take keeps
                // the key as played.
                const int heard = moved_note(t, note);
                key_shift_[t][note] = int8_t(heard - int(note));
                events_[nevents_++] = Event{uint8_t(t), uint8_t(heard), vel, 0, 0, 1, 0, 0};
                if (!playing_) tr_[t].lock_mask = 0;   // a pad plays the track's sound, not a step's
                if (recording_) rec_note_on(t, note, vel);
                else if (playing_) retro_note(t, note, vel, tick_, 0.0, true);   // CAPTURE (WM11)
            }
            break;
        case Cmd::NoteOff:
            if (edit_track) arp_key(t, uint8_t(c.a < 0 ? 0 : (c.a > 127 ? 127 : c.a)), 0, false);   // keeps the key list
            if (edit_track && !p.tracks[t].arp_on) {
                const int key = c.a < 0 ? 0 : (c.a > 127 ? 127 : c.a);
                const int heard = key + key_shift_[t][key];
                tr_[t].m->release(uint8_t(heard < 0 ? 0 : (heard > 127 ? 127 : heard)));
            }
            if (edit_track && rec_nopen_ > 0) rec_note_off(t, uint8_t(c.a < 0 ? 0 : (c.a > 127 ? 127 : c.a)));
            if (edit_track && retro_n_ > 0) retro_note_off(t, uint8_t(c.a < 0 ? 0 : (c.a > 127 ? 127 : c.a)));
            if (edit_track && tr_[t].ndown == 0) pressure_->release(t);   // a lost pressure release
            break;
        case Cmd::RecordArm: rec_arm(c.a != 0, int(c.b)); break;   // engine/record.cpp
        case Cmd::Quantize: case Cmd::Humanize: quantize_command(c); break;   // engine/quantize_engine.cpp (SQ17)
        case Cmd::CapturePlayed: retro_capture(); break;            // engine/record.cpp (WM11)
        case Cmd::SetRecQuantize:
        case Cmd::SetRecordTo:
        case Cmd::SetRecLength:
        case Cmd::MotionTouch:
        case Cmd::RecErase: rec_command(c); break;
        case Cmd::ClearLocks:
        case Cmd::ClearMotion:
        case Cmd::SetMotionRes: capture_command(c); break;   // engine/capture.cpp (LV34)
        // perform
        case Cmd::Fill: fill_ = c.a != 0; break;
        case Cmd::BeatRepeat: {
            // 1/4 .. 1/32T (the STRATA port: triplets and the pitch drop).
            const int div = (c.a == 4 || c.a == 6 || c.a == 8 || c.a == 12 || c.a == 16 || c.a == 24 || c.a == 32 ||
                             c.a == 48) ? c.a : 0;
            const bool pitch = c.b == 1;
            if (div == 0) {
                repeat_->hold(false);
                repeat_div_ = 0;
                repeat_pending_ = 0;
                repeat_pitch_ = false;
            } else if (div != repeat_div_ || pitch != repeat_pitch_) {
                repeat_->hold(false);
                repeat_div_ = div;
                repeat_pitch_ = pitch;
                repeat_->set(uint32_t((384.0f / float(div)) * tick_frames()), pitch);
                if (playing_) repeat_pending_ = div;   // engaged on the grid (fire_step)
                else repeat_->hold(true);
            }
            break;
        }
        case Cmd::SceneEditParam:
            if (edit_track && (c.param == kPVolume || c.param == kPPan || c.param == kPDelay || c.param == kPReverb || c.param == kPChorus))
                mix_ref_ramping_ &= ~(uint64_t(1) << t);
            if (edit_track && c.a >= 0 && c.a < kScenes && addr_is_fx(c.param)) {
                // FX4b: an insert's parameter in the scene at that side. b = the detents of the turn, f the knob's
                // travel, done on a copy of the slot as a lock's is. A scene stores bytes for the type the slot
                // holds: another type's are dropped when this one is first written.
                const int sl = scene_slot(p, c.a), k = fx_addr_slot(c.param), field = fx_addr_field(c.param);
                Scene& sc = p.scenes[sl];
                const mach::FxSlot& now = p.tracks[t].fx[k];
                if (now.type == 0 || !fx_field_live(now, field)) break;
                const bool had = scene_has(p, sl, t, c.param);
                if (sc.fx_type[t][k] != now.type) {   // another type's bytes mean something else
                    const uint16_t slot_bits = uint16_t(((1u << kFxFields) - 1u) << (k * kFxFields));
                    sc.fx_mask[t] = uint16_t(sc.fx_mask[t] & ~slot_bits);
                    sc.fx_type[t][k] = now.type;
                }
                mach::FxSlot tmp = now;
                const float before = had ? scene_value(p, sl, t, c.param) : track_value(p, t, c.param);
                fx_field_byte(tmp, field) = fx_value_byte(before);
                mach::fx_slot_turn(tmp, fx_cmd_field(field), c.b == 0 ? (c.f < 0.0f ? -1 : 1) : int(c.b), std::fabs(c.f), mach::kFxInsert);
                const float after = fx_byte_value(fx_field_byte(tmp, field));
                sc.fx_mask[t] = uint16_t(sc.fx_mask[t] | (1u << (c.param - kFxAddrBase)));
                sc.fx_val[t][c.param - kFxAddrBase] = fx_field_byte(tmp, field);
                undo_->begin_group(UndoLabel::SceneParam);
                undo_->push_scene(sl, t, c.param, had, before, true, after, frame_);
                break;
            }
            if (edit_track && c.a >= 0 && c.a < kScenes && param_sceneable(c.param)) {
                const int slot = scene_slot(p, c.a);   // the stored scene at that side
                Scene& sc = p.scenes[slot];
                const bool had = (sc.mask[t] >> c.param) & 1u;
                const float before = had ? sc.value[t][c.param] : p.tracks[t].params[c.param];
                const float after = clamp01(before + c.f);
                sc.mask[t] |= 1u << c.param;
                sc.value[t][c.param] = after;
                undo_->begin_group(UndoLabel::SceneParam);
                undo_->push_scene(slot, t, c.param, had, before, true, after, frame_);
            }
            break;
        case Cmd::Crossfader: {
            const float f = clamp01(c.f);
            if (c.b != 1) { snap_xfade(f); scene_pending_ = -1; hand_take(kSecMorph); break; }   // the screen
            // The physical fader picks up (11 §4 item 3, D3): after a snap it acts once it reaches
            // the morph or crosses it; until then it moves nothing, and a pending snap stays.
            const float prev = fader_pos_;
            fader_pos_ = f;
            if (fader_held_off_) {
                const bool crossed = prev >= 0.0f && (prev - xfade_) * (f - xfade_) <= 0.0f;
                if (!crossed && std::fabs(f - xfade_) > kFaderPickup) {
                    if (!fader_hint_) toast("Crossfader: move to %d%% to take over", int(xfade_ * 100.0f + 0.5f));
                    fader_hint_ = true;
                    break;
                }
                fader_held_off_ = false;
            }
            xfade_ = f;
            scene_pending_ = -1;
            hand_take(kSecMorph);   // WM3: the fader moves the morph: the hand's
            break;
        }
        case Cmd::XyFx:
            if (xy_learning_) break;
            if (!c.a && xy_custom_layout(p) && xy_custom_layout(p)->release == kXyStay) break;
            xy_on_ = c.a != 0;
            xy_x_ = clamp01(c.f);
            xy_y_ = clamp01(float(c.b) * 0.001f);
            break;
        case Cmd::MasterNudge:
            if (c.param >= 0 && c.param < kMasterParams) {
                if (learn_macro_ < 0 && auto_turn(lane_of_master(c.param), c.f, c.b == 1)) break;   // AUTO REC (SQ14)
                // b = 1: f is the value, not a delta (a learned MIDI controller, SM20)
                if (learn_macro_ < 0 && lane_turn(lane_of_master(c.param), c.f, c.b == 1)) break;   // recorded (LV34)
                if (learn_macro_ < 0) hand_lane(lane_of_master(c.param));   // SQ14: the hand takes it from the song
                if (learn_macro_ >= 0 && !learn_touch(kMacroMaster, uint8_t(c.param), p.master[c.param])) break;
                p.master[c.param] = clamp01(c.b == 1 ? c.f : p.master[c.param] + c.f);
            }
            break;
        case Cmd::Master2Nudge:
        case Cmd::Master2Set:
            if (c.param >= 0 && c.param < kMaster2Params) {
                if (learn_macro_ < 0 && auto_turn(lane_of_master2(c.param), c.f, c.type == Cmd::Master2Set)) break;
                if (learn_macro_ < 0 && lane_turn(lane_of_master2(c.param), c.f, c.type == Cmd::Master2Set)) break;
                if (learn_macro_ < 0) hand_lane(lane_of_master2(c.param));
                if (learn_macro_ >= 0 && !learn_touch(kMacroMaster2, uint8_t(c.param), p.master2[c.param])) break;
                p.master2[c.param] = clamp01(c.type == Cmd::Master2Set ? c.f : p.master2[c.param] + c.f);
            }
            break;
        case Cmd::ScenePick:
        case Cmd::MacroSet:
        case Cmd::MacroLearn:
        case Cmd::MacroClear: case Cmd::MacroAuto: bank_command(c); break;   // the PERFORM bank (perform_bank.cpp)
        case Cmd::SceneRecall:
            // A scene tap snaps the crossfader at the launch quantization (08 §4); SHIFT: now.
            if (c.a < 0 || c.a >= kScenes) scene_pending_ = -1;
            else if (c.b >= 0 || !playing_ || launch_quantize_steps() == 0) { snap_xfade(float(c.a)); scene_pending_ = -1; }
            else scene_pending_ = c.a;
            if (c.a >= 0 && c.a < kScenes) hand_take(kSecMorph);   // WM3
            break;
        // edit
        case Cmd::Undo:
        case Cmd::Redo: {
            int touched = -1;
            UndoInfo info;
            const bool ok = c.type == Cmd::Undo ? undo_->undo(p, touched, &info) : undo_->redo(p, touched, &info);
            if (!ok) {
                if (info.kind == UndoKind::KitPads) toast("Kit history: missing path or no room");
                else toast("Nothing to %s", c.type == Cmd::Undo ? "undo" : "redo");
                break;
            }
            if (touched >= 0 && touched < kMaxTracks && tr_[touched].machine != morph_machine(p, touched, machine_xf()))
                apply_machine(touched);
            // Grouped kit edits may restore pads without changing the program or track machine.
            for (auto& pads : pad_cache_) pads.kit = -1;
            used_dirty_ = true;
            undo_toast(c.type == Cmd::Undo, info);
            break;
        }
        // surface agent's block
        case Cmd::ClipStop:
            if (edit_track) {
                tr_[t].clip_stopped = c.a != 0;
                if (c.a) tr_[t].m->release_all();
            }
            break;
        case Cmd::NudgeLevel:
        case Cmd::SetLevel:
            // Mixing is playing, not editing: not undoable, like mutes.
            if (edit_track) mix_edit(t, kPVolume, c.f, c.type == Cmd::SetLevel);
            break;
        // workflow pass
        case Cmd::NudgePan:
        case Cmd::SetPan:
            if (edit_track) mix_edit(t, kPPan, c.f, c.type == Cmd::SetPan);
            break;
        case Cmd::NudgeSend:
        case Cmd::SetSend:
            if (edit_track && c.a >= 0 && c.a <= 2)   // A delay, B reverb, C chorus (v45)
                mix_edit(t, c.a == 0 ? kPDelay : c.a == 1 ? kPReverb : kPChorus, c.f, c.type == Cmd::SetSend);
            break;
        case Cmd::QueueMute:
        case Cmd::QueueSolo:
            if (edit_track) {
                // b: -1 the project's launch quantization; 0 now, 1 beat, 2 bar (older senders).
                const int lq = c.b < 0 ? int(p.launch_quantize) : launch_quantize_from_legacy(int(c.b));
                queue_flip(c.type == Cmd::QueueSolo, t, c.a != 0, lq);
            }
            break;
        case Cmd::SetMuteQuantize:
        case Cmd::SetLaunchQuantize: {
            const int lq = c.type == Cmd::SetMuteQuantize ? launch_quantize_from_legacy(c.a) : int(c.a);
            if (lq < 0 || lq >= kLaunchQuantizes) break;
            p.launch_quantize = uint8_t(lq);
            toast("Launch quantize: %s", launch_quantize_name(lq));
            break;
        }
        case Cmd::StopAll:
            if (c.a == 0) {   // a waiting STOP ALL is cancelled (11 §4 item 6); else the tracks un-stop
                if (stop_all_pending_) { stop_all_pending_ = false; toast("Stop all cancelled"); }
                else all_stopped_ = false;
                break;
            }
            if (!playing_ || launch_quantize_steps() == 0) stop_all_now();
            else stop_all_pending_ = true;
            break;
        case Cmd::Tap:
            if (c.a == 1) ntaps_ = 0;   // TAP held for a tempo move: its press was no tap
            else tap();
            break;
        case Cmd::RestoreParam:
        case Cmd::RestoreMaster:
        case Cmd::RestoreTempo:
            if (c.type == Cmd::RestoreParam && edit_track &&
                (c.param == kPVolume || c.param == kPPan || c.param == kPDelay || c.param == kPReverb || c.param == kPChorus))
                mix_ref_ramping_ &= ~(uint64_t(1) << t);
            restore_command(c); break;   // storage_engine.cpp (D4)
        case Cmd::ClearMutes: clear_mutes(c.a == 1, c.b < 0 ? int(p.launch_quantize) : 0); break;
        case Cmd::SetCountIn:
            p.count_in = uint8_t(c.a >= 0 && c.a <= 2 ? c.a : 0);
            if (p.count_in) toast("Count-in: %d bar%s", p.count_in, p.count_in > 1 ? "s" : "");
            else toast("Count-in: off");
            break;
        case Cmd::SetMeter: {   // SQ13: the project's time signature (core/meter.hpp)
            int num = c.param == 1 ? int(p.meter_num) + c.a : (c.param == 2 ? int(p.meter_num) : c.a);
            int den = c.param == 2 ? int(p.meter_den) + int(c.b) : (c.param == 1 ? int(p.meter_den) : int(c.b));
            num = meter_num_clamp(num);
            den = meter_den_clamp(den);
            if (num == p.meter_num && den == p.meter_den) break;
            p.meter_num = uint8_t(num);
            p.meter_den = uint8_t(den);
            char name[8];
            meter_name(num, den, name);
            toast("Time signature: %s (%d sixteenths a bar)", name, meter_bar16(num, den));
            break;
        }
        case Cmd::SceneCapture: if (c.a >= 0 && c.a < kScenes) scene_capture(scene_slot(p, c.a)); break;
        case Cmd::SceneClear: if (c.a >= 0 && c.a < kScenes) scene_clear(scene_slot(p, c.a)); break;
        case Cmd::Save:
        case Cmd::Load:
            if (c.a < 0 || c.a >= 8) break;
            if (storage_busy_) {
                toast("Storage busy, try again");
                break;
            }
            // storage_ holds the project waiting for its line: a snapshot or a slot load into it
            // would replace what is about to open.
            if (!storage_free_for(c.type == Cmd::Save ? StorageOp::Save : StorageOp::Load)) {
                toast("%s waits for bar %u: cancel it first", pq_name_, unsigned(pq_line_ / uint64_t(bar16()) + 1));
                break;
            }
            {
                StorageRequest r{};
                r.op = c.type == Cmd::Save ? StorageOp::Save : StorageOp::Load;
                r.slot = uint8_t(c.a);
                if (c.type == Cmd::Save) snapshot_to_storage(r, 1);
                else storage_push(r, 2);
            }
            break;
        default: perf_command(c); break;   // performance depth (engine/perform.cpp)
    }
}

// The copy is the snapshot: what is saved is the project as of one edit_seq_. Only the active
// tracks are copied, and of the step pool only the pages taken (SQ3): about 30 KiB plus 416 bytes a
// page of 16 steps for 8 tracks, one block; the full pool, 1.7 MiB, takes about 14 blocks. The
// file writes no other tracks.
void Engine::snapshot_to_storage(const StorageRequest& r, int busy_kind) {
    alt_ = false;   // storage_ held the project UNDO would bring back after a load (D1)
    storage_busy_ = true;
    busy_kind_ = uint8_t(busy_kind);
    snap_req_ = r;
    snap_kind_ = uint8_t(busy_kind);
    snap_stage_ = 0;
    snap_seq_ = edit_seq_;
    snapshot_step();   // 8 tracks: done in this block, as before
}

void Engine::snapshot_step() {
    if (snap_stage_ < 0) return;
    if (edit_seq_ != snap_seq_) {   // an edit since the copy began: copy again from the start
        snap_stage_ = 0;
        snap_seq_ = edit_seq_;
    }
    while (snap_stage_ < kSnapStages) {
        if (!snapshot_stage(snap_stage_, *storage_)) return;
        ++snap_stage_;
    }
    StorageRequest& r = snap_req_;
    if (r.op == StorageOp::Autosave || r.op == StorageOp::ProjRename) r.dirty = project_dirty();
    if (!storage_push(r, snap_kind_)) return;   // the ring is full: again next block
    snap_stage_ = -1;
    if (r.op == StorageOp::ProjSave) save_seq_ = snap_seq_;
    if (r.op == StorageOp::Autosave) autosave_seq_ = snap_seq_;
}

bool Engine::snapshot_stage(int stage, Project& s) {
    const Project& p = *live_;
    const int n = p.track_count;
    // Reserve before writing. A command and render may both advance the same
    // snapshot within one block, and a revision change may restart it.
    auto reserve = [&](int bytes) {
        if (bytes > snap_remaining_) return false;
        snap_remaining_ -= bytes;
        return true;
    };
    if (stage > 3 + kSnapPoolStages) {
        static_assert(sizeof(Kit) <= kSnapBytes);
        const int k = stage - (4 + kSnapPoolStages);
        if (k == p.kit_live % kKits || !((kits_used_mask(p) >> k) & 1u)) return true;
        if (!reserve(int(sizeof(Track)) * n)) return false;
        std::memcpy(s.kits[k].tracks, p.kits[k].tracks, sizeof(Track) * size_t(n));
        return true;
    }
    if (stage == 3 + kSnapPoolStages) {   // the motion lanes (LV34): refs, map, the pages taken
        const MotionStore& m = p.motion;
        MotionStore& d = s.motion;
        static_assert(sizeof(MotionStore) <= kSnapBytes);
        int bytes = int(sizeof(MotionStore) - sizeof m.page);
        for (auto bits : m.map) bytes += __builtin_popcountll(bits) * int(sizeof(MotionPage));
        if (!reserve(bytes)) return false;
        d.res = m.res;
        d.used = m.used;
        d.fails = m.fails;
        std::memcpy(d.map, m.map, sizeof d.map);
        std::memcpy(d.ref, m.ref, sizeof d.ref);
        for (int i = 0; i < kMotionPages; i++) {
            if (!((m.map[i >> 6] >> (i & 63)) & 1u)) continue;
            d.page[i] = m.page[i];
        }
        return true;
    }
    if (stage >= 3) {   // the step pool: the pages taken in this run (SQ3)
        constexpr int kRun = kStepPages / kSnapPoolStages;
        static_assert(kRun == 64 && sizeof(StepPage) * kRun <= kSnapBytes);
        const int first = (stage - 3) * kRun;
        const auto bits = p.pool.map[stage - 3];
        if (!bits) return true;
        if (!reserve(__builtin_popcountll(bits) * int(sizeof(StepPage)))) return false;
        for (int i = first; i < first + kRun; i++) {
            if (!((p.pool.map[i >> 6] >> (i & 63)) & 1u)) continue;
            std::memcpy(&s.pool.page[i], &p.pool.page[i], sizeof(StepPage));
        }
        return true;
    }
    if (stage == 2) {   // every pattern's slots for the active tracks, and the pool's map
        constexpr int full = int(sizeof s.patterns + sizeof s.pool - sizeof s.pool.page);
        static_assert(full <= kSnapBytes);
        if (!reserve(full - int(sizeof(TrackSlot)) * (kMaxTracks - n) * kPatternSlots)) return false;
        for (int pat = 0; pat < kPatternSlots; pat++) {
            std::memcpy(s.patterns[pat].tracks, p.patterns[pat].tracks, sizeof(TrackSlot) * size_t(n));
            s.patterns[pat].swing = p.patterns[pat].swing;   // SQ11: the pattern's groove
            s.patterns[pat].swing_grid = p.patterns[pat].swing_grid;
        }
        s.pool.used = p.pool.used;
        s.pool.fails = p.pool.fails;
        std::memcpy(s.pool.map, p.pool.map, sizeof s.pool.map);
        return true;
    }
    if (stage == 1) {
        static_assert(sizeof s.scenes <= kSnapBytes && sizeof(Scene) % kMaxTracks == 0);
        if (!reserve(int(sizeof(Scene) / kMaxTracks) * n * kSceneSlots)) return false;
        for (int sc = 0; sc < kSceneSlots; sc++) {
            std::memcpy(s.scenes[sc].mask, p.scenes[sc].mask, sizeof(uint32_t) * size_t(n));
            std::memcpy(s.scenes[sc].machine, p.scenes[sc].machine, size_t(n));
            std::memcpy(s.scenes[sc].value, p.scenes[sc].value, sizeof(s.scenes[sc].value[0]) * size_t(n));
            std::memcpy(s.scenes[sc].fx_mask, p.scenes[sc].fx_mask, sizeof(s.scenes[sc].fx_mask[0]) * size_t(n));
            std::memcpy(s.scenes[sc].fx_type, p.scenes[sc].fx_type, sizeof(s.scenes[sc].fx_type[0]) * size_t(n));
            std::memcpy(s.scenes[sc].fx_val, p.scenes[sc].fx_val, sizeof(s.scenes[sc].fx_val[0]) * size_t(n));
        }
        return true;
    }
    // Include all metadata and padding except the portions handled above.
    constexpr int head = int(sizeof(Project) - sizeof s.kits - sizeof s.scenes - sizeof s.patterns
                             - sizeof s.pool - sizeof s.motion);
    static_assert(head <= kSnapBytes);
    if (!reserve(head - int(sizeof(Track)) * (kMaxTracks - n))) return false;
    s.bpm = p.bpm;
    std::memcpy(s.master, p.master, sizeof s.master);
    s.track_count = p.track_count;
    s.pattern = p.pattern;
    s.selected = p.selected;
    s.metronome = p.metronome;
    s.launch_quantize = p.launch_quantize;
    s.count_in = p.count_in;
    s.rec_quantize = p.rec_quantize;
    s.rec_length = p.rec_length;
    std::memcpy(s.tracks, p.tracks, sizeof(Track) * size_t(n));
    // Pattern identity, the click and the chain (these were not copied: a save lost them).
    std::memcpy(s.pattern_name, p.pattern_name, sizeof s.pattern_name);
    std::memcpy(s.pattern_colour, p.pattern_colour, sizeof s.pattern_colour);
    s.click_level = p.click_level;
    s.click_sound = p.click_sound;
    std::memcpy(s.master2, p.master2, sizeof s.master2);
    s.chain_on = p.chain_on;
    s.chain_len = p.chain_len;
    s.chain_end = p.chain_end;
    std::memcpy(s.chain, p.chain, sizeof s.chain);
    s.song_auto = p.song_auto;
    std::memcpy(s.section, p.section, sizeof s.section);       // SQ7
    std::memcpy(s.bank_kit, p.bank_kit, sizeof s.bank_kit);    // SQ10 (the kits: their own stage)
    s.kit_live = p.kit_live;
    s.key_root = p.key_root;   // WM1
    s.key_scale = p.key_scale;
    s.key_follow = p.key_follow;
    s.meter_num = p.meter_num;   // SQ13
    s.meter_den = p.meter_den;
    std::memcpy(s.scene_ab, p.scene_ab, sizeof s.scene_ab);   // the PERFORM bank and scene picks
    std::memcpy(s.macros, p.macros, sizeof s.macros);
    std::memcpy(s.macro_pos, p.macro_pos, sizeof s.macro_pos);
    std::memcpy(s.xy_layouts, p.xy_layouts, sizeof s.xy_layouts);
    s.xy_layout_slot = p.xy_layout_slot;
    // The SAMPLER's sample names (15 SP5): 12 KiB, the zones are in the tracks above.
    std::memcpy(s.xpads, p.xpads, sizeof s.xpads);
    std::memcpy(s.sample_path, p.sample_path, sizeof s.sample_path);
    std::memcpy(s.sample_slot, p.sample_slot, sizeof s.sample_slot);
    std::memcpy(s.sample_serial, p.sample_serial, sizeof s.sample_serial);
    for (int k = 0; k < Project::kFxReturns; k++) s.fx_return[k] = p.fx_return[k];   // 25-effects.md (the inserts are in the tracks above)
    std::memcpy(s.fx_master, p.fx_master, sizeof s.fx_master);
    std::memcpy(s.xf_side, p.xf_side, sizeof s.xf_side);
    std::memcpy(s.track_group, p.track_group, sizeof s.track_group);   // FX11
    std::memcpy(s.group, p.group, sizeof s.group);
    std::memcpy(s.mute_state, p.mute_state, sizeof s.mute_state);   // SQ9
    s.mute_state_set = p.mute_state_set;
    std::memcpy(s.mastering, p.mastering, sizeof s.mastering);   // SN10 / SN11
    std::memcpy(s.sidechain, p.sidechain, sizeof s.sidechain);
    std::memcpy(s.choke_group, p.choke_group, sizeof s.choke_group);
    return true;
}

void Engine::poll_storage() {
    StorageResult r;
    while (from_storage.pop(r)) {
        resolve_dirty();   // a loaded project or preset may land in live_
        if (r.op == StorageOp::Load && r.ok) {   // a slot: swap at the fade's silence
            switch_result_ = r;
            switch_state_ = 1;
            continue;   // still busy until the swap
        }
        if (r.op == StorageOp::Load) {
            storage_busy_ = false;
            busy_kind_ = 0;
            toast("Slot %d is empty", r.slot + 1);
        } else if (r.op == StorageOp::Save) {
            storage_busy_ = false;
            busy_kind_ = 0;
            if (r.ok) toast("Saved to slot %d", r.slot + 1);
            else toast("Save to slot %d failed", r.slot + 1);
        } else if (r.op == StorageOp::Export) {
            export_result(r);    // EXPORT (export_engine.cpp)
        } else if (r.op >= StorageOp::PresetScan) {
            preset_result(r);    // presets (storage_presets.cpp)
        } else {
            project_result(r);   // autosave and projects (storage_engine.cpp)
        }
    }
    while (from_presets.pop(r)) preset_result(r);   // presets (storage_presets.cpp)
    export_poll();   // a finished export's toast (export_engine.cpp)
    sample_poll();   // samples (samples_engine.cpp)
    preset_poll();   // the preset list's copy, a scan when the selected machine changed
}

// --- the sequencer ------------------------------------------------------------------------------

void Engine::schedule_trig(int t, const Step& s, int frame, bool live, uint8_t note, uint8_t velocity) {
    if (nevents_ >= kMaxEvents) {
        ++steps_dropped_;   // AU-7: counted (a live trig with 512 events already in this block)
        return;
    }
    const float len = length_steps(s.length);
    const uint32_t gate = len < 0.0f ? 0u : uint32_t(len * step_frames());
    events_[nevents_++] = Event{uint8_t(t), note, velocity, uint8_t(s.flags & (kStepTrig | kStepSlide | kStepAccent)), uint16_t(frame), uint8_t(live), 0, gate};
}

// SQ11: swing per pattern, a share per track (core/params.hpp swing_offset). The share is a
// track setting; the depth and the grid are the playing pattern's.
double Engine::track_swing_depth(int t) const {
    const Project& p = *live_;
    const Pattern& pt = p.patterns[p.pattern];
    const int share = p.tracks[t].swing > 100 ? 100 : p.tracks[t].swing;
    return swing_depth(pt.swing, pt.swing_grid) * (double(share) / 100.0);
}

double Engine::track_line(int t, double x) const {
    const Pattern& pt = live_->patterns[live_->pattern];
    return double(frame_) + (x + swing_offset(x, track_swing_depth(t), pt.swing_grid) - seq_t0_) / seq_tpf_;
}

// The MASTER SWING knob edits the playing pattern's swing, and a pattern switch (a launch, the
// chain, a queue, a project's own) brings its swing to the knob. Each block, after the commands:
// whichever of the two moved since the last sync wins. Not a resolve input (no track resolves
// from master[kMSwing]); resolve_dirty() all the same, as for any change made outside a command.
void Engine::swing_sync() {
    Project& p = *live_;
    Pattern& pt = p.patterns[p.pattern];
    float& knob = p.master[kMSwing];
    if (p.pattern == swing_pat_ && knob == swing_seen_ && pt.swing == swing_seen_) return;
    if (p.pattern != swing_pat_ || knob == swing_seen_) knob = pt.swing;   // a switch, or the pattern's own changed
    else pt.swing = knob;                                                   // the knob moved
    swing_pat_ = p.pattern;
    swing_seen_ = knob;
    resolve_dirty();
}

void Engine::swing_reset() {
    Project& p = *live_;
    p.master[kMSwing] = p.patterns[p.pattern].swing;
    swing_pat_ = p.pattern;
    swing_seen_ = p.master[kMSwing];
}

// Step k of the cycle at its grid line: `frame` in this block, `abs_frame` the exact engine frame
// (fractional), `next_abs` the next step's grid line, where trigs with negative micro-timing are
// decided now so they can sound up to 23/24 of a step early.
void Engine::fire_step(int k, int frame, double abs_frame, double next_abs) {
    (void)abs_frame;   // the tracks' own lines (track_line) since SQ11
    Project& p = *live_;
    if (p.metronome) {   // 4/4 clicks on the cycle's quarters as it always did; another meter on the song's beats (SQ13)
        const uint64_t in_bar = song_step_ % uint64_t(bar16());
        if (meter_is_44(p.meter_num, p.meter_den) ? (k % 4) == 0 : in_bar % uint64_t(beat16()) == 0)
            click()->trigger(uint32_t(frame), in_bar == 0);
    }
    if (recording_ && rec_len_left_ >= 0) rec_length_step();   // record length: punch-out (record.cpp)
    if ((pend_mute_ | pend_solo_) != 0) apply_pending(false);
    if (stop_all_pending_ && launch_due(song_step_)) stop_all_now();
    if (scene_pending_ >= 0 && launch_due(song_step_)) { snap_xfade(float(scene_pending_)); scene_pending_ = -1; }
    if (pick_side_ >= 0 && launch_due(song_step_)) scene_pick_now(pick_side_, pick_slot_);   // ScenePick
    if (perf_reset_pending_ && launch_due(song_step_)) perform_reset_now();   // RESET PERFORM (LV30)
    if (song_back_pending_ && launch_due(song_step_)) song_back_now();   // BACK TO SONG (WM3)
    if (ramp_on_) ramp_step();   // a section's MORPH / ENERGY ramp (WM3)
    if (vary_mask_ != 0 && evolve_ != 0) vary_evolve();   // EVOLVE's bar lines (vary.cpp)
    if (repeat_pending_ != 0 && ((k * 24) % repeat_grid(repeat_pending_)) == 0) {
        repeat_->hold(true);
        repeat_pending_ = 0;
    }
    if (stage_.pending >= 0 && launch_due(song_step_)) stage_land();
    clips_step();   // LV37: queued clip launches and follow actions land on this line
    rec_check_replace();
    const double tf = double(tick_frames());
    // What the next step is: the same pattern's next cycle step, or after the cycle's end the
    // pattern a queue or the chain switches to, from its top.
    const bool last = k + 1 >= master_length();
    const int target = last ? boundary_target(nullptr) : launch_target(song_step_ + 1);
    const int npat = target >= 0 ? target : p.pattern;
    const uint32_t ncs = target >= 0 ? 0u : cycle_step_ + 1;
    const uint32_t nstart = target >= 0 ? 0u : cycle_start_;
    const double x0 = double(k) * 24.0;
    for (int t = 0; t < p.track_count; t++) {
        TrackRt& r = tr_[t];
        // SQ11: this track's lines for this step and the next, its swing applied (the next is
        // straight where a cycle or another pattern starts). At 1/16 and 100 % these are the lines
        // the master's swing used to move, to the bit.
        const double tline = track_line(t, x0);
        const double tnext = last || target >= 0 ? next_abs : track_line(t, x0 + 24.0);
        // LV37: the track plays its own clip (a launch or a follow action moved it off the playing
        // pattern's row): that pattern's slot, its steps counted from where the clip began.
        const uint8_t cref = clip_ref_[t];
        if (cref == kClipRefStopped) { r.early_pat = -1; continue; }
        const int pat = cref ? cref - 1 : p.pattern;
        const uint32_t cs = cref ? cycle_step_ - clip_t0_[t] : cycle_step_;
        const uint32_t cstart = cref ? 0u : cycle_start_;
        const TrackSlot& slot = p.patterns[pat].tracks[t];
        const int len = slot.length < 1 ? 1 : slot.length;
        const int sp = slot.speed < kSpeeds ? slot.speed : kSpeedX1;
        const bool early = r.early_pat == pat && r.early_cs == cs;
        r.early_pat = -1;
        // SQ4: the track's own steps that start on this sixteenth: one at 1X, two at 2X (the second
        // half way to the next line), one on every second or fourth line at 1/2X and 1/4X.
        if (track_steps_on(sp, cs)) {
            const uint64_t g0 = track_g_at(sp, cstart);
            for (int h = 0; h < speed_per16(sp); h++) {
                const uint64_t g = track_g_at(sp, cs) + uint64_t(h);
                const int ts = live_rnd_[t] ? track_play_step_rnd(len < int(live_rnd_[t]) ? len : int(live_rnd_[t]), g, t, live_seed_[t])
                                            : track_play_step(len, slot.mode, g, t);   // SQ9 LIVE RND
                if (h == 0) r.playing_step = uint8_t(ts);
                if (recording_ && rec_mode_) rec_pass_step(t, ts);   // REC clearing, erase, motion locks
                const Step& s = step_get(p, pat, t, ts);
                // A live-recorded step already sounding is not played again (skipped once, early or not).
                const bool skip = r.skip_step == ts;
                if (skip) r.skip_step = -1;
                const double line = h == 0 ? tline : tline + (tnext - tline) * 0.5;
                if (s.trig() && !(early && h == 0) && !skip) {
                    const uint32_t loop = track_play_loop(len, slot.mode, g, g0);
                    const int micro = sp == kSpeedX2 ? (s.micro < -11 ? -11 : (s.micro > 11 ? 11 : s.micro)) : s.micro;
                    double at = line + (micro > 0 ? double(micro) * tf : 0.0);
                    if (h > 0 && micro < 0) at = line + double(micro) * tf < tline ? tline : line + double(micro) * tf;   // decided here
                    eval_trig(t, s, loop, at, ts, pat);
                } else if ((energy_ > 0 || stage_fill()) && !s.trig() && s.nlocks == 0 && !skip) {   // ENERGY up: a ghost (moves.cpp)
                    const uint32_t loop = track_play_loop(len, slot.mode, g, g0);
                    energy_fill(t, len, ts, pat, loop, line);
                } else if (!s.trig() && s.nlocks > 0) {
                    // A lock step (LV34, Elektron's trigless lock): at its line its locks move the
                    // sound that rings, until the next trig sets the track's locks again.
                    Pend e{};
                    e.at = uint64_t(line < 0.0 ? 0.0 : line);
                    e.track = uint8_t(t);
                    e.kind = 4;
                    e.flags = s.flags;
                    e.nlocks = s.nlocks;
                    for (int l = 0; l < s.nlocks; l++) e.locks[l] = s.locks[l];
                    lock_jitter(e.locks, e.nlocks, s.lock_rnd());
                    push_pend(e);
                }
            }
        }
        // Look ahead: the next line's trig when it is pulled early. Not into a pattern whose bank
        // plays another kit (SQ10): that trig plays on the line, with the new kit's sound.
        if (npat != p.pattern && pattern_kit(p, npat) != p.kit_live % kKits) continue;
        // LV37: a pattern change brings every track to its row; without one the track's own clip
        // goes on, unless a launch or a follow action moves it at the next line (that trig plays
        // on the line).
        if (target < 0 && clip_change_next(t)) continue;
        const int tpat = target >= 0 ? npat : pat;
        const uint32_t tcs = target >= 0 ? ncs : cs + 1;
        const uint32_t tstart = target >= 0 ? nstart : cstart;
        const TrackSlot& ntp = p.patterns[tpat].tracks[t];
        const int nsp = ntp.speed < kSpeeds ? ntp.speed : kSpeedX1;
        if (!track_steps_on(nsp, tcs)) continue;
        const int nlen = ntp.length < 1 ? 1 : ntp.length;
        const uint64_t ng = track_g_at(nsp, tcs);
        const int nts = live_rnd_[t] ? track_play_step_rnd(nlen < int(live_rnd_[t]) ? nlen : int(live_rnd_[t]), ng, t, live_seed_[t])
                                     : track_play_step(nlen, ntp.mode, ng, t);
        const Step& ns = step_get(p, tpat, t, nts);
        const int nmicro = nsp == kSpeedX2 && ns.micro < -11 ? -11 : ns.micro;
        if (ns.trig() && nmicro < 0 && !(recording_ && rec_blocks_early(t, tpat, nts, ns))) {
            r.early_pat = tpat;
            r.early_cs = tcs;
            const uint32_t nloop = track_play_loop(nlen, ntp.mode, ng, track_g_at(nsp, tstart));
            eval_trig(t, ns, nloop, tnext + double(nmicro) * tf, nts, npat);
        }
    }
    cycle_step_++;
    song_step_++;
}

void Engine::sequence(int frames) {
    if (!playing_) {
        mixer_->set_fx_clock({});
        return;
    }
    const double tpf = 1.0 / double(tick_frames());
    mach::FxClock fx_clock{tick_ / 96.0, tpf / 96.0};
    double t0 = tick_;
    double t1 = tick_ + double(frames) * tpf;
    // SQ11: the master's lines are straight; each track's trigs are moved by its own swing
    // (fire_step, track_line). Before SQ11 the odd lines themselves moved, by the master's swing.
    auto grid = [&](int k) { return double(k) * 24.0; };
    int L = master_length();
    for (int guard = 0; guard < 128; guard++) {   // lines a block can hold, with room
        const bool boundary = next_step_ >= L;
        const double tn = boundary ? double(L) * 24.0 : grid(next_step_);
        if (tn >= t1) break;
        if (boundary) {
            const int transition = std::clamp(int((tn - t0) / tpf), 0, frames - 1);
            t0 -= double(L) * 24.0;
            t1 -= double(L) * 24.0;
            next_step_ = 0;
            for (int t = 0; t < kMaxTracks; t++) tr_[t].clip_stopped = clip_ref_[t] == kClipRefStopped;   // LV37
            chain_stop_ = false;
            boundary_switch();
            freeze_check_scope(transition);
            // END STOP: the song is over; PLAY starts it again from slot 1. Following MIDI clock,
            // the transport is the clock's, so the song loops.
            if (chain_stop_ && !((clk_mode_ & kClockFollow) != 0 && clock_arriving())) {
                chain_stop_ = false;
                Command s{};
                s.type = Cmd::Stop;
                command(s);
                tick_ = 0.0;
                toast("Chain end: stopped");
                mixer_->set_fx_clock({});
                return;
            }
            if (arr_state_) arr_cycle();   // ARR REC (WM5): every pattern start
            L = master_length();
            continue;
        }
        int frame = int((tn - t0) / tpf);
        frame = frame < 0 ? 0 : (frame >= frames ? frames - 1 : frame);
        const double abs = double(frame_) + (tn - t0) / tpf;
        const double tnext = next_step_ + 1 >= L ? double(L) * 24.0 : grid(next_step_ + 1);
        if (next_step_ > 0 && launch_target(song_step_) >= 0) {
            // A queued pattern lands on a launch-quantize line inside the cycle: it starts from its
            // top here (a 2-bar pattern on a 1-bar grid switches mid-pattern, as on the Force).
            t0 -= tn;
            t1 -= tn;
            next_step_ = 0;
            int ep[kMaxTracks];   // the early trigs of its first step were decided for it: keep them
            for (int t = 0; t < kMaxTracks; t++) ep[t] = tr_[t].early_pat;
            const int jump = chain_jump_;   // NEXT (WM4) lands its slot here
            switch_pattern(queued_);
            for (int t = 0; t < kMaxTracks; t++) tr_[t].early_pat = ep[t];
            cycle_step_ = 0;
            cycle_start_ = 0;
            if (jump >= 0) chain_land(jump);
            if (arr_state_) arr_cycle();   // ARR REC (WM5): a launch is a slot
            L = master_length();
            continue;
        }
        seq_t0_ = t0;
        seq_tpf_ = tpf;
        if (next_step_ == 0) fx_clock.restart = frame;
        if (next_step_ == 0 && freeze_state_ != kFreezeIdle) freeze_cycle_line(frame);
        fire_step(next_step_, frame, abs, double(frame_) + (tnext - t0) / tpf);
        next_step_++;
    }
    tick_ = t1;
    mixer_->set_fx_clock(fx_clock);
    song_ticks_ += double(frames) * tpf;
}

// --- parameters ---------------------------------------------------------------------------------

namespace {
uint32_t float_bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, sizeof b);
    return b;
}
}  // namespace

// Everything resolve_track needs from the scene morph, the locks, the macros and a Q-Link motion,
// up to the machine bytes, into tr_[t].rc. Valid (reusable) only with the cache on and no Q-Link
// motion being recorded (its values are not part of the key).
void Engine::resolve_base(int t) {
    const Project& p = *live_;
    const Track& tr = p.tracks[t];
    TrackRt& r = tr_[t];
    TrackRt::Resolved& c = r.rc;
    const MachineId m = r.machine;   // the machine heard (scenes may switch it)
    float* v = c.v;
    for (int i = 0; i < kAddrs; i++) {   // the machine's 32, then the two inserts' 14 (FX4b, core/fx_addr.hpp)
        v[i] = ((r.lock_mask >> i) & 1u) ? r.lock_val[i] : scene_morph(p, t, i, xfade_);
    }
    macro_apply_track(p, t, v, r.lock_mask, learn_macro_, macro_heard_);   // the PERFORM bank (core/macros.hpp)
    c.xy_send_d = float(tr.send_d) / 127.f;
    if (xy_learning_) xy_apply_track(xy_preview_, xy_full_, t, v, r.lock_mask, c.xy_send_d);
    else if (const auto* xy = xy_custom_layout(p)) xy_apply_track(*xy, xy_pos_, t, v, r.lock_mask, c.xy_send_d);
    if (nmotion_ > 0) rec_override(t, v);   // a Q-Link recording motion is heard over the locks
    // The LFO's destination and rate (resolve_track runs it).
    const int dest = param_index(param_def(m, kPLfoDest), v[kPLfoDest]);
    // Not onto a Werk machine's PRESET (it would swap the whole patch every block).
    c.lfo_dest = 0;
    c.lfo_bars = 0.0f;
    if (dest > 0 && param_def(m, dest - 1).target != kTgtPreset) {
        c.lfo_dest = int8_t(dest);
        c.lfo_bars = lfo_rate_bars(param_index(param_def(m, kPLfoRate), v[kPLfoRate]));
    }
    hidden_bytes(m, tr, c.bytes);
    for (int i = 0; i < kTrackParams; i++) {
        const ParamDef& d = param_def(m, i);
        c.eff[i] = param_quantize(d, v[i]);
        c.target[i] = d.target;
        c.byte[i] = d.target < kTgtByte ? param_byte(d, v[i]) : 0;
        if (d.target < kTgtByte) c.bytes.v[d.target] = c.byte[i];
    }
    c.machine = m;
    c.gen = resolve_gen_;
    c.xfade_bits = float_bits(xfade_);
    c.lock_mask = r.lock_mask;
    c.learn = learn_macro_;
    c.valid = resolve_cache_ && nmotion_ == 0;
}

// One MOD slot's wave now, -1..1: its phase from the song's ticks (synced, `bars` a cycle) or the
// engine's frames (FREE, in Hz), counted from the track's last trig when RETRIG is on.
float Engine::mod_value(const Mod& m, float bars, const TrackRt& r, uint32_t seed) const {
    const bool retrig = (m.mode & kModRetrig) != 0;
    double cycles;
    if (m.mode & kModFree) {
        const double frames = retrig ? double(frame_) - double(r.mod_trig_frame) : double(frame_);
        cycles = frames * double(mod_free_hz(m.rate)) / double(rate_);
    } else {
        const double ticks = retrig ? song_ticks_ - r.mod_trig_ticks : song_ticks_;
        cycles = ticks / (double(bars) * (bars >= 1.0f ? bar_ticks() : 384.0));   // SQ13: a bar or more is the meter's, a fraction a note value
    }
    const double whole = std::floor(cycles);
    return mod_wave(m.shape, cycles - whole, uint32_t(int64_t(whole)), seed);
}

bool Engine::resolve_fresh(int t) const {
    const TrackRt& r = tr_[t];
    const TrackRt::Resolved& c = r.rc;
    return c.valid && resolve_cache_ && nmotion_ == 0 && c.gen == resolve_gen_ && c.machine == r.machine &&
           c.xfade_bits == float_bits(xfade_) && c.lock_mask == r.lock_mask && c.learn == learn_macro_;
}

void Engine::resolve_track(int t) {
    const Project& p = *live_;
    const Track& tr = p.tracks[t];
    TrackRt& r = tr_[t];
    const TrackRt::Resolved& c = r.rc;
    const MachineId m = r.machine;   // the machine heard (scenes may switch it)
    if (!resolve_fresh(t)) {
        resolve_base(t);
    } else {
#if KERN_RESOLVE_VERIFY
        const TrackRt::Resolved held = c;
        resolve_base(t);
        if (std::memcmp(held.v, c.v, sizeof c.v) != 0 || std::memcmp(held.eff, c.eff, sizeof c.eff) != 0 ||
            std::memcmp(held.byte, c.byte, sizeof c.byte) != 0 || std::memcmp(held.target, c.target, sizeof c.target) != 0 ||
            std::memcmp(&held.bytes, &c.bytes, sizeof c.bytes) != 0 || held.lfo_dest != c.lfo_dest ||
            float_bits(held.lfo_bars) != float_bits(c.lfo_bars)) {
            std::fprintf(stderr, "KERN_RESOLVE_VERIFY: track %d resolved from stale inputs (frame %llu)\n", t,
                         (unsigned long long)frame_);
            std::abort();
        }
#endif
    }
    float v[kAddrs];
    std::memcpy(v, c.v, sizeof v);
    // The LFO: a triangle phase-locked to the song, so it lands on the bar every time.
    // SQ6 (core/mod.hpp): MOD 1 is this LFO with a shape, a free rate and a retrig; with the zeroed
    // settings the wave is the same triangle to the bit. MOD 2 is a second LFO of its own.
    if (c.lfo_dest > 0) {
        const int dest = c.lfo_dest;
        const Mod& m0 = tr.mod[0];
        const float w = mod_value(m0, m0.mode & kModFree ? 0.0f : c.lfo_bars, r, uint32_t(t * 2 + 1));
        const float depth = (v[kPLfoDepth] - 0.5f) * 2.0f;
        v[dest - 1] = clamp01(v[dest - 1] + 0.5f * depth * w);
    }
    const Mod& m1 = tr.mod[1];
    if (m1.dest > 0 && m1.depth != 0 && param_def(m, m1.dest - 1).target != kTgtPreset) {
        const float w = mod_value(m1, lfo_rate_bars(int(m1.rate) * kLfoRates / 128), r, uint32_t(t * 2 + 2));
        v[m1.dest - 1] = clamp01(v[m1.dest - 1] + 0.5f * mod_depth(m1.depth) * w);
    }
    if (r.glide_mask != 0) {   // SQ5 LOCK GLIDE: from what was heard to the lock, across the step
        const double u = (double(frame_) - double(r.glide_t0)) / r.glide_len;
        if (u >= 1.0) {
            r.glide_mask = 0;
        } else {
            const float k = u <= 0.0 ? 0.0f : float(u);
            for (int i = 0; i < kAddrs; i++)
                if ((r.glide_mask >> i) & 1u) v[i] = clamp01(r.glide_from[i] + (v[i] - r.glide_from[i]) * k);
        }
    }
    // FX4b: the inserts' parameters as heard (locks, scene, macros, glide): a byte that differs from the slot's
    // own is carried to master_prepare, which hands the slot to the mixer with it (fx_heard).
    {
        uint16_t over = 0;
        for (int k = 0; k < kFxAddrs; k++) {
            const uint8_t b = fx_value_byte(v[kFxAddrBase + k]);
            const mach::FxSlot& s = tr.fx[k / kFxFields];
            if (b != fx_field_byte(s, k % kFxFields)) over = uint16_t(over | (1u << k));
            r.fx_byte[k] = b;
        }
        r.fx_over = over;
    }
    if (machine_has(m, kMachSampleMap)) {   // the track's zones, as bank slots (15 SP5): SAMPLER, LOOP
        SampleMap sm;
        project_sample_map(*live_, t, sm);
        if (m == MachineId::Sampler) xp_map(t, sm);
        bank_->set_sample_map(m, t, sm);
    }
    auto* sampler = m == MachineId::Sampler ? &bank_->track(t).sampler : nullptr;
    const auto* kp = sampler ? sampler->key_performance() : nullptr;
    pressure_->apply(t, m, v, kp && kp->pressure, kp && kp->wheel);
    if (kp) sampler->key_controls(pressure_->key_after(t), pressure_->key_wheel(t));
    // What the LFO and pressure moved is quantized again; the rest is rc's. The bytes are written
    // again in param order when anything moved, so a byte two knobs share ends as it did.
    r.bytes = c.bytes;
    uint32_t moved = 0;
    for (int i = 0; i < kTrackParams; i++) {
        if (float_bits(v[i]) == float_bits(c.v[i])) {
            r.eff[i] = c.eff[i];
        } else {
            moved |= 1u << i;
            r.eff[i] = param_quantize(param_def(m, i), v[i]);
        }
    }
    if (moved != 0) {
        for (int i = 0; i < kTrackParams; i++) {
            if (c.target[i] >= kTgtByte) continue;
            r.bytes.v[c.target[i]] = ((moved >> i) & 1u) ? param_byte(param_def(m, i), v[i]) : c.byte[i];
        }
    }
    r.eff[kPSteps] = param_value_of_index(param_def(m, kPSteps), track_slot(*live_, edit_pat(t), t).length - 1);
    if (machine_is_va(m)) r.bytes.v[27] = uint8_t(0.75f * float(r.bytes.v[25]));   // FSU follows SUSTAIN
    if (m == MachineId::Hat) r.hat_group = (int(r.bytes.v[10]) * 5) / 128;
    if (m == MachineId::PolyWerk)   // PRESET: the whole patch, before the knobs move it (prepare)
        bank_->track(t).werk.set_preset(werk_presets_->get(param_index(param_def(m, 0), r.eff[0])));
    if (m == MachineId::SubWerk)
        bank_->track(t).sub.set_preset(sub_presets_->get(param_index(param_def(m, 0), r.eff[0])));

    const bool audible = any_solo_ ? tr.solo : !tr.mute;
    const float vol = v[kPVolume];
    if (m == MachineId::Midi) {
        bank_->track(t).midi.set_audible(audible && !midi_bus_closed_);   // muted: its notes end (SM11)
        bank_->track(t).midi.set_level(mach::volume_cc(vol));             // VOLUME as CC 7 (SM11)
    }
    // A cued track keeps its chain running while muted: the mixer takes it off the main mix (AU9).
    r.mix.level = audible || cued(t) ? 2.0f * vol * vol : 0.0f;
    r.mix.duck = v[kPDuck];
    r.mix.chorus = v[kPChorus];
    r.mix.send_d = (xy_learning_ || xy_custom_layout(p)) ? c.xy_send_d : float(tr.send_d > 127 ? 127 : tr.send_d) * (1.0f / 127.0f);   // FX1
    r.mix.width = machine_is_drum(m) ? v[13] : 0.0f;
    perf_->apply_track(t, r.bytes, r.mix);   // the mute bus, the risers' sends, the throw (perfmix.hpp)
}

void Engine::master_prepare() {
    const Project& p = *live_;
    // The two master banks as heard: the knobs, then the PERFORM bank's macros (core/macros.hpp).
    float mst[kMasterParams], mst2[kMaster2Params];
    std::memcpy(mst, p.master, sizeof mst);
    std::memcpy(mst2, p.master2, sizeof mst2);
    if (lanes_on_)   // the motion lanes over their knobs (LV34, capture.cpp), under the macros
        for (int lane = kLaneMaster0; lane < kLanePerfFx; lane++) {
            if (lane < kLaneMaster2) mst[kLaneFirstMaster + lane - kLaneMaster0] = lane_heard(lane, mst[kLaneFirstMaster + lane - kLaneMaster0]);
            else mst2[lane - kLaneMaster2] = lane_heard(lane, mst2[lane - kLaneMaster2]);
        }
    macro_apply_master(p, mst, mst2, learn_macro_, macro_heard_);
    if (xy_learning_) xy_apply_master(xy_preview_, xy_full_, mst, mst2);
    else if (const auto* xy = xy_custom_layout(p)) xy_apply_master(*xy, xy_pos_, mst, mst2);
    const float beat_s = 60.0f / tempo();   // TEMPO GLIDE moves the divisions too (LV29)
    mach::SendSettings s;
    s.delay_seconds = delay_div_beats(int(clamp01(mst[kMDelayTime]) * kDelayDivs * 0.9999f)) * beat_s;
    s.delay_feedback = mst[kMDelayFb] * 0.95f;
    s.delay_tone = 0.44f;
    s.delay_ping_pong = true;
    s.delay_level = 1.0f;
    s.delay_to_reverb = 0.22f;
    s.reverb_decay_s = 0.3f * std::exp2(4.4f * mst[kMReverbSize]);
    // Send B is the modulated reverb (machines/ambient.hpp HallReverb; SN20, 2026-12-13): the
    // classic one's fixed lines rang metallic on a held chord (machines/QUALITY.md, "Reverb").
    // SIZE moves the lines with the decay (0.4 to 0.7: short rooms stay dense), TONE keeps the
    // classic's damping corner (14 kHz bright to 1.5 kHz dark, as the hall's 18 kHz x 2^-6d), and
    // the level matches the classic's energy at every SIZE (-2 dB).
    s.reverb_hall = true;
    s.reverb_size = 0.4f + 0.3f * clamp01(mst[kMReverbSize]);
    s.reverb_mod = 0.45f;
    s.reverb_damping = std::log2(18000.0f / (1500.0f + 12500.0f * clamp01(mst[kMReverbTone]))) * (1.0f / 6.0f);
    s.reverb_high_pass_hz = 180.0f;   // keeps the kick out of the tail: lush, not muddy
    s.reverb_level = 0.79f;
    s.chorus_rate_hz = 0.5f;
    s.chorus_depth = 0.55f;
    s.chorus_to_reverb = 0.15f;
    s.reverb_duck = sc_rev_duck(p.sidechain[kScByteRevDuck]);   // the tail breathes with the kick (SN11: 0.35 until changed)
    mach::MasterSettings m;
    m.dj = (mst[kMFilter] - 0.5f) * 2.0f;
    m.compressor = mst[kMComp];
    m.limit = mach::master_value_from_byte(uint8_t(mach::MasterField::limit), 100);
    m.level = mst[kMVolume];
    // SN10: the mastering stage, the project's bytes (kMasteringDefault is what these always were).
    m.push = mach::master_value_from_byte(uint8_t(mach::MasterField::push), p.mastering[kMgPush]);
    m.clip = mach::master_value_from_byte(uint8_t(mach::MasterField::clip), p.mastering[kMgClip]);
    m.mono_low_hz = mach::master_value_from_byte(uint8_t(mach::MasterField::mono_low), p.mastering[kMgMono]);
    m.drum_drive = float(p.mastering[kMgDrumDrive]) / 127.0f;
    m.drum_boom = float(p.mastering[kMgDrumBoom]) / 127.0f;
    m.drum_glue = float(p.mastering[kMgDrumGlue]) / 127.0f;
    m.drum_low = float(p.mastering[kMgDrumLow]) / 127.0f;
    // SN11: the duck's times (a release in note values follows the tempo).
    mixer_->set_duck(sc_attack_s(p.sidechain[kScByteAttack]), sc_hold_s(p.sidechain[kScByteHold]),
                     p.sidechain[kScByteSync] ? mach::delay_division_seconds(p.sidechain[kScByteReleaseDiv], beat_s)
                                              : sc_release_ms_s(p.sidechain[kScByteRelease]));
    m.warmth = mst2[kM2Warmth];   // WRM, the master page's second bank (0.3 by default)
    float throw_amount = 0.0f;
    if (xy_on_ && !xy_custom_layout(p)) {
        // XY: X sweeps the master filter (left low-pass, right high-pass), Y throws the mix into
        // the delay and pushes its feedback towards a wash.
        m.dj = (xy_x_ - 0.5f) * 2.0f;
        throw_amount = xy_y_ * 0.7f;
        const float fb = s.delay_feedback + (0.88f - s.delay_feedback) * xy_y_;
        s.delay_feedback = fb > s.delay_feedback ? fb : s.delay_feedback;
    }
    // The kill EQ (master2 LOW / MID / HIGH, the switches) and the performance mixer's plan.
    const float eq[3] = {kill_eq_gain(mst2[kM2Low]), kill_eq_gain(mst2[kM2Mid]),
                         kill_eq_gain(mst2[kM2High])};
    perf_->apply_master(s, m, eq, *mixer_);
    mixer_->set_throw(throw_amount);
    mixer_->prepare(s, m);
    // The effect slots (25-effects.md, FX1): RETURN D, the master's two, every track's two inserts
    // (a track past the project's count OFF, so its engines go back to the pool).
    for (int k = 0; k < Project::kFxReturns; k++) {   // as heard: the freeze and the throw on a slot (FX4)
        mach::FxSlot heard = p.fx_return[k];
        fx_return_heard(k, heard);
        mixer_->set_return(k, heard, beat_s);
    }
    for (int i = 0; i < mach::Mixer::kMasterFx; i++) mixer_->set_master_fx(i, p.fx_master[i], beat_s);
    // The group buses (FX11): which tracks go to which, each bus's gain (a mute is 0) and inserts.
    uint8_t of_track[kMaxTracks] = {};
    for (int t = 0; t < p.track_count; t++) of_track[t] = p.track_group[t];
    mixer_->set_track_groups(of_track);
    for (int g = 0; g < kGroups; g++) {
        const Group& grp = p.group[g];
        mixer_->set_group(g, grp.mute ? 0.0f : group_gain(grp.level), grp.fx, beat_s);
    }
    static const mach::FxSlot kOff{};
    for (int t = 0; t < kMaxTracks; t++)
        for (int k = 0; k < kTrackInserts; k++)
            mixer_->set_insert(t, k, t < p.track_count ? fx_heard_insert(t, k) : kOff, beat_s);
}

// FX4b: a track's insert as heard this block: the project's slot with the parameters a step lock, a scene, a
// macro, a recorded move or a lock glide holds (TrackRt::fx_over, set by resolve_track).
mach::FxSlot Engine::fx_heard_insert(int t, int k) const {
    mach::FxSlot s = live_->tracks[t].fx[k];
    const TrackRt& r = tr_[t];
    for (int f = 0; f < kFxFields; f++)
        if ((r.fx_over >> (k * kFxFields + f)) & 1u) fx_field_byte(s, f) = r.fx_byte[k * kFxFields + f];
    return s;
}

// --- triggering ----------------------------------------------------------------------------------

void Engine::poly_make_room(int t, uint8_t note) {
    mach::PolyMachine* poly = bank_->budget_poly(tr_[t].machine, t);
    if (poly == nullptr || !poly->would_add_voice(note)) return;   // a retrigger in place, or it steals its own
    if (poly_lifted_) return;
    int cost = 0, voices = 0;
    for (int i = 0; i < live_->track_count; i++)
        if (mach::PolyMachine* p = bank_->budget_poly(tr_[i].machine, i)) {
            const int n = p->budget_voices();
            voices += n;
            cost += n * int(machine_desc(tr_[i].machine).cost);
        }
    const bool hot = cpu_peak_ > kPolyShed && voices >= kPolyShedFloor;   // the block is nearly spent: no voice is added, one is exchanged
    if (cost < kPolyCost && voices < kPolyMaxVoices && !hot) return;
    if (hot && frame_ >= poly_shed_toast_) {
        poly_shed_toast_ = frame_ + 44100;
        toast("CPU at %d%%: voices stolen", int(cpu_peak_ * 100.0f + 0.5f));
    }
    int best_t = -1, best_slot = -1;
    float best = 0.0f;
    for (int i = 0; i < live_->track_count; i++) {
        mach::PolyMachine* p = bank_->budget_poly(tr_[i].machine, i);
        if (p == nullptr) continue;
        float level = 0.0f;
        const int slot = p->quietest_voice(level);
        if (slot >= 0 && (best_t < 0 || level < best)) {
            best_t = i;
            best_slot = slot;
            best = level;
        }
    }
    if (best_t >= 0) bank_->budget_poly(tr_[best_t].machine, best_t)->choke(best_slot);
}

int Engine::poly_voices() const {
    int total = 0;
    for (int i = 0; i < live_->track_count; i++)
        if (mach::PolyMachine* p = bank_->budget_poly(tr_[i].machine, i)) total += p->budget_voices();
        else if (tr_[i].machine == MachineId::PolyWerk) total += bank_->track(i).werk.budget_voices();
    return total;
}

void Engine::trigger_machine(int t, uint8_t note, uint8_t velocity, uint8_t flags, uint32_t gate, uint32_t frame,
                             bool held) {
    TrackRt& r = tr_[t];
    if (r.fading == r.m) cut_now(t);   // a note right after STOP twice: the fade's rest goes
    trig_ring_[trigs_++ & 15] = note;
    mach::Trig tg;
    tg.note = note;
    tg.velocity = velocity;
    tg.accent = (flags & kStepAccent) != 0;
    tg.slide = (flags & kStepSlide) != 0;
    tg.gate_frames = gate;
    tg.held = held;
    tg.frame = frame;
    if (held && block_ticks_ >= 0.0) {   // a live note: where it falls between two sixteenth lines
        const double tf = double(tick_frames());
        const double into = std::fmod(block_ticks_ + double(frame) / tf, 24.0);
        tg.since_line = uint32_t(into * tf + 0.5);
        tg.to_line = uint32_t((24.0 - into) * tf + 0.5);
    }
    if (mach::PolyMachine* poly = bank_->budget_poly(r.machine, t)) {
        // VA POLY, WAVE POLY, FM4, E-PIANO, STRINGS: CHORD is param 3; ORGAN's is 7, after its
        // drawbars (kMachChord; the registry test checks it is one of SOUND's eight).
        int extra[4];
        int cp = 3;
        for (int i = 0; i < 8; i++)
            if (param_def(r.machine, i).target == kTgtChord) {
                cp = i;
                break;
            }
        const int chord = param_index(param_def(r.machine, cp), r.eff[cp]);
        int n = (flags & kEvChord) ? 0 : -1;   // SQ16: the step's own chord, no second one from CHORD
        const Project& lp = *live_;
        if (n < 0 && key_in(lp.key_follow)) n = key_chord(lp.key_root, lp.key_scale, note, chord_stack(chord), extra);   // WM2
        if (n < 0) n = chord_intervals(chord, extra);
        if (key_close(lp.key_follow) && n > 0) r.voice_centre = close_voicing(note, extra, n, r.voice_centre);   // VOICING CLOSE
        else r.voice_centre = -1.f;
        poly_make_room(t, note);
        poly->set_key(note);   // the chord's notes are the key's: a NoteOff lets them all go
        poly->trigger(tg);
        for (int i = 0; i < n; i++) {
            const int nn = int(note) + extra[i];
            if (nn > 127) continue;
            tg.note = uint8_t(nn);
            poly_make_room(t, tg.note);
            poly->trigger(tg);
        }
        poly->set_key(-1);
    } else {
        r.m->trigger(tg);
    }
    if (track_triggers_duck(t)) mixer_->trigger_duck(frame);
    if (const uint8_t cg = live_->choke_group[t]; cg != 0) {   // SN11: the others of the choke group are cut
        for (int o = 0; o < live_->track_count; o++)
            if (o != t && live_->choke_group[o] == cg && tr_[o].m != nullptr) cut(o, tr_[o].m);
    }
    if (r.machine == MachineId::Hat && r.hat_group > 0) {
        for (int o = 0; o < live_->track_count; o++)
            if (o != t && tr_[o].machine == MachineId::Hat && tr_[o].hat_group == r.hat_group) bank_->track(o).hat.choke(int(frame));   // at the hit's frame (AU-8)
    }
    r.last_trig_frame = uint32_t(frame_ + frame);
}

void Engine::dispatch_events() {
    if (ringing_) { nevents_ = 0; return; }
    const int capturing = freeze_tap_track();
    for (int i = 0; i < nevents_; i++) {
        const Event& e = events_[i];
        if (freeze_suppresses_event(e.track, e.frame)) continue;
        if (e.track == capturing && e.frame < kBlock) freeze_block_trigs_ |= uint64_t(1) << e.frame;
        if (export_sink_ != nullptr && block_ticks_ >= 0.0 && tr_[e.track].mix.level > 0.0f) {   // EXPORT's MIDI file
            const double tf = double(tick_frames());
            export_sink_->note(export_sink_->user, e.track, int(tr_[e.track].machine), e.note, e.velocity,
                               block_ticks_ + double(e.frame) / tf, e.gate ? double(e.gate) / tf : 0.0);
        }
        trigger_machine(e.track, e.note, e.velocity, e.flags, e.gate, e.frame, e.held != 0);
    }
    nevents_ = 0;
}

// --- render ---------------------------------------------------------------------------------------

void Engine::render(float* out, int frames) {
    if (frames > kBlock) frames = kBlock;
    if (frames <= 0) return;
    flush_denormals();
    if (pool_on_) pool_->wake();   // AU6: sleeping helpers start spinning while the serial part below runs
    poll_storage();
    if (upd_committing_ && upd_failed_.exchange(false, std::memory_order_acq_rel)) {
        upd_committing_ = false;
        toast("UPDATE FAILED: CHECK CARD AND RETRY");
    }
    stage_checkpoint_step();      // LV45: preserve the last dirty revision before switching
    xy_tick(frames);
    project_queue_tick(frames);   // D1: a project waiting for the launch line may swap in here
    swing_sync();                 // SQ11: the SWING knob and the playing pattern's swing
    kit_sync();                   // SQ10: the playing pattern's bank's kit (an undo, a load)
    stage_tick(frames);
    mix_reference_tick(frames);
    setlist_tick();               // LV23: the set list's copy, a NEXT deferred, the preload
    Project& p = *live_;
    if (restart_resume_) {   // LV32: the set was playing when the engine died, and RESUME says play again
        restart_resume_ = false;
        if (rig_[kRigResume] != 0 && restarted_ && !playing_ && (clk_mode_ & kClockFollow) == 0) {   // a followed clock starts it itself
            Command t{};
            t.type = Cmd::Play;
            handle(t);
            toast("Engine restarted: playing from the bar");
        }
    }
    if (playing_) restarted_ = false;   // D7: the set has resumed (PLAY, SHIFT + PLAY or a count-in)

    if (export_sink_ != nullptr && playing_ && tempo() != export_tempo_) {   // EXPORT's tempo map
        export_tempo_ = tempo();
        export_sink_->tempo(export_sink_->user, song_ticks_, export_tempo_);
    }
    if (tempo() != last_bpm_) {
        last_bpm_ = tempo();
        for (int t = 0; t < kMaxTracks; t++) tr_[t].m->set_tick_frames(tick_frames());
        if (repeat_div_ != 0) repeat_->set(uint32_t((384.0f / float(repeat_div_)) * tick_frames()), repeat_pitch_);
    }

    // An autosave every kAutosaveFrames after edits; and at once when the storage thread must
    // learn which project is open (sync_owed_: after a cancelled load or UNDO's swap back, D1).
    // Never while storage_ holds a project waiting for its line.
    if (opened_owed_) push_opened();
    snapshot_step();   // a save or autosave copying over several blocks (AU-5)
    if (((edited_ && frame_ >= autosave_at_) || sync_owed_) && !storage_busy_ && switch_state_ == 0 && pq_state_ == 0) {
        sync_owed_ = false;
        StorageRequest r{};
        r.op = StorageOp::Autosave;
        std::memcpy(r.name, proj_name_, sizeof r.name);
        snapshot_to_storage(r, 0);   // r.dirty is set when the copy is done
        autosave_at_ = frame_ + kAutosaveFrames;
    }

    rec_tick();
    capture_tick();   // lanes whose knob rests end (capture.cpp)
    countin(frames);
    perf_->set_bar_beats(float(bar16()) * 0.25f);   // SQ13: what "1 BAR" is for the performance effects
    const double st0 = song_ticks_;   // the block's start, for the looper's bar line
    block_ticks_ = playing_ && st0 >= 0.0 ? st0 : -1.0;
    tempo_ramp_tick(frames);   // LV24: this block's tempo, before the clock's lines are placed
    freeze_block_start();
    xp_bar(frames);
    sequence(frames);
    capture_block();   // motion lanes: recorded and played (LV34, capture.cpp)
    clock_block(st0, frames);   // MIDI clock out (midiclock.cpp)
    roll_run(frames);   // note repeat (rolls.cpp), on the clock block arp_run then advances
    arp_run(frames);
    drain_pending(frames);

    xside_follow();
    for (int t = 0; t < p.track_count; t++)
        if (tr_[t].machine != morph_machine(p, t, machine_xf())) apply_machine(t);   // a scene's machine, at 50 %
    for (int t = 0; t < p.track_count; t++) werk_retry(t);
    perf_->tick(frames, tempo());
    {   // SM11: the performance mixer's mute bus shuts the MIDI tracks too (their notes end) when it is
        // all but closed (-26 dB of the faders); open again at -20 dB, so a ride does not chatter
        const float bus = perf_->tracks_gain();
        if (bus < 0.05f) midi_bus_closed_ = true;
        else if (bus >= 0.1f) midi_bus_closed_ = false;
    }
    if (fx_listen_slot_ >= 0) fx_listen_tick(frames);
    master_prepare();
    any_solo_ = false;
    for (int t = 0; t < p.track_count; t++) any_solo_ = any_solo_ || p.tracks[t].solo;
    xf_block_prepare();   // LV38 / AU9: the tracks' gains at the fader, the cue's tracks (crossfade.cpp)
    for (int t = 0; t < p.track_count; t++) {
        TrackRt& r = tr_[t];
        resolve_track(t);
        if (r.pitch_mod_m != static_cast<const void*>(r.m) || r.pitch_mod != float(vari_) * 0.1f) {   // SQ9 VARISPEED
            r.m->set_pitch_mod(float(vari_) * 0.1f);
            r.pitch_mod_m = r.m;
            r.pitch_mod = float(vari_) * 0.1f;
        }
        if (!r.prepared_valid || std::memcmp(&r.bytes, &r.prepared, sizeof r.bytes) != 0) {
            r.m->prepare(r.bytes);
            r.prepared = r.bytes;
            r.prepared_valid = true;
        }
        if (!r.chain_valid || std::memcmp(&r.bytes, &r.chain_bytes, sizeof r.bytes) != 0 ||
            std::memcmp(&r.mix, &r.chain_mix, sizeof r.mix) != 0) {
            mixer_->chain(t).prepare(r.bytes, r.mix, machine_own_filter(r.machine));
            r.chain_bytes = r.bytes;
            r.chain_mix = r.mix;
            r.chain_valid = true;
        }
    }
    xp_tick();
    freeze_check_scope();
    dispatch_events();
    freeze_replay_duck(frames);

    switch_tracks(frames);   // a project switch: the tracks out, swap at silence, in (LV29)
    mixer_->begin_block(frames);
    mixer_->set_key(live_->key_root, live_->key_scale);   // TUNE and HARMONY follow the project's key (FX12)
    render_tracks(frames);
    freeze_capture_block(frames);
    input_monitor_block(frames);
    mixer_->finish_block(out, frames);
    il_block(out, frames, st0);   // the input looper's loop and monitor into the mix (idle: nothing added)
    bank_->publish_sample_use(kMaxTracks);   // which samples voices still hold: the bank frees the rest
    if (test_nan_blocks_ > 0) test_nan_blocks_--;
    {   // AU-1b: a module reset after a NaN; the machines' voices first, they feed the rest
        int n = 0;
        const char* what = mixer_->take_reset(n);
        if (voice_reset_[0]) report_reset(voice_reset_);
        else if (what) report_reset(what);
        voice_reset_[0] = 0;
    }
    gain_reduction(frames);   // WM15: the limiter's meter and its warning
    over_block();             // LV42: which tracks, groups and the master went over 0 dBFS

    // The master looper and the performance mixer's own effects (perfmix.hpp), on the finished mix:
    // a bar line in this block (384 ticks a bar from PLAY), and the place in the beat.
    {
        const double tpb = 1.0 / double(tick_frames());   // ticks a frame
        int32_t bar = -1, bar_frame = 0;
        if (playing_ && st0 >= 0.0) {
            const double bt = bar_ticks();
            const double next = std::ceil(st0 / bt);
            if (next * bt < st0 + double(frames) * tpb) {
                bar = int32_t(next);
                bar_frame = int32_t((next * bt - st0) / tpb + 0.5);
            }
        }
        if (playing_) perf_phase_ = float((st0 < 0.0 ? 0.0 : std::fmod(st0, 96.0)) / 96.0);
        const float phase_step = float(tpb / 96.0);
        perf_->process_mix(out, frames, playing_, bar, bar_frame, perf_phase_, phase_step);
        perf_phase_ += phase_step * float(frames);
        perf_phase_ -= perf_phase_ >= 1.0f ? float(int(perf_phase_)) : 0.0f;
    }

    // The click renders into its own block first for the level (SHIFT + METRONOME). (It used to
    // render into a mono block-sized scratch and overran it by a block, into frame_: any click
    // corrupted the clock.) CLICK OUT (LV26): MAIN and BOTH add it into the main mix here, clamped,
    // and outputs 3/4 copy the main mix; 3/4 keeps it out of the main mix (and so out of JAM REC)
    // and leaves it, at its level, for outputs 3/4 alone (cue_block, engine/main.cpp). A device
    // without outputs 3/4 gets it as MAIN.
    // A SAMPLER audition (15 SP6) goes where the click goes, at its own level (-6 dB).
    cue_live_ = false;
    cue_solo_ = false;
    const bool aud = bank_->audition_active();
    bool click_in_buf = false;
    if (click_->active() || click_low_->active() || aud) {
        std::memset(click_buf_, 0, sizeof(float) * size_t(2 * frames));
        if (click_->active()) click_->render_add(click_buf_, frames);
        if (click_low_->active()) click_low_->render_add(click_buf_, frames);
        const float g = 2.0f * live_->click_level * live_->click_level;
        for (int i = 0; i < 2 * frames; i++) click_buf_[i] *= g;
        if (aud) bank_->audition_render(click_buf_, frames, 0.5f);
        click_in_buf = true;
        if (click_out_ == kClickOut34 && out_channels_ >= 4) {
            cue_live_ = true;
        } else {
            for (int i = 0; i < 2 * frames; i++) {
                const float v = out[i] + click_buf_[i];
                out[i] = v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v);
            }
        }
    }
    // AU9 / LV22: any track on the cue: the cue pair carries the cue mix (and the click on 3/4 or BOTH).
    xf_cue_mix(frames, click_in_buf && click_out_ == kClickOutBoth);
    pressure_->repeat_pre(out, frames, repeat_->active());
    repeat_->process(out, frames);   // captures while idle, loops while held
    perf_->process_out(out, frames, 96.0f * tick_frames());   // the tape stop, over a repeat too
    switch_fade(frames);             // the switch's fade: where it got, the swap at silence
    pressure_->repeat_post(out, frames);   // pad pressure: how much of the loop is heard

    // Safety and meters: a NaN never reaches the DAC; nothing passes full scale.
    float pk = 0.0f;
    for (int i = 0; i < frames; i++) {
        for (int c = 0; c < 2; c++) {
            float& s = out[2 * i + c];
            if (!(s == s)) s = 0.0f;
            s = s > 1.0f ? 1.0f : (s < -1.0f ? -1.0f : s);
            const float a = absf(s);
            if (a > master_peak_[c]) master_peak_[c] = a;
            pk = a > pk ? a : pk;
        }
        if (++scope_skip_ >= 4) {
            scope_skip_ = 0;
            scope_[scope_at_] = 0.5f * (out[2 * i] + out[2 * i + 1]);
            scope_at_ = (scope_at_ + 1) & 255;
        }
    }
    last_peak_ = pk;
    midi_release(frame_ + uint64_t(frames));   // MIDI that waited its delay out (midi_delay.cpp)
    if (midi_exit_.load(std::memory_order_relaxed) == 1) midi_exit_now();
    spectrum_->push(out, frames);   // the visualizer (UI24): one store a frame, analysed off this thread
    jam_block(out, frames);   // JAM REC: what the DAC gets
    resample_block(out, frames, st0);   // RESAMPLE: the master, the input or a track's tap
    in_ = nullptr;                      // the input is set again before the next render
    snap_remaining_ = kSnapBytes;
    frame_ += uint64_t(frames);
    blocks_since_publish_++;
}

// --- the tracks (AU6, docs/concept/49-render-workers.md) ---------------------------------------------------

// One track's block: its machine (and the one it is fading out), the fades, then its insert chain into
// outs_[t]. Touches that track's state, the lane's scratch and outs_[t] only, so tracks run at once on
// different threads; what is shared (the Werk pools, the MIDI ring, the toasts) is left for render_tracks.
void Engine::render_track(int t, int lane) {
    const int frames = job_frames_;
    TrackRt& r = tr_[t];
    mach::TrackOut& o = outs_[t];
    RenderLane& ln = lanes_[lane];
    mach::InsertChain& chain = mixer_->chain(t);
    const bool capturing = t == freeze_tap_track();
    float* const tap_l = t == job_tap_track_ ? rs_tap_ : (capturing ? freeze_tap_ : nullptr);
    float* const tap_r = tap_l ? tap_l + kBlock : nullptr;
    if (freeze_active(t)) {
        freeze_output(ln.a, ln.b, frames);
        mixer_->process_track(t, ln.a, freeze_pair_ ? ln.b : nullptr, tap_l, tap_r, false, o, ln.mix, true);
        if (o.peak > r.meter) r.meter = o.peak;
        return;
    }
    auto mix_track = [&](float* left, float* right) {
        if (t != freeze_thaw_track_) {
            const auto* pad_send = r.machine == MachineId::Sampler && !(job_flags_[t] & kJobIdle)
                ? bank_->track(t).sampler.kit_send() : nullptr;
            mixer_->process_track(t, left, right, tap_l, tap_r, false, o, ln.mix, false, nullptr, pad_send, r.mix.level);
            return;
        }
        freeze_output(ln.c, ln.d, frames);
        const int start = freeze_thaw_at_ >= frame_ ? int(freeze_thaw_at_ - frame_) : -int(frame_ - freeze_thaw_at_);
        const mach::ChainBounceBlend blend{ln.c, freeze_pair_ ? ln.d : nullptr, start, kFreezeThawFrames};
        mixer_->process_track(t, left, right, tap_l, tap_r, false, o, ln.mix, false, &blend);
    };
    if ((job_flags_[t] & kJobIdle) != 0) {   // the machine is silent, the chain still rings: the filter's ring out, not cut
        std::memset(ln.a, 0, sizeof(float) * size_t(frames));
        if (chain.paired()) {
            if (capturing) freeze_pair_ = true;
            std::memset(ln.b, 0, sizeof(float) * size_t(frames));
            mix_track(ln.a, ln.b);
        } else {
            mix_track(ln.a, nullptr);
        }
        return;
    }
    float peak = 0.0f;
    mach::PolyMachine* const wm = wide_of(bank_->track(t), r.m);
    const bool wide = wm != nullptr;
    // A wide machine (VA POLY with WID up, POLYWERK) fading out of a track keeps the pair until
    // it is gone: its voices' sides summed onto a mono chain would jump on the right.
    if (wide || wide_of(bank_->track(t), r.fading) != nullptr) {
        if (capturing) freeze_pair_ = true;
        float* l = ln.a;
        float* rr = ln.b;
        std::memset(l, 0, sizeof(float) * size_t(frames));
        std::memset(rr, 0, sizeof(float) * size_t(frames));
        if (wide) {
            wm->render_add_stereo(l, rr, frames);
        } else {
            r.m->render_add(l, frames);
            std::memcpy(rr, l, sizeof(float) * size_t(frames));
        }
        if (r.rise_gain < 1.0f) fade_rise(r, l, rr, frames);
        if (r.fading) fade_cut(t, l, rr, frames, ln.c, ln.d);
        if (test_nan_blocks_ > 0 && t == test_nan_track_) l[frames / 2] = std::nanf("");
        if (mixer_->diagnosing()) voices_ok(t, l, rr, frames);   // AU-1b
        for (int i = 0; i < frames; i++) {
            const float a = absf(l[i]) > absf(rr[i]) ? absf(l[i]) : absf(rr[i]);
            peak = a > peak ? a : peak;
        }
        mix_track(l, rr);
    } else {
        if (capturing && chain.inserts_running()) freeze_pair_ = true;
        float* mono = ln.a;
        std::memset(mono, 0, sizeof(float) * size_t(frames));
        r.m->render_add(mono, frames);
        if (r.rise_gain < 1.0f) fade_rise(r, mono, nullptr, frames);
        if (r.fading) fade_cut(t, mono, nullptr, frames, ln.c, ln.d);
        if (test_nan_blocks_ > 0 && t == test_nan_track_) mono[frames / 2] = std::nanf("");
        if (mixer_->diagnosing()) voices_ok(t, mono, nullptr, frames);   // AU-1b
        for (int i = 0; i < frames; i++) peak = absf(mono[i]) > peak ? absf(mono[i]) : peak;
        mix_track(mono, nullptr);
    }
    peak *= r.mix.level;
    if (peak > r.meter) r.meter = peak;
}

static_assert(kGroups == mach::Mixer::kGroups, "the group buses");

void Engine::group_job(void* self, int index, int) {
    Engine* e = static_cast<Engine*>(self);
    e->mixer_->group_process(e->group_list_[index]);
}

void Engine::render_job(void* self, int index, int lane) {
    Engine* e = static_cast<Engine*>(self);
    e->render_track(e->exec_track_[index], lane);
}

// Every sounding track's job, then the sums. A track with nothing to play and nothing ringing costs
// one compare and no job. MIDI tracks run first on this thread (their machines write the MIDI ring,
// which has one producer). The jobs run here alone, or over the pool's helpers; either way each
// writes buffers of its own, and the sums below go in track order, so the output is the same bit for bit.
void Engine::render_tracks(int frames) {
    Project& p = *live_;
    mach::Mixer& mx = *mixer_;
    job_frames_ = frames;
    // RESAMPLE from a track: its bounce tap, stereo (resample.cpp). A silent track leaves zeros.
    job_tap_track_ = rs_tap_track();
    if (job_tap_track_ >= 0) std::memset(rs_tap_, 0, sizeof(float) * size_t(2 * kBlock));
    const int freeze_tap = freeze_tap_track();
    freeze_use_rs_tap_ = freeze_tap >= 0 && freeze_tap == job_tap_track_;
    if (freeze_tap >= 0 && !freeze_use_rs_tap_) std::memset(freeze_tap_, 0, sizeof freeze_tap_);
    njobs_ = 0;
    nexec_ = 0;
    int serial[kMaxTracks];
    int nserial = 0;
    for (int t = 0; t < p.track_count; t++) {
        TrackRt& r = tr_[t];
        job_flags_[t] = 0;
        if (freeze_active(t)) {
            job_track_[njobs_++] = int8_t(t);
            exec_track_[nexec_++] = int8_t(t);
            continue;
        }
        if (!r.m->active() && r.fading == nullptr) {
            r.rise_gain = 1.0f;
            if (t != freeze_thaw_track_ && !mx.chain(t).ringing()) {
                mx.chain(t).idle();
                continue;
            }
            job_flags_[t] = kJobIdle;
        }
        job_track_[njobs_++] = int8_t(t);
        const TrackMachines& mm = bank_->track(t);
        const mach::Machine* const midi = &mm.midi;
        if (r.m == midi || r.fading == midi) serial[nserial++] = t;
        else exec_track_[nexec_++] = int8_t(t);
    }
    const bool timed = pool_ != nullptr && render_setting_ != 0;
    // AUTO: the helpers join when the tracks' jobs add up to more than about a fifth of the block, and
    // leave after 512 blocks (0.75 s) below a tenth. The setting 2 and 3: whenever two jobs could share.
    if (timed) {
        if (render_setting_ == 1) {
            uint64_t est = 0;
            for (int k = 0; k < njobs_; k++) est += job_cost_[job_track_[k]];
            const uint64_t block_ns = uint64_t(double(kBlock) * 1e9 / double(rate_));
            if (!pool_on_) {
                if (nexec_ >= 2 && est * 5 > block_ns) {
                    pool_on_ = true;
                    pool_calm_ = 0;
                }
            } else if (est * 10 < block_ns) {
                if (++pool_calm_ >= 512) pool_on_ = false;
            } else {
                pool_calm_ = 0;
            }
        } else {
            pool_on_ = nexec_ >= 2;
        }
    }
    for (int i = 0; i < nserial; i++) render_track(serial[i], 0);
    if (pool_on_ && timed && nexec_ >= 2) {
        // Costliest first: an insertion sort of the previous block's cost, the order barely changes.
        for (int i = 1; i < nexec_; i++) {
            const int8_t v = exec_track_[i];
            int j = i - 1;
            while (j >= 0 && job_cost_[exec_track_[j]] < job_cost_[v]) {
                exec_track_[j + 1] = exec_track_[j];
                j--;
            }
            exec_track_[j + 1] = v;
        }
        pool_->run(&Engine::render_job, this, nexec_, exec_ns_);
        for (int i = 0; i < nexec_; i++) {
            uint32_t& c = job_cost_[exec_track_[i]];
            c = (c + exec_ns_[i]) / 2;
        }
        rs_shared_.fetch_add(1, std::memory_order_relaxed);
    } else if (timed) {   // the cost is still wanted: AUTO decides on it
        for (int i = 0; i < nexec_; i++) {
            const int t = exec_track_[i];
            const uint64_t t0 = sys::now_ns();
            render_track(t, 0);
            uint32_t& c = job_cost_[t];
            c = (c + uint32_t(sys::now_ns() - t0)) / 2;
        }
    } else {
        for (int i = 0; i < nexec_; i++) render_track(exec_track_[i], 0);
    }
    preset_preview_output(frames); // jobs are joined; trim every route before the track sums
    // The sums, in track order, and what the jobs left for this thread.
    for (int k = 0; k < njobs_; k++) {
        const int t = job_track_[k];
        if ((job_flags_[t] & kJobBad) != 0 && !voice_reset_[0]) std::snprintf(voice_reset_, sizeof voice_reset_, "T%d voices", t + 1);
        if ((job_flags_[t] & kJobCut) != 0) cut_now(t);
        mx.accumulate_track(t, outs_[t]);
    }
    // The group buses' inserts (a reverb on a group is a heavy one): independent of one another, so two
    // or more share the helpers; a single one runs in finish_block as it always did.
    if (pool_on_ && timed) {
        const int ng = mx.group_jobs(group_list_);
        if (ng >= 2) {
            pool_->run(&Engine::group_job, this, ng, nullptr);
            rs_groups_.fetch_add(1, std::memory_order_relaxed);
        }
    }
    if (timed) {
        uint64_t sum = 0;
        for (int k = 0; k < njobs_; k++) sum += job_cost_[job_track_[k]];
        rs_blocks_.fetch_add(1, std::memory_order_relaxed);
        rs_ns_sum_.fetch_add(sum, std::memory_order_relaxed);
        if (sum > rs_ns_max_.load(std::memory_order_relaxed)) rs_ns_max_.store(sum, std::memory_order_relaxed);
        if (uint32_t(njobs_) > rs_jobs_max_.load(std::memory_order_relaxed)) rs_jobs_max_.store(uint32_t(njobs_), std::memory_order_relaxed);
    }
}

void Engine::set_render_pool(RenderPool* pool, int setting) {
    pool_ = pool != nullptr && pool->helpers() > 0 ? pool : nullptr;
    render_setting_ = pool_ != nullptr && setting > 0 && setting <= 3 ? setting : 0;
    run_render_ = uint8_t(render_setting_);
    pool_on_ = false;
}

Engine::RenderStats Engine::take_render_stats() {
    RenderStats s;
    s.blocks = rs_blocks_.exchange(0, std::memory_order_relaxed);
    s.shared = rs_shared_.exchange(0, std::memory_order_relaxed);
    s.groups_shared = rs_groups_.exchange(0, std::memory_order_relaxed);
    s.job_ns_sum = rs_ns_sum_.exchange(0, std::memory_order_relaxed);
    s.job_ns_max = rs_ns_max_.exchange(0, std::memory_order_relaxed);
    s.jobs_max = rs_jobs_max_.exchange(0, std::memory_order_relaxed);
    return s;
}

// --- NaN recovery (review AU-1b) --------------------------------------------------------------------

// A NaN or inf in a machine's block (only checked while the mixer diagnoses one): the block is
// zeroed before it reaches the chain, every voice of the track is cut, and its chain cleared.
bool Engine::voices_ok(int t, float* l, float* r, int frames) {
    float s = 0.0f;
    for (int i = 0; i < frames; i++) s += l[i] - l[i];
    if (r) for (int i = 0; i < frames; i++) s += r[i] - r[i];
    if (s == 0.0f) return true;
    std::memset(l, 0, sizeof(float) * size_t(frames));
    if (r) std::memset(r, 0, sizeof(float) * size_t(frames));
    TrackRt& tr = tr_[t];
    if (tr.m) tr.m->kill_all();
    if (tr.fading) tr.fading->kill_all();
    mixer_->chain(t).clear_all();
    job_flags_[t] = uint8_t(job_flags_[t] | kJobBad);   // render_tracks names the first one (voice_reset_)
    return false;
}

// The toast at most every 2 s (a NaN that keeps coming would toast every block); the count and the
// name for the log (main.cpp) every time.
void Engine::report_reset(const char* what) {
    std::snprintf(audio_reset_name_, sizeof audio_reset_name_, "%s", what);
    audio_resets_.fetch_add(1, std::memory_order_release);
    if (reset_toast_at_ != 0 && frame_ - reset_toast_at_ < uint64_t(2.0f * rate_)) return;
    reset_toast_at_ = frame_ + 1;
    toast("Audio reset: %s", what);
}

// --- the view ---------------------------------------------------------------------------------------

void Engine::build_view(EngineView& v) {
    stage_view(v);
    mix_reference_view(v);
    const Project& p = *live_;
    v.version = kViewVersion;
    v.seq_publish = ++seq_publish_;
    v.frame = frame_;
    v.bpm = tempo();   // the glided tempo while TEMPO GLIDE runs (LV29)
    v.playing = playing_;
    v.recording = recording_;
    v.metronome = p.metronome;
    v.fill = fill_ || stage_.touch_fill;
    v.repeat = uint8_t(repeat_div_);
    v.repeat_pitch = repeat_pitch_ ? 1 : 0;
    v.roll_rate = roll_rate_;
    v.rolling_lo = v.rolling_hi = 0;
    for (int t = 0; t < kMaxTracks; t++)
        if (roll_[t].on) (t < 32 ? v.rolling_lo : v.rolling_hi) |= 1u << (t & 31);
    v.clock_mode = clk_mode_;   // MIDI clock (midiclock.cpp)
    v.click_out = click_out_;   // CLICK OUT (LV26)
    v.click_out_main = out_channels_ < 4 ? 1 : 0;
    // v47 (LV38, AU9, LV22): the tracks' sides, the cue, SOLO CUE
    std::memcpy(v.xf_side, live_->xf_side, sizeof v.xf_side);
    v.cue_mask = out_channels_ >= 4 ? cue_mask_ : 0;
    v.xf_any = xf_any(*live_) ? 1 : 0;
    v.solo_cue = solo_cue_ ? 1 : 0;
    v.cue_avail = out_channels_ >= 4 ? 1 : 0;
    v.start_clip = start_clip_;   // start in CLIP (LV28)
    build_view_settings(v);   // SETTINGS (settings_engine.cpp, 23)
    build_view_export(v);     // EXPORT (export_engine.cpp)
    v.perf_reset_pending = perf_reset_pending_ ? 1 : 0;   // RESET PERFORM (LV30)
    v.perf_reset_seq = perf_reset_seq_;
    for (int t = 0; t < kMaxTracks; t++)   // NOTE's drum layout (LV31)
        v.pad_note[t] = uint8_t(t < live_->track_count ? pad_note(t) : 60);
    v.tempo_glide = glide_;   // TEMPO GLIDE (LV29)
    v.tempo_gliding = glide_bpm_ > 0.0f ? 1 : 0;
    v.swing_grid = p.patterns[p.pattern].swing_grid;   // SQ11
    for (int t = 0; t < kMaxTracks; t++) v.track_swing[t] = p.tracks[t].swing;
    v.clock_in = clock_arriving() ? 1 : 0;
    {   // JAM REC (jamrec.cpp)
        const uint8_t js = jam_->state.load(std::memory_order_relaxed);
        v.jam_state = js == JamRing::Idle ? 0 : (js == JamRing::Recording ? 1 : 2);
        v.jam_number = uint16_t(jam_->number.load(std::memory_order_relaxed));
        v.jam_seconds = uint32_t(jam_frames_ / uint64_t(rate_ > 0.0f ? rate_ : 44100.0f));
        v.jam_dropped = jam_->dropped.load(std::memory_order_relaxed);
    }
    v.perf_fx = uint8_t(perf_->fx());
    v.perf_amount = perf_->amount();
    v.perf_target_fx = uint8_t(perf_->target_fx());
    v.perf_target_amount = perf_->target_amount();
    v.perf_glide = uint8_t(perf_->glide());
    for (int i = 0; i < kPerfSlots; i++) {
        v.perf_depth[i] = perf_->depth(i + 1);
        v.perf_time[i] = uint8_t(perf_->time(i + 1));
    }
    v.kills = perf_->kills();
    v.looper_state = perf_->looper_state();
    v.looper_bars = perf_->looper_bars();
    v.looper_mix = perf_->looper_mix();
    v.tape_stopping = perf_->tape_stopping() ? 1 : 0;
    v.looper_pos = perf_->looper_position();
    v.energy = energy_;
    v.vary_kind = spine_cand_ ? uint8_t(3) : vary_kind_;   // MUTATE and GEN (vary.cpp); 3: a GEN SONG candidate (spine.cpp)
    v.vary_pattern = vary_pat_;
    v.vary_tracks = vary_mask_;
    v.vary_seq = vary_seq_;
    v.mutate_amount = mutate_amount_;
    v.gen_density = gen_density_;
    v.evolve = evolve_;
    v.vary_role = p.selected < p.track_count ? uint8_t(track_role(p.selected)) : 0;
    v.gen_have = spine_have_ ? 1 : 0;   // GEN SONG (spine.cpp, v61)
    v.gen_cand = spine_cand_ ? 1 : 0;
    v.gen_sections = spine_have_ ? spine_->score.sections : uint8_t(spine_dial_[kSpineDialSections]);
    v.gen_bars = spine_have_ ? spine_->score.bars : uint8_t(spine_bars_of(1 << spine_dial_[kSpineDialBars]));
    v.gen_block = spine_block_;
    v.gen_hist = uint8_t(spine_->nhist);
    v.gen_locked = spine_locked_;
    v.gen_placed = 0;
    for (int i = 0; i < kSpineParts; i++) {
        v.gen_part_track[i] = spine_part_track_[i];
        if (spine_part_track_[i] < p.track_count) v.gen_placed |= uint8_t(1u << i);
    }
    std::memcpy(v.gen_dial, spine_dial_, kSpineDials);
    for (int i = 0; i < kSpineViewSections; i++) {
        v.gen_kind[i] = spine_have_ ? spine_->score.kind[i] : uint8_t(0);
        v.gen_present[i] = spine_have_ ? spine_->score.present[i] : uint8_t(0);
        v.gen_chord[i] = spine_have_ ? spine_->score.chord_degree[i][0] : uint8_t(0);
    }
    v.gen_seed = spine_have_ ? spine_->score.params.seed : 0u;
    v.gen_seq = spine_seq_;
    v.transpose = transpose_;
    v.key_root = live_->key_root;   // WM1
    v.key_scale = live_->key_scale;
    v.key_follow = live_->key_follow;
    key_pub_.store(uint32_t(v.key_root) | uint32_t(v.key_scale) << 8, std::memory_order_relaxed);
    // The PERFORM bank and the stored scenes (perform_bank.cpp).
    v.scene_ab[0] = uint8_t(scene_slot(p, 0));
    v.scene_ab[1] = uint8_t(scene_slot(p, 1));
    v.scene_slots_used = 0;
    for (int sc = 0; sc < kSceneSlots; sc++)
        if (scene_used(p, sc)) v.scene_slots_used = uint8_t(v.scene_slots_used | (1u << sc));
    v.scene_pick_side = pick_side_;
    v.scene_pick_slot = pick_slot_;
    v.macro_learn = learn_macro_;
    v.macro_learn_count = nlearn_;
    for (int i = 0; i < kMacroTargets; i++) {
        v.learn_track[i] = i < nlearn_ ? learn_[i].track : 0;
        v.learn_param[i] = i < nlearn_ ? learn_[i].param : 0;
    }
    v.perf_glide_pos = perf_->glide_position();
    for (int m = 0; m < kMacros; m++) {
        v.macro_pos[m] = p.macro_pos[m];
        v.macro_count[m] = uint8_t(macro_count(p.macros[m], p.track_count));
        for (int i = 0; i < kMacroTargets; i++) {
            const MacroTarget& x = p.macros[m].targets[i];
            const bool ok = macro_target_usable(x, p.track_count);
            v.macro_track[m][i] = ok ? x.track : 0xFF;
            v.macro_param[m][i] = ok ? x.param : 0;
        }
    }
    v.xy_on = xy_on_;
    xy_view(v);
    v.pattern = p.pattern;
    v.queued_pattern = uint8_t(queued_);
    if (used_dirty_) {
        used_mask_[0] = used_mask_[1] = 0;
        for (int pat = 0; pat < kPatternSlots; pat++)
            if (pattern_used(p, pat)) used_mask_[pat >> 6] |= 1ull << (pat & 63);
        used_dirty_ = false;
    }
    v.pattern_used_mask = uint32_t(used_mask_[0] & ((1ull << kPatterns) - 1));   // A1-B8, as before SQ3
    v.pattern_used[0] = used_mask_[0];
    v.pattern_used[1] = used_mask_[1];
    // The position of the step sounding now: song_step_ already counts the step just fired.
    const uint64_t pos = song_step_ > 0 ? song_step_ - 1 : 0;
    const BarPos bp = meter_pos(pos, p.meter_num, p.meter_den);   // SQ13: 4/4 is pos / 16, (pos / 4) % 4, pos % 4
    v.bar = bp.bar;
    v.beat = bp.beat;
    v.sixteenth = bp.sixteenth;
    v.meter_num = p.meter_num;
    v.meter_den = p.meter_den;
    const int L = master_length();
    float phase = float(tick_ / (double(L) * 24.0));
    v.bar_phase = phase < 0.0f ? 0.0f : (phase > 1.0f ? 1.0f : phase);
    v.crossfader = xfade_;
    v.xy_x = xy_x_;
    v.xy_y = xy_y_;
    v.track_count = p.track_count;
    v.selected_track = p.selected;
    v.undo_depth = uint8_t(undo_->depth() > 255 ? 255 : undo_->depth());
    v.redo_depth = uint8_t(undo_->redo_depth() > 255 ? 255 : undo_->redo_depth());

    bool solo = false;
    for (int t = 0; t < p.track_count; t++) solo = solo || p.tracks[t].solo;
    for (int t = 0; t < kMaxTracks; t++) {
        TrackView& tv = v.tracks[t];
        const Track& tr = p.tracks[t];
        TrackRt& r = tr_[t];
        track_shown_name(tr, t, tv.name);   // the user's name, the preset's, or T<n>
        tv.named = tr.name[0] != 0;
        tv.colour = tr.colour;
        tv.machine = tr.machine;
        tv.mute = tr.mute;
        tv.solo = tr.solo;
        const TrackSlot& ts = p.patterns[edit_pat(t)].tracks[t];
        tv.length = ts.length;
        tv.playing_step = playing_ ? r.playing_step : 255;
        tv.audible = solo ? tr.solo : !tr.mute;
        uint64_t trig = 0, lock = 0, prob = 0;
        uint8_t* vel = v.velocity64[t];
        for (int k = 0; k < kTrackPages; k++) {
            if (ts.page[k] == 0) {
                std::memset(vel + k * kPageSteps, 0, kPageSteps);
                continue;
            }
            const StepPage& pg = p.pool.page[ts.page[k] - 1];
            for (int i = 0; i < kPageSteps; i++) {
                const Step& st = pg.steps[i];
                const uint64_t bit = 1ull << (k * kPageSteps + i);
                if (st.trig()) trig |= bit;
                if (st.nlocks) lock |= bit;
                if (st.trig() && st.prob < 100) prob |= bit;
                vel[k * kPageSteps + i] = st.trig() ? st.velocity : 0;
            }
        }
        v.trig_mask64[t] = trig;
        v.lock_mask64[t] = lock;
        v.prob_mask64[t] = prob;
        tv.trig_mask = uint32_t(trig);   // steps 1-32: the window older readers have
        tv.lock_mask = uint32_t(lock);
        tv.prob_mask = uint32_t(prob);
        std::memcpy(tv.velocity, vel, kMaxSteps);
        v.track_speed[t] = ts.speed;
        v.track_mode[t] = ts.mode;
        tv.level = tr.params[kPVolume];
        tv.meter = r.meter > 1.0f ? 1.0f : r.meter;
        r.meter = 0.0f;
        tv.last_trig_frame = r.last_trig_frame;
    }

    // The selected track's parameters, and which are locked on the held (or playing) step.
    const int sel = p.selected < p.track_count ? p.selected : 0;
    const MachineId m = tr_[sel].machine;   // heard: the names match the sound
    int held = 255;
    if (surface_view_ != nullptr) {
        SurfaceView sv;
        if (surface_view_->read(sv, 4) && sv.held_step < kTrackSteps &&
            ((sv.held_steps == 0 && sv.held_steps64 == 0) || sv.held_steps_track == sel))
            held = sv.held_step;
    }
    const int here = held != 255 ? held : (playing_ ? tr_[sel].playing_step : 255);
    const Step* hs = here < kTrackSteps ? &step_get(p, edit_pat(sel), sel, here) : nullptr;
    view_step_ = hs;
    for (int i = 0; i < kTrackParams; i++) {
        ParamView& pv = v.params[i];
        const ParamDef& d = param_def(m, i);
        std::snprintf(pv.name, sizeof pv.name, "%s", d.name);
        float shown = tr_[sel].eff[i];
        // base = what a knob turn edits (the nearer scene when it stores the parameter)
        float base = i == kPSteps ? shown : *edit_slot(sel, i);
        if (held != 255 && hs != nullptr && hs->trig() && step_field_param(i)) {
            shown = base = step_field_get(*hs, i);   // the held step's own value
        } else if (held != 255 && hs != nullptr && hs->find_lock(i) >= 0) {
            shown = lock_value(hs->locks[hs->find_lock(i)]);
        }
        param_text(m, i, shown, pv.text, sizeof pv.text);
        if (d.target == kTgtChord && key_in(live_->key_follow) && scale_of(live_->key_scale).n == 7) {   // WM2: from the key
            const int st = chord_stack(param_index(d, shown));
            if (st) std::snprintf(pv.text, sizeof pv.text, "%s", st == 3 ? "KEY 3" : st == 4 ? "KEY 7" : "KEY 9");
        }
        pv.value = shown;
        pv.base = base;
        pv.bipolar = d.bipolar;
        pv.locked_here = hs != nullptr && hs->find_lock(i) >= 0;
    }
    float mst[kMasterParams], mst2[kMaster2Params];   // as heard: with the PERFORM bank's macros
    std::memcpy(mst, p.master, sizeof mst);
    std::memcpy(mst2, p.master2, sizeof mst2);
    for (int lane = kLaneMaster0; lane < kLanePerfFx; lane++) {   // recorded moves (LV34) as heard
        if (lane < kLaneMaster2) mst[kLaneFirstMaster + lane - kLaneMaster0] = lane_heard(lane, mst[kLaneFirstMaster + lane - kLaneMaster0]);
        else mst2[lane - kLaneMaster2] = lane_heard(lane, mst2[lane - kLaneMaster2]);
    }
    macro_apply_master(p, mst, mst2, learn_macro_, macro_heard_);
    if (xy_learning_) xy_apply_master(xy_preview_, xy_full_, mst, mst2);
    else if (const auto* xy = xy_custom_layout(p)) xy_apply_master(*xy, xy_pos_, mst, mst2);
    for (int i = 0; i < kMasterParams; i++) {
        ParamView& pv = v.master[i];
        std::snprintf(pv.name, sizeof pv.name, "%s", master_def(i).name);
        float value = mst[i];
        if (xy_on_ && !xy_custom_layout(p) && i == kMFilter) value = xy_x_;
        master_text(i, value, pv.text, sizeof pv.text);
        pv.value = value;
        pv.base = p.master[i];
        pv.bipolar = master_def(i).bipolar;
        pv.locked_here = lane_of_master(i) >= 0 && ((lanes_on_ >> lane_of_master(i)) & 1u);   // a recorded move plays
    }
    for (int i = 0; i < 8; i++) {   // the master page's second bank: unused knobs have no name
        ParamView& pv = v.master2[i];
        std::memset(&pv, 0, sizeof pv);
        if (i >= kMaster2Params) continue;
        std::snprintf(pv.name, sizeof pv.name, "%s", master2_def(i).name);
        master2_text(i, mst2[i], pv.text, sizeof pv.text);
        pv.value = mst2[i];
        pv.base = p.master2[i];
        pv.bipolar = master2_def(i).bipolar;
        pv.locked_here = (lanes_on_ >> lane_of_master2(i)) & 1u;
    }
    v.scene_pending = uint8_t(scene_pending_ >= 0 ? scene_pending_ : 255);
    v.master_meter[0] = master_peak_[0];
    v.master_meter[1] = master_peak_[1];
    v.master_gr = gr_.take_view();   // WM15: the meter's highest since the last view
    v.master_gr_warn = gr_.warn ? 1 : 0;
    v.over_tracks = over_.tracks;   // LV42
    v.over_groups = over_.groups;
    v.over_master = over_.master;
    v.over_kind = over_.last_kind;
    v.over_idx = over_.last_idx;
    v.over_age_ms = over_.age_ms(frame_, rate_);
    master_peak_[0] = master_peak_[1] = 0.0f;
    for (int i = 0; i < 256; i++) v.scope[i] = scope_[(scope_at_ + i) & 255];
    spectrum_->read(v.viz_band, &v.viz_seq);   // UI24: the newest analysis
    v.cpu_load = cpu_load_;
    v.xruns = xruns_;
    std::memcpy(v.toast, toast_, sizeof v.toast);
    v.toast_seq = toast_seq_;

    v.detail_flags = kDetailScenes | kDetailSteps;
    for (int sc = 0; sc < kScenes; sc++)
        for (int i = 0; i < kTrackParams; i++)
            v.scene_value[sc][i] = scene_has(p, scene_slot(p, sc), sel, i) ? p.scenes[scene_slot(p, sc)].value[sel][i] : -1.0f;
    for (int s = 0; s < kTrackSteps; s++) {
        const Step& st = step_get(p, edit_pat(sel), sel, s);
        v.step_note64[s] = st.note;
        for (int k = 0; k < kStepChordMax; k++) v.step_chord64[s][k] = st.chord[k];
        v.step_prob64[s] = st.trig() ? st.prob : 100;
        for (int k = 0; k < kMaxLocks; k++) {
            v.lock_param64[s][k] = k < st.nlocks ? int8_t(st.locks[k].param) : int8_t(-1);
            v.lock_value64[s][k] = k < st.nlocks ? lock_value(st.locks[k]) : 0.0f;
        }
    }
    std::memcpy(v.step_note, v.step_note64, sizeof v.step_note);   // steps 1-32 for older readers
    std::memcpy(v.step_prob, v.step_prob64, sizeof v.step_prob);
    std::memcpy(v.lock_param, v.lock_param64, sizeof v.lock_param);
    std::memcpy(v.lock_value, v.lock_value64, sizeof v.lock_value);

    for (int t = 0; t < kMaxTracks; t++) {
        v.pan[t] = *edit_slot(t, kPPan);
        v.send[0][t] = *edit_slot(t, kPDelay);
        v.send[1][t] = *edit_slot(t, kPReverb);
        v.machine_heard[t] = uint8_t(tr_[t].machine);
    }
    v.pending_mute = pend_mute_;
    v.pending_solo = pend_solo_;
    v.mute_quantize = launch_quantize_legacy(p.launch_quantize);   // derived, for older readers
    v.launch_quantize = p.launch_quantize;
    v.stop_all_pending = stop_all_pending_ ? 1 : 0;
    v.all_stopped = all_stopped_ ? 1 : 0;
    v.fader_pos = fader_pos_;
    v.fader_held_off = fader_held_off_ ? 1 : 0;
    {   // the next launch-quantize line: the step numbered song_step_ fires next
        const int g = launch_quantize_steps();   // the song's steps
        const uint64_t d = g > 1 ? (uint64_t(g) - song_step_ % uint64_t(g)) % uint64_t(g) : 0;
        const double ahead = double(next_step_ + int(d)) * 24.0 - tick_;
        v.launch_steps = float(playing_ && ahead > 0.0 ? ahead / 24.0 : 0.0);
    }
    v.count_in = p.count_in;
    v.count_in_left = uint8_t(countin_on_ ? countin_left_ + 1 : 0);
    if (ntaps_ > 0 && frame_ - taps_[ntaps_ - 1] > uint64_t(2.0f * rate_)) ntaps_ = 0;
    v.tap_count = uint8_t(ntaps_);
    v.scene_used = uint8_t((scene_used(p, scene_slot(p, 0)) ? 1 : 0) | (scene_used(p, scene_slot(p, 1)) ? 2 : 0));

    std::memcpy(v.pattern_name, p.pattern_name, sizeof v.pattern_name);   // A1-B8
    std::memcpy(v.pattern_colour, p.pattern_colour, sizeof v.pattern_colour);
    std::memcpy(v.pattern_names, p.pattern_name, sizeof v.pattern_names);   // all 128 (SQ3)
    std::memcpy(v.pattern_colours, p.pattern_colour, sizeof v.pattern_colours);
    v.step_count = uint8_t(kTrackSteps);
    v.pattern_count = uint8_t(kPatternSlots);
    v.pool_free = uint32_t(pool_free_pages(p));
    // The switch point: the cycle wraps (and a queued pattern switches) at L steps (sequence()).
    v.cycle_len = uint8_t(L > 255 ? 255 : L);
    v.cycle_steps = uint16_t(L);
    const double left = double(L) * 24.0 - tick_;
    v.switch_steps = float(left > 0.0 ? left / 24.0 : 0.0);
    v.switch_frame = frame_ + uint64_t(left > 0.0 ? left * double(tick_frames()) : 0.0);
    v.click_level = p.click_level;
    v.click_sound = p.click_sound;
    build_view_perf(v, sel);
    build_view_rec(v, sel);
    build_view_capture(v);
    build_view_projects(v);
    build_view_setlist(v);
    build_view_presets(v);
    // v33: machines a pick would leave silent now (their pool is used up; 14 §5, the browser greys them)
    v.machine_full = (werk_pool_ && werk_pool_->free_count() == 0 ? 1ull << int(MachineId::PolyWerk) : 0) |
                     (sub_pool_ && sub_pool_->free_count() == 0 ? 1ull << int(MachineId::SubWerk) : 0);
    build_view_samples(v);
    build_view_edit(v);   // SM25 (sample_edit.cpp)
    build_view_song(v);   // SQ10 / SQ7
    build_view_hand(v);   // WM3-WM5 (song.cpp)
    build_view_clips(v, sel);   // LV37: clips and follow actions (clips.cpp)
    build_view_fx(v);     // effects FX4 (fx_engine.cpp), after the master knobs: the shortcuts
    build_view_mastering(v);   // SN10 / SN11 (mastering_engine.cpp)
    build_view_resample(v);   // RESAMPLE (resample.cpp)
    v.freeze_state = freeze_state_;
    v.freeze_track = freeze_track_;
    v.freeze_pattern = freeze_pattern_;
    v.pad_freeze_ = 0;
    build_view_il(v);         // the input looper (input_looper_engine.cpp)
    input_monitor_view(v);
    blocks_since_publish_ = 0;
}

// --- workflow pass: quantized mutes, tap tempo, count-in, scene capture -------------------------

void Engine::queue_flip(bool solo, int t, bool on, int grid) {
    Track& tr = live_->tracks[t];
    uint8_t& state = solo ? tr.solo : tr.mute;
    uint64_t& pend = solo ? pend_solo_ : pend_mute_;
    uint8_t* grids = solo ? pend_solo_grid_ : pend_mute_grid_;
    const uint64_t bit = 1ull << t;
    if (!solo) hand_mute(t);   // WM3: a mute played, or waiting for its line, is the hand's
    if ((state != 0) == on || grid <= 0 || grid >= kLaunchQuantizes || !playing_) {
        // Same as now: cancels a pending flip. No grid, or stopped: at once.
        state = on ? 1 : 0;
        pend &= ~bit;
        return;
    }
    pend |= bit;
    grids[t] = uint8_t(grid);   // a launch quantization 1..7
}

// DELETE + MUTE / SOLO (11 §4 item 11): every track whose mute (solo) is on, or will be at the
// line, goes off at the line (at once when stopped or with no grid). One toast for all of them.
void Engine::clear_mutes(bool solo, int lq) {
    const Project& p = *live_;
    const uint64_t pend = solo ? pend_solo_ : pend_mute_;
    int n = 0;
    for (int t = 0; t < p.track_count; t++) {
        const bool on = (solo ? p.tracks[t].solo : p.tracks[t].mute) != 0;
        if (on == (((pend >> t) & 1u) != 0)) continue;   // off, or on its way off already
        queue_flip(solo, t, false, lq);
        n++;
    }
    const char* what = solo ? "solo" : "mute";
    if (n == 0) toast("No %ss to clear", what);
    else if (!playing_ || lq <= 0 || launch_quantize_grid(lq % kLaunchQuantizes, bar16()) <= 1)
        toast("%d %s%s cleared", n, what, n > 1 ? "s" : "");
    else
        toast("%d %s%s clear at bar %u", n, what, n > 1 ? "s" : "", unsigned(next_line_step(lq) / uint64_t(bar16()) + 1));
}

// The song step of the next launch-quantize line (lq -1: the project's): the step that fires next
// when it is on the grid, else the next one that is. Counts from 0, like song_step_.
uint64_t Engine::next_line_step(int lq) const {
    const uint64_t g = uint64_t(launch_quantize_grid((lq < 0 ? live_->launch_quantize : lq) % kLaunchQuantizes, bar16()));
    return g > 1 ? song_step_ + (g - song_step_ % g) % g : song_step_;
}

// The grid lines count steps since play (song_step_), so 8 bars means bars 1, 9, 17 of the take.
bool Engine::launch_due(uint64_t song_step, int lq) const {
    const int g = launch_quantize_grid(lq < 0 ? live_->launch_quantize : lq, bar16());
    return g <= 1 || song_step % uint64_t(g) == 0;
}

int Engine::launch_quantize_steps() const { return launch_quantize_grid(live_->launch_quantize % kLaunchQuantizes, bar16()); }

// The morph jumps to v (a scene snap, the screen's fader). The physical fader, when it is
// somewhere else, holds off until it reaches or crosses the morph (pickup, D3).
void Engine::snap_xfade(float v) {
    xfade_ = v;
    xside_ = v >= 0.5f;   // a snap (screen, scene recall) is exact: no hysteresis
    if (fader_pos_ >= 0.0f && std::fabs(fader_pos_ - v) > kFaderPickup) {
        fader_held_off_ = true;
        fader_hint_ = false;
    } else {
        fader_held_off_ = false;
    }
}

// STOP ALL lands: every track silent until a pattern launches; held notes and arps released.
void Engine::stop_all_now() {
    stop_all_pending_ = false;
    all_stopped_ = true;
    queued_ = 255;
    all_notes(false);
}

// At a step: flips whose grid line this is (song_step_ counts steps since play; a bar is 16).
void Engine::apply_pending(bool all) {
    for (int t = 0; t < kMaxTracks; t++) {
        const uint64_t bit = 1ull << t;
        if ((pend_mute_ & bit) && (all || launch_due(song_step_, pend_mute_grid_[t]))) {
            live_->tracks[t].mute ^= 1;
            pend_mute_ &= ~bit;
        }
        if ((pend_solo_ & bit) && (all || launch_due(song_step_, pend_solo_grid_[t]))) {
            live_->tracks[t].solo ^= 1;
            pend_solo_ &= ~bit;
        }
    }
}

// Tap tempo timed by the audio clock: a block's jitter (1.45 ms) over four averaged intervals is
// well under 0.1 BPM at dance tempos. A pause over 2 s starts a new series.
void Engine::tap() {
    const uint64_t now = frame_;
    if (ntaps_ > 0 && now - taps_[ntaps_ - 1] > uint64_t(2.0f * rate_)) ntaps_ = 0;
    if (ntaps_ == 5) {
        for (int i = 0; i < 4; i++) taps_[i] = taps_[i + 1];
        ntaps_ = 4;
    }
    taps_[ntaps_++] = now;
    if (ntaps_ < 2) return;
    const double interval = double(taps_[ntaps_ - 1] - taps_[0]) / double(ntaps_ - 1);
    if (interval <= 0.0) return;
    float bpm = float(60.0 * double(rate_) / interval);
    bpm = std::round(bpm * 10.0f) / 10.0f;
    const float before = live_->bpm;
    live_->bpm = bpm < 30.0f ? 30.0f : (bpm > 300.0f ? 300.0f : bpm);
    undo_->push_tempo(before, live_->bpm, now, kTempoGesture);
    hand_take(kSecTempo);   // WM3   // a tap series is one undo step (D5)
}

// The count-in clicks every beat (accent on each bar's first), then starts the transport from the
// top at the exact frame the next beat would fall on: a negative tick_ makes sequence() fire step 0
// inside this block.
void Engine::countin(int frames) {
    if (!countin_on_) return;
    const double beat = 24.0 * double(beat16()) * double(tick_frames());
    while (countin_on_ && countin_wait_ < double(frames)) {
        const int f = int(countin_wait_);
        if (countin_left_ > 0) {
            click()->trigger(uint32_t(f), (countin_left_ % meter_num_clamp(live_->meter_num)) == 0);
            countin_left_--;
            countin_wait_ += beat;
        } else {
            countin_on_ = false;
            Command c{};
            c.type = Cmd::PlayFromTop;
            handle(c);
            for (int t = 0; t < kMaxTracks; t++)   // keys recorded to step 0 in the count-in's tail
                if ((rec_preskip_ >> t) & 1u) tr_[t].skip_step = 0;
            rec_preskip_ = 0;
            tick_ = -double(f) / double(tick_frames());
            song_ticks_ = tick_;
            recording_ = true;
        }
    }
    countin_wait_ -= double(frames);
}

void Engine::scene_capture(int sc) {
    Project& p = *live_;
    Scene& s = p.scenes[sc];
    undo_->begin_group(UndoLabel::SceneCapture);
    for (int t = 0; t < p.track_count; t++) {
        SceneTrack before, after;
        scene_track_read(s, t, before);   // padding zeroed too: compared with memcmp below
        std::memcpy(&after, &before, sizeof after);
        after.machine = uint8_t(int(morph_machine(p, t, machine_xf())) + 1);
        for (int i = 0; i < kTrackParams; i++) {
            if (!param_capturable(i)) continue;
            after.mask |= 1u << i;
            after.value[i] = scene_morph(p, t, i, xfade_);   // the heard value (no locks, no LFO)
        }
        scene_capture_fx(p, t, after, [&](int a) { return scene_morph(p, t, a, xfade_); });   // FX4b: the inserts' bytes
        if (std::memcmp(&before, &after, sizeof before) == 0) continue;
        undo_->push_scene_track(sc, t, before, after);
        scene_track_write(s, t, after);
    }
    toast("Scene %d captured", sc + 1);
}

void Engine::scene_clear(int sc) {
    Project& p = *live_;
    Scene& s = p.scenes[sc];
    undo_->begin_group(UndoLabel::SceneClear);
    for (int t = 0; t < p.track_count; t++) {
        if (s.mask[t] == 0 && s.machine[t] == 0 && s.fx_mask[t] == 0) continue;
        SceneTrack before, after;
        scene_track_read(s, t, before);
        std::memset(&after, 0, sizeof after);
        undo_->push_scene_track(sc, t, before, after);
        scene_track_write(s, t, after);
    }
    toast("Scene %d cleared", sc + 1);
}

}  // namespace kern
