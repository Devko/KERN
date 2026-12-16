// MIDI clock (the STRATA port, ST7; engine/midiclock.cpp, surface/midi_clock_in.hpp). SEND: 24
// clocks a beat at the tempo, playing or not; START, CONTINUE with SONG POSITION, STOP on the
// transport. FOLLOW: the other device's tempo (a beat's average, jittered stamps), START on its next
// clock, STOP, the phase held, the panel's transport refused while a clock arrives and free again
// when it stops. The incoming parser takes realtime bytes from inside other messages. The mode is
// kept in session.cfg.
#include <cmath>
#include <cstdlib>
#include <unistd.h>
#include <vector>

#include "engine/storage.hpp"
#include "engine_check.hpp"
#include "surface/midi_clock_in.hpp"

using namespace kern;
using namespace kern::test;

namespace {

std::vector<MidiMsg> drain(Engine& e) {
    std::vector<MidiMsg> v;
    MidiMsg m;
    while (e.midi_out.pop(m)) v.push_back(m);
    return v;
}
int count(const std::vector<MidiMsg>& v, uint8_t s) {
    int n = 0;
    for (const MidiMsg& m : v) n += m.b[0] == s ? 1 : 0;
    return n;
}

void test_send() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 120.0f));
    run_blocks(*e, 10);
    CHECK(drain(*e).empty());   // INT: nothing
    e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockSend));
    // Stopped: the clock runs, 48 a second at 120 BPM.
    run_blocks(*e, 689);        // 1.0 s
    std::vector<MidiMsg> v = drain(*e);
    CHECK(count(v, 0xF8) >= 47 && count(v, 0xF8) <= 49);
    CHECK(int(v.size()) == count(v, 0xF8));
    // PLAY from the top: START first, then a clock on tick 0 of the same block.
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 1);
    v = drain(*e);
    CHECK(v.size() >= 2 && v[0].b[0] == 0xFA && v[0].n == 1 && v[1].b[0] == 0xF8);
    run_blocks(*e, 688);
    v = drain(*e);
    CHECK(count(v, 0xF8) >= 47 && count(v, 0xF8) <= 49);
    // STOP: STOP once, the clock goes on.
    e->command(cmd(Cmd::Stop));
    run_blocks(*e, 100);
    v = drain(*e);
    CHECK(count(v, 0xFC) == 1 && v[0].b[0] == 0xFC);
    CHECK(count(v, 0xF8) >= 6);
    // PLAY where it stopped: SONG POSITION (sixteenths), then CONTINUE.
    e->command(cmd(Cmd::Play));
    run_blocks(*e, 1);
    v = drain(*e);
    CHECK(v.size() >= 2 && v[0].b[0] == 0xF2 && v[0].n == 3 && v[1].b[0] == 0xFB);
    const int spp = v[0].b[1] | v[0].b[2] << 7;
    CHECK(spp == 7 || spp == 8);   // ~1 s at 120 BPM: 8 sixteenths
    // The view says the mode.
    EngineView* ev = new EngineView;
    e->build_view(*ev);
    CHECK(ev->clock_mode == kClockSend && ev->clock_in == 0);
    delete ev;
    delete e;
}

// The outside clock at `bpm`, each stamp jittered by up to +-1 ms (the surface thread's poll),
// delivered at the blocks it falls in.
struct Outside {
    double bpm;
    double t_us = 1000000.0;
    double next_us = 1000000.0;
    uint32_t seed = 1;
    int skip = 0;   // clocks lost on the cable: time goes on, nothing arrives
    double clock_us() const { return 60.0e6 / (bpm * 24.0); }
    void run(Engine& e, int blocks, std::vector<uint8_t> first = {}) {
        for (uint8_t s : first) e.command(cmd(Cmd::MidiClockIn, 0, 0, 0, s, int32_t(uint32_t(t_us))));
        for (int b = 0; b < blocks; b++) {
            t_us += 64.0 * 1e6 / 44100.0;
            while (next_us <= t_us) {
                seed = seed * 1664525u + 1013904223u;
                const double jitter = (double(seed >> 8) / double(1u << 24) - 0.5) * 2000.0;
                if (skip > 0) { skip--; next_us += clock_us(); continue; }
                e.command(cmd(Cmd::MidiClockIn, 0, 0, 0, 0xF8, int32_t(uint32_t(next_us + jitter))));
                next_us += clock_us();
            }
            run_blocks(e, 1);
        }
    }
};

