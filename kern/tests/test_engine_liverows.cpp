// The live performance review's rows on the engine side (docs/reviews/2026-12-12-live-performance-
// review.md; BACKLOG LV28, LV30, LV31).
//   LV28: "start in CLIP" is the rig's setting: session.cfg start_clip=, STEP SEQ when the file has
//         none, a change written back, in the view; not an undo step, not an edit.
//   LV30: RESET PERFORM. Playing with a launch quantization it waits for the line, then every
//         overlay is neutral at once (the perf FX riding out), one toast; a second command
//         cancels; param 1, a stopped transport or "none": now. Sounds, patterns, mutes, scenes,
//         tempo, the transport and the undo history are untouched.
//   LV31: NOTE's drum layout plays each track at its own note (EngineView.pad_note: the NOTE
//         parameter with the track's TRANSPOSE on top), and a hit recorded while REC is armed
//         lands on that track, whatever Record To says, stored as the track's NOTE with the
//         row's velocity. WM1: IN KEY, a melodic track's note is moved down into the project key.
#include <cstdlib>
#include <string>
#include <unistd.h>

#include "core/machines.hpp"
#include "core/params.hpp"
#include "core/scales.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

std::string read_file(const char* path) {
    std::string s;
    if (FILE* f = std::fopen(path, "r")) {
        char buf[512];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
        std::fclose(f);
    }
    return s;
}

void test_start_in_clip() {
    char dir[] = "/tmp/kern-liverows-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    char path[600];
    std::snprintf(path, sizeof path, "%s/session.cfg", dir);
    static EngineView v;
    {   // a session.cfg from before LV28: no start_clip= line
        FILE* f = std::fopen(path, "w");
        std::fputs("dirty=0\nclean=1\nclock=0\nclick_out=1\n", f);
        std::fclose(f);
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        st.startup(*e, true);
        CHECK(!e->start_clip());
        e->build_view(v);
        CHECK(v.start_clip == 0 && v.version == kViewVersion);
        const uint8_t undo = v.undo_depth;
        e->command(cmd(Cmd::StartInClip, 0, 0, 0, 1));
        run_blocks(*e, 1);
        e->build_view(v);
        CHECK(e->start_clip() && v.start_clip == 1 && v.undo_depth == undo);
        CHECK(std::strcmp(v.toast, "Start in: CLIP") == 0);
        e->command(cmd(Cmd::Undo));   // not an undo step: it stays
        run_blocks(*e, 1);
        CHECK(e->start_clip());
        st.poll(*e);
        delete e;
    }
    CHECK(read_file(path).find("start_clip=1\n") != std::string::npos);
    CHECK(read_file(path).find("click_out=1\n") != std::string::npos);   // the other settings kept
    {
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        st.startup(*e, true);
        CHECK(e->start_clip());
        e->command(cmd(Cmd::StartInClip, 0, 0, 0, 0));
        st.poll(*e);
        delete e;
    }
    {
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        st.startup(*e, true);
        CHECK(!e->start_clip());
        delete e;
    }
    // An engine alone (the headless render, the other tests) starts in STEP SEQ.
    Engine* e = make_engine();
    CHECK(!e->start_clip());
    delete e;
}

constexpr int kLq1Bar = 4;   // kLaunchQuantizeSteps[4] = 16 steps

// Every overlay on: a latched effect, two kills, a loop being made, ENERGY, TRANSPOSE, a macro, the
// beat repeat, a note repeat, the XY field.
void overlays_on(Engine& e) {
    e.command(cmd(Cmd::PerfFx, 0, 0, 0, 1, 127));           // LP SWEEP at once
    e.command(cmd(Cmd::KillEq, 0, 0, 0, 1 | 4, 1));
    e.command(cmd(Cmd::PerfLooper, 0, 0, 0, 1, 1));
    e.command(cmd(Cmd::Energy, 0, 0, 0, 0, -20));
    e.command(cmd(Cmd::Transpose, 0, 0, 0, 0, 5));
    e.command(cmd(Cmd::MacroSet, 0, 0, 0, 2, 0, 0.8f));
    e.command(cmd(Cmd::BeatRepeat, 0, 0, 0, 16));
    e.command(cmd(Cmd::NoteRepeat, kFBass, 0, 1, 36, 100));
    e.command(cmd(Cmd::XyFx, 0, 0, 0, 1, 700, 0.3f));
}

bool overlays_neutral(const EngineView& v) {
    bool macros = true;
    for (int m = 0; m < kMacros; m++) macros = macros && v.macro_pos[m] == 0.0f;
    // The looper is leaving (its mix fades over a block, then it clears): checked after a while.
    return v.perf_target_amount == 0 && v.kills == 0 && v.energy == 0 && v.transpose == 0 && macros &&
           v.repeat == 0 && v.rolling_lo == 0 && v.rolling_hi == 0 && v.xy_on == 0;
}

