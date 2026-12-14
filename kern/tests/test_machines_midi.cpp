// MIDI, the machine that plays external gear (machines/midi.hpp): its registry entry and param
// bytes, the machine on its own (what it sends for program, bend, lanes, notes, ties, slides, the
// rate limit, mute, channel changes), and the machine on an engine track: a sequenced step's Note
// On and Note Off, locks on a lane, the LFO on a lane, mute, STOP once and twice (the panic), a
// machine change, a project load, no allocation on the audio path, and exact silence.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

#include "core/energy.hpp"
#include "core/machines.hpp"
#include "core/params.hpp"
#include "core/presets.hpp"
#include "engine/machine_bank.hpp"
#include "engine_check.hpp"
#include "machines/midi.hpp"

// The audio path never allocates (as test_engine_noalloc): any operator new while g_forbid is set
// is counted.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
namespace {
bool g_forbid = false;
int g_allocs = 0;
}  // namespace
void* operator new(std::size_t n) {
    if (g_forbid) g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    if (g_forbid) g_allocs++;
    return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

namespace {

constexpr MachineId kM = MachineId::Midi;
enum : int { kChan = 0, kProg = 1, kPrgSend = 2, kBendP = 3, kCcA = 4, kNumA = 8, kPort = 12 };

// --- the machine on its own --------------------------------------------------------------------

struct Msg {
    uint8_t dest, b0, b1, b2, n;
};
struct Recorder : mach::MidiSink {
    std::vector<Msg> v;
    void send(uint8_t dest, uint8_t b0, uint8_t b1, uint8_t b2, uint8_t n) override { v.push_back({dest, b0, b1, b2, n}); }
};

// The machine bytes of the table's knobs at `vals` (defaults where vals is null), as the engine
// makes them.
struct Knobs {
    float v[16];
    Knobs() {
        for (int i = 0; i < 16; i++) v[i] = param_def(kM, i).def;
    }
    Knobs& index(int p, int i) { v[p] = param_value_of_index(param_def(kM, p), i); return *this; }
    Knobs& byte(int p, int b) { v[p] = float(b) / 127.0f; return *this; }
    mach::TrackParams bytes() const {
        mach::TrackParams t{};
        for (int i = 0; i < 16; i++) {
            const ParamDef& d = param_def(kM, i);
            if (d.target < kTgtByte) t.v[d.target] = param_byte(d, v[i]);
        }
        return t;
    }
};

mach::Trig trig(uint8_t note, uint32_t gate, uint32_t frame = 0, bool slide = false, bool held = false) {
    mach::Trig t;
    t.note = note;
    t.velocity = 100;
    t.gate_frames = gate;
    t.frame = frame;
    t.slide = slide;
    t.held = held;
    return t;
}

bool is(const Msg& m, uint8_t b0, int b1 = -1, int b2 = -1) {
    return m.b0 == b0 && (b1 < 0 || m.b1 == b1) && (b2 < 0 || m.b2 == b2);
}

void test_registry() {
    const MachineDesc& d = machine_desc(kM);
    CHECK(int(kM) == 9);
    CHECK(std::strcmp(d.key, "MIDI") == 0 && std::strcmp(d.name, "MIDI") == 0 && std::strcmp(d.short_name, "MIDI") == 0);
    CHECK(machine_by_key("midi") == &d);
    CHECK(d.category == MachineCategory::Synth);
    CHECK(d.tags == kTagMidi && std::strcmp(machine_tag_name(8), "MIDI") == 0);
    CHECK(d.flags == kMachPoly);
    CHECK(energy_tier(kM) == EnergyTier::midi);
    CHECK(factory_preset_count(kM) >= 10);

    // Bytes are the values (byte tables), not byte * steps / 128.
    CHECK(param_byte(param_def(kM, kChan), param_value_of_index(param_def(kM, kChan), 15)) == 15);
    CHECK(param_byte(param_def(kM, kChan), param_def(kM, kChan).def) == 0);
    for (int i = 0; i < 16; i++) CHECK(param_byte(param_def(kM, kChan), param_value_of_index(param_def(kM, kChan), i)) == i);
    for (int i = 0; i < 128; i++) CHECK(param_byte(param_def(kM, kProg), param_value_of_index(param_def(kM, kProg), i)) == i);
    CHECK(param_byte(param_def(kM, kProg), param_value_of_index(param_def(kM, kProg), 127)) == 127);
    CHECK(param_byte(param_def(kM, kPrgSend), param_def(kM, kPrgSend).def) == 0);
    CHECK(param_byte(param_def(kM, kPrgSend), param_value_of_index(param_def(kM, kPrgSend), 1)) == 1);
    CHECK(param_byte(param_def(kM, kBendP), param_def(kM, kBendP).def) == 64);
    for (int l = 0; l < 4; l++) {
        const ParamDef& n = param_def(kM, kNumA + l);
        CHECK(n.target == 24 + l && param_def(kM, kCcA + l).target == 8 + l);
        CHECK(param_byte(n, n.def) == 0);                              // OFF
        CHECK(param_byte(n, param_value_of_index(n, 120)) == 120);     // CC 119
        for (int i = 0; i < 121; i++) CHECK(param_byte(n, param_value_of_index(n, i)) == i);
        CHECK(param_byte(param_def(kM, kCcA + l), param_def(kM, kCcA + l).def) == 0);
    }
    const ParamDef& port = param_def(kM, kPort);
    CHECK(port.target == 28 && param_byte(port, port.def) == kMidiDestDin);
    CHECK(param_byte(port, param_value_of_index(port, 1)) == kMidiDestUsb);
    CHECK(param_byte(port, param_value_of_index(port, 2)) == kMidiDestBoth);
    char s[16];
    param_text(kM, kChan, param_value_of_index(param_def(kM, kChan), 15), s, sizeof s);
    CHECK(std::strcmp(s, "16") == 0);
    param_text(kM, kProg, param_def(kM, kProg).def, s, sizeof s);
    CHECK(std::strcmp(s, "1") == 0);
    param_text(kM, kNumA, param_def(kM, kNumA).def, s, sizeof s);
    CHECK(std::strcmp(s, "OFF") == 0);
    param_text(kM, kNumA, param_value_of_index(param_def(kM, kNumA), 75), s, sizeof s);
    CHECK(std::strcmp(s, "CC 74") == 0);
    param_text(kM, kCcA, 100.0f / 127.0f, s, sizeof s);
    CHECK(std::strcmp(s, "100") == 0);
    param_text(kM, kPort, param_value_of_index(port, 2), s, sizeof s);
    CHECK(std::strcmp(s, "DIN+USB") == 0);
    CHECK(preset_mask(kM) == (((1u << kPresetParams) - 1u) & ~(1u << kPort)));
}

void test_machine() {
    Recorder r;
    mach::MidiOut m;
    m.init(44100.0f);
    m.set_sink(&r);
    CHECK(std::strcmp(m.param_name(0), "CHN") == 0);
    CHECK(std::strcmp(m.param_name(12), "PRT") == 0 && std::strcmp(m.param_name(15), "---") == 0);

    // Defaults: nothing at all.
    m.prepare(Knobs().bytes());
    m.prepare(Knobs().bytes());
    CHECK(r.v.empty());
    CHECK(!m.active());

    // PRG SEND: on start (turned on) and on change only.
    Knobs k;
    k.index(kPrgSend, 1).index(kProg, 4);
    m.prepare(k.bytes());
    CHECK(r.v.size() == 1 && is(r.v[0], 0xC0, 4) && r.v[0].n == 2 && r.v[0].dest == kMidiDestDin);
    r.v.clear();
    m.render_add(nullptr, 4096);   // the window passes
    m.prepare(k.bytes());
    CHECK(r.v.empty());
    k.index(kProg, 9);
    m.prepare(k.bytes());
    CHECK(r.v.size() == 1 && is(r.v[0], 0xC0, 9));
    r.v.clear();
    m.render_add(nullptr, 4096);
    k.index(kPrgSend, 0);
    m.prepare(k.bytes());
    CHECK(r.v.empty());
    k.index(kPrgSend, 1);
    m.prepare(k.bytes());   // turned on again: sent again
    CHECK(r.v.size() == 1 && is(r.v[0], 0xC0, 9));
    r.v.clear();
    m.render_add(nullptr, 4096);

    // BEND: 14 bits, the centre exact.
    k.byte(kBendP, 127);
    m.prepare(k.bytes());
    CHECK(r.v.size() == 1 && is(r.v[0], 0xE0, 0x7F, 0x7F));
    m.render_add(nullptr, 4096);
    k.byte(kBendP, 0);
    m.prepare(k.bytes());
    CHECK(r.v.size() == 2 && is(r.v[1], 0xE0, 0, 0));
    m.render_add(nullptr, 4096);
    k.byte(kBendP, 64);
    m.prepare(k.bytes());
    CHECK(r.v.size() == 3 && is(r.v[2], 0xE0, 0, 64));
    r.v.clear();
    m.render_add(nullptr, 4096);

    // A lane: nothing while OFF, the value when assigned, then rate limited with the last value
    // arriving when the window ends.
    k.byte(kCcA, 10);
    m.prepare(k.bytes());
    CHECK(r.v.empty());
    k.index(kNumA, 75);   // CC 74
    m.prepare(k.bytes());
    CHECK(r.v.size() == 1 && is(r.v[0], 0xB0, 74, 10));
    k.byte(kCcA, 11);
    m.prepare(k.bytes());
    k.byte(kCcA, 12);
    m.prepare(k.bytes());
    CHECK(r.v.size() == 1);   // inside the window: held back
    CHECK(m.active());
    m.render_add(nullptr, 64);
    m.render_add(nullptr, 64);
    m.render_add(nullptr, 64);
    CHECK(r.v.size() == 1);
    m.render_add(nullptr, 64);   // 256 frames > 5 ms at 44.1 kHz
    CHECK(r.v.size() == 2 && is(r.v[1], 0xB0, 74, 12));
    m.render_add(nullptr, 4096);
    CHECK(!m.active());
    // Back to the value last sent inside a window: nothing more.
    k.byte(kCcA, 20);
    m.prepare(k.bytes());
    k.byte(kCcA, 12);   // not sent: 20 went out, 12 is new again
    m.prepare(k.bytes());
    m.render_add(nullptr, 4096);
    CHECK(r.v.size() == 4 && is(r.v[2], 0xB0, 74, 20) && is(r.v[3], 0xB0, 74, 12));
    r.v.clear();
    m.render_add(nullptr, 4096);
    // CC 119 is the last lane number; 120 and up never go out.
    k.index(kNumA, 120);
    m.prepare(k.bytes());
    CHECK(r.v.size() == 1 && is(r.v[0], 0xB0, 119, 12));
    r.v.clear();
    m.render_add(nullptr, 4096);
    k.index(kNumA, 0);
    m.prepare(k.bytes());
    CHECK(r.v.empty());

    // Notes: a gate ends inside the block it falls in.
    m.trigger(trig(60, 100, 10));
    CHECK(r.v.size() == 1 && is(r.v[0], 0x90, 60, 100));
    m.render_add(nullptr, 64);
    CHECK(r.v.size() == 1 && m.held() == 1);
    m.render_add(nullptr, 64);   // frame 110: in the second block
    CHECK(r.v.size() == 2 && is(r.v[1], 0x80, 60) && m.held() == 0);
    r.v.clear();
    // Accent: 127.
    mach::Trig a = trig(61, 10);
    a.accent = true;
    m.trigger(a);
    CHECK(is(r.v[0], 0x90, 61, 127));
    m.render_add(nullptr, 64);
    r.v.clear();
    // A tie: held until the next trig that is not a slide; that trig ends it first.
    m.trigger(trig(48, 0));
    m.render_add(nullptr, 100000);
    CHECK(m.held() == 1);
    m.trigger(trig(50, 0, 5));
    CHECK(r.v.size() == 3 && is(r.v[0], 0x90, 48) && is(r.v[1], 0x80, 48) && is(r.v[2], 0x90, 50));
    r.v.clear();
    // Slide: the new Note On before the Note Off of the note it replaces.
    m.trigger(trig(53, 0, 7, true));
    CHECK(r.v.size() == 2 && is(r.v[0], 0x90, 53) && is(r.v[1], 0x80, 50));
    CHECK(m.held() == 1);
    r.v.clear();
    // A slide onto the note already sounding carries it on: nothing sent.
    m.trigger(trig(53, 500, 7, true));
    CHECK(r.v.empty() && m.held() == 1);
    m.render_add(nullptr, 1000);
    CHECK(r.v.size() == 1 && is(r.v[0], 0x80, 53) && m.held() == 0);
    r.v.clear();
    // The same note again: Note Off first, then Note On.
    m.trigger(trig(64, 1000));
    m.trigger(trig(64, 1000, 20));
    CHECK(r.v.size() == 3 && is(r.v[1], 0x80, 64) && is(r.v[2], 0x90, 64) && m.held() == 1);
    // A gate that ends before a later trig in the same block: its Note Off goes first.
    m.release_all();
    r.v.clear();
    m.trigger(trig(65, 10, 0));
    m.trigger(trig(67, 10, 30));
    CHECK(r.v.size() == 3 && is(r.v[1], 0x80, 65) && is(r.v[2], 0x90, 67));
    m.release_all();
    r.v.clear();

    // Keys: until their release; a release before its trig (one block) plays a tap.
    m.trigger(trig(70, 0, 0, false, true));
    m.trigger(trig(72, 0, 0, false, false));   // a sequencer trig does not end a key
    CHECK(m.held() == 2);
    m.render_add(nullptr, 100000);
    m.release(70);
    CHECK(m.held() == 1 && is(r.v.back(), 0x80, 70));
    m.release_all();
    r.v.clear();
    // A key let go ends keys only: the sequencer's note of the same pitch, which replaced the key,
    // keeps its tie (review 2 SF-7).
    m.trigger(trig(74, 0, 0, false, true));
    m.trigger(trig(74, 0, 0, false, false));   // the same note: the key's Note Off, the trig's On
    r.v.clear();
    m.release(74);
    CHECK(r.v.empty() && m.held() == 1);
    m.release_all();
    r.v.clear();
    m.release(75);
    m.trigger(trig(75, 0, 3, false, true));
    m.render_add(nullptr, 64);
    CHECK(r.v.size() == 2 && is(r.v[1], 0x80, 75) && m.held() == 0);
    r.v.clear();
    m.render_add(nullptr, 64);
    m.trigger(trig(75, 0, 3, false, true));   // a later press holds again
    m.render_add(nullptr, 64);
    CHECK(m.held() == 1);
    m.release_all();
    r.v.clear();

    // Full: the oldest note gives its place, its Note Off before the new Note On.
    for (int i = 0; i < mach::MidiOut::kHeld + 1; i++) m.trigger(trig(uint8_t(30 + i), 0, 0, false, true));
    CHECK(m.held() == mach::MidiOut::kHeld);
    CHECK(is(r.v[size_t(mach::MidiOut::kHeld)], 0x80, 30) && is(r.v[size_t(mach::MidiOut::kHeld) + 1], 0x90, 46));
    m.kill_all();
    CHECK(m.held() == 0);
    r.v.clear();

    // A channel change mid-note: the Note Off on the old channel, a bend left off centre there
    // re-centred, then the new channel's settings.
    k.byte(kBendP, 100).index(kPrgSend, 0);
    m.prepare(k.bytes());
    m.render_add(nullptr, 4096);
    m.trigger(trig(60, 0));
    r.v.clear();
    k.index(kChan, 2).index(kNumA, 2).byte(kCcA, 5);
    m.prepare(k.bytes());
    CHECK(r.v.size() == 4);
    CHECK(is(r.v[0], 0x80, 60) && is(r.v[1], 0xE0, 0, 64));
    CHECK(is(r.v[2], 0xE2) && is(r.v[3], 0xB2, 1, 5));
    CHECK(m.channel() == 2 && m.held() == 0);
    r.v.clear();
    m.render_add(nullptr, 4096);
    // The port: the next notes go to USB, the held ones end on DIN.
    m.trigger(trig(62, 0));
    k.index(kPort, 1);
    m.prepare(k.bytes());
    CHECK(r.v[1].dest == kMidiDestDin && is(r.v[1], 0x82, 62));
    m.trigger(trig(63, 0));
    CHECK(r.v.back().dest == kMidiDestUsb && is(r.v.back(), 0x92, 63));
    m.kill_all();
    r.v.clear();

    // Muted: the held notes end, trigs play nothing; settings still go out.
    m.render_add(nullptr, 4096);
    m.trigger(trig(60, 0));
    m.set_audible(false);
    CHECK(m.held() == 0 && is(r.v.back(), 0x82, 60));
    r.v.clear();
    m.trigger(trig(61, 0));
    CHECK(r.v.empty());
    k.byte(kCcA, 6);
    m.prepare(k.bytes());
    CHECK(r.v.size() == 1 && is(r.v[0], 0xB2, 1, 6));
    m.set_audible(true);
    m.trigger(trig(61, 0));
    CHECK(m.held() == 1);
    m.kill_all();

    // forget: the next prepare sends the settings again.
    r.v.clear();
    m.render_add(nullptr, 4096);
    m.prepare(k.bytes());
    CHECK(r.v.empty());
    m.forget();
    m.prepare(k.bytes());
    CHECK(r.v.size() == 2 && is(r.v[0], 0xE2) && is(r.v[1], 0xB2, 1, 6));
}

// --- on an engine track ------------------------------------------------------------------------

struct Logged {
    MidiMsg m;
    int block;
};
std::vector<Logged> g_log;
int g_block = 0;

void run(Engine& e, int blocks, float* peak = nullptr) {
    static float buf[2 * Engine::kBlock];
    for (int b = 0; b < blocks; b++) {
        e.render(buf, Engine::kBlock);
        if (peak)
            for (float s : buf) *peak = std::fabs(s) > *peak ? std::fabs(s) : *peak;
        MidiMsg m;
        while (e.midi_out.pop(m)) g_log.push_back({m, g_block});
        g_block++;
    }
}
std::vector<Logged> take(Engine& e, int blocks) {
    g_log.clear();
    run(e, blocks);
    return g_log;
}
int find(const std::vector<Logged>& v, uint8_t b0, int b1 = -1, size_t from = 0) {
    for (size_t i = from; i < v.size(); i++)
        if (v[i].m.b[0] == b0 && (b1 < 0 || v[i].m.b[1] == b1)) return int(i);
    return -1;
}
int count(const std::vector<Logged>& v, uint8_t b0, int b1 = -1) {
    int n = 0;
    for (const Logged& l : v) n += l.m.b[0] == b0 && (b1 < 0 || l.m.b[1] == b1) ? 1 : 0;
    return n;
}

void put(Project& p, int t, int s, uint8_t note, int length, uint8_t flags = kStepTrig) {
    Step& st = step_at(p, 0, t, s);
    std::memset(&st, 0, sizeof st);
    st.flags = flags;
    st.note = note;
    st.velocity = 100;
    st.length = uint8_t(length);
    st.prob = 100;
}
void lock(Project& p, int t, int s, int param, int byte) {
    Step& st = step_at(p, 0, t, s);
    st.locks[st.nlocks].param = uint8_t(param);
    st.locks[st.nlocks].value = uint8_t(std::lround(double(byte) / 127.0 * 255.0));
    st.nlocks++;
}

// A project whose track 0 is MIDI at 120 BPM (a step is 5512.5 frames, ~86 blocks).
Project* midi_project() {
    Project* p = new Project;
    project_init(*p);
    p->bpm = 120.0f;
    track_set_machine(p->tracks[0], kM);
    return p;
}
constexpr int kStepBlocks = 86;
constexpr int kLen1 = 4, kLen2 = 6, kLenInf = 15;   // length_steps: 1 step, 2 steps, INF

void test_sequenced() {
    CHECK(length_steps(kLen1) == 1.0f && length_steps(kLen2) == 2.0f && length_steps(kLenInf) < 0.0f);
    Engine* e = new Engine;
    e->init(44100.0f);
    Project* p = midi_project();
    put(*p, 0, 0, 60, kLen1);
    put(*p, 0, 4, 62, kLenInf);                  // a tie, ended by step 8
    put(*p, 0, 8, 64, kLen2);                    // overlaps step 9's slide
    put(*p, 0, 9, 67, kLen1, kStepTrig | kStepSlide);
    put(*p, 0, 12, 69, kLen2);
    put(*p, 0, 13, 69, kLen1);                   // the same note again
    e->set_project(*p);
    std::vector<Logged> v = take(*e, 10);
    CHECK(v.empty());   // a fresh MIDI track: nothing
    e->command(cmd(Cmd::PlayFromTop));
    v = take(*e, 15 * kStepBlocks);
    const int on60 = find(v, 0x90, 60), off60 = find(v, 0x80, 60);
    CHECK(on60 >= 0 && off60 > on60);
    if (on60 >= 0 && off60 > on60) {
        const int len = v[size_t(off60)].block - v[size_t(on60)].block;
        CHECK(len >= kStepBlocks - 1 && len <= kStepBlocks + 1);
        CHECK(v[size_t(on60)].m.b[2] == 100 && v[size_t(on60)].m.dest == kMidiDestDin);
    }
    const int on62 = find(v, 0x90, 62), off62 = find(v, 0x80, 62), on64 = find(v, 0x90, 64);
    CHECK(on62 >= 0 && off62 > on62 && on64 == off62 + 1);   // the tie ends at the next trig
    if (on62 >= 0 && on64 >= 0) CHECK(v[size_t(off62)].block - v[size_t(on62)].block >= 4 * kStepBlocks - 1);
    const int on67 = find(v, 0x90, 67), off64 = find(v, 0x80, 64);
    CHECK(on67 >= 0 && off64 == on67 + 1);   // the slide: Note On, then the replaced note's Note Off
    const int on69 = find(v, 0x90, 69), off69 = find(v, 0x80, 69);
    const int on69b = on69 >= 0 ? find(v, 0x90, 69, size_t(on69 + 1)) : -1;
    CHECK(on69 >= 0 && off69 > on69 && on69b == off69 + 1);   // the same note: off, then on
    CHECK(count(v, 0x90) == count(v, 0x80) + 0);
    CHECK(e->machine_bank().track(0).midi.held() == 0);
    CHECK(e->midi_dropped() == 0);
    delete p;
    delete e;
}

void test_locks_and_lfo() {
    Engine* e = new Engine;
    e->init(44100.0f);
    Project* p = midi_project();
    Track& tr = p->tracks[0];
    tr.params[kNumA] = param_value_of_index(param_def(kM, kNumA), 75);   // CC 74
    tr.params[kCcA] = 10.0f / 127.0f;
    put(*p, 0, 0, 60, kLen1);
    put(*p, 0, 2, 60, kLen1);
    lock(*p, 0, 2, kCcA, 100);
    put(*p, 0, 4, 60, kLen1);
    e->set_project(*p);
    std::vector<Logged> v = take(*e, 4);
    CHECK(v.size() == 1 && v[0].m.b[0] == 0xB0 && v[0].m.b[1] == 74 && v[0].m.b[2] == 10);   // the lane at start
    e->command(cmd(Cmd::PlayFromTop));
    v = take(*e, 6 * kStepBlocks);
    int i100 = -1, i10 = -1;
    for (size_t i = 0; i < v.size(); i++) {
        if (v[i].m.b[0] != 0xB0) continue;
        if (v[i].m.b[2] == 100 && i100 < 0) i100 = int(i);
        if (v[i].m.b[2] == 10 && i100 >= 0) i10 = int(i);
    }
    const int on2 = find(v, 0x90, 60, size_t(find(v, 0x90, 60) + 1));
    CHECK(i100 >= 0 && on2 > i100 && v[size_t(on2)].block == v[size_t(i100)].block);   // the lock with its step
    CHECK(i10 > i100);   // and the knob's value after it
    e->command(cmd(Cmd::Stop));
    run(*e, 10);

    // The LFO on the lane: rate limited, never two sends of a lane closer than 5 ms.
    e->command(cmd(Cmd::SetParam, 0, 0, kPLfoDest, 0, 0, param_value_of_index(param_def(kM, kPLfoDest), 1 + kCcA)));
    e->command(cmd(Cmd::SetParam, 0, 0, kPLfoRate, 0, 0, param_value_of_index(param_def(kM, kPLfoRate), 0)));
    e->command(cmd(Cmd::SetParam, 0, 0, kPLfoDepth, 0, 0, 1.0f));
    e->command(cmd(Cmd::PlayFromTop));
    v = take(*e, 689);   // 1 s
    int ccs = 0, last = -1000, closest = 1000;
    for (const Logged& l : v) {
        if (l.m.b[0] != 0xB0 || l.m.b[1] != 74) continue;
        ccs++;
        closest = l.block - last < closest ? l.block - last : closest;
        last = l.block;
    }
    std::printf("engine: LFO on CC 74: %d messages in 1 s, closest %d blocks apart\n", ccs, closest);
    CHECK(ccs > 50 && ccs <= 201);
    CHECK(closest >= 3);   // 220 frames: never within 3 blocks of 64
    // The LFO off: the knob's value arrives, the last word.
    e->command(cmd(Cmd::SetParam, 0, 0, kPLfoDest, 0, 0, 0.0f));
    e->command(cmd(Cmd::Stop));
    v = take(*e, 20);
    int lastv = -1;
    for (const Logged& l : v)
        if (l.m.b[0] == 0xB0 && l.m.b[1] == 74) lastv = l.m.b[2];
    CHECK(lastv == 10);
    CHECK(!e->machine_bank().track(0).midi.active());
    delete p;
    delete e;
}

void test_prg_mute_channel() {
    Engine* e = new Engine;
    e->init(44100.0f);
    Project* p = midi_project();
    e->set_project(*p);
    run(*e, 4);
    // PRG SEND turned on: one Program Change; again only when PROGRAM moves.
    e->command(cmd(Cmd::SetParam, 0, 0, kProg, 0, 0, param_value_of_index(param_def(kM, kProg), 7)));
    std::vector<Logged> v = take(*e, 4);
    CHECK(v.empty());
    e->command(cmd(Cmd::SetParam, 0, 0, kPrgSend, 0, 0, 0.75f));
    v = take(*e, 20);
    CHECK(v.size() == 1 && v[0].m.b[0] == 0xC0 && v[0].m.b[1] == 7 && v[0].m.n == 2);
    e->command(cmd(Cmd::SetParam, 0, 0, kProg, 0, 0, param_value_of_index(param_def(kM, kProg), 8)));
    v = take(*e, 20);
    CHECK(v.size() == 1 && v[0].m.b[0] == 0xC0 && v[0].m.b[1] == 8);

    // Mute: the held note ends, new notes are not played.
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 90));
    v = take(*e, 4);
    CHECK(v.size() == 1 && v[0].m.b[0] == 0x90 && v[0].m.b[1] == 60 && v[0].m.b[2] == 90);
    e->command(cmd(Cmd::SetMute, 0, 0, 0, 1));
    v = take(*e, 2);
    CHECK(v.size() == 1 && v[0].m.b[0] == 0x80 && v[0].m.b[1] == 60);
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 61, 90));
    v = take(*e, 4);
    CHECK(v.empty());
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 61));
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 60));
    e->command(cmd(Cmd::SetMute, 0, 0, 0, 0));
    run(*e, 4);

    // A channel change mid-note: the Note Off on the old channel, then the new one's program.
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 62, 90));
    run(*e, 2);
    e->command(cmd(Cmd::SetParam, 0, 0, kChan, 0, 0, param_value_of_index(param_def(kM, kChan), 3)));
    v = take(*e, 4);
    CHECK(v.size() == 2 && v[0].m.b[0] == 0x80 && v[0].m.b[1] == 62 && v[1].m.b[0] == 0xC3 && v[1].m.b[1] == 8);
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 62));
    v = take(*e, 2);
    CHECK(v.empty());   // already ended
    // A tap: NoteOn and NoteOff in one block still end the note.
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 63, 90));
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 63));
    v = take(*e, 2);
    CHECK(v.size() == 2 && v[0].m.b[0] == 0x93 && v[1].m.b[0] == 0x83 && v[1].m.b[1] == 63);
    CHECK(e->machine_bank().track(0).midi.held() == 0);
    delete p;
    delete e;
}