// The surface can submit a clock and a panel command in one audio block.
void test_follow_same_block() {
    auto* e = make_engine();
    e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockFollow));
    auto midi = [&](int status, int stamp) {
        e->command(cmd(Cmd::MidiClockIn, 0, 0, 0, status, stamp));
    };
    midi(0xF8, 1000000); // first callback, frame zero
    const auto bpm = e->project().bpm;
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 91.f));
    e->command(cmd(Cmd::Play));
    CHECK(!e->playing() && e->project().bpm == bpm);
    run_blocks(*e, 14);
    midi(0xFA, 1020800);
    midi(0xF8, 1020833);
    CHECK(e->playing());
    e->command(cmd(Cmd::Stop));
    CHECK(e->playing());
    midi(0xFC, 1021000);
    CHECK(!e->playing());
    midi(0xFB, 1021100);
    midi(0xF8, 1041666);
    CHECK(e->playing());
    run_blocks(*e, 345); // after half a second without F8 the panel can stop again
    e->command(cmd(Cmd::Stop));
    CHECK(!e->playing());
    delete e;
}

void test_follow() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 100.0f));
    e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockFollow));
    Outside o{127.0};
    o.run(*e, 690);   // a second of clocks, stopped
    CHECK(!e->playing());
    CHECK(std::fabs(e->project().bpm - 127.0f) < 0.6f);
    EngineView* ev = new EngineView;
    e->build_view(*ev);
    CHECK(ev->clock_in == 1);
    // The panel's PLAY is refused while the clock arrives.
    e->command(cmd(Cmd::Play));
    run_blocks(*e, 1);
    CHECK(!e->playing());
    e->build_view(*ev);
    CHECK(std::strncmp(ev->toast, "Following MIDI clock", 20) == 0);
    // START: plays from the top on the next clock, and stays in phase with it.
    o.run(*e, 3445, {0xFA});   // 5 s
    CHECK(e->playing());
    CHECK(std::fabs(e->project().bpm - 127.0f) < 0.6f);
    // STOP.
    o.run(*e, 10, {0xFC});
    CHECK(!e->playing());
    // The clock stops arriving: the panel's transport works again, at the followed tempo.
    run_blocks(*e, 400);
    e->command(cmd(Cmd::Play));
    run_blocks(*e, 1);
    CHECK(e->playing());
    delete ev;
    delete e;
}

// Phase: FOLLOW+SEND passes KERN's own clock on, one on every 4th tick of its song position; if
// KERN holds the phase, the clocks it sends since START stay level with the clocks it got.
void test_follow_phase() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockFollowSend));
    Outside o{96.5};
    o.run(*e, 400);
    drain(*e);
    o.run(*e, 1, {0xFA});
    int sent = count(drain(*e), 0xF8);
    // Two clocks lost on the cable halfway: KERN stays level with the clocks that arrive (the
    // beat's average slows for that beat, and the phase trim does the rest). Measured as the mean of (sent - got) over 3 s before and 3 s from 6 s after: single blocks
    // differ by one either way, as a clock lands just before or after a block's end.
    double before = 0.0, after = 0.0;
    int nb = 0, na = 0, got = 0;
    for (int b = 0; b < 20000; b++) {   // ~29 s
        if (b == 10000) o.skip = 2;
        const double n0 = o.next_us;
        const int skipped0 = o.skip;
        o.run(*e, 1);
        got += int(std::lround((o.next_us - n0) / o.clock_us())) - (skipped0 - o.skip);
        sent += count(drain(*e), 0xF8);
        const double d = double(sent - got);
        if (b >= 8000 && b < 10000) { before += d; nb++; }
        if (b >= 14000 && b < 16000) { after += d; na++; }
    }
    before /= double(nb);
    after /= double(na);
    CHECK(std::fabs(after - before) < 0.5);
    CHECK(std::fabs(e->project().bpm - 96.5f) < 0.5f);
    delete e;
}

