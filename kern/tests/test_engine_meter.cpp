// Time signatures (BACKLOG SQ13, docs/concept/48-time-signatures.md): the project's meter sets the
// bar's length in sixteenths (core/meter.hpp). 4/4 is what the engine always did: the first section
// hashes the output and the position fields of a few scenes (click, launch lines, looper, count-in,
// BARS, tempo ramp) and holds them to the values measured before the meter existed.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "core/bars.hpp"
#include "core/follow.hpp"
#include "core/meter.hpp"
#include "core/perffx.hpp"
#include "engine/export.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView{};
const EngineView& view(Engine& e) {
    e.build_view(*g_view);
    return *g_view;
}

struct Hash {
    uint64_t h = 1469598103934665603ull;
    void add(const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    }
    void u32(uint32_t v) { add(&v, 4); }
};

// Runs `blocks` blocks, hashing the audio and the position fields of the view after each block.
void run_hash(Engine& e, int blocks, Hash& h) {
    static float buf[2 * Engine::kBlock];
    for (int i = 0; i < blocks; i++) {
        e.render(buf, Engine::kBlock);
        h.add(buf, sizeof buf);
        const EngineView& v = view(e);
        h.u32(v.bar);
        h.u32(v.beat);
        h.u32(v.sixteenth);
        h.u32(v.proj_queued_bar);
        float ph = v.bar_phase;
        h.add(&ph, 4);
        h.u32(v.pending_mute);
        h.u32(v.looper_bars);
    }
}

int blocks_per_bar(float bpm) { return int(44100.0 * 4.0 * 60.0 / bpm / Engine::kBlock + 0.5); }

// What the five scenes hashed to before the meter existed (measured on 6665128): the 4/4 engine is
// bit for bit what it was.
constexpr uint64_t kGolden[5] = {0x771800651e2ea67full, 0x7801e646bcef873aull, 0x23a9d958c9fa751aull,
                                 0xc44ff304b27ea836ull, 0xa68ed27bad187cf7ull};

bool has_chunk(const uint8_t* b, size_t n, const char* tag) {
    for (size_t i = 12; i + 8 <= n;) {
        if (std::memcmp(b + i, tag, 4) == 0) return true;
        const uint32_t len = uint32_t(b[i + 4]) | uint32_t(b[i + 5]) << 8 | uint32_t(b[i + 6]) << 16 | uint32_t(b[i + 7]) << 24;
        i += 8 + size_t(len);
    }
    return false;
}

void scene_click(Hash& h) {
    Engine* e = make_engine(true);
    e->command(cmd(Cmd::Metronome, 0, 0, 0, 1));
    e->command(cmd(Cmd::PlayFromTop));
    run_hash(*e, blocks_per_bar(e->tempo()) * 4 + 37, h);
    delete e;
}

void scene_launch(Hash& h) {
    Engine* e = make_engine(true);
    e->command(cmd(Cmd::PlayFromTop));
    const int bar = blocks_per_bar(e->tempo());
    run_hash(*e, bar + 11, h);
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 1));
    e->command(cmd(Cmd::QueueMute, 1, 0, 0, 1, -1));
    e->command(cmd(Cmd::SetLaunchQuantize, 0, 0, 0, 3));   // 2 bars
    run_hash(*e, bar * 3, h);
    e->command(cmd(Cmd::StopAll, 0, 0, 0, 1));
    run_hash(*e, bar * 2, h);
    delete e;
}

void scene_looper(Hash& h) {
    Engine* e = make_engine(true);
    e->command(cmd(Cmd::PlayFromTop));
    const int bar = blocks_per_bar(e->tempo());
    run_hash(*e, bar / 2 + 5, h);
    e->command(cmd(Cmd::PerfLooper, 0, 0, 0, 1, 1));
    run_hash(*e, bar * 3, h);
    delete e;
}

void scene_countin(Hash& h) {
    Engine* e = make_engine(true);
    e->command(cmd(Cmd::SetCountIn, 0, 0, 0, 1));
    e->command(cmd(Cmd::RecordArm, 0, 0, 0, 1));
    run_hash(*e, blocks_per_bar(e->tempo()) * 3, h);
    delete e;
}

void scene_bars_ramp(Hash& h) {
    Engine* e = make_engine(true);
    e->command(cmd(Cmd::SetTrackBars, 0, 0, 0, 2));
    e->command(cmd(Cmd::PlayFromTop));
    e->command(cmd(Cmd::TempoRamp, 0, 0, 0, 2, 0, 90.0f));
    run_hash(*e, blocks_per_bar(e->tempo()) * 3, h);
    delete e;
}

