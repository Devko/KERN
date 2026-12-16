// The status chips' logic (ui/app/status_chips.hpp) and the pad map's hold rule (pad_hold_active).
#include <cstring>
#include "ipc/views.hpp"
#include "ipc/launch_feedback.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/pad_map.hpp"
#include "ui/app/status_chips.hpp"

using namespace kern;
using namespace kern::ui;

namespace {

bool has(const Chip* c, int n, const char* word) {
    for (int i = 0; i < n; ++i)
        if (std::strstr(c[i].text, word)) return true;
    return false;
}

void test_chips() {
    static EngineView ev;
    ev = EngineView{};
    ev.version = kViewVersion;
    Chip c[kMaxChips];
    ExportMemo ex;
    UCHECK(status_chips(ev, true, ex, c) == 0);   // all quiet: no chips

    ev.playing = 1;
    char when[24];
    ev.proj_queued = 2;
    ev.proj_queued_steps = 4.1f;
    std::strcpy(ev.proj_queued_name, "BASS");
    UCHECK(launch_feedback(ev, when, sizeof when) && !std::strcmp(when, "IN 2 BEATS"));
    ev.meter_den = 1;
    UCHECK(launch_feedback(ev, when, sizeof when) && std::strstr(when, "IN 3 BEATS"));
    ev.launch_release = 1;
    UCHECK(launch_feedback(ev, when, sizeof when) && std::strstr(when, "RING IN"));
    ev.launch_ringing = 1;
    UCHECK(launch_feedback(ev, when, sizeof when) && std::strstr(when, "RING TAILS"));
    ev.launch_saving = 1;
    UCHECK(launch_feedback(ev, when, sizeof when) && std::strstr(when, "SAVING EDITS"));
    ev.proj_queued = 3;
    ev.launch_saving = ev.launch_release = ev.launch_ringing = 0;
    ev.proj_queued_steps = 2;
    UCHECK(launch_feedback(ev, when, sizeof when) && std::strstr(when, "IN 1 BEAT"));
    ev.proj_queued = 0;
    ev.chain_on = ev.hand_set = 1;
    UCHECK(status_chips(ev, false, ex, c) == 1 && has(c, 1, "MANUAL OVERRIDE"));
    ev.song_flags = kSongFlagHold;
    UCHECK(status_chips(ev, false, ex, c) == 1 && has(c, 1, "SONG HOLD"));
    ev.song_flags |= kSongFlagBack;
    UCHECK(status_chips(ev, false, ex, c) == 1 && has(c, 1, "BACK TO SONG"));
    ev.song_flags = ev.chain_on = ev.hand_set = 0;
    ev.cpu_hot = 1;
    UCHECK(status_chips(ev, false, ex, c) == 1 && has(c, 1, "FREEZE"));
    UCHECK(status_chips(ev, false, ex, c, false) == 0);
    UCHECK(status_chips(ev, false, ex, c, true, true) == 0);
    ev.cpu_hot = 0;
    ev.poly_limited = 1;
    UCHECK(status_chips(ev, false, ex, c) == 1 && has(c, 1, "VOICE LIMIT"));
    ev.poly_limited = 0;
    ev.poly_load = 96;
    UCHECK(status_chips(ev, false, ex, c) == 1 && has(c, 1, "96% USED"));
    ev.checkpoint_failed = 1;
    std::strcpy(ev.checkpoint_name, "BASS");
    UCHECK(status_chips(ev, false, ex, c) == 2 && has(c, 2, "SAVE FAILED / BASS"));
    ev = EngineView{};
    ev.version = kViewVersion;

    // LV42: the CLIP chip: the newest source, held kClipHoldMs, +n for the others still flagged, rightmost.
    ev.over_kind = 1;
    ev.over_idx = 2;
    ev.over_age_ms = 300;
    ev.over_tracks = 1ull << 2;
    int n = status_chips(ev, false, ex, c);
    UCHECK(n == 1 && c[0].tone == ChipTone::Clip && std::strcmp(c[0].text, "CLIP T3") == 0);
    ev.over_tracks |= 1ull << 5;
    ev.over_groups = 2;
    ev.over_master = 1;
    ev.over_kind = 3;
    n = status_chips(ev, false, ex, c);
    UCHECK(n == 1 && std::strcmp(c[0].text, "CLIP MASTER +3") == 0);
    ev.over_kind = 2;
    ev.over_idx = 1;
    ev.over_master = 0;
    ev.over_tracks = 0;
    n = status_chips(ev, false, ex, c);
    UCHECK(std::strcmp(c[0].text, "CLIP GRP 2") == 0);
    ev.over_age_ms = kClipHoldMs;   // held 2 s, no longer
    UCHECK(status_chips(ev, false, ex, c) == 0);
    ev.over_age_ms = 65535;
    ev.over_kind = 0;
    ev.ex_state = 1;
    ev.ex_percent = 42;
    ev.over_kind = 1;   // the newest clip with the export: CLIP first (the corner), EXPORT beside it
    ev.over_age_ms = 0;
    ev.over_tracks = 1;
    ev.over_idx = 0;
    n = status_chips(ev, false, ex, c);
    UCHECK(n == 2 && c[0].tone == ChipTone::Clip && c[1].tone == ChipTone::Pending);
    ev.over_kind = 0;
    n = status_chips(ev, false, ex, c);
    UCHECK(n == 1 && std::strstr(c[0].text, "42") && c[0].tone == ChipTone::Pending && c[0].run > 0.41f && c[0].run < 0.43f);
    ev.ex_state = 2;   // the worker finished: shown for kExportShowDone s, from the widget's memo
    ev.ex_files = 3;
    UCHECK(status_chips(ev, false, ex, c) == 0);
    ex.since = 1.f;
    ex.state = 2;
    n = status_chips(ev, false, ex, c);
    UCHECK(n == 1 && has(c, n, "DONE") && has(c, n, "3"));
    ex.since = kExportShowDone + 1.f;
    UCHECK(status_chips(ev, false, ex, c) == 0);
    ex.since = 2.f;
    ex.state = 3;
    n = status_chips(ev, false, ex, c);
    UCHECK(n == 1 && c[0].tone == ChipTone::Alert);
    ev.ex_state = 0;
    ex = ExportMemo{};

    ev.learn_state = 1;
    ev.learn_maps = 5;
    n = status_chips(ev, false, ex, c);
    UCHECK(n == 1 && has(c, n, "Q-LINK") && has(c, n, "5"));
    ev.learn_state = 2;
    n = status_chips(ev, false, ex, c);
    UCHECK(n == 1 && has(c, n, "CONTROLLER"));
    ev.learn_state = 0;

    ev.tramp_bars_left_x10 = 125;
    ev.tramp_target = 128.f;
    ev.vari_tenths = -12;
    n = status_chips(ev, false, ex, c);
    UCHECK(n == 2 && has(c, n, "RAMP > 128.0") && has(c, n, "12.5 BARS") && has(c, n, "VARI -1.2"));
    ev.tramp_bars_left_x10 = 0;
    ev.vari_tenths = 0;

    ev.lock_on = 1;
    ev.cue_mask = 0x5;
    ev.xf_any = 1;
    ev.xf_side[0] = 1;
    ev.xf_side[1] = 2;
    ev.xf_side[2] = 2;
    ev.live_rnd[3] = 4;
    n = status_chips(ev, false, ex, c);
    UCHECK(n == 4 && has(c, n, "LOCK") && has(c, n, "CUE 2") && has(c, n, "XF A 1 B 2") && has(c, n, "RND 1"));

    ev.mute_state_set = 0x0B;   // states 1, 2, 4
    UCHECK(!has(c, status_chips(ev, false, ex, c), "MUTES"));   // MIXER only
    n = status_chips(ev, true, ex, c);
    UCHECK(has(c, n, "MUTES 1 2 4"));

    ev.over_kind = 1;
    ev.over_age_ms = 0;
    ev.version = 66;   // a publisher from before the clip indicator: no CLIP
    UCHECK(!has(c, status_chips(ev, true, ex, c), "CLIP"));
    ev.over_kind = 0;
    ev.version = 50;   // an older publisher: none of these fields are there
    UCHECK(status_chips(ev, true, ex, c) == 0);
}

void test_hold_rule() {
    SurfaceView sv{};
    sv.held_track = sv.held_scene = 255;
    sv.peek = Mode::Clip;
    UCHECK(!pad_hold_active(sv));
    sv.held_track = 2;
    UCHECK(pad_hold_active(sv));   // TRACK + PAD launches its clip
    sv.held_track = 255;
    sv.held_scene = 0;
    UCHECK(pad_hold_active(sv));
    sv.held_scene = 255;
    sv.held_launch = 1;
    sv.peek = Mode::StepSeq;
    UCHECK(pad_hold_active(sv));   // LAUNCH 1 + PAD: a length
    sv.peek = Mode::Master;
    UCHECK(!pad_hold_active(sv));  // LAUNCH 1 means nothing on MASTER
    sv.held_launch = 0;
    sv.held_steps = 1;
    sv.peek = Mode::StepSeq;
    UCHECK(!pad_hold_active(sv));  // a held step has its own page
    sv.held_steps = 0;
    sv.shift = 1;
    UCHECK(!pad_hold_active(sv));  // a modifier has the held-modifier overlay
}

}  // namespace

int main() {
    test_chips();
    test_hold_rule();
    return uitest_result("test_ui_status_chips");
}