void test_perform_reset_at_the_line() {
    static EngineView v;
    Engine* e = make_engine();
    e->command(cmd(Cmd::SetLaunchQuantize, 0, 0, 0, kLq1Bar));
    e->command(cmd(Cmd::SetMute, 2, 0, 0, 1));
    e->command(cmd(Cmd::Play));
    run_blocks(*e, 40);
    overlays_on(*e);
    run_blocks(*e, 2);
    e->build_view(v);
    CHECK(v.perf_amount == 127 && v.kills == 5 && v.energy == -20 && v.transpose == 5 && v.repeat == 16 &&
          v.xy_on == 1 && (v.rolling_lo >> kFBass & 1u) && v.macro_pos[2] > 0.7f && v.looper_state != 0);
    // What the reset must leave alone.
    static uint8_t before[kProjectFileMax], after[kProjectFileMax];
    Project* snap = new Project(e->project());
    const uint8_t pattern = v.pattern, undo = v.undo_depth;
    const float bpm = v.bpm, xfade = v.crossfader;
    const uint32_t reset0 = v.perf_reset_seq;

    e->command(cmd(Cmd::PerformReset, 0, 0, 0, 1));
    e->build_view(v);
    CHECK(v.perf_reset_pending == 1 && v.perf_amount == 127 && v.kills == 5);   // waits for the line
    // Block by block up to the line: still on until song step 16, neutral from there.
    int landed_at = -1;
    const int bar_blocks = int(44100.0 * 240.0 / double(bpm)) / Engine::kBlock + 1;
    for (int b = 0; b < 2 * bar_blocks && landed_at < 0; b++) {
        run_blocks(*e, 1);
        e->build_view(v);
        if (!v.perf_reset_pending) landed_at = int(v.bar * 16 + v.sixteenth % 16);
        else CHECK(v.kills == 5 && v.energy == -20 && v.xy_on == 1);
    }
    CHECK(landed_at >= 0);
    CHECK(v.bar == 1 && v.sixteenth % 16 == 0);                 // bar 2's first step: the 1-bar line
    CHECK(overlays_neutral(v));
    CHECK(v.perf_reset_seq == reset0 + 1);
    CHECK(std::strcmp(v.toast, "Perform reset") == 0);
    CHECK(v.perf_fx == 1 || v.perf_amount == 0);                // LP SWEEP rides out over the release
    run_blocks(*e, bar_blocks);                                 // ... and the loop fades out and clears
    e->build_view(v);
    CHECK(v.perf_amount == 0 && v.looper_state == 0);
    CHECK(v.playing == 1 && v.pattern == pattern && v.bpm == bpm && v.crossfader == xfade);
    CHECK(v.undo_depth == undo && v.tracks[2].mute == 1);
    // Sounds and patterns: the project as bytes, but for the macro positions it put back.
    Project* now = new Project(e->project());
    for (int m = 0; m < kMacros; m++) snap->macro_pos[m] = 0.0f;
    const size_t nb = project_bytes(*snap, before), na = project_bytes(*now, after);
    CHECK(nb == na && std::memcmp(before, after, nb) == 0);
    delete snap;
    delete now;

    // A second command while it waits cancels it.
    overlays_on(*e);
    run_blocks(*e, 2);
    e->command(cmd(Cmd::PerformReset, 0, 0, 0, 1));
    e->command(cmd(Cmd::PerformReset, 0, 0, 0, 0));
    e->build_view(v);
    CHECK(v.perf_reset_pending == 0 && std::strcmp(v.toast, "Perform reset cancelled") == 0);
    run_blocks(*e, 3 * bar_blocks);                             // three bars: nothing lands
    e->build_view(v);
    CHECK(v.kills == 5 && v.energy == -20 && v.perf_reset_seq == reset0 + 1);
    // SHIFT (param 1): now.
    e->command(cmd(Cmd::PerformReset, 0, 0, 1, 1));
    e->build_view(v);
    CHECK(v.perf_reset_pending == 0 && overlays_neutral(v) && v.perf_reset_seq == reset0 + 2);
    // STOP while one waits: it lands with the stop, as a waiting scene does.
    overlays_on(*e);
    e->command(cmd(Cmd::PerformReset, 0, 0, 0, 1));
    e->command(cmd(Cmd::Stop));
    e->build_view(v);
    CHECK(v.perf_reset_pending == 0 && overlays_neutral(v) && v.perf_reset_seq == reset0 + 3);
    // Stopped: at once.
    overlays_on(*e);
    e->command(cmd(Cmd::PerformReset, 0, 0, 0, 1));
    e->build_view(v);
    CHECK(v.perf_reset_pending == 0 && overlays_neutral(v) && v.perf_reset_seq == reset0 + 4);
    CHECK(v.undo_depth == undo);
    delete e;
}