// SONG POSITION followed (SM5): while stopped, the last one before a CONTINUE is where it plays from
// (inside the pattern, position mod its length); START and a CONTINUE without one are as before.
// FOLLOW+SEND shows KERN's own position: its SONG POSITION out is the followed one.
void test_follow_spp() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockFollowSend));
    Outside o{120.0};
    o.run(*e, 400);
    drain(*e);
    const int len = e->project().patterns[e->project().pattern].tracks[0].length;
    CHECK(len >= 2);
    auto spp_of = [&](const std::vector<MidiMsg>& v) {
        for (const MidiMsg& m : v)
            if (m.b[0] == 0xF2) return m.b[1] | m.b[2] << 7;
        return -1;
    };
    // SONG POSITION 37, then CONTINUE: KERN plays from sixteenth 37, the pattern's step 37 mod length.
    e->command(cmd(Cmd::MidiClockIn, 0, 0, 37, 0xF2, 0));
    o.run(*e, 20, {0xFB});
    CHECK(e->playing());
    std::vector<MidiMsg> v = drain(*e);
    CHECK(spp_of(v) == 37);
    EngineView* ev = new EngineView;
    e->build_view(*ev);
    const int step = ev->tracks[0].playing_step;
    CHECK(step < 64 && (step - 37 % len + len) % len <= 2);   // 37 mod the pattern; a block or two on
    // STOP, then CONTINUE with no SONG POSITION: on from where KERN stopped (it was not consumed twice).
    o.run(*e, 20, {0xFC});
    CHECK(!e->playing());
    drain(*e);
    e->command(cmd(Cmd::MidiClockIn, 0, 0, 0, 0xFB, 0));
    o.run(*e, 20);
    CHECK(e->playing());
    v = drain(*e);
    CHECK(spp_of(v) >= 37 && spp_of(v) <= 40);   // on from where it stopped (a block or two after 37), not 0 and not the old SONG POSITION again
    // START clears a SONG POSITION waiting.
    o.run(*e, 20, {0xFC});
    e->command(cmd(Cmd::MidiClockIn, 0, 0, 900, 0xF2, 0));
    o.run(*e, 20, {0xFA});
    CHECK(e->playing());
    e->build_view(*ev);
    CHECK(ev->tracks[0].playing_step < 8);   // from the top
    // A SONG POSITION while playing is not followed.
    drain(*e);
    e->command(cmd(Cmd::MidiClockIn, 0, 0, 5, 0xF2, 0));
    o.run(*e, 100);
    CHECK(e->playing());
    delete ev;
    delete e;
}

void test_parser() {
    MidiClockIn p;
    std::vector<Command> got;
    auto emit = [&](const Command& c) { got.push_back(c); };
    // A clock inside a note-on, SONG POSITION with a clock between its data bytes, SysEx ignored.
    const uint8_t b[] = {0x90, 0x3C, 0xF8, 0x64, 0xF2, 0x10, 0xF8, 0x02, 0xF0, 0x01, 0xF7, 0xFA, 0xFE, 0xFC};
    p.feed(b, int(sizeof b), 5000000000ull, emit);
    CHECK(got.size() == 5);
    CHECK(got[0].type == Cmd::MidiClockIn && got[0].a == 0xF8 && got[0].b == 5000000);
    CHECK(got[1].a == 0xF8);
    CHECK(got[2].a == 0xF2 && got[2].param == (0x10 | 0x02 << 7));
    CHECK(got[3].a == 0xFA && got[4].a == 0xFC);   // active sensing (FE) dropped
}

void test_session_keeps_the_mode() {
    char dir[] = "/tmp/kern-clock-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    {
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        st.startup(*e, true);
        CHECK(e->clock_mode() == kClockInternal);
        e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockFollowSend));
        st.poll(*e);
        delete e;
    }
    Storage st;
    st.init(dir);
    Engine* e = make_engine();
    st.startup(*e, true);
    CHECK(e->clock_mode() == kClockFollowSend);
    delete e;
}

}  // namespace

int main() {
    test_send();
    test_follow_same_block();
    test_follow();
    test_follow_phase();
    test_follow_spp();
    test_parser();
    test_session_keeps_the_mode();
    return finish("test_engine_midiclock");
}
