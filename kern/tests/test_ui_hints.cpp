// The mode pill and the next-action prompt (ui/app/hints.cpp): every row of the prompt table names
// a binding the STEP control map really has in each mode the row is written for, the pads text of
// every mode names what a plain pad press runs there, and the prompts read as intended for the held
// states the views publish. Also the launch-line count.
#include <cstdlib>
#include <cstring>
#include <ctime>
#include "personalities/step/bindings.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/hints.hpp"

using namespace kern;
using namespace kern::ui;

static constexpr Mode kModes[] = {Mode::StepSeq, Mode::Matrix, Mode::Note, Mode::Clip, Mode::XyFx,
                                  Mode::Mixer, Mode::Master, Mode::Menu, Mode::Navigate};

static SurfaceView idle(Mode m) {
    SurfaceView sv{};
    sv.mode = sv.peek = m;
    sv.held_step = sv.held_track = sv.held_scene = sv.held_pattern = 255;
    sv.copy_source = sv.menu_armed = 255;
    sv.held_steps_track = 255;
    sv.held_slot = 255;
    return sv;
}

static EngineView view() {
    static EngineView ev;
    std::memset(&ev, 0, sizeof ev);
    ev.version = kViewVersion;
    ev.queued_pattern = 255;
    std::strcpy(ev.tracks[2].name, "CLAP");
    std::strcpy(ev.tracks[6].name, "BASS");
    std::strcpy(ev.pattern_names[1], "GROOVE");
    ev.selected_track = 6;
    return ev;
}

static bool is(const Hint& h, const char* control, const char* text_prefix) {
    const bool ok = !std::strcmp(h.control, control) && !std::strncmp(h.text, text_prefix, std::strlen(text_prefix));
    if (!ok) std::fprintf(stderr, "  got \"%s\" / \"%s\"\n", h.control, h.text);
    return ok;
}