int param_idx(const Engine& e, int t, int param) {
    const Project& p = e.project();
    return param_index(param_def(MachineId(p.tracks[t].machine), param), p.tracks[t].params[param]);
}

bool melodic(const Engine& e, int t) {
    const MachineCategory c = machine_desc(MachineId(e.project().tracks[t].machine)).category;
    return c == MachineCategory::Bass || c == MachineCategory::Synth || c == MachineCategory::Poly;
}

int in_key(const Engine& e, int note) {
    const Project& p = e.project();
    if (!key_in(p.key_follow) || p.key_scale == kScaleChromatic) return note;
    return note - key_degree(p.key_root, p.key_scale, note).offset;
}

void test_drum_layout_notes_and_record() {
    static EngineView v;
    Engine* e = make_engine();
    e->build_view(v);
    for (int t = 0; t < e->project().track_count; t++) {
        const int want = param_idx(*e, t, kPNote) + param_idx(*e, t, kPTranspose) - 24;
        CHECK(v.pad_note[t] == want || melodic(*e, t));   // a melodic track may be moved into the key
        if (melodic(*e, t)) CHECK(v.pad_note[t] == in_key(*e, want));
    }
    // TRANSPOSE up on the bass: its pad note follows, a step's note does not change.
    const MachineId bm = MachineId(e->project().tracks[kFBass].machine);
    const int tr0 = param_idx(*e, kFBass, kPTranspose);
    e->command(cmd(Cmd::SetParam, kFBass, 0, kPTranspose, 0, 0, param_value_of_index(param_def(bm, kPTranspose), tr0 + 3)));
    e->build_view(v);
    CHECK(v.pad_note[kFBass] == param_idx(*e, kFBass, kPNote) + tr0 + 3 - 24);

    // Recording with Record To on track 1: a drum hit on the snare's column records on the snare.
    e->command(cmd(Cmd::SetRecordTo, 0, 0, 0, 0));
    e->command(cmd(Cmd::ClearTrack, kFClap));
    e->command(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));   // overdub: nothing else is cleared
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 30);
    const int note = v.pad_note[kFClap];
    e->command(cmd(Cmd::NoteOn, kFClap, 0, 0, note, kDrumVelocity[4]));
    run_blocks(*e, 10);
    e->command(cmd(Cmd::NoteOff, kFClap, 0, 0, note));
    run_blocks(*e, 2);
    const Project& p = e->project();
    int hits = 0;
    for (int s = 0; s < kTrackSteps; s++) {
        const Step& st = step_get(p, p.pattern, kFClap, s);
        if (!st.trig()) continue;
        ++hits;
        CHECK(st.velocity == kDrumVelocity[4]);
        CHECK(st.note == param_idx(*e, kFClap, kPNote));   // the track's NOTE, as a new trig's
    }
    CHECK(hits == 1);
    delete e;
}

// WM1: IN KEY, a melodic track's column plays its note moved down into the project key; a drum's
// stays its tuning; FREE plays the note as it is.
void test_drum_layout_follows_the_key() {
    static EngineView v;
    Engine* e = make_engine();
    e->build_view(v);
    CHECK(melodic(*e, kFBass) && !melodic(*e, kFClap));
    const int bass = param_idx(*e, kFBass, kPNote) + param_idx(*e, kFBass, kPTranspose) - 24;
    const int clap = param_idx(*e, kFClap, kPNote) + param_idx(*e, kFClap, kPTranspose) - 24;
    // A major key whose root is a semitone under the bass note: the note is outside it.
    e->command(cmd(Cmd::KeySet, 0, 0, 0, (bass + 11) % 12, 0));
    e->command(cmd(Cmd::KeySet, 0, 0, 1, 1));   // IN KEY
    e->build_view(v);
    CHECK(v.pad_note[kFBass] == bass - 1);
    CHECK(v.pad_note[kFClap] == clap);
    e->command(cmd(Cmd::KeySet, 0, 0, 1, 0));   // FREE
    e->build_view(v);
    CHECK(v.pad_note[kFBass] == bass);
    delete e;
}

}  // namespace

int main() {
    test_start_in_clip();
    test_perform_reset_at_the_line();
    test_drum_layout_notes_and_record();
    test_drum_layout_follows_the_key();
    return finish("test_engine_liverows");
}
