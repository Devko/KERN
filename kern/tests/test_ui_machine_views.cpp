// SOUND's right column for GRAIN, FM4 and the WAVE pair (ui/app/machine_views.hpp; 18-grain.md GR3,
// 19-fm4-wave.md FW2): FM4's eight algorithms against the engine's names and carriers (every
// operator placed once, every modulator above what it modulates), GRAIN's SPRAY spans with the
// wrap, SCAN's byte mapping and words, the launch times and the lane, the three windows; the WAVE
// scan's travel per mode and WARP's bend; the knob names the screen matches against the registry's
// texts. Also the fallback machine tables (machines.hpp) against the registry, and the browser
// (browser.hpp) placing the new machines: categories, the SAMPLES level, the tags.
#include <cstring>
#include "core/machines.hpp"
#include "core/params.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/browser.hpp"
#include "ui/app/machine_views.hpp"
#include "ui/app/machines.hpp"

using namespace kern;
using namespace kern::ui;

namespace {

int find(MachineId m, const char* name) {
    for (int p = 0; p < kTrackParams; ++p)
        if (param_def(m, p).name && !std::strcmp(param_def(m, p).name, name)) return p;
    return -1;
}
// The registry's text for index i of a discrete knob.
void text_of(MachineId m, int p, int i, char* out, int n) {
    param_text(m, p, param_value_of_index(param_def(m, p), i), out, n);
}

}  // namespace

