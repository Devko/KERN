// 08 §10 orientation: "asked which mode you are in at random moments, the player answers from the
// LEDs alone". For every mode, assign function, mixer page and modifier state, the button LEDs the
// Force really has (force_reachable) are watched for one second and each one is classified as
// off, dim, on or blinking. No two states may show the same picture.
//
// Pads are left out on purpose: they show content (steps, patterns), which varies with the
// project; the buttons alone must say where the player is.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "personalities/step/step_map.hpp"
#include "surface/force_protocol.hpp"
#include "surface/sim_engine.hpp"

using namespace kern;
using namespace kern::step;

static int g_fail = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

namespace {

constexpr uint64_t kMsT = 1000000ull;

struct State {
    const char* mode;
    Control mode_btn;     // tapped to latch (kControlCount: stay in STEP SEQ)
    bool shift_mode;      // the mode needs SHIFT + button (XYFX on the Force: SHIFT + NAVIGATE [A61])
    int assign;           // 0..3: MUTE SOLO REC ARM CLIP STOP
    int mixer_page;       // KNOBS presses in MIXER
    Control modifier;     // held while watching (kControlCount: none)
};

const char* name_of(Control c) {
    switch (c) {
    case Control::Shift: return "SHIFT";
    case Control::Delete: return "DELETE";
    case Control::Copy: return "COPY";
    case Control::Select: return "SELECT";
    case Control::TapTempo: return "TAP";
    case Control::Arp: return "ARP";
    case Control::Edit: return "EDIT";
    default: return "-";
    }
}

struct Panel {
    SimEngine eng;
    StepMap map;
    uint64_t t = 5000 * kMsT;
    static bool push(void* u, const Command& c) {
        static_cast<Panel*>(u)->eng.apply(c);
        return true;
    }
    Panel() {
        map.set_sink({this, &Panel::push});
        eng.load_demo();
        map.on_view(eng.view(), t);
    }
    void ev(Control c, EventKind k, int v = 100) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(v);
        map.on_event(e, t);
        map.on_view(eng.view(), t);
        t += 40 * kMsT;
    }
    void tap(Control c) { ev(c, EventKind::Press); ev(c, EventKind::Release, 0); }
};

// One LED over a second: 0 off, 1 dim, 2 on, 3 slow blink or pulse, 4 fast blink. The eye tells
// a slow blink (KNOBS bank 3: 300 ms) from a fast one (bank 4: 100 ms), so the rate counts.
std::string picture(const State& s) {
    Panel p;
    if (s.mode_btn != Control::kControlCount) {
        if (s.shift_mode) p.ev(Control::Shift, EventKind::Press);
        p.tap(s.mode_btn);
        if (s.shift_mode) p.ev(Control::Shift, EventKind::Release, 0);
    }
    const Control assign[4] = {Control::Mute, Control::Solo, Control::RecArm, Control::ClipStop};
    if (s.assign) p.tap(assign[s.assign]);
    for (int i = 0; i < s.mixer_page; ++i) p.tap(Control::Knobs);
    if (s.modifier != Control::kControlCount) p.ev(s.modifier, EventKind::Press);
    static SurfaceOut out;
    SurfaceView sv;
    int changes[uint16_t(Control::kControlCount)] = {};
    uint8_t first[uint16_t(Control::kControlCount)] = {}, last[uint16_t(Control::kControlCount)] = {};
    for (int k = 0; k < 100; ++k) {   // 1 s at 10 ms
        p.map.render(out, sv, p.t + uint64_t(k) * 10 * kMsT);
        for (uint16_t c = uint16_t(Control::Launch1); c < uint16_t(Control::kControlCount); ++c) {
            const uint8_t l = uint8_t(out.leds[c]);
            if (k == 0) first[c] = l;
            else if (l != last[c]) ++changes[c];
            last[c] = l;
        }
    }
    std::string pic;
    for (uint16_t c = uint16_t(Control::Launch1); c < uint16_t(Control::kControlCount); ++c) {
        if (!force_reachable(Control(c))) continue;
        pic += char('0' + (changes[c] == 0 ? first[c] : changes[c] <= 6 ? 3 : 4));
    }
    return pic;
}

}  // namespace

int main() {
    struct ModeDef { const char* name; Control btn; bool shift; };
    const ModeDef modes[] = {
        {"STEP SEQ", Control::kControlCount, false}, {"MATRIX", Control::Matrix, false},
        {"NOTE", Control::Note, false}, {"CLIP", Control::Clip, false},
        {"XYFX", Control::Navigate, true}, {"MIXER", Control::Mixer, false},
        {"MASTER", Control::Master, false}, {"MENU", Control::Menu, false},
        {"NAVIGATE", Control::Navigate, false},
    };
    const Control mods[] = {Control::kControlCount, Control::Shift, Control::Delete, Control::Copy, Control::Select,
                            Control::TapTempo, Control::Arp, Control::Edit};
    std::vector<State> states;
    for (const auto& m : modes)
        for (int a = 0; a < 4; ++a)
            for (int pg = 0; pg < (m.btn == Control::Mixer ? 4 : 1); ++pg)
                for (Control mod : mods)
                    // TAP held gives the Q-Links to the tempo: the mixer page is not in force then.
                    if (!((mod == Control::TapTempo || mod == Control::Arp) && pg > 0)) states.push_back({m.name, m.btn, m.shift, a, pg, mod});

    std::vector<std::string> pics;
    for (const auto& s : states) pics.push_back(picture(s));
    const char* assign_names[4] = {"MUTE", "SOLO", "REC ARM", "CLIP STOP"};
    int clashes = 0;
    for (size_t i = 0; i < states.size(); ++i)
        for (size_t j = i + 1; j < states.size(); ++j)
            if (pics[i] == pics[j]) {
                if (++clashes <= 20)
                    std::fprintf(stderr, "same LEDs: %s/%s/page %d/%s  and  %s/%s/page %d/%s\n", states[i].mode,
                                 assign_names[states[i].assign], states[i].mixer_page, name_of(states[i].modifier),
                                 states[j].mode, assign_names[states[j].assign], states[j].mixer_page,
                                 name_of(states[j].modifier));
            }
    CHECK(clashes == 0);
    std::printf("test_surface_orientation: %zu states, %d clashes, %d failed\n", states.size(), clashes, g_fail);
    return g_fail ? 1 : 0;
}
