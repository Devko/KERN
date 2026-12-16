// The binding audit (2026-12-15, Roland: "SHIFT + MIXER does nothing", knobs dead after EDIT): every
// control, under every modifier, in every mode and overlay state, pressed on the real engine through the
// real control map. A press that changes nothing the player can see (no command, no pad / LED / OLED
// pixel, no screen state, no engine view field) although the table binds it there is a finding.
//
// The sweep forks: each state is built once (engine, factory project, panel), then one child per
// (modifier, control) replays the same blocks with and without the press and sends back four hashes.
// `test_surface_audit` checks the findings the table below pins; `test_surface_audit --sweep [state-filter]`
// prints every bound control that did nothing (the working list), `--all` also the unbound ones.
//
// Second check (always): the screen's reading of the Q-Links (ui/app/routing.hpp knob_target, from the
// SurfaceView alone) must agree with what a Q-Link turn does on the panel, in every state.
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "engine_check.hpp"
#include "personalities/step/bindings.hpp"
#include "surface/core.hpp"
#include "surface/force_map.hpp"
#include "ui/app/routing.hpp"

using namespace kern;
using namespace kern::test;

namespace {

constexpr double kRate = 44100.0;

uint64_t fnv(const void* p, size_t n, uint64_t h = 1469598103934665603ull) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}

struct Hashes {
    uint64_t cmds = 0, view = 0, screen = 0, panel = 0;
    uint32_t classes = 0;   // bit per command class the press sent (see cmd_class)
    bool operator==(const Hashes& o) const { return cmds == o.cmds && view == o.view && screen == o.screen && panel == o.panel; }
};

// What a command moves, coarsely: the screen's knob target must match it.
enum Class : uint8_t { kOther, kTrackParam, kMixer, kMaster };
Class cmd_class(const Command& c) {
    switch (c.type) {
    case Cmd::NudgeParam: case Cmd::SetParam: case Cmd::NudgeLock: case Cmd::SceneEditParam: case Cmd::ResetParam:
    case Cmd::RestoreParam: case Cmd::ClearLock:
        return kTrackParam;
    case Cmd::NudgeLevel: case Cmd::SetLevel: case Cmd::NudgePan: case Cmd::SetPan: case Cmd::NudgeSend: case Cmd::SetSend:
        return kMixer;
    case Cmd::MasterNudge: case Cmd::Master2Nudge: case Cmd::Master2Set: case Cmd::RestoreMaster:
        return kMaster;
    default: return kOther;
    }
}

struct Harness {
    Engine* e = nullptr;
    SurfaceCore* core = nullptr;
    EngineView* v = nullptr;
    int ncmds = 0;
    uint32_t classes = 0;
    Command first{};   // the first command a press sent (the Q-Link check reads its address)
    bool have_first = false;
    uint8_t bytes[16384];
    float buf[2 * Engine::kBlock];