// STOP once, STOP twice (the panic), a machine change and a project load: no note left held.
void test_stops() {
    Engine* e = new Engine;
    e->init(44100.0f);
    Project* p = midi_project();
    track_set_machine(p->tracks[1], kM);
    p->tracks[1].params[kChan] = param_value_of_index(param_def(kM, kChan), 1);
    put(*p, 0, 0, 60, kLenInf);
    put(*p, 1, 0, 48, kLenInf);
    e->set_project(*p);
    mach::MidiOut& m0 = e->machine_bank().track(0).midi;
    mach::MidiOut& m1 = e->machine_bank().track(1).midi;

    e->command(cmd(Cmd::PlayFromTop));
    run(*e, 4);
    CHECK(m0.held() == 1 && m1.held() == 1);
    e->command(cmd(Cmd::Stop));
    std::vector<Logged> v = take(*e, 2);
    CHECK(m0.held() == 0 && m1.held() == 0);
    CHECK(count(v, 0x80, 60) == 1 && count(v, 0x81, 48) == 1 && count(v, 0xB0) == 0);

    // STOP twice: the notes, then All Notes Off and All Sound Off on 16 channels, DIN and USB.
    e->command(cmd(Cmd::PlayFromTop));
    run(*e, 4);
    CHECK(m0.held() == 1);
    e->command(cmd(Cmd::Stop));
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    v = take(*e, 2);
    CHECK(m0.held() == 0 && m1.held() == 0);
    int a123 = 0, a120 = 0;
    for (const Logged& l : v) {
        if ((l.m.b[0] & 0xF0) != 0xB0) continue;
        CHECK(l.m.dest == kMidiDestBoth && l.m.n == 3 && l.m.b[2] == 0);
        a123 += l.m.b[1] == 123 ? 1 : 0;
        a120 += l.m.b[1] == 120 ? 1 : 0;
    }
    CHECK(a123 == 16 && a120 == 16);
    CHECK(count(v, 0x80, 60) == 1 && count(v, 0x81, 48) == 1);
    // A panic with nothing held: the 32 controller messages alone.
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    v = take(*e, 2);
    CHECK(v.size() == 32);

    // The clock's STOP still goes out with the panic.
    e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockSend));
    e->command(cmd(Cmd::PlayFromTop));
    run(*e, 4);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    v = take(*e, 4);
    CHECK(count(v, 0xFC) == 1 && count(v, 0xB0, 123) == 1);
    e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockInternal));

    // A machine change away: the note ends at once (no fade to wait for).
    e->command(cmd(Cmd::PlayFromTop));
    run(*e, 4);
    CHECK(m0.held() == 1);
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Va)));
    v = take(*e, 1);
    CHECK(m0.held() == 0 && count(v, 0x80, 60) == 1);
    // Back to MIDI: the settings go out again (none here, all at their defaults).
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(kM)));
    run(*e, kStepBlocks * 17);   // a whole cycle: the step plays again
    CHECK(m0.held() == 1);

    // A project load: every held note ends.
    Project* q = new Project;
    project_init(*q);
    e->set_project(*q);
    CHECK(m0.held() == 0 && m1.held() == 0);
    v = take(*e, 2);
    CHECK(count(v, 0x80, 60) + count(v, 0x81, 48) >= 1);
    CHECK(e->midi_dropped() == 0);
    delete q;
    delete p;
    delete e;
}

