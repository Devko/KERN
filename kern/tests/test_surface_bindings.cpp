// Host test: the STEP control map table passes the 08 §9 checks (every performance action has a
// binding the Force can send, no conflicts per mode, globals not overridden), and prints the control
// reference generated from the table.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "personalities/step/bindings.hpp"
#include "personalities/step/open_map.hpp"
#include "surface/force_protocol.hpp"

using namespace kern;
using namespace kern::step;

namespace {

int g_fail = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

Act act_of(Control c, Mode m, Mod mod, Trig t = Trig::Press) {
    const Mod mods[2] = {mod, Mod::None};
    const Binding* b = lookup(c, t, m, mods, mod == Mod::None ? 1 : 2);
    return b && b->mod == mod ? b->act : Act::None;
}

// The printed-labels rule (ADR-0010 rule 2, 08 §4): the panel's labels and the Force guide's
// SHIFT functions, on the controls M1 found [V:S18].
void test_printed_labels() {
    for (int m = 0; m <= int(Mode::Navigate); ++m) {
        const Mode md = Mode(m);
        CHECK(act_of(track_sel(0), md, Mod::Shift) == Act::LaunchQuantize);   // [A63]
        CHECK(act_of(track_sel(7), md, Mod::Shift) == Act::LaunchQuantize);
        CHECK(act_of(track_sel(2), md, Mod::Edit) == Act::TrackSettings);
        CHECK(act_of(track_sel(2), md, Mod::None) == Act::TrackSelect);
        CHECK(act_of(Control::Navigate, md, Mod::Shift) == Act::ModeXyFx);   // [A61]
        CHECK(act_of(Control::Master, md, Mod::Shift) == Act::ResampleSettings);   // SHIFT + mode = settings (SM2)
        CHECK(act_of(Control::Mute, md, Mod::Shift) == Act::None);
        CHECK(act_of(track_assign(0), md, Mod::Shift) == Act::None);        // Oct- / Oct+ [A63]: unbound
        CHECK(act_of(Control::StopAll, md, Mod::None) == Act::StopAll);
        CHECK(act_of(Control::StopAll, md, Mod::Shift) == Act::Panic);       // LV33: panic, playing on
        CHECK(act_of(Control::Stop, md, Mod::Shift) == Act::StopReset);
        CHECK(act_of(Control::TapTempo, md, Mod::Shift) == Act::ClickSettings);
        CHECK(act_of(Control::Rec, md, Mod::Shift) == Act::CountIn);
        CHECK(act_of(Control::Arp, md, Mod::Shift) == Act::ArpSettings);
        CHECK(act_of(Control::Note, md, Mod::Shift) == Act::NoteSettings);
        CHECK(act_of(Control::StepSeq, md, Mod::Shift) == Act::StepSettings);
        CHECK(act_of(Control::Clip, md, Mod::Shift) == Act::TrackSettings);
        CHECK(act_of(Control::LaunchMode, md, Mod::None) == (open::kLaunchIsClip ? Act::ModeClip : Act::None));   // [A62]
        CHECK(act_of(launch(3), md, Mod::Edit) == Act::SceneCapture);
        CHECK(act_of(launch(3), md, Mod::Shift) == Act::None);
        CHECK(act_of(qlink(2), md, Mod::HoldKnobs, Trig::Touch) == Act::KnobsPick);
        CHECK(act_of(Control::Knobs, md, Mod::Shift) == Act::MacroLearn);   // Q-Link assignment: a PERFORM macro
        CHECK(act_of(Control::Menu, md, Mod::Shift) == Act::SetListNext);   // LV23: the set list's next song
        CHECK(act_of(Control::Menu, md, Mod::None) == Act::ModeMenu);
        // ASSIGN A / B as the scene buttons [A62]: SHIFT is LAUNCH 4 / 5's (a tap recalls now), not the
        // Force's "clear the side" (the owner, 2026-12-13); DELETE + ASSIGN clears.
        const Act assign_shift = Act::None;   // no SHIFT layer: the plain scene binding takes it
        CHECK(act_of(Control::AssignA, md, Mod::Shift) == assign_shift);
        CHECK(act_of(Control::AssignB, md, Mod::Shift) == assign_shift);
        CHECK(act_of(Control::AssignB, md, Mod::Delete) == (open::kAssignAreScenes ? Act::SceneClear : Act::None));
        CHECK(act_of(Control::AssignA, md, Mod::None) == (open::kAssignAreScenes ? Act::Scene : Act::None));
        // [A62] - / +: the selected track's presets (13 §5) while kBindMinusPlus is on
        CHECK(act_of(Control::Minus, md, Mod::None) == (open::kBindMinusPlus ? Act::PresetStep : Act::None));
        CHECK(act_of(Control::Plus, md, Mod::Shift) == (open::kBindMinusPlus ? Act::PresetStep : Act::None));
        // The preset browser: SHIFT + LOAD opens it; browsing, the jog loads and a mode button cancels.
        CHECK(act_of(Control::Load, md, Mod::Shift) == Act::PresetBrowse);
        CHECK(act_of(Control::Load, md, Mod::None) == Act::ModeMenu);
        CHECK(act_of(Control::Jog, md, Mod::Browse, Trig::Turn) == Act::PresetJog);
        CHECK(act_of(Control::Mixer, md, Mod::Browse) == Act::PresetCancel);
        CHECK(act_of(Control::Save, md, Mod::Browse) == Act::PresetSave);
    }
    CHECK(act_of(launch(0), Mode::Navigate, Mod::None) == Act::ChainToggle);
    // No binding at all on buttons the Force does not have [V:S18].
    int n = 0;
    const Binding* b = bindings(n);
    for (int i = 0; i < n; ++i)
        for (Control gone : {Control::Metronome, Control::Overdub, Control::XyFx})
            CHECK(!(uint16_t(b[i].first) <= uint16_t(gone) && uint16_t(gone) <= uint16_t(b[i].last)));
}

}  // namespace