int main() {
    // ---------------------------------------------------------------- FM4
    {
        const int pa = find(MachineId::Fm4, "ALGO");
        UCHECK(pa >= 0 && param_def(MachineId::Fm4, pa).steps == mview::kFmAlgos);
        static const int kCarriers[mview::kFmAlgos] = {1, 1, 1, 1, 2, 3, 3, 4};   // 19 §3's table
        for (int a = 0; a < mview::kFmAlgos; ++a) {
            char t[16];
            text_of(MachineId::Fm4, pa, a, t, sizeof t);
            UCHECK(!std::strcmp(t, mview::kFmAlgoNames[a]));
            UCHECK(mview::fm_algo(t, 0.f) == a);   // by the engine's words
            UCHECK(mview::fm_algo("", param_value_of_index(param_def(MachineId::Fm4, pa), a)) == a);   // by the value
            UCHECK(mview::fm_carriers(a) == kCarriers[a]);
            const mview::FmAlgo& g = mview::kFmAlgo[a];
            for (int i = 0; i < mview::kFmOps; ++i) {
                UCHECK(!(g.mods[i] >> i & 1));                                  // no self-modulation but 4's feedback
                UCHECK(mview::fm_is_carrier(a, i) == (g.row[i] == 0));         // carriers on the output rule
                UCHECK(g.x[i] >= 1 && g.x[i] <= 7);
                for (int j = 0; j < mview::kFmOps; ++j) {
                    if (j != i) UCHECK(g.x[i] != g.x[j] || g.row[i] != g.row[j]);   // one place each
                    if (g.mods[i] >> j & 1) UCHECK(g.row[j] == g.row[i] + 1);       // a modulator right above
                }
                // A modulator modulates something; a carrier is heard.
                bool mods_any = false;
                for (int k = 0; k < mview::kFmOps; ++k) mods_any |= (g.mods[k] >> i & 1) != 0;
                UCHECK(mods_any != mview::fm_is_carrier(a, i));
            }
            UCHECK(mview::fm_rows(a) >= 1 && mview::fm_rows(a) <= 4);
            // The ratio labels: never two in one gap between boxes, never one beyond the edge
            // columns' outside on a side with no room (x 1 left is the area's edge: allowed, x 7
            // right holds the feedback loop's side only for operator 4).
            for (int i = 0; i < mview::kFmOps; ++i)
                for (int j = 0; j < mview::kFmOps; ++j) {
                    if (g.row[i] != g.row[j] || g.x[j] != g.x[i] + 2) continue;   // j right beside i
                    UCHECK(!(!mview::fm_label_left(a, i) && mview::fm_label_left(a, j)));
                }
        }
        UCHECK(mview::fm_rows(0) == 4 && mview::fm_rows(7) == 1);
        // The wiring of the engine's run<A> (machines/fm4.cpp): 4>3>2>1 and 3>2+4>1.
        UCHECK(mview::kFmAlgo[0].mods[0] == 0x2 && mview::kFmAlgo[0].mods[1] == 0x4 && mview::kFmAlgo[0].mods[2] == 0x8);
        UCHECK(mview::kFmAlgo[2].mods[0] == (0x2 | 0x8) && mview::kFmAlgo[2].mods[1] == 0x4);
        UCHECK(mview::fm_is_carrier(4, 2) && !mview::fm_is_carrier(4, 1));   // 4>3, 2>1: 1 and 3 heard
        UCHECK(mview::fm_algo("NONSENSE", 0.99f) == 7);
        for (const char* n : {"RATIO A", "RATIO B", "RATIO C", "INDEX", "MOD DECAY", "FEEDBACK", "ATTACK", "DECAY", "SUSTAIN", "RELEASE"})
            UCHECK(find(MachineId::Fm4, n) >= 0);
    }

    // ---------------------------------------------------------------- GRAIN
    {
        mview::Span s[2];
        UCHECK(mview::spray_spans(.5f, 0.f, s) == 0);
        UCHECK(mview::spray_spans(.5f, 1.f, s) == 1 && s[0].lo == 0.f && s[0].hi == 1.f);   // +-1/2: the whole file
        UCHECK(mview::spray_spans(.5f, .5f, s) == 1);
        UNEAR(s[0].lo, .375f, 1e-6);   // half = 0.5 x 0.25
        UNEAR(s[0].hi, .625f, 1e-6);
        UCHECK(mview::spray_spans(.05f, .5f, s) == 2);   // wraps round the start
        UNEAR(s[0].lo, 0.f, 1e-6);
        UNEAR(s[0].hi, .175f, 1e-6);
        UNEAR(s[1].lo, .925f, 1e-6);
        UNEAR(s[1].hi, 1.f, 1e-6);
        UCHECK(mview::spray_spans(.95f, .5f, s) == 2);   // and the end
        UNEAR(s[0].lo, .825f, 1e-6);
        UNEAR(s[1].hi, .075f, 1e-6);
        // SCAN: the byte's mapping, 64 exactly still.
        UNEAR(mview::grain_scan(.5f), 0.f, 1e-6);      // 63.5 rounds to 64
        UNEAR(mview::grain_scan(1.f), 1.f, 1e-6);
        UNEAR(mview::grain_scan(0.f), -1.f, 1e-6);
        UCHECK(mview::grain_scan(.6f) > 0.f && mview::grain_scan(.4f) < 0.f);
        char w[48];
        mview::scan_words(0.f, w, sizeof w);
        UCHECK(!std::strncmp(w, "FREEZE", 6));
        mview::scan_words(.25f, w, sizeof w);
        UCHECK(!std::strcmp(w, "STRETCHED 4.0X"));
        mview::scan_words(-.5f, w, sizeof w);
        UCHECK(!std::strcmp(w, "BACKWARDS, STRETCHED 2.0X"));
        mview::scan_words(1.f, w, sizeof w);
        UCHECK(!std::strcmp(w, "THE FILE'S OWN TIME"));
        // Launches: even without SPRAY, loose with it, never past the lane, held to the array.
        float t[64];
        const int n = mview::grain_starts(20.f, 0.f, .5f, t, 64);
        UCHECK(n == 10);
        for (int i = 1; i < n; ++i) UNEAR(t[i] - t[i - 1], .05f, 1e-5);
        const int nl = mview::grain_starts(20.f, 1.f, .5f, t, 64);
        bool uneven = false;
        for (int i = 1; i < nl; ++i) {
            const float gap = t[i] - t[i - 1];
            UCHECK(gap >= .05f * .5f - 1e-5f && gap <= .05f * 1.5f + 1e-5f);   // +-SPRAY^2 / 2 of the interval
            uneven |= std::fabs(gap - .05f) > 1e-3f;
            UCHECK(t[i] < .5f);
        }
        UCHECK(uneven);
        UCHECK(mview::grain_starts(128.f, 0.f, 2.f, t, 64) == 64);
        UNEAR(mview::overlap(.1f, 20.f), 2.f, 1e-6);
        UCHECK(mview::lane_span(1.f, 128.f) >= 1.f && mview::lane_span(.005f, 1.f) <= 2.f);
        UCHECK(mview::lane_span(.1f, 20.f) >= .3f - 1e-6f);   // six launches
        // Windows: zero at the ends, full in the body, PERC struck early.
        for (int k = 0; k < mview::kGrainWindows; ++k) {
            const auto wk = mview::Window(k);
            UNEAR(mview::window_at(wk, 0.f), 0.f, 1e-6);
            UNEAR(mview::window_at(wk, 1.f), 0.f, 1e-6);
        }
        UNEAR(mview::window_at(mview::Window::Smooth, .5f), 1.f, 1e-5);
        UNEAR(mview::window_at(mview::Window::Flat, .5f), 1.f, 1e-6);
        UNEAR(mview::window_at(mview::Window::Perc, 1.f / 16.f), 1.f, 1e-5);
        UCHECK(mview::window_at(mview::Window::Perc, .2f) > mview::window_at(mview::Window::Perc, .8f));
        // The knobs the column reads, and the discrete knobs' words.
        for (const char* nm : {"POSITION", "SPRAY", "SIZE", "DENSITY", "SCAN", "PITCH RND", "SPREAD", "ATTACK", "RELEASE"})
            UCHECK(find(MachineId::Grain, nm) >= 0);
        const int pw = find(MachineId::Grain, "WINDOW"), pp = find(MachineId::Grain, "PLAY");
        for (int i = 0; i < mview::kGrainWindows; ++i) {
            char tx[16];
            text_of(MachineId::Grain, pw, i, tx, sizeof tx);
            UCHECK(!std::strcmp(tx, mview::kWindowNames[i]));
        }
        for (int i = 0; i < mview::kGrainPlays; ++i) {
            char tx[16];
            text_of(MachineId::Grain, pp, i, tx, sizeof tx);
            UCHECK(!std::strcmp(tx, mview::kPlayNames[i]));
        }
        UCHECK(mview::play_reverse(2) && mview::play_reverse(3) && !mview::play_reverse(1));
        UCHECK(mview::play_hold(1) && mview::play_hold(3) && !mview::play_hold(2));
        // SIZE and DENSITY on their curves: 5 ms .. 1 s, 1 .. 128 a second.
        const ParamDef& sz = param_def(MachineId::Grain, find(MachineId::Grain, "SIZE"));
        UNEAR(mview::curve(sz.lo, sz.oct, 0.f), 5.f, 1e-4);
        UNEAR(mview::curve(sz.lo, sz.oct, 1.f), 1000.f, 1.f);
        const ParamDef& dn = param_def(MachineId::Grain, find(MachineId::Grain, "DENSITY"));
        UNEAR(mview::curve(dn.lo, dn.oct, 1.f), 128.f, 1e-3);
    }

    // ---------------------------------------------------------------- WAVE
    {
        for (MachineId m : {MachineId::Wave, MachineId::WavePoly}) {
            const int ps = find(m, "SCAN");
            UCHECK(ps >= 0 && param_def(m, ps).steps == mview::kScanModes);
            for (int i = 0; i < mview::kScanModes; ++i) {
                char tx[16];
                text_of(m, ps, i, tx, sizeof tx);
                UCHECK(!std::strcmp(tx, mview::kScanNames[i]));
                UCHECK(int(mview::scan_mode(tx, 0.f)) == i);
            }
            for (const char* nm : {"TABLE", "POSITION", "SCAN RATE", "SCAN END", "WARP", "DETUNE", "ATTACK", "DECAY", "SUSTAIN"})
                UCHECK(find(m, nm) >= 0);
            UCHECK(param_def(m, find(m, "TABLE")).steps == mview::kWaveTables);
        }
        using mview::Scan;
        UNEAR(mview::scan_travel(Scan::Off, .3f), 0.f, 1e-6);
        UNEAR(mview::scan_travel(Scan::Fwd, .25f), .25f, 1e-6);
        UNEAR(mview::scan_travel(Scan::Fwd, 1.7f), 1.f, 1e-6);   // one-shot: stays at the end
        UNEAR(mview::scan_travel(Scan::Rev, 1.7f), 0.f, 1e-6);
        UNEAR(mview::scan_travel(Scan::Loop, 1.25f), .25f, 1e-6);
        UNEAR(mview::scan_travel(Scan::LoopRev, .25f), .75f, 1e-6);
        UNEAR(mview::scan_travel(Scan::Ping, .5f), 1.f, 1e-6);
        UNEAR(mview::scan_travel(Scan::Ping, 1.25f), .5f, 1e-6);
        UNEAR(mview::scan_travel(Scan::Ret, 1.25f), 0.f, 1e-6);   // there and back once
        UNEAR(mview::scan_travel(Scan::Sine, .5f), 1.f, 1e-6);
        for (float ph = 0.f; ph < 3.f; ph += .05f)
            for (int i = 0; i < mview::kScanModes; ++i) {
                const float u = mview::scan_travel(Scan(i), ph);
                UCHECK(u >= 0.f && u <= 1.f);
            }
        UNEAR(mview::scan_travel(Scan::Random, .1f), mview::scan_travel(Scan::Random, .9f), 1e-6);   // one frame a cycle
        UNEAR(mview::scan_travel(Scan::Drift, 1.f), mview::scan_travel(Scan::Random, .5f), 1e-5);   // glides into the next
        UNEAR(mview::scan_position(Scan::Fwd, .2f, .8f, .5f), .5f, 1e-6);
        UNEAR(mview::scan_position(Scan::Fwd, .8f, .2f, 1.f), .2f, 1e-6);   // END under POS scans down
        UCHECK(mview::scan_once(Scan::Ret) && !mview::scan_once(Scan::Ping));
        // WARP: none at 0 (the straight line), the knee at 2 % at full; the middle always lands at half.
        UNEAR(mview::warp_phase(0.f, .3f), .3f, 1e-6);
        UNEAR(mview::warp_knee(1.f), .02f, 1e-6);
        UNEAR(mview::warp_phase(1.f, .02f), .5f, 1e-6);
        UNEAR(mview::warp_phase(.5f, 1.f), 1.f, 1e-6);
    }

    // ---------------------------------------------------------------- the fallback tables
    {
        set_machine_catalog(nullptr);
        for (int m = 0; m < kMachineCount; ++m) {
            UCHECK(!std::strcmp(machine_label(m), machine_desc(MachineId(m)).name));
            UCHECK(machine_category(m) == int(machine_desc(MachineId(m)).category));
        }
        UCHECK(!std::strcmp(machine_label(int(MachineId::Grain)), "GRAIN"));
        UCHECK(!std::strcmp(machine_label(int(MachineId::Wave)), "WAVE MONO"));
        UCHECK(!std::strcmp(machine_label(int(MachineId::Fm4)), "FM4"));
        // The browser without a catalogue: GRAIN (and LOOP) get the SAMPLES level, FM4 and WAVE
        // MONO open on SYNTH, WAVE POLY on POLY; every machine is in ALL once.
        UCHECK(mbrowse::takes_samples(int(MachineId::Grain)) && mbrowse::takes_samples(int(MachineId::Loop)));
        UCHECK(!mbrowse::takes_samples(int(MachineId::Fm4)) && !mbrowse::takes_samples(int(MachineId::WavePoly)));
        UCHECK(mbrowse::open_category(int(MachineId::Fm4)) == int(MachineCategory::Synth));
        UCHECK(mbrowse::open_category(int(MachineId::Wave)) == int(MachineCategory::Synth));
        UCHECK(mbrowse::open_category(int(MachineId::WavePoly)) == int(MachineCategory::Poly));
        uint8_t rows[kMaxMachines];
        UCHECK(mbrowse::machines_in(mbrowse::kAll, rows, kMaxMachines) == kMachineCount);
        // With the catalogue: the same, and FM4's tags name it.
        static MachineCatalog cat;
        machine_catalog(cat);
        set_machine_catalog(&cat);
        UCHECK(mbrowse::open_category(int(MachineId::Fm4)) == int(MachineCategory::Synth));
        UCHECK(mbrowse::takes_samples(int(MachineId::Grain)));
        char tags[64];
        mbrowse::tag_line(int(MachineId::Fm4), tags, sizeof tags);
        UCHECK(std::strstr(tags, "FM") == tags);
        set_machine_catalog(nullptr);
    }
    return uitest_result("test_ui_machine_views");
}
