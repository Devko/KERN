// KERN: SETTINGS on the engine's side (docs/concept/23-settings.md). Cmd::Setting for the rig's
// settings that had no command (INPUT, BUFFER, BRIGHTNESS, THEME), RESET, and the view: the stored
// values, what this start runs with, and the storage thread's system readings.
//
// Audio thread (commands, build_view) except set_rig before the audio starts. No allocation, no
// I/O: session.cfg and the backlight are the storage thread's (storage.cpp poll).
#include <cstring>
#include "../core/settings.hpp"
#include "jamrec.hpp"
#include "engine.hpp"

namespace kern {

namespace {
int rig_of(int id) {   // settings::Id -> Engine::kRig*, -1 for none
    switch (id) {
    case settings::kInput: return Engine::kRigInput;
    case settings::kBuffer: return Engine::kRigBuffer;
    case settings::kBrightness: return Engine::kRigBrightness;
    case settings::kTheme: return Engine::kRigTheme;
    case settings::kPadCurve: return Engine::kRigPadCurve;
    case settings::kPadFloor: return Engine::kRigPadFloor;
    case settings::kMidiIn: return Engine::kRigMidiIn;
    case settings::kMidiThru: return Engine::kRigMidiThru;
    case settings::kMidiChan: return Engine::kRigMidiChan;
    case settings::kXfCurve: return Engine::kRigXfCurve;
    case settings::kCueOut: return Engine::kRigCueOut;
    case settings::kMidiDelay: return Engine::kRigMidiDelay;
    case settings::kMidiOffset: return Engine::kRigMidiOffset;
    case settings::kResume: return Engine::kRigResume;
    case settings::kSaver: return Engine::kRigSaver;
    case settings::kSaverTime: return Engine::kRigSaverTime;
    case settings::kRender: return Engine::kRigRender;
    case settings::kAudition: return Engine::kRigAudition;
    case settings::kUpdChannel: return Engine::kRigUpdChannel;
    case settings::kKeepIns: return Engine::kRigKeepIns;
    default: return -1;
    }
}
constexpr settings::Id kRigIds[Engine::kRigCount] = {settings::kInput, settings::kBuffer, settings::kBrightness,
                                                     settings::kTheme, settings::kPadCurve, settings::kPadFloor,
                                                     settings::kMidiIn, settings::kMidiThru,
                                                     settings::kMidiChan, settings::kXfCurve, settings::kCueOut,
                                                     settings::kMidiDelay, settings::kMidiOffset, settings::kResume,
                                                     settings::kSaver, settings::kSaverTime,
                                                     settings::kRender, settings::kAudition, settings::kKeepIns, settings::kUpdChannel};
}  // namespace

int Engine::rig_setting(int which) { return which >= 0 && which < kRigCount ? int(kRigIds[which]) : 0; }

void Engine::set_rig(int which, int value) {
    if (which < 0 || which >= kRigCount) return;
    const settings::Row& r = settings::row(kRigIds[which]);
    rig_[which] = uint8_t(value < 0 || value >= r.count ? r.def : value);
    rig_pub_[which].store(rig_[which], std::memory_order_relaxed);
    if (which == kRigMidiDelay || which == kRigMidiOffset) midi_delay_set();
}

void Engine::settings_command(const Command& c) {
    if (c.a == settings::kWantReadings) {
        want_seq_.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (c.a == settings::kReset) {   // every choice back to its default (23 §3, SYSTEM)
        for (int i = 0; i < kRigCount; ++i) set_rig(i, settings::row(kRigIds[i]).def);
        set_click_out(kClickOutDefault);
        set_clock_mode(kClockInternal);
        set_start_clip(false);
        set_tempo_glide(kTempoGlideOff);
        ex_opt_[0] = kExportSong;
        ex_opt_[1] = kExportPcm24;
        ex_opt_[2] = ex_opt_[3] = 1;
        midi_in_release(-1);
        learn_state_ = midi_learn::kStateOff;   // the learned controllers are the rig's map: CLEAR MAP's, not RESET's
        toast("Settings: back to the defaults");
        return;
    }
    if (c.a == settings::kExGo) {   // EXPORT (33): start, or cancel the run
        export_request();
        return;
    }
    if (c.a >= settings::kUpdCheck && c.a <= settings::kUpdLocal) {   // the card updater (54-online-update.md)
        update_command(c.a);
        return;
    }
    if (c.a >= settings::kExSource && c.a <= settings::kExMidi) {   // its choices: the session's, not saved
        const settings::Row& r = settings::row(settings::Id(c.a));
        const int v = c.b >= 0 && c.b < r.count ? int(c.b) : r.def;
        ex_opt_[c.a - settings::kExSource] = uint8_t(v);
        toast("%s: %s", r.name, settings::value_name(r.id, v));
        return;
    }
    const int which = rig_of(c.a);
    if (which < 0) return;
    const settings::Id id = kRigIds[which];
    set_rig(which, int(c.b));
    if (which == kRigMidiIn) midi_in_release(-1);   // keys held through a change end, not hang
    const settings::Row& r = settings::row(id);
    if (r.apply == settings::Apply::NextStart)
        toast("%s: %s at the next start", r.name, settings::value_name(id, rig_[which]));
    else
        toast("%s: %s", r.name, settings::value_name(id, rig_[which]));
}

// CARD's update actions. The work is kern-update's, on the storage thread (a child process); what is decided
// here is only whether the push makes sense now. INSTALL and PREVIOUS restart KERN, so never with the
// transport running or recording (a set is not interrupted by a menu push); the project is autosaved on the way out.
void Engine::update_command(int id) {
    const SysInfo& s = sys_last_;
    if (s.upd_state == kUpdOff) {
        toast("UPDATE: NOT ON THIS CARD");
        return;
    }
    if (s.upd_busy || upd_checkpoint_ || upd_committing_) {
        toast("UPDATE: WORKING, WAIT");
        return;
    }
    uint8_t req = 0;
    switch (id) {
    case settings::kUpdCheck:
        req = settings::kUpdReqCheck;
        toast("UPDATE: ASKING THE SERVER");
        break;
    case settings::kUpdGet:
        if (s.upd_state == kUpdStaged) {
            toast("UPDATE: ALREADY DOWNLOADED, PUSH INSTALL");
            return;
        }
        req = settings::kUpdReqStage;
        toast("UPDATE: DOWNLOADING");
        break;
    case settings::kUpdLocal:
        req = settings::kUpdReqScan;
        toast("UPDATE: LOOKING ON THE CARD AND STICKS");
        break;
    case settings::kUpdInstall:
        if (playing_ || recording_) {
            toast("INSTALL: STOP THE TRANSPORT FIRST");
            return;
        }
        if (s.upd_state != kUpdStaged) {
            toast("INSTALL: NOTHING DOWNLOADED YET");
            return;
        }
        req = settings::kUpdReqApply;

        break;
    case settings::kUpdPrev:
        if (playing_ || recording_) {
            toast("PREVIOUS: STOP THE TRANSPORT FIRST");
            return;
        }
        if (!s.upd_prev) {
            toast("PREVIOUS: NO OLD BUILD ON THE CARD");
            return;
        }
        req = settings::kUpdReqRollback;

        break;
    default: return;
    }
    if (req == settings::kUpdReqApply || req == settings::kUpdReqRollback) {
        if (storage_busy_ || pq_state_ || switch_state_ || sl_deferred_ || opened_owed_ ||
            rs_phase_ || jam_->state.load(std::memory_order_acquire) != JamRing::Idle || preview_track_ >= 0) {
            toast("UPDATE: FINISH CURRENT TASK FIRST");
            return;
        }
        StorageRequest r{};
        r.op = StorageOp::Autosave;
        r.flag = 1;   // require a durable session as well as a durable snapshot
        std::memcpy(r.name, proj_name_, sizeof r.name);
        upd_checkpoint_ = req;
        snapshot_to_storage(r, 0);
        toast("UPDATE: SAVING PROJECT FIRST");
        return;
    }
    upd_req_.store(req, std::memory_order_release);
}

void Engine::build_view_settings(EngineView& v) {
    v.set_input = rig_[kRigInput];
    v.set_buffer = rig_[kRigBuffer];
    v.set_brightness = rig_[kRigBrightness];
    v.set_theme = rig_[kRigTheme];
    v.set_pad_curve = int8_t(rig_[kRigPadCurve] - settings::kPadCurveDefault);   // PADS (WM9): 0 LINEAR
    v.set_pad_floor = rig_[kRigPadFloor];
    v.set_midi_in = rig_[kRigMidiIn];       // MIDI IN, MIDI THRU (SM14, SM22): the rows' indices
    v.set_midi_thru = rig_[kRigMidiThru];
    v.set_midi_chan = rig_[kRigMidiChan];   // MIDI CH (MI8)
    v.learn_state = learn_state_;           // MIDI LEARN (SM20): not kept
    v.learn_maps = uint8_t(map_.n);
    v.learn_pick = learn_state_ == midi_learn::kStateWaitCc ? learn_tgt_.kind : uint8_t(0);
    v.set_xf_curve = rig_[kRigXfCurve];   // LV38: XF CURVE
    v.set_cue_out = rig_[kRigCueOut];     // AU9: CUE OUT (3/4 or 1/2)
    v.set_midi_delay = rig_[kRigMidiDelay];   // MIDI DELAY, CLOCK OFFSET (SM12, SM5)
    v.set_midi_offset = int8_t(int(rig_[kRigMidiOffset]) - midi_timing::kOffsetDefault);
    v.set_saver = rig_[kRigSaver];          // the idle saver (UI35)
    v.set_saver_time = rig_[kRigSaverTime];
    v.set_resume = rig_[kRigResume];        // RESUME AFTER RESTART (LV32)
    v.set_render = rig_[kRigRender];        // RENDER (AU6)
    v.run_render = run_render_;
    v.set_audition = rig_[kRigAudition];   // AUDITION (SN14b)
    v.set_keep_ins = rig_[kRigKeepIns];    // KEEP INSERTS (FX7b)
    v.run_input = run_input_;
    v.run_buffer = run_buffer_;
    SysInfo s;
    if (sys_box_.version() != 0 && sys_box_.read(s, 2)) sys_last_ = s;   // torn twice: the last copy
    v.sys = sys_last_;
    v.sys.upd_channel = rig_[kRigUpdChannel];   // UPDATES is the rig's: shown at once, not at the next reading
}

}  // namespace kern