    static bool push(void* u, const Command& c) {
        auto* h = static_cast<Harness*>(u);
        ++h->ncmds;
        if (!h->have_first) { h->first = c; h->have_first = true; }
        h->classes |= 1u << unsigned(cmd_class(c));
        h->e->command(c);
        return true;
    }
    Harness() {
        e = make_engine(true);
        core = new SurfaceCore;
        v = new EngineView;
        std::memset(v, 0, sizeof *v);
        core->set_sink({this, &Harness::push});
        view_now();
    }
    uint64_t now() const { return uint64_t(double(e->frame()) / kRate * 1e9) + 1000000000ull; }
    void block() {
        e->render(buf, Engine::kBlock);
        if (e->publish_due()) {
            e->build_view(*v);
            core->view(*v, now());
        }
    }
    void view_now() {
        e->build_view(*v);
        core->view(*v, now());
    }
    void ev(Control c, EventKind k, int value = 100) {
        ControlEvent x{};
        x.control = c;
        x.kind = k;
        x.value = int16_t(value);
        uint8_t b[32];
        const int n = encode_input(x, b, sizeof b);
        if (n > 0) core->input_bytes(fmap::kInputPort, b, n, now());
        else core->control(x, now());
        block();
        view_now();
    }
    void press(Control c, int vel = 100) { ev(c, EventKind::Press, vel); }
    void release(Control c) { ev(c, EventKind::Release, 0); }
    void tap(Control c) { press(c); release(c); }
    void idle() { block(); view_now(); }   // an event's worth of time with no event
    void wait_ms(double ms) {
        const uint64_t until = e->frame() + uint64_t(ms * kRate / 1000.0);
        while (e->frame() < until) block();
        view_now();
    }
    // SHIFT (or another modifier) held across a tap.
    void with(Control mod, Control c) { press(mod); tap(c); release(mod); }
    void latch(Control mod, Control c) { with(mod, c); }
    void enter(Mode m) {
        switch (m) {
        case Mode::StepSeq: tap(Control::StepSeq); break;
        case Mode::Matrix: tap(Control::Matrix); break;
        case Mode::Note: tap(Control::Note); break;
        case Mode::Clip: tap(Control::Clip); break;
        case Mode::XyFx: with(Control::Shift, Control::Navigate); break;
        case Mode::Mixer: tap(Control::Mixer); break;
        case Mode::Master: tap(Control::Master); break;
        case Mode::Menu: tap(Control::Menu); break;
        case Mode::Navigate: tap(Control::Navigate); break;
        }
        wait_ms(400);   // the start-up CLIP latch and the mode peek window settle
    }

    Hashes snapshot() {
        view_now();
        core->frame(now(), bytes, sizeof bytes);
        Hashes h;
        SurfaceView sv = core->surface_view();
        sv.seq_publish = 0;
        sv.last_control = 0;
        sv.press_seq = 0;
        std::memset(sv.qlink_last_turn_s, 0, sizeof sv.qlink_last_turn_s);
        h.screen = fnv(&sv, sizeof sv);
        const SurfaceOut& o = core->panel();
        h.panel = fnv(o.pads, sizeof o.pads);
        h.panel = fnv(o.leds, sizeof o.leds, h.panel);
        h.panel = fnv(o.oled, sizeof o.oled, h.panel);
        h.panel = fnv(o.rows, sizeof o.rows, h.panel);
        h.view = fnv(v, sizeof *v);
        h.cmds = uint64_t(ncmds);
        h.classes = classes;
        return h;
    }
};

// ---- states: how a session gets there ----

struct State {
    std::string name;
    Mode mode;
    std::function<void(Harness&)> setup;
};

constexpr Mode kModes[] = {Mode::StepSeq, Mode::Matrix, Mode::Note, Mode::Clip, Mode::XyFx,
                           Mode::Mixer, Mode::Master, Mode::Menu, Mode::Navigate};
const char* mode_name(Mode m) {
    static const char* n[] = {"STEP", "MATRIX", "NOTE", "CLIP", "XYFX", "MIXER", "MASTER", "MENU", "NAVIGATE"};
    return n[int(m)];
}