void test_golden_4_4() {
    void (*const scenes[5])(Hash&) = {scene_click, scene_launch, scene_looper, scene_countin, scene_bars_ramp};
    for (int i = 0; i < 5; i++) {
        Hash h;
        scenes[i](h);
        // The values were taken on x86-64 before the meter work. On ARM the compiler's rounding (fused multiply-add)
        // gives other bits in the audio, whatever the engine does (the Force build, measured: same positions,
        // audio within -68 dBFS, identical with fusing off), so the hash is only compared on x86-64.
#if defined(__x86_64__)
        if (h.h != kGolden[i]) std::fprintf(stderr, "golden %d: 0x%016llxull\n", i, static_cast<unsigned long long>(h.h));
        CHECK(h.h == kGolden[i]);
#else
        (void)kGolden;
        CHECK(h.h != 0);
#endif
    }
}

// ---------------------------------------------------------------------------------------------
// The pure parts

void test_pure() {
    CHECK(meter_bar16(4, 0) == 16 && meter_beat16(0) == 4);
    CHECK(meter_bar16(3, 0) == 12 && meter_bar16(5, 0) == 20 && meter_bar16(7, 0) == 28);
    CHECK(meter_bar16(7, 1) == 14 && meter_bar16(6, 1) == 12 && meter_beat16(1) == 2);
    CHECK(meter_bar16(5, 2) == 5 && meter_bar16(7, 2) == 7 && meter_beat16(2) == 1);
    CHECK(meter_bar16(16, 0) == 64 && meter_bar16(1, 2) == 1);
    CHECK(meter_bar16(0, 0) == 4 && meter_bar16(99, 0) == 64 && meter_bar16(4, 9) == 4);   // clamped
    CHECK(meter_bar_ticks(7, 1) == 14 * 24 && meter_is_44(4, 0) && !meter_is_44(4, 1) && !meter_is_44(3, 0));
    char nm[8];
    meter_name(7, 1, nm);
    CHECK(std::strcmp(nm, "7/8") == 0);
    meter_name(12, 2, nm);
    CHECK(std::strcmp(nm, "12/16") == 0);
    // 4/4 counts as it always did: bar = pos / 16, beat = (pos / 4) % 4, sixteenth = pos % 4
    bool same = true;
    for (uint64_t pos = 0; pos < 3000; pos++) {
        const BarPos b = meter_pos(pos, 4, 0);
        same = same && b.bar == pos / 16 && b.beat == (pos / 4) % 4 && b.sixteenth == pos % 4;
    }
    CHECK(same);
    const BarPos b78 = meter_pos(14 + 5, 7, 1);   // the sixth sixteenth of bar 2 of 7/8: beat 3, sixteenth 1
    CHECK(b78.bar == 1 && b78.beat == 2 && b78.sixteenth == 1);
    // launch quantization: the four bar lines scale with the bar, the note values do not
    for (int q = 0; q < kLaunchQuantizes; q++) CHECK(launch_quantize_grid(q, 16) == int(kLaunchQuantizeSteps[q]));
    CHECK(launch_quantize_grid(4, 12) == 12 && launch_quantize_grid(3, 12) == 24 && launch_quantize_grid(1, 14) == 112);
    CHECK(launch_quantize_grid(5, 12) == 4 && launch_quantize_grid(7, 14) == 1 && launch_quantize_grid(0, 12) == 0);
    // the view of a writer before v63 (meter_num 0) is 4/4
    EngineView v{};
    CHECK(view_bar16(v) == 16 && view_beat16(v) == 4 && view_meter_num(v) == 4);
    v.meter_num = 7;
    v.meter_den = 1;
    CHECK(view_bar16(v) == 14 && view_beat16(v) == 2);
    // the performance effects' "1 BAR" is the bar in quarter notes
    CHECK(perf_glide_ms(PerfGlide::bar, 120.0f) == 2000 && perf_glide_ms(PerfGlide::bar, 120.0f, 3.0f) == 1500);
    CHECK(perf_glide_ms(PerfGlide::beat, 120.0f, 3.0f) == 500);   // a beat is a beat
    CHECK(perf_time_beats(PerfTime::two_bars) == 8.0f && perf_time_beats(PerfTime::two_bars, 3.5f) == 7.0f);
    CHECK(perf_ride_ms(PerfFx::gate, PerfTime::four_bars, PerfGlide::beat, 120.0f, false, 3.0f) == 6000);
}