int main() {
    // Every row: its binding exists in every mode it is written for.
    for (int r = 1; r <= hint_row_count(); ++r)
        for (Mode m : kModes)
            if (hint_row_modes(r) & step::mode_bit(m)) {
                const bool ok = hint_row_valid(r, m);
                if (!ok) std::fprintf(stderr, "  row %d, mode %d: no such binding\n", r, int(m));
                UCHECK(ok);
            }
    for (Mode m : kModes) UCHECK(mode_pads_valid(m));

    const EngineView& ev = view();
    Hint h;

    // Mode pill.
    {
        SurfaceView sv = idle(Mode::StepSeq);
        ModeLine l = mode_line(sv);
        UCHECK(!std::strcmp(l.name, "STEP SEQ") && !std::strcmp(l.pads, "STEPS + KEYS") && !l.peek);
        sv.peek = Mode::Mixer;
        sv.mixer_page = 1;
        l = mode_line(sv);
        UCHECK(!std::strcmp(l.name, "MIXER") && !std::strcmp(l.pads, "PAN") && l.peek && !std::strcmp(l.back, "STEP SEQ"));
        sv = idle(Mode::Clip);   // LV28: the table's CLIP keeps patterns in columns 1-2 (Binding::cols)
        UCHECK(!std::strcmp(mode_line(sv).pads, "COL 1-2 PATTERNS / 3-8 FX"));
        sv = idle(Mode::Matrix);
        UCHECK(!std::strcmp(mode_line(sv).pads, "EDIT STEPS / TRACK ROWS"));
        sv = idle(Mode::Master);   // the longest: whole (ModeLine::pads holds it)
        UCHECK(!std::strcmp(mode_line(sv).pads, "KILLS + LOOP + FX + JAM REC"));
    }
    // Beat repeat held (LAUNCH 7): its rate; pitched down an octave (EngineView v17), an arrow after it.
    {
        SurfaceView sv = idle(Mode::StepSeq);
        sv.held_launch = 1u << 6;
        EngineView e = ev;
        e.repeat = 16;
        UCHECK(next_action(sv, e, -1, 0, -1, h) && !std::strcmp(h.control, "REPEAT 1/16"));
        e.repeat_pitch = 1;
        UCHECK(next_action(sv, e, -1, 0, -1, h) && !std::strcmp(h.control, "REPEAT 1/16 \xE2\x86\x93"));
    }

    // Nothing held, playing, nothing waiting: no prompt; the band shows its title.
    {
        EngineView e = ev;
        e.playing = 1;
        UCHECK(!next_action(idle(Mode::StepSeq), e, -1, 0, -1, h) && h.row == 0);
    }
    // Stopped (11 §2.4, §4 item 10): what PLAY starts and where; mid-pattern, the way to the top.
    {
        EngineView e = ev;
        UCHECK(next_action(idle(Mode::StepSeq), e, -1, 0, -1, h) && is(h, "PLAY", "starts A1 at 1.1") &&
               !std::strstr(h.text, "SHIFT"));
        e.pattern = 1;
        e.bar = 7;
        e.beat = 2;
        UCHECK(next_action(idle(Mode::Mixer), e, -1, 0, -1, h) &&
               is(h, "PLAY", "continues A2 GROOVE at 8.3 \xC2\xB7 SHIFT + PLAY from the top"));
        e.rec_mode = 1;   // armed: REC from stop counts in, PLAY is not the next thing to say
        UCHECK(!next_action(idle(Mode::StepSeq), e, -1, 0, -1, h));
        // Anything held wins.
        e.rec_mode = 0;
        SurfaceView sv = idle(Mode::StepSeq);
        sv.held_step = 3;
        UCHECK(next_action(sv, e, 3, 1, 6, h) && is(h, "STEP 04", ""));
    }
    // Waiting for the line, where one press cancels it (11 §4 item 6): the pill amber.
    {
        EngineView e = ev;
        e.playing = 1;
        e.queued_pattern = 1;
        e.bar = 7;
        e.beat = 3;
        e.sixteenth = 2;          // step 126
        e.switch_steps = 1.5f;    // the cycle ends at step 128: bar 9
        UCHECK(next_action(idle(Mode::Clip), e, -1, 0, -1, h) &&
               is(h, "A2 GROOVE", "lands at bar 9 \xC2\xB7 tap it again to cancel") && h.tone == HintTone::Queue);
        // Not in STEP SEQ: no pattern pad there to tap; NOW / NEXT shows it.
        UCHECK(!next_action(idle(Mode::StepSeq), e, -1, 0, -1, h));
        e.queued_pattern = 255;
        e.pending_mute = 1u << 2;  // CLAP
        e.launch_steps = 1.5f;
        SurfaceView sv = idle(Mode::StepSeq);
        sv.assign = Assign::Mute;
        UCHECK(next_action(sv, e, -1, 0, -1, h) &&
               is(h, "CLAP MUTE", "at bar 9 \xC2\xB7 press it again on the TRACK ROW to cancel") && h.tone == HintTone::Queue);
        e.tracks[2].mute = 1;
        UCHECK(next_action(sv, e, -1, 0, -1, h) && is(h, "CLAP UNMUTE", "at bar 9"));
        e.pending_mute |= 1u << 6;
        UCHECK(next_action(sv, e, -1, 0, -1, h) && is(h, "2 MUTES", "at bar 9 \xC2\xB7 press one again"));
        // The row on SOLO, or the track on another bank: that press would not cancel it.
        sv.assign = Assign::Solo;
        UCHECK(!next_action(sv, e, -1, 0, -1, h));
        sv.assign = Assign::Mute;
        sv.track_bank = 1;
        UCHECK(!next_action(sv, e, -1, 0, -1, h));
        e.pending_solo = uint64_t(1) << 9;
        std::strcpy(e.tracks[9].name, "RIM");
        sv.assign = Assign::Solo;
        UCHECK(next_action(sv, e, -1, 0, -1, h) && is(h, "RIM SOLO", "at bar 9"));
    }
    // The start card: the project, ready; what PLAY starts; each way in only with its bindings.
    {
        setenv("TZ", "UTC", 1);
        tzset();
        EngineView e = ev;
        std::strcpy(e.project_name, "Live set 12-12");
        e.project_saved_time = 1797082800u;   // 2026-12-12 13:40 UTC
        e.bpm = 124.f;
        e.track_count = 8;
        e.chain_len = 8;
        e.chain_on = 1;
        std::strcpy(e.pattern_names[0], "INTRO");
        StartCard c;
        const SurfaceView sv = idle(Mode::StepSeq);
        UCHECK(start_card(sv, e, 1797082800L + 3600, c));
        UCHECK(!std::strcmp(c.project, "LIVE SET 12-12") && !std::strcmp(c.saved, "saved today 13:40"));
        UCHECK(!std::strcmp(c.facts, "124.0 BPM \xC2\xB7 8 TRACKS \xC2\xB7 SONG 8 SLOTS"));
        UCHECK(!std::strcmp(c.slot, "A1") && !std::strcmp(c.name, "INTRO") && !std::strcmp(c.verb, "starts") &&
               !std::strcmp(c.at, "1.1") && !c.unsaved && !c.recovery && !c.recovery_line[0]);
        UCHECK(!std::strcmp(c.how[0], "CLIP + a pattern pad picks another first pattern") &&
               !std::strcmp(c.how[1], "MENU another project") && !c.how[2][0]);
        UCHECK(start_card(sv, e, 1797082800L + 2 * 86400, c) && !std::strcmp(c.saved, "saved 12 DEC 13:40"));
        e.bar = 3;
        e.project_dirty = 1;
        e.recovery = 1;
        e.recovery_time = 1797082800u + 720;
        UCHECK(start_card(sv, e, 1797082800L + 3600, c) && !std::strcmp(c.verb, "continues") && !std::strcmp(c.at, "4.1") &&
               !std::strcmp(c.how[0], "SHIFT + PLAY from the top") && c.unsaved && c.recovery);
        UCHECK(!std::strcmp(c.recovery_line, "LAST SESSION ENDED UNSAVED \xC2\xB7 AUTOSAVE 13:52 \xC2\xB7 MENU, THEN RECOVER"));
        e.project_name[0] = 0;
        e.project_saved_time = 0;
        UCHECK(start_card(sv, e, 0, c) && !std::strcmp(c.project, "UNTITLED") && !std::strcmp(c.saved, "never saved"));
        e.playing = 1;   // the UI came back to a set in progress
        UCHECK(!start_card(sv, e, 0, c));
    }

    // KS3: a chain slot held in NAVIGATE (its section on the Q-Links); a pattern held (Q1: its bank's
    // kit, the jog: its colour).
    {
        EngineView e = ev;
        e.chain_len = 3;
        e.chain[1] = 1;
        SurfaceView sv = idle(Mode::Navigate);
        sv.held_slot = 1;
        UCHECK(next_action(sv, e, -1, 0, -1, h) && is(h, "SLOT 02", "tap a pattern to replace it \xC2\xB7 COPY + pattern: insert before \xC2\xB7 Q1-Q8: section") &&
               !std::strcmp(h.context, "A2 GROOVE"));
        sv.held_slot = 5;   // past the chain: an empty slot (SQ18), the patterns tapped go onto the end
        UCHECK(next_action(sv, e, -1, 0, -1, h) && is(h, "SLOT 06", "empty \xC2\xB7 tap patterns to add them to the chain \xC2\xB7 let go: done"));
        sv.held_slot = 255;   // none (stopped: what PLAY starts)
        UCHECK(next_action(sv, e, -1, 0, -1, h) && is(h, "PLAY", "starts"));
        sv = idle(Mode::Clip);
        sv.held_pattern = 1;
        e.bank_kit[0] = 2;
        UCHECK(next_action(sv, e, -1, 0, -1, h) && is(h, "GROOVE", "turn Q1: kit of its bank") &&
               !std::strcmp(h.context, "BANK A \xC2\xB7 KIT 3"));
    }
    // COPY: pick a source, then paste; the source named as the mode reads it.
    {
        SurfaceView sv = idle(Mode::Clip);
        sv.modifier = 2;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "COPY", "pick a pattern"));
        sv.copy_source = 1;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "COPY GROOVE", "press patterns to paste"));
        sv = idle(Mode::StepSeq);
        sv.modifier = 2;
        sv.copy_source = 4;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "COPY STEP 05", "press steps to paste"));
        sv = idle(Mode::Mixer);
        sv.modifier = 2;
        sv.copy_source = 2;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "COPY CLAP", "press TRACK SELECT to paste"));
        UCHECK(h.tone == HintTone::Hand);
    }
    // DELETE: red, what the pads clear in this mode; recording: erase a note.
    {
        SurfaceView sv = idle(Mode::StepSeq);
        sv.modifier = 1;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "DELETE", "press a step, or TRACK SELECT twice") &&
               h.tone == HintTone::Delete);
        sv = idle(Mode::Navigate);
        sv.modifier = 1;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "DELETE", "press a song slot"));
        sv = idle(Mode::Mixer);
        sv.modifier = 1;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "DELETE", "press TRACK SELECT twice to clear a track"));
        // Armed (D2): the target and its second press; a playing pattern says so.
        sv = idle(Mode::Clip);
        sv.modifier = 1;
        sv.del_armed = 1;
        sv.del_armed_index = 1;
        sv.del_armed_playing = 1;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "DELETE GROOVE", "press it again to clear") &&
               h.tone == HintTone::Delete);
        UCHECK(!std::strcmp(h.context, "IT IS PLAYING"));
        sv.del_armed = 2;
        sv.del_armed_index = 6;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "DELETE BASS", "press TRACK SELECT again"));
        sv = idle(Mode::Navigate);
        sv.modifier = 1;
        sv.del_armed = 3;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "DELETE SONG", "press the chain pad again"));
        EngineView rec = ev;
        rec.recording = 1;
        rec.rec_mode = 1;
        sv = idle(Mode::Note);
        sv.modifier = 1;
        UCHECK(next_action(sv, rec, -1, 0, -1, h) && is(h, "DELETE", "hold a key to erase"));
    }
    // EDIT, KNOBS, SHIFT + REC, NAVIGATE held: the hardware's words; EDIT reuses the table's label.
    {
        SurfaceView sv = idle(Mode::StepSeq);
        sv.edit_held = 1;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "EDIT", "press TRACK SELECT for that track's settings"));
        sv = idle(Mode::StepSeq);
        sv.knobs_held = 1;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "KNOBS", "touch Q1-Q4 to pick a bank"));
        sv = idle(Mode::StepSeq);
        sv.rec_page = 1;
        sv.knob_page = 8;
        sv.settings_latched = 1;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "RECORD", "turn Q1-Q8 \xC2\xB7 SHIFT + REC closes") &&
               h.tone == HintTone::Record);
        sv = idle(Mode::StepSeq);
        sv.peek = Mode::Navigate;
        sv.chain_edit = 1;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "NAVIGATE", "press patterns to append"));
        sv = idle(Mode::StepSeq);
        sv.knob_page = 5;
        sv.settings_latched = 1;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "CLICK", "turn a Q-Link \xC2\xB7 SHIFT + TAP TEMPO closes"));
    }
    // ARP held: the prompt carries the binding's own label.
    {
        SurfaceView sv = idle(Mode::StepSeq);
        sv.arp_held = 1;
        sv.knob_page = 7;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && !std::strcmp(h.control, "ARP"));
        int n = 0;
        const step::Binding* t = step::bindings(n);
        const char* label = nullptr;
        for (int i = 0; i < n; ++i)
            if (t[i].act == step::Act::ArpTurn) label = t[i].label;
        UCHECK(label && std::strstr(h.text, label));
    }
    // Held step (G1): its number, the lock, the track as context; two steps; on the TRIG bank.
    {
        SurfaceView sv = idle(Mode::StepSeq);
        sv.held_step = 8;
        UCHECK(next_action(sv, ev, 8, 1, 6, h) && is(h, "STEP 09", "turn a Q-Link to lock") && !std::strcmp(h.context, "BASS"));
        UCHECK(next_action(sv, ev, 8, 3, 6, h) && is(h, "3 STEPS", "turn a Q-Link to lock"));
        sv = idle(Mode::Mixer);
        UCHECK(next_action(sv, ev, 3, 1, 6, h) && is(h, "STEP 04", "turn a Q-Link to lock") && !std::strstr(h.text, "key"));
        sv = idle(Mode::StepSeq);
        sv.knob_page = 6;
        UCHECK(next_action(sv, ev, 8, 1, 6, h) && is(h, "STEP 09", "turn Q1-Q8 to set the trig"));
    }
    // A held scene: in its colour.
    {
        SurfaceView sv = idle(Mode::Clip);
        sv.held_scene = 1;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "SCENE B", "turn a Q-Link to edit the held scene") &&
               h.tone == HintTone::SceneB);
    }
    // A mode button held (G3): says it returns.
    {
        SurfaceView sv = idle(Mode::StepSeq);
        sv.peek = Mode::Mixer;
        UCHECK(next_action(sv, ev, -1, 0, -1, h) && is(h, "MIXER", "held \xC2\xB7 release returns to STEP SEQ"));
    }
    // Priority: a modifier wins over a held step; the record page over everything.
    {
        SurfaceView sv = idle(Mode::StepSeq);
        sv.held_step = 2;
        sv.modifier = 1;
        UCHECK(next_action(sv, ev, 2, 1, 6, h) && is(h, "DELETE", ""));
        sv.rec_page = 1;
        UCHECK(next_action(sv, ev, 2, 1, 6, h) && is(h, "RECORD", ""));
    }
    // Every prompt fits its buffers with room (the band shows it in one line).
    for (Mode m : kModes) {
        SurfaceView sv = idle(m);
        sv.modifier = 7;
        sv.copy_source = 1;
        if (next_action(sv, ev, -1, 0, -1, h)) UCHECK(std::strlen(h.text) < sizeof h.text - 8);
    }

    // Waiting for the launch line: queued pattern, pending mutes and solos, STOP ALL.
    {
        EngineView e = ev;
        UCHECK(launch_pending(e) == 0);
        e.queued_pattern = 3;
        e.pending_mute = 0x5;
        e.pending_solo = uint64_t(1) << 40;
        e.stop_all_pending = 1;
        UCHECK(launch_pending(e) == 5);
        e.proj_queued = 2;                // D1: a project load waits for the line too
        UCHECK(launch_pending(e) == 6);
        e.proj_queued = 0;
        UCHECK(launch_progress(e) < 0);   // stopped
        e.playing = 1;
        e.launch_quantize = 4;            // 1 bar = 16 steps
        e.launch_steps = 4.f;
        UNEAR(launch_progress(e), 0.75f, 1e-6);
        e.launch_quantize = 0;
        UCHECK(launch_progress(e) < 0);
    }
    // LV31 (SurfaceView v27 note_layout): NOTE's pill names the drum layout; a held step's prompt
    // says the pads play their tracks then (Mod::DrumLayout comes before the held step).
    {
        SurfaceView sv = idle(Mode::Note);
        UCHECK(!std::strcmp(mode_line(sv).pads, "KEYS"));
        sv.note_layout = 1;
        UCHECK(!std::strcmp(mode_line(sv).pads, "TRACKS \xC3\x97 VELOCITY"));
        Hint h;
        UCHECK(next_action(sv, ev, 4, 1, 6, h) && is(h, "STEP 05", "turn a Q-Link to lock \xC2\xB7 a pad plays its track"));
        sv.xpm_map = 1;
        UCHECK(!std::strcmp(mode_line(sv).pads, "KIT A-D"));
        sv.xpm_page = 1;
        UCHECK(!std::strcmp(mode_line(sv).pads, "KIT E-H"));
        UCHECK(next_action(sv, ev, 4, 1, 6, h) && std::strstr(h.text, "sets the note"));
        sv.xpm_map = 2;
        UCHECK(!std::strcmp(mode_line(sv).pads, "CHROMATIC KEYS"));
        sv.xpm_map = 0;
        sv.note_layout = 0;
        UCHECK(!std::strcmp(mode_line(sv).pads, "KEYS"));
        UCHECK(next_action(sv, ev, 4, 1, 6, h) && is(h, "STEP 05", "turn a Q-Link to lock \xC2\xB7 a key sets the note"));
        sv.note_layout = 4;   // LV39, LV40: 16 LEVELS, PROGRESSION, TONNETZ name themselves
        UCHECK(!std::strcmp(mode_line(sv).pads, "16 PITCHES"));
        sv.note_layout = 7;
        UCHECK(!std::strcmp(mode_line(sv).pads, "PROGRESSIONS"));
        sv.note_layout = 8;
        UCHECK(!std::strcmp(mode_line(sv).pads, "TONNETZ"));
        sv = idle(Mode::Clip);
        sv.note_layout = 1;   // the layout is NOTE's only
        UCHECK(!std::strcmp(mode_line(sv).pads, "COL 1-2 PATTERNS / 3-8 FX"));
    }
    // LV30 (EngineView v27 perf_reset_pending): RESET PERFORM waiting for the line: an amber prompt
    // with the bar and what cancels it (the table's DELETE + MASTER), one more on the launch chip;
    // nothing while stopped, when nothing waits, or from an engine before v27.
    {
        EngineView e{};
        e.version = kViewVersion;
        e.queued_pattern = 255;
        e.playing = 1;
        e.bar = 40;
        e.launch_quantize = 4;
        e.launch_steps = 6.f;
        Hint h;
        UCHECK(!next_action(idle(Mode::StepSeq), e, -1, 0, -1, h));
        UCHECK(launch_pending(e) == 0);
        e.perf_reset_pending = 1;
        UCHECK(next_action(idle(Mode::StepSeq), e, -1, 0, -1, h) && is(h, "RESET PERFORM", "at bar 41") &&
               std::strstr(h.text, "DELETE + MASTER again cancels") && h.tone == HintTone::Queue);
        UCHECK(launch_pending(e) == 1);
        SurfaceView del = idle(Mode::StepSeq);
        del.modifier = 1;                               // DELETE held: the held thing comes first
        UCHECK(next_action(del, e, -1, 0, -1, h) && !std::strcmp(h.control, "DELETE"));
        e.version = 26;                                 // an engine without LV30: the byte is not its
        UCHECK(launch_pending(e) == 0);
        UCHECK(!next_action(idle(Mode::StepSeq), e, -1, 0, -1, h) || std::strcmp(h.control, "RESET PERFORM"));
        e.version = kViewVersion;
        e.playing = 0;
        UCHECK(launch_pending(e) == 0);
        UCHECK(!next_action(idle(Mode::StepSeq), e, -1, 0, -1, h) || std::strcmp(h.control, "RESET PERFORM"));
    }
    // A3/C: before REC, identify the effective destination and destructive mode,
    // preserving the stopped PLAY hint and all higher-priority held/queued prompts.
    {
        EngineView e = view();
        e.track_count = 8;
        e.rec_track = 2;
        e.version = kViewVersion;
        e.trig_mask64[2] = 0; // empty is still the next destination
        e.tracks[2].length = 16;
        e.rec_length = 2;
        SurfaceView s = idle(Mode::Note);
        Hint h;
        UCHECK(next_action(s, e, -1, 0, -1, h));
        UCHECK(std::strstr(h.context, "REC REPLACE 03 CLAP"));
        e.playing = 1;
        UCHECK(next_action(s, e, -1, 0, -1, h));
        UCHECK(h.tone == HintTone::Queue && !std::strcmp(h.control, "NEXT REC REPLACE") && std::strstr(h.text, "03 CLAP"));
        UCHECK(std::strstr(h.context, "PUNCH OUT / 2 BARS"));
        e.trig_mask64[2] = 1;
        s.rec_overdub = 1;
        UCHECK(next_action(s, e, -1, 0, -1, h) && h.tone == HintTone::Hand && !std::strcmp(h.control, "NEXT REC OVERDUB"));
        s.modifier = 1;
        UCHECK(next_action(s, e, -1, 0, -1, h) && std::strcmp(h.control, "NEXT REC OVERDUB"));
    }
    {
        EngineView e = view();
        e.track_count = 16;
        e.capture_notes = 3;
        e.capture_bars = 4;
        e.capture_min_bars = 2;
        e.capture_tracks = (1ull << 2) | (1ull << 9);
        SurfaceView s = idle(Mode::Note);
        Hint h;
        UCHECK(next_action(s, e, -1, 0, -1, h) && !std::strcmp(h.control, "COPY + REC"));
        UCHECK(std::strstr(h.text, "2-4 BARS") && std::strstr(h.context, "03") && std::strstr(h.context, "10"));
        s.modifier = 1;
        UCHECK(next_action(s, e, -1, 0, -1, h) && std::strcmp(h.control, "COPY + REC"));
    }
    return uitest_result("test_ui_hints");
}