std::vector<State> make_states() {
    std::vector<State> out;
    auto add = [&](Mode m, const std::string& what, std::function<void(Harness&)> f) {
        out.push_back({std::string(mode_name(m)) + (what.empty() ? "" : " + " + what), m, [m, f](Harness& h) {
                           h.enter(m);
                           if (f) f(h);
                       }});
    };
    const Control Sh = Control::Shift;
    for (Mode m : kModes) {
        add(m, "", nullptr);
        for (int k = 1; k <= 8; ++k)
            add(m, "KNOBS x" + std::to_string(k), [k](Harness& h) { for (int i = 0; i < k; ++i) h.tap(Control::Knobs); });
        add(m, "EDIT", [](Harness& h) { h.tap(Control::Edit); });
        add(m, "EDIT, KNOBS x2", [](Harness& h) { h.tap(Control::Edit); h.tap(Control::Knobs); h.tap(Control::Knobs); });
        add(m, "EDIT, KNOBS x5 (FX)", [](Harness& h) { h.tap(Control::Edit); for (int i = 0; i < 5; ++i) h.tap(Control::Knobs); });
        add(m, "playing", [](Harness& h) { h.tap(Control::Play); h.wait_ms(200); });
        add(m, "recording", [](Harness& h) { h.tap(Control::Play); h.tap(Control::Rec); h.wait_ms(200); });
        add(m, "held step", [](Harness& h) { h.press(pad(0, 0)); });
        add(m, "held track", [](Harness& h) { h.press(track_sel(1)); });
        add(m, "held pattern", [](Harness& h) { h.press(pad(0, 3)); });
        add(m, "held scene", [](Harness& h) { h.press(launch(3)); });
        add(m, "held repeat", [](Harness& h) { h.press(launch(5)); });
        add(m, "held TAP", [](Harness& h) { h.press(Control::TapTempo); });
        add(m, "held ARP", [](Harness& h) { h.press(Control::Arp); });
        add(m, "held NOTE", [](Harness& h) { h.press(Control::Note); h.wait_ms(400); });
        add(m, "held KNOBS", [](Harness& h) { h.press(Control::Knobs); });
        add(m, "held EDIT", [](Harness& h) { h.press(Control::Edit); h.wait_ms(400); });
        add(m, "held ASSIGN A", [](Harness& h) { h.press(Control::AssignA); });
        add(m, "held effect pad", [](Harness& h) { h.press(pad(1, 6)); });
        add(m, "held MUTATE", [](Harness& h) { h.press(pad(2, 2)); });
        add(m, "SHIFT+TAP page", [Sh](Harness& h) { h.latch(Sh, Control::TapTempo); });
        add(m, "SHIFT+ARP page", [Sh](Harness& h) { h.latch(Sh, Control::Arp); });
        add(m, "SHIFT+NOTE page", [Sh](Harness& h) { h.latch(Sh, Control::Note); });
        add(m, "SHIFT+STEP page", [Sh](Harness& h) { h.latch(Sh, Control::StepSeq); });
        add(m, "SHIFT+REC page", [Sh](Harness& h) { h.latch(Sh, Control::Rec); });
        add(m, "SHIFT+MASTER page", [Sh](Harness& h) { h.latch(Sh, Control::Master); });
        add(m, "SHIFT+MIXER page", [Sh](Harness& h) { h.latch(Sh, Control::Mixer); });
        add(m, "SHIFT+EDIT page", [Sh](Harness& h) { h.latch(Sh, Control::Edit); });
        add(m, "preset browser", [Sh](Harness& h) { h.latch(Sh, Control::Load); });
        add(m, "PERFORM bank", [](Harness& h) {
            h.press(Control::Knobs);
            h.ev(qlink(7), EventKind::Touch);
            h.ev(qlink(7), EventKind::Untouch);
            h.release(Control::Knobs);
        });
        add(m, "FX picker", [m](Harness& h) {
            const int n = m == Mode::Master || m == Mode::XyFx ? 3 : 5;   // RETURN A; INSERT 1
            for (int i = 0; i < n; ++i) h.tap(Control::Knobs);
            h.ev(qlink(0), EventKind::Touch);
        });
        add(m, "visualizer", [](Harness& h) { h.enter(Mode::Master); h.tap(pad(7, 0)); });
        add(m, "GEN panel", [](Harness& h) { h.enter(Mode::Master); h.tap(pad(7, 1)); });
    }
    // MENU pages
    for (int p = 0; p < 8; ++p)
        add(Mode::Menu, "page pad " + std::to_string(p + 1), [p](Harness& h) { h.tap(pad(0, p)); });
    return out;
}

// ---- the sweep ----