// No allocation on the audio path, and a MIDI-only project renders exact silence.
void test_noalloc_silence() {
    Engine* e = new Engine;
    e->init(44100.0f);
    Project* p = midi_project();
    for (int t = 0; t < p->track_count; t++) {
        track_set_machine(p->tracks[t], kM);
        p->tracks[t].params[kChan] = param_value_of_index(param_def(kM, kChan), t);
        p->tracks[t].params[kNumA] = param_value_of_index(param_def(kM, kNumA), 2);   // mod wheel
        p->tracks[t].params[kPLfoDest] = param_value_of_index(param_def(kM, kPLfoDest), 1 + kCcA);
        p->tracks[t].params[kPLfoDepth] = 1.0f;
        p->tracks[t].params[kPDelay] = 0.5f;   // sends up: still nothing to send
        p->tracks[t].params[kPReverb] = 0.5f;
        for (int s = 0; s < 16; s += 1 + t % 3) {
            put(*p, t, s, uint8_t(36 + (s * 7 + t * 5) % 48), (s + t) % kLengths, uint8_t(kStepTrig | (s % 5 == 0 ? kStepSlide : 0)));
            lock(*p, t, s, kCcA + 1, (s * 9) % 128);
        }
    }
    e->set_project(*p);
    static float buf[2 * Engine::kBlock];
    g_allocs = 0;
    g_forbid = true;
    e->command(cmd(Cmd::PlayFromTop));
    for (int i = 0; i < 3000; i++) {
        if (i % 37 == 0) e->command(cmd(Cmd::NoteOn, i % 8, 0, 0, 40 + i % 40, 100));
        if (i % 37 == 5) e->command(cmd(Cmd::NoteOff, i % 8, 0, 0, 40 + (i - 5) % 40));
        if (i % 400 == 100) e->command(cmd(Cmd::SetMute, 2, 0, 0, (i / 400) % 2));
        if (i % 500 == 250) e->command(cmd(Cmd::SetParam, 3, 0, kChan, 0, 0, float(i % 16) / 16.0f + 0.01f));
        if (i == 1000) e->command(cmd(Cmd::SetMachine, 4, 0, 0, int(MachineId::Kick)));
        if (i == 1100) e->command(cmd(Cmd::SetMachine, 4, 0, 0, int(kM)));
        if (i == 2000) e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
        if (i == 2010) e->command(cmd(Cmd::PlayFromTop));
        e->render(buf, Engine::kBlock);
        MidiMsg m;
        while (e->midi_out.pop(m)) {}
    }
    g_forbid = false;
    std::printf("engine: allocations on the audio path with 8 MIDI tracks: %d; dropped %u\n", g_allocs, e->midi_dropped());
    CHECK(g_allocs == 0);
    CHECK(e->midi_dropped() == 0);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    run(*e, 2);
    for (int t = 0; t < p->track_count; t++) CHECK(e->machine_bank().track(t).midi.held() == 0);

    // The same project on a fresh engine, only MIDI playing (the KICK above made sound, and its
    // tail is still in the sends): every sample is exactly 0, sends and LFOs and all.
    delete e;
    e = new Engine;
    e->init(44100.0f);
    e->set_project(*p);
    e->command(cmd(Cmd::PlayFromTop));
    bool exact = true;
    float peak = 0.0f;
    for (int i = 0; i < 1500; i++) {
        if (i % 37 == 0) e->command(cmd(Cmd::NoteOn, i % 8, 0, 0, 40 + i % 40, 100));
        if (i % 37 == 5) e->command(cmd(Cmd::NoteOff, i % 8, 0, 0, 40 + (i - 5) % 40));
        e->render(buf, Engine::kBlock);
        for (float s : buf) {
            if (s != 0.0f) exact = false;
            peak = std::fabs(s) > peak ? std::fabs(s) : peak;
        }
        MidiMsg m;
        while (e->midi_out.pop(m)) {}
    }
    std::printf("engine: a MIDI-only project's output peak: %g\n", double(peak));
    CHECK(exact);
    delete p;
    delete e;
}

}  // namespace

int main() {
    test_registry();
    test_machine();
    test_sequenced();
    test_locks_and_lfo();
    test_prg_mute_channel();
    test_stops();
    test_noalloc_silence();
    return finish("test_machines_midi");
}