void test_bars_pure() {
    CHECK(bars_speed(4, kSpeedX1, 12) == kSpeedX1);      // 48 steps
    CHECK(bars_speed(8, kSpeedX1, 12) == kSpeedHalf);    // 96 sixteenths: 48 steps at 1/2X
    CHECK(bars_speed(4, kSpeedX1, 20) == kSpeedHalf);    // 5/4: 80 sixteenths
    CHECK(bars_speed(16, kSpeedX1, 28) == -1);           // 448 sixteenths: more than a pattern holds
    CHECK(bars_speed(3, kSpeedX1, 5) == kSpeedX1);       // 5/16: 15 steps
    CHECK(bars_speed(1, kSpeedX1, 3) == kSpeedX1);       // 3/16: one bar is 3 sixteenths
    TrackSlot ts{};
    ts.length = 28;
    ts.speed = kSpeedX1;
    CHECK(track_bars(ts, 14) == 2 && track_bars(ts, 16) == 0 && track_bars(ts) == 0);
    CHECK(kBarsList[bars_choice(ts, 14)] == 2);
    static TrackPattern in, out;
    track_pattern_clear(in);
    in.length = 14;
    in.steps[0].flags = kStepTrig;
    in.steps[0].note = 60;
    in.steps[6].flags = kStepTrig;
    in.steps[6].note = 63;
    const BarsResult r = track_set_bars(in, 4, out, 14);
    CHECK(r.changed && r.copied == 3 && out.length == 56 && out.speed == kSpeedX1);
    for (int k = 0; k < 4; k++) CHECK(out.steps[14 * k].trig() && out.steps[14 * k + 6].trig() && !out.steps[14 * k + 1].trig());
}

void test_file() {
    static uint8_t buf[kProjectFileMax];
    Project* p = new Project;
    project_init(*p);
    size_t n = project_write(*p, buf, sizeof buf);
    CHECK(n > 0 && !has_chunk(buf, n, "METR"));   // 4/4 writes what it always wrote
    CHECK(buf[8] == kProjectFileVersion && kProjectFileVersion >= 15);
    p->meter_num = 7;
    p->meter_den = 1;
    n = project_write(*p, buf, sizeof buf);
    CHECK(n > 0 && has_chunk(buf, n, "METR"));
    Project* q = new Project;
    CHECK(project_read(*q, buf, n));
    CHECK(q->meter_num == 7 && q->meter_den == 1);
    // out-of-range bytes are ignored: 4/4
    for (size_t i = 12; i + 12 < n; i++) {
        if (std::memcmp(buf + i, "METR", 4) == 0) {
            buf[i + 8] = 99;
            break;
        }
    }
    Project* r = new Project;
    CHECK(project_read(*r, buf, n));
    CHECK(r->meter_num == 4 && r->meter_den == 0);
    delete p;
    delete q;
    delete r;
}

void test_midi_file() {
    ExportMidi m;
    std::vector<uint8_t> f = m.build("X");
    const uint8_t def[] = {0xFF, 0x58, 0x04, 4, 2, 24, 8};
    CHECK(std::search(f.begin(), f.end(), def, def + sizeof def) != f.end());   // 4/4 as before SQ13
    m.set_meter(7, 1);
    f = m.build("X");
    const uint8_t s78[] = {0xFF, 0x58, 0x04, 7, 3, 12, 8};
    CHECK(std::search(f.begin(), f.end(), s78, s78 + sizeof s78) != f.end());
    m.set_meter(3, 0);
    f = m.build("X");
    const uint8_t s34[] = {0xFF, 0x58, 0x04, 3, 2, 24, 8};
    CHECK(std::search(f.begin(), f.end(), s34, s34 + sizeof s34) != f.end());
    m.set_meter(5, 2);
    f = m.build("X");
    const uint8_t s516[] = {0xFF, 0x58, 0x04, 5, 4, 6, 8};
    CHECK(std::search(f.begin(), f.end(), s516, s516 + sizeof s516) != f.end());
}

// ---------------------------------------------------------------------------------------------
// The engine, in each meter

void set_meter(Engine& e, int num, int den) {
    e.command(cmd(Cmd::SetMeter, 0, 0, 0, num, den));
    run_blocks(e, 1);
}