struct Target {
    std::string name;
    Control c;
    step::Trig trig;
    std::function<void(Harness&)> act;   // the gesture, mod already held
};

std::vector<Target> make_targets() {
    std::vector<Target> t;
    auto btn = [&](const std::string& n, Control c) {
        t.push_back({n, c, step::Trig::Press, [c](Harness& h) { h.press(c); h.release(c); }});
    };
    for (int i = 0; i < 64; ++i) {
        char n[16];
        std::snprintf(n, sizeof n, "PAD%d", i + 1);
        btn(n, Control(i));
    }
    for (int i = 0; i < 8; ++i) {
        char n[24];
        std::snprintf(n, sizeof n, "LAUNCH%d", i + 1);
        btn(n, launch(i));
        std::snprintf(n, sizeof n, "TRACK%d", i + 1);
        btn(n, track_sel(i));
        std::snprintf(n, sizeof n, "ASSIGNROW%d", i + 1);
        btn(n, track_assign(i));
    }
    const std::pair<const char*, Control> buttons[] = {
        {"NAVIGATE", Control::Navigate}, {"KNOBS", Control::Knobs}, {"MENU", Control::Menu}, {"MATRIX", Control::Matrix},
        {"NOTE", Control::Note}, {"MASTER", Control::Master}, {"CLIP", Control::Clip}, {"MIXER", Control::Mixer},
        {"STEPSEQ", Control::StepSeq}, {"ARP", Control::Arp}, {"UNDO", Control::Undo}, {"EDIT", Control::Edit},
        {"TAPTEMPO", Control::TapTempo}, {"PLAY", Control::Play}, {"STOP", Control::Stop}, {"REC", Control::Rec},
        {"STOPALL", Control::StopAll}, {"MUTE", Control::Mute}, {"SOLO", Control::Solo}, {"RECARM", Control::RecArm},
        {"CLIPSTOP", Control::ClipStop}, {"JOGPUSH", Control::JogPush}, {"UP", Control::Up}, {"DOWN", Control::Down},
        {"LEFT", Control::Left}, {"RIGHT", Control::Right}, {"LOAD", Control::Load}, {"SAVE", Control::Save},
        {"LAUNCHMODE", Control::LaunchMode}, {"ASSIGNA", Control::AssignA}, {"ASSIGNB", Control::AssignB},
        {"MINUS", Control::Minus}, {"PLUS", Control::Plus}};
    for (const auto& b : buttons) btn(b.first, b.second);
    for (int i = 0; i < 8; ++i) {
        char n[24];
        const Control q = qlink(i);
        std::snprintf(n, sizeof n, "Q%d touch", i + 1);
        t.push_back({n, q, step::Trig::Touch, [q](Harness& h) { h.ev(q, EventKind::Touch); h.ev(q, EventKind::Untouch); }});
        std::snprintf(n, sizeof n, "Q%d turn", i + 1);
        t.push_back({n, q, step::Trig::Turn, [q](Harness& h) {
                         h.ev(q, EventKind::Touch);
                         h.ev(q, EventKind::Turn, 3);
                         h.ev(q, EventKind::Untouch);
                     }});
    }
    t.push_back({"JOG turn", Control::Jog, step::Trig::Turn, [](Harness& h) { h.ev(Control::Jog, EventKind::Turn, 1); h.idle(); }});
    t.push_back({"CROSSFADER", Control::Crossfader, step::Trig::Position, [](Harness& h) {
                     h.ev(Control::Crossfader, EventKind::Position, 100);
                     h.idle();
                 }});
    return t;
}

struct Mod {
    const char* name;
    Control c;
    step::Mod m;
};
constexpr Mod kMods[] = {{"", Control::kControlCount, step::Mod::None}, {"SHIFT", Control::Shift, step::Mod::Shift},
                         {"DELETE", Control::Delete, step::Mod::Delete}, {"COPY", Control::Copy, step::Mod::Copy},
                         {"SELECT", Control::Select, step::Mod::Select}, {"EDIT", Control::Edit, step::Mod::Edit}};

