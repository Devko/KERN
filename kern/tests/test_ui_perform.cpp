// PERFORM's live set flow words and clocks (ui/app/perform_logic.hpp): the next project at the
// line and UNDO's way back (D1), DELETE armed (D2), the crossfader pickup (D3).
#include <cstring>
#include "tests/ui_check.hpp"
#include "ui/app/perform_logic.hpp"
#include "ui/app/song_return.hpp"

using namespace kern;
using namespace kern::ui;

static EngineView view() {
    static EngineView ev;
    std::memset(&ev, 0, sizeof ev);
    ev.version = kViewVersion;
    ev.queued_pattern = 255;
    return ev;
}

int main() {
    {
        EngineView e = view();
        UCHECK(!song_return::available(e));
        e.chain_on = 1;
        e.chain_len = 2;
        e.chain_pos = 0;
        e.chain_next = 1;
        e.hand_set = kSecSceneA | kSecMorph | kSecTempo | kSecMutes;
        e.hand_mutes = (1ull << 2) | (1ull << 63);
        e.auto_held = 1u << 7;
        e.song_flags = kSongFlagHold;
        e.section[0].set = kSecMorph | kSecMutes;
        e.section[0].ramp = 1;
        e.section[0].morph = 40;
        char held[128], target[128], when[32];
        song_return::held_text(e, held, sizeof held);
        UCHECK(std::strstr(held, "A") && std::strstr(held, "MORPH") && std::strstr(held, "BPM"));
        UCHECK(std::strstr(held, "2 MUTES") && std::strstr(held, "1 AUTO") && std::strstr(held, "HOLD"));
        UCHECK(song_return::mute_held(e, 63) && !song_return::mute_held(e, 62));
        song_return::target_text(e, target, sizeof target);
        UCHECK(std::strstr(target, "M >40%") && std::strstr(target, "0 MUTED"));
        song_return::timing_text(e, when, sizeof when);
        UCHECK(!std::strcmp(when, "NOW"));
        e.playing = 1;
        e.launch_quantize = 7;   // BACK is immediate on a sixteenth, as it is with quantize off.
        UCHECK(!song_return::quantized(e));
        e.launch_quantize = 5;   // in 3/8, the quarter-note grid can cross bar lines.
        e.meter_num = 3;
        e.meter_den = 1;
        e.bar = 1;
        e.beat = 0;
        e.sixteenth = 1;
        e.launch_steps = .75f;
        e.switch_steps = .75f;
        e.song_flags |= kSongFlagBack;
        UCHECK(song_return::waiting(e));
        song_return::timing_text(e, when, sizeof when);
        UCHECK(!std::strcmp(when, "AT 2.2"));
        e.beat = 1;
        e.sixteenth = 0;           // the following quarter-note line is 3.1
        song_return::timing_text(e, when, sizeof when);
        UCHECK(!std::strcmp(when, "AT BAR 3"));
        e.launch_quantize = 6;
        e.meter_den = 0;
        e.beat = 0;
        e.sixteenth = 1;
        song_return::timing_text(e, when, sizeof when);
        UCHECK(!std::strcmp(when, "AT 2.1.3"));
        UCHECK(song_return::target(e) == &e.section[0]);   // HOLD keeps the repeating section.
        e.proj_queued = 2;
        e.proj_queued_steps = e.launch_steps;
        std::strcpy(e.proj_queued_name, "B side");
        song_return::target_text(e, target, sizeof target);
        UCHECK(!std::strcmp(target, "NEXT PROJECT  B SIDE"));
        song_return::timing_text(e, when, sizeof when);
        UCHECK(!std::strcmp(when, "LOAD FIRST") && song_return::available(e));
        e.proj_queued_steps += 16.f;
        UCHECK(song_return::target(e) == &e.section[0]);
        e.proj_queued = 1;
        song_return::target_text(e, target, sizeof target);
        UCHECK(!std::strcmp(target, "READING  B SIDE"));
        e.proj_queued = 0;
        e.queued_pattern = 3;
        UCHECK(!song_return::target(e));                   // an explicit launch can move the song.
        e.queued_pattern = 255;
        e.song_flags &= ~kSongFlagHold;
        UCHECK(!song_return::target(e));                   // the boundary can change the active section.
        e.switch_steps = 8.f;
        UCHECK(song_return::target(e) == &e.section[0]);   // return lands before the boundary.
        e.hand_set = 0;
        e.hand_mutes = 0;
        e.auto_held = 0;
        UCHECK(song_return::available(e));                 // a waiting return can still be cancelled.
    }
    {
        EngineView e = view();
        SurfaceView s{};
        e.track_count = 16;
        e.selected_track = 9;
        char text[80];
        UCHECK(editing_bank_text(e, s, text, sizeof text) && std::strstr(text, "BANK 2"));
        s.track_bank = 1;
        UCHECK(!editing_bank_text(e, s, text, sizeof text));
    }
    // D1: nothing waits.
    {
        EngineView ev = view();
        ProjNext pn;
        char u[64];
        UCHECK(!proj_waiting(ev));
        UCHECK(!proj_next_text(ev, pn));
        UCHECK(!proj_undo_text(ev, u, sizeof u));
    }
    // D1: a project read and waiting for bar 33 (bar 32 from 0), 128 BPM.
    {
        EngineView ev = view();
        ev.proj_queued = 2;
        std::strcpy(ev.proj_queued_name, "Broken beat");
        ev.proj_queued_bpm = 128.f;
        ev.proj_queued_bar = 32;
        ev.proj_queued_steps = 6.5f;
        ProjNext pn;
        UCHECK(proj_next_text(ev, pn));
        UCHECK(!std::strcmp(pn.legend, "NEXT PROJECT \xC2\xB7 AT BAR 33"));
        UCHECK(!std::strcmp(pn.name, "BROKEN BEAT"));
        UCHECK(!std::strcmp(pn.sub, "128.0 BPM"));
        UNEAR(proj_steps_left(ev, 500.0), 6.5, 1e-6);   // the engine's own count wins once read
        // Being read: the bar is estimated, the count comes from the playhead.
        ev.proj_queued = 1;
        ev.proj_queued_steps = 0;
        UCHECK(proj_next_text(ev, pn));
        UCHECK(!std::strcmp(pn.legend, "NEXT PROJECT \xC2\xB7 AT BAR 33 \xC2\xB7 READING"));
        UNEAR(proj_steps_left(ev, 32 * 16 - 20.0), 20.0, 1e-9);
        UNEAR(proj_steps_left(ev, 32 * 16 + 3.0), 0.0, 1e-9);   // never negative
        // Fading out to the line.
        ev.proj_queued = 3;
        UCHECK(proj_next_text(ev, pn));
        UCHECK(!std::strcmp(pn.legend, "NEXT PROJECT \xC2\xB7 NOW"));
        // No tempo known: no data line; no name: UNTITLED.
        ev.proj_queued = 2;
        ev.proj_queued_bpm = 0;
        ev.proj_queued_name[0] = 0;
        UCHECK(proj_next_text(ev, pn));
        UCHECK(pn.sub[0] == 0);
        UCHECK(!std::strcmp(pn.name, "UNTITLED"));
        // While a load waits, UNDO's way back is not offered.
        ev.proj_undo_back = 1;
        std::strcpy(ev.proj_back_name, "live set");
        char u[64];
        UCHECK(!proj_undo_text(ev, u, sizeof u));
    }
    // D1: UNDO's swap back waiting for the line; UNDO again cancels.
    {
        EngineView ev = view();
        ev.proj_queued = 2;
        ev.proj_queued_back = 1;
        std::strcpy(ev.proj_queued_name, "LIVE SET 12-12");
        ev.proj_queued_bar = 40;
        ProjNext pn;
        UCHECK(proj_next_text(ev, pn));
        UCHECK(!std::strcmp(pn.legend, "BACK TO \xC2\xB7 AT BAR 41"));
        UCHECK(!std::strcmp(pn.name, "LIVE SET 12-12"));
        UCHECK(!std::strcmp(pn.sub, "UNDO AGAIN CANCELS"));
    }
    // D1: after the load, UNDO brings the previous project back.
    {
        EngineView ev = view();
        ev.proj_undo_back = 1;
        std::strcpy(ev.proj_back_name, "Live set 12-12");
        char u[64];
        UCHECK(proj_undo_text(ev, u, sizeof u));
        UCHECK(!std::strcmp(u, "UNDO \xE2\x86\x92 BACK TO LIVE SET 12-12"));
        // A full-length name (no terminator in the view) stays inside its field.
        std::memset(ev.proj_back_name, 'a', kProjectNameLen);
        UCHECK(proj_undo_text(ev, u, sizeof u));
        UCHECK(std::strlen(u) < sizeof u);
        // An older engine publishes nothing of it.
        ev.version = 12;
        UCHECK(!proj_undo_text(ev, u, sizeof u));
    }
    // D2: the arm's clock starts when the screen first sees it, restarts on a new target, stops when
    // it goes.
    {
        SurfaceView sv{};
        DelArmClock c;
        c.observe(sv, 1.0);
        UCHECK(c.kind == 0 && c.left(1.0) == 0.f);
        sv.del_armed = 1;
        sv.del_armed_index = 3;
        c.observe(sv, 2.0);
        UCHECK(c.pattern(3) && !c.pattern(2) && !c.track(3));
        UNEAR(c.left(2.0), 1.0, 1e-6);
        c.observe(sv, 3.5);
        UNEAR(c.left(3.5), 0.5, 1e-6);
        UNEAR(c.left(9.0), 0.0, 1e-6);
        sv.del_armed = 2;
        sv.del_armed_index = 6;   // another target re-arms
        c.observe(sv, 4.0);
        UCHECK(c.track(6) && !c.pattern(3));
        UNEAR(c.left(4.0), 1.0, 1e-6);
        sv.del_armed = 0;
        c.observe(sv, 4.5);
        UCHECK(!c.track(6) && c.left(4.5) == 0.f);
    }
    // D2: the words.
    {
        char a[48], b[48];
        del_pattern_text("A1", "INTRO", true, a, sizeof a, b, sizeof b);
        UCHECK(!std::strcmp(a, "PRESS A1 AGAIN TO CLEAR"));
        UCHECK(!std::strcmp(b, "A1 INTRO IS PLAYING"));
        del_pattern_text("A4", "BUILD", false, a, sizeof a, b, sizeof b);
        UCHECK(!std::strcmp(b, "LET GO OF DELETE TO KEEP IT"));
    }
    // D3: the pickup.
    {
        EngineView ev = view();
        ev.crossfader = 1.f;
        ev.fader_pos = 0.2f;
        UCHECK(!fader_pickup(ev).active);
        ev.fader_held_off = 1;
        Pickup p = fader_pickup(ev);
        UCHECK(p.active && p.dir == 1 && p.pct == 100);
        UNEAR(p.fader, 0.2, 1e-6);
        UCHECK(!std::strcmp(p.text, "MOVE FADER TO 100 % TO TAKE OVER"));
        ev.crossfader = 0.f;
        ev.fader_pos = 0.7f;
        p = fader_pickup(ev);
        UCHECK(p.dir == -1 && p.pct == 0);
        ev.fader_pos = -1.f;   // not moved since start: where it is is unknown
        p = fader_pickup(ev);
        UCHECK(p.active && p.fader < 0 && p.dir == 0);
        ev.version = 11;
        UCHECK(!fader_pickup(ev).active);
    }
    return uitest_result("test_ui_perform");
}