// The counter reads bar . beat . sixteenth of the meter: from play, every change of the reading is the
// next sixteenth, and the bar is bar16 of them.
void test_counter(int num, int den) {
    Engine* e = make_engine(false);
    set_meter(*e, num, den);
    CHECK(view(*e).meter_num == num && view(*e).meter_den == den);
    e->command(cmd(Cmd::PlayFromTop));
    const int bar16 = meter_bar16(num, den);
    uint64_t n = 0;
    BarPos last{};
    bool first = true, ok = true;
    int bars_seen = 0;
    const int blocks = int(double(bar16) * 3.2 * 5512.5 / Engine::kBlock);
    for (int i = 0; i < blocks; i++) {
        run_blocks(*e, 1);
        const EngineView& v = view(*e);
        const BarPos got{v.bar, v.beat, v.sixteenth};
        if (!first && (got.bar != last.bar || got.beat != last.beat || got.sixteenth != last.sixteenth)) n++;
        const BarPos want = meter_pos(n, num, den);
        ok = ok && got.bar == want.bar && got.beat == want.beat && got.sixteenth == want.sixteenth;
        ok = ok && got.beat < uint32_t(num) && got.sixteenth < uint32_t(meter_beat16(den));
        if (got.bar > last.bar && !first) bars_seen++;
        last = got;
        first = false;
    }
    CHECK(ok);
    CHECK(bars_seen == 3);
    CHECK(n >= uint64_t(bar16) * 3);
    delete e;
}

struct ClickHit {
    double at16;    // where it sounded, in sixteenths from play
    float peak;
};

// The click alone (an empty project): where each click falls and how loud it is.
std::vector<ClickHit> click_hits(int num, int den, int sixteenths) {
    Engine* e = make_engine(false);
    set_meter(*e, num, den);
    e->command(cmd(Cmd::Metronome, 0, 0, 0, 1));
    e->command(cmd(Cmd::PlayFromTop));
    std::vector<ClickHit> hits;
    hits.reserve(256);
    const double spf = 44100.0 * 60.0 / (double(e->tempo()) * 4.0);
    const int blocks = int(double(sixteenths) * spf / Engine::kBlock);
    static float buf[2 * Engine::kBlock];
    int quiet = 99, since = 99;
    for (int i = 0; i < blocks; i++) {
        e->render(buf, Engine::kBlock);
        float pk = 0.0f;
        for (int k = 0; k < 2 * Engine::kBlock; k++) pk = std::max(pk, std::fabs(buf[k]));
        if (pk > 0.02f && quiet >= 40) {
            hits.push_back({double(i) * Engine::kBlock / spf, pk});
            quiet = 0;
            since = 0;
        } else if (!hits.empty() && since < 25) {
            hits.back().peak = std::max(hits.back().peak, pk);
            since++;
        }
        if (pk < 0.005f) quiet++;
        else if (quiet < 40) quiet = 0;
    }
    delete e;
    return hits;
}

void test_click(int num, int den) {
    const int bar16 = meter_bar16(num, den), beat16 = meter_beat16(den);
    const std::vector<ClickHit> h = click_hits(num, den, bar16 * 3 + 2);
    int want = 0;
    bool grid = true, accent = true;
    for (const ClickHit& c : h) {
        const long at = std::lround(c.at16);
        grid = grid && at == long(want) * beat16 && std::fabs(c.at16 - double(at)) < 0.6;
        const bool bar_line = (long(want) * beat16) % bar16 == 0;
        // the bar's first beat is the higher, louder click (core Click: 0.32 against 0.22 of full scale)
        accent = accent && (bar_line ? c.peak > 0.27f : c.peak < 0.27f);
        want++;
    }
    CHECK(grid);
    CHECK(accent);
    CHECK(int(h.size()) >= 3 * num);
}

// A pattern queued on 2 BARS goes at the second bar line of the meter, not at 32 sixteenths.
void test_launch_line(int num, int den) {
    Engine* e = make_engine(false);
    set_meter(*e, num, den);
    const int bar16 = meter_bar16(num, den);
    for (int t = 0; t < 8; t++) e->command(cmd(Cmd::SetTrackLength, t, 0, 0, bar16));
    e->command(cmd(Cmd::SetLaunchQuantize, 0, 0, 0, 3));   // 2 BARS
    e->command(cmd(Cmd::PlayFromTop));
    const double spf = 44100.0 * 60.0 / (double(e->tempo()) * 4.0);
    const uint64_t f0 = view(*e).frame;
    run_blocks(*e, int(1.5 * spf / Engine::kBlock));
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 3));
    double at = -1.0;
    for (int i = 0; i < int(double(bar16) * 4 * spf / Engine::kBlock) && at < 0.0; i++) {
        run_blocks(*e, 1);
        if (view(*e).pattern == 3) at = double(view(*e).frame - f0) / spf;
    }
    CHECK(at > 0.0 && std::fabs(at - double(2 * bar16)) < 1.5);
    CHECK(view(*e).bar == 2 || view(*e).bar == 1);   // on the second bar line (the view counts the sounding step)
    delete e;
}