// Runs one gesture in a child and returns the two snapshots (mod still held, all let go).
struct Result {
    Hashes held, free_;
};

Result run_child(Harness& h, const Mod& md, const Target* tg) {
    int fd[2];
    if (pipe(fd) != 0) std::abort();
    const pid_t pid = fork();
    if (pid == 0) {
        close(fd[0]);
        Result r;
        const bool has_mod = md.c != Control::kControlCount;
        if (has_mod) h.press(md.c); else h.idle();
        if (tg) tg->act(h);
        else { h.idle(); h.idle(); }
        r.held = h.snapshot();
        if (has_mod) h.release(md.c); else h.idle();
        h.wait_ms(300);
        r.free_ = h.snapshot();
        if (write(fd[1], &r, sizeof r) != ssize_t(sizeof r)) _exit(2);
        _exit(0);
    }
    close(fd[1]);
    Result r{};
    ssize_t n = read(fd[0], &r, sizeof r);
    close(fd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    if (n != ssize_t(sizeof r)) std::fprintf(stderr, "child failed\n");
    return r;
}

struct Finding {
    std::string state, mod, target;
    bool bound;
    bool noop;
    step::Act act;
};

bool is_bound(const step::Binding*& found, Mode m, const Mod& md, const Target& tg) {
    const step::Mod mods[2] = {md.m, step::Mod::None};
    found = step::lookup(tg.c, tg.trig, m, mods, md.m == step::Mod::None ? 1 : 2);
    return found != nullptr;
}

std::vector<Finding> sweep(const State& s, const std::vector<Target>& targets) {
    std::vector<Finding> out;
    Harness h;
    s.setup(h);
    for (const Mod& md : kMods) {
        const Result base = run_child(h, md, nullptr);
        for (const Target& tg : targets) {
            if (md.c == tg.c) continue;
            const Result r = run_child(h, md, &tg);
            Finding f;
            f.state = s.name;
            f.mod = md.name;
            f.target = tg.name;
            const step::Binding* b = nullptr;
            f.bound = is_bound(b, h.core->map().mode(), md, tg);
            f.act = b ? b->act : step::Act::None;
            f.noop = r.held == base.held && r.free_ == base.free_;
            out.push_back(f);
        }
    }
    delete h.core;
    delete h.v;
    delete h.e;
    return out;
}

// ---- knob target vs what a Q-Link turn does ----

struct Turned {
    uint32_t classes = 0;
    bool have = false;
    Command first{};
};

// One Q-Link turned in a session already in its state: what it sent. (No fork: the Force's test run is
// qemu-user. A turn changes no page, so the probes of one state can follow each other.)
Turned turn_probe(Harness& h, int k) {
    h.classes = 0;
    h.have_first = false;
    h.ncmds = 0;
    h.ev(qlink(k), EventKind::Touch);
    h.ev(qlink(k), EventKind::Turn, 2);
    h.ev(qlink(k), EventKind::Untouch);
    Turned q;
    q.classes = h.classes;
    q.have = h.have_first;
    q.first = h.first;
    return q;
}

// What the screen says the Q-Links do (ui::knob_target from the SurfaceView alone) against what a turn of each
// Q-Link sends: the class (track parameter, mixer value, master knob), and the address (the bank on the track
// page, the track and the page on the mixer).
int check_knob_targets(const std::vector<State>& states, bool verbose) {
    int bad = 0;
    constexpr int kProbe[] = {0, 3, 7};   // Q1, Q4, Q8: the address checks do not depend on which knob
    for (const State& s : states) {
        if (!shard_take()) continue;
        Harness h;
        s.setup(h);
        h.snapshot();
        const SurfaceView sv = h.core->surface_view();
        for (int k : kProbe) {
            const Turned r = turn_probe(h, k);
            const ui::KnobTarget kt = ui::knob_target(sv);
            const bool knobs_held = sv.knobs_held != 0;   // a touch then picks the bank: its own address
            const bool track = r.classes & (1u << kTrackParam), mixer = r.classes & (1u << kMixer),
                       master = r.classes & (1u << kMaster);
            bool ok = true;
            const char* why = "";
            switch (kt) {
            case ui::KnobTarget::TrackParams: case ui::KnobTarget::StepLocks: case ui::KnobTarget::SceneEdit:
                ok = !mixer && !master;
                if (ok && r.have && r.first.type == Cmd::NudgeParam && sv.qlink_bank < 4 && !knobs_held && r.first.param != sv.qlink_bank * 8 + k) {
                    ok = false;
                    why = " (wrong bank)";
                }
                break;
            case ui::KnobTarget::Mixer:
                ok = !track && !master;
                if (ok && r.have && sv.mixer_page < 6 && !knobs_held) {
                    const Cmd want[] = {Cmd::NudgeLevel, Cmd::NudgePan, Cmd::NudgeSend, Cmd::NudgeSend, Cmd::NudgeSend, Cmd::FxSet};   // SEND D is an effect field
                    if (r.first.type != want[sv.mixer_page] || r.first.track != sv.track_bank * 8 + k) {
                        ok = false;
                        why = " (wrong mixer page or track)";
                    }
                }
                break;
            case ui::KnobTarget::Master: ok = !track && !mixer; break;
            case ui::KnobTarget::FxSlot: ok = !track && !mixer; break;   // a STOCK return's TIME / FDBK are MASTER's DLY knobs
            default: ok = !track && !mixer && !master; break;   // a page of its own: no track / mixer / master move
            }
            if (!ok) {
                ++bad;
                std::fprintf(stderr, "knob/screen mismatch: %s: Q%d turn moves %s%s%s%s, the screen shows target %d (knob_page %d)\n",
                             s.name.c_str(), k + 1, track ? "track " : "", mixer ? "mixer " : "", master ? "master " : "", why,
                             int(kt), int(sv.knob_page));
            } else if (verbose) {
                std::printf("ok %s Q%d target %d\n", s.name.c_str(), k + 1, int(kt));
            }
        }
        delete h.core;
        delete h.v;
        delete h.e;
    }
    return bad;
}

}  // namespace