int main() {
    static char report[8192];
    const int problems = check_bindings(report, sizeof report);
    if (problems) {
        std::fprintf(stderr, "control map check: %d problems\n%s", problems, report);
        return 1;
    }
    test_printed_labels();
    if (g_fail) return 1;
    // Reference (also what the SHIFT overlay will list): one line per binding.
    int n = 0;
    const Binding* b = bindings(n);
    static const char* const mods[] = {"", "DELETE+", "COPY+", "SELECT+", "hold LAUNCH1+", "hold scene+",
                                       "hold TAP+", "hold NOTE+", "hold step+", "hold track+", "SHIFT+",
                                       "hold ARP+", "hold pattern+", "hold EDIT+", "hold KNOBS+",
                                       "hold REPEAT+", "browsing+", "drums+", "hold MUTATE/GEN+", "hold slot+",
                                       "RESAMPLE page+", "hold effect+", "hold Q1 on FX+", "visualizer+",
                                       "SAMPLE EDIT page+", "GEN panel+"};
    static_assert(sizeof mods / sizeof mods[0] == size_t(Mod::kCount), "one name per Mod");
    // Expand every range and pad column in every advertised mode. A printable
    // first button alone cannot establish that the rest of the gesture works.
    int expanded = 0;
    for (int i = 0; i < n; ++i) {
        const auto& row = b[i];
        const int before = expanded;
        for (Mode mode : {Mode::StepSeq, Mode::Matrix, Mode::Note, Mode::Clip, Mode::XyFx,
                          Mode::Mixer, Mode::Master, Mode::Menu, Mode::Navigate}) {
            if (!(row.modes & mode_bit(mode))) continue;
            for (int j = int(row.first); j <= int(row.last); ++j) {
                const auto ctl = Control(j);
                if (!covers(row, ctl)) continue;
                CHECK(lookup(ctl, row.trig, mode, &row.mod, 1) == &row);
                CHECK(force_reachable(ctl) || ctl == Control::ScreenStep);
                ++expanded;
            }
        }
        CHECK(expanded > before);
    }
    std::printf("expanded %d control, mode and modifier assignments across %d rows\n", expanded, n);
    if (g_fail) return 1;
    int unreachable = 0;
    for (int i = 0; i < n; ++i) {
        const bool reach = force_reachable(b[i].first);
        unreachable += !reach;
        std::printf("%-14s ctl %3d-%3d modes %02X  %-36s%s\n", mods[int(b[i].mod)], int(b[i].first), int(b[i].last),
                    unsigned(b[i].modes), b[i].label, reach ? "" : "  [no Force message yet]");
    }
    std::printf("control map: %d bindings, %d on controls without a known Force message, 0 problems\n", n, unreachable);
    return 0;
}