void test_count_in(int num, int den) {
    Engine* e = make_engine(false);
    set_meter(*e, num, den);
    e->command(cmd(Cmd::SetCountIn, 0, 0, 0, 1));
    e->command(cmd(Cmd::RecordArm, 0, 0, 0, 1));
    const double spf = 44100.0 * 60.0 / (double(e->tempo()) * 4.0);
    int most = 0;
    double at = -1.0;
    const uint64_t f0 = view(*e).frame;
    for (int i = 0; i < int(double(meter_bar16(num, den)) * 2.0 * spf / Engine::kBlock) && at < 0.0; i++) {
        run_blocks(*e, 1);
        const EngineView& v = view(*e);
        most = std::max(most, int(v.count_in_left));
        if (v.playing) at = double(v.frame - f0) / spf;
    }
    CHECK(most == num);   // a click a beat: num of them
    CHECK(at > 0.0 && std::fabs(at - double(meter_bar16(num, den))) < 1.5);   // then the transport starts
    delete e;
}

void test_looper(int num, int den) {
    Engine* e = make_engine(false);
    set_meter(*e, num, den);
    const int bar16 = meter_bar16(num, den);
    e->command(cmd(Cmd::PlayFromTop));
    const double spf = 44100.0 * 60.0 / (double(e->tempo()) * 4.0);
    const uint64_t f0 = view(*e).frame;
    run_blocks(*e, int(0.5 * spf / Engine::kBlock));
    e->command(cmd(Cmd::PerfLooper, 0, 0, 0, 1, 1));   // one bar
    double rec = -1.0, play = -1.0;
    for (int i = 0; i < int(double(bar16) * 3.5 * spf / Engine::kBlock) && play < 0.0; i++) {
        run_blocks(*e, 1);
        const EngineView& v = view(*e);
        if (v.looper_state == 2 && rec < 0.0) rec = double(v.frame - f0) / spf;
        if (v.looper_state == 3 && play < 0.0) play = double(v.frame - f0) / spf;
    }
    CHECK(rec > 0.0 && std::fabs(rec - double(bar16)) < 1.5);              // starts at the bar line
    CHECK(play > 0.0 && std::fabs(play - rec - double(bar16)) < 1.5);      // and is one bar long
    delete e;
}

void test_bars_engine() {
    Engine* e = make_engine(false);
    set_meter(*e, 7, 1);   // 7/8: 14 sixteenths
    e->command(cmd(Cmd::SetTrackBars, 0, 0, 0, 2));
    run_blocks(*e, 1);
    const TrackSlot& a = e->project().patterns[e->project().pattern].tracks[0];
    CHECK(a.length == 28 && a.speed == kSpeedX1);
    e->command(cmd(Cmd::SetTrackBars, 0, 0, 0, 1));
    run_blocks(*e, 1);
    CHECK(e->project().patterns[e->project().pattern].tracks[0].length == 14);
    set_meter(*e, 3, 0);   // 3/4: 12
    e->command(cmd(Cmd::SetTrackBars, 0, 0, 0, 4));
    run_blocks(*e, 1);
    CHECK(e->project().patterns[e->project().pattern].tracks[0].length == 48);
    delete e;
}