int main(int argc, char** argv) {
    bool do_sweep = false, all = false, primary = false;
    std::string filter;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--primary")) { primary = true; do_sweep = true; }
        else if (!std::strcmp(argv[i], "--sweep")) do_sweep = true;
        else if (!std::strcmp(argv[i], "--all")) { do_sweep = true; all = true; }
        else filter = argv[i];
    }
    const std::vector<State> states = make_states();
    if (do_sweep) {
        const std::vector<Target> targets = make_targets();
        for (const State& s : states) {
            if (primary && s.name != mode_name(s.mode)) continue;
            if (!filter.empty() && s.name.compare(0, filter.size(), filter) != 0) continue;
            if (primary) std::printf("MODE %s, %zu controls, six modifier states\n", s.name.c_str(), targets.size());
            for (const Finding& f : sweep(s, targets))
                if (f.noop && (f.bound || all))
                    std::printf("%s | %s%s%s | %s act=%d\n", f.state.c_str(), f.mod.c_str(), f.mod.empty() ? "" : "+",
                                f.target.c_str(), f.bound ? "BOUND" : "unbound", int(f.act));
        }
        return 0;
    }
    int bad = 0;
    std::vector<State> sub;
    for (const State& s : states)
        if (filter.empty() || s.name.compare(0, filter.size(), filter) == 0) sub.push_back(s);
    bad += check_knob_targets(sub, false);
    std::printf("test_surface_audit: %s (%d knob/screen mismatches over %zu states)\n", bad ? "FAILED" : "ok", bad, sub.size());
    return bad ? 1 : 0;
}