// A clip's follow action waits N bars of the meter.
void test_follow(int num, int den) {
    Engine* e = make_engine(false);
    set_meter(*e, num, den);
    const int bar16 = meter_bar16(num, den);
    for (int t = 0; t < 8; t++) e->command(cmd(Cmd::SetTrackLength, t, 0, 0, bar16));
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 0));
    e->command(cmd(Cmd::ToggleStep, 0, 0));
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 1));
    e->command(cmd(Cmd::ToggleStep, 0, 1));
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 0));
    e->command(cmd(Cmd::FollowSet, 0, 0, 0, 0, kFollowNext));
    e->command(cmd(Cmd::FollowSet, 0, 0, 1, 0, 1));   // after 2 bars
    run_blocks(*e, 2);
    const double spf = 44100.0 * 60.0 / (double(e->tempo()) * 4.0);
    const uint64_t f0 = view(*e).frame;
    e->command(cmd(Cmd::PlayFromTop));
    std::vector<int> steps;
    steps.reserve(64);
    uint32_t last = 0;
    for (int i = 0; i < int(double(bar16) * 4.5 * spf / Engine::kBlock); i++) {
        run_blocks(*e, 1);
        const uint32_t lt = view(*e).tracks[0].last_trig_frame;
        if (lt != last && lt != 0) {
            last = lt;
            steps.push_back(int(std::lround((double(lt) - double(f0)) / spf)));
        }
    }
    // pattern A1's step 0 for two bars, then A2's step 1 (its cycle is the default 16): the line is at
    // 2 x bar16, not at 32 sixteenths
    const bool ok = steps.size() >= 3 && steps[0] == 0 && steps[1] == bar16 && steps[2] == 2 * bar16 + 1;
    if (!ok) { for (int s : steps) std::fprintf(stderr, " %d", s); std::fprintf(stderr, " (bar16 %d)\n", bar16); }
    CHECK(ok);
    delete e;
}

// QUANTIZE and humanize act on steps, whatever the meter: the same notes in 4/4 and 7/8 come out equal.
void test_quantize_unmoved() {
    static TrackPattern a, b;
    for (int pass = 0; pass < 2; pass++) {
        Engine* e = make_engine(false);
        if (pass == 1) set_meter(*e, 7, 1);
        e->command(cmd(Cmd::ToggleStep, 0, 3));
        e->command(cmd(Cmd::SetStepField, 0, 3, int(StepField::Micro), 9));
        e->command(cmd(Cmd::ToggleStep, 0, 8));
        e->command(cmd(Cmd::SetStepField, 0, 8, int(StepField::Micro), -7));
        e->command(cmd(Cmd::Quantize, 0, 0, 0, 0, 100));
        run_blocks(*e, 2);
        track_get(e->project(), e->project().pattern, 0, pass == 0 ? a : b);
        delete e;
    }
    CHECK(std::memcmp(&a, &b, sizeof a) == 0);
    CHECK(a.steps[3].micro == 0 && a.steps[8].micro == 0);
}

void test_set_meter_command() {
    Engine* e = make_engine(false);
    CHECK(view(*e).meter_num == 4 && view(*e).meter_den == 0);
    e->command(cmd(Cmd::SetMeter, 0, 0, 1, 3));    // turn the beats by 3
    run_blocks(*e, 1);
    CHECK(view(*e).meter_num == 7);
    e->command(cmd(Cmd::SetMeter, 0, 0, 2, 0, 1)); // turn the note by 1
    run_blocks(*e, 1);
    CHECK(view(*e).meter_den == 1);
    e->command(cmd(Cmd::SetMeter, 0, 0, 1, 99));
    e->command(cmd(Cmd::SetMeter, 0, 0, 2, 0, 99));
    run_blocks(*e, 1);
    CHECK(view(*e).meter_num == 16 && view(*e).meter_den == 2);   // clamped
    e->command(cmd(Cmd::SetMeter, 0, 0, 0, 0, 0));
    run_blocks(*e, 1);
    CHECK(view(*e).meter_num == 1 && view(*e).meter_den == 0);
    // saved with the project
    static uint8_t buf[kProjectFileMax];
    e->command(cmd(Cmd::SetMeter, 0, 0, 0, 5, 2));
    run_blocks(*e, 1);
    const size_t n = project_bytes(e->project(), buf);
    Project* p = new Project;
    CHECK(project_read(*p, buf, n) && p->meter_num == 5 && p->meter_den == 2);
    delete p;
    delete e;
}

}  // namespace

int main() {
    test_golden_4_4();
    test_pure();
    test_bars_pure();
    test_file();
    test_midi_file();
    test_set_meter_command();
    const int kMeters[][2] = {{4, 0}, {3, 0}, {7, 1}, {6, 1}, {5, 0}, {5, 2}};
    for (const auto& m : kMeters) {
        test_counter(m[0], m[1]);
        test_click(m[0], m[1]);
    }
    for (const auto& m : {std::pair<int, int>{3, 0}, {7, 1}, {5, 2}}) {
        test_launch_line(m.first, m.second);
        test_count_in(m.first, m.second);
        test_looper(m.first, m.second);
        test_follow(m.first, m.second);
    }
    test_bars_engine();
    test_quantize_unmoved();
    return finish("test_engine_meter");
}
