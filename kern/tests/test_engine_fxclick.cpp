// Clicks when an effect slot is switched while a note holds (docs/concept/25-effects.md). A dark held
// bass (CUTOFF ~150 Hz, the method of test_engine_clicks.cpp), one Cmd::FxSet / Cmd::FxPreset at a
// block boundary, and the peak above 5 kHz in the 12 ms after it against the steadier side, floored
// 60 dB under the signal. A smooth change leaves the splatter within a few dB of what the effect makes
// of the note anyway; a cut wet, or a stage switched in at full level, shows as a spike far over both.
//
// KERN_FXCLICK_ALL=1 prints every case, not only the ones over the limit.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "core/fx_presets.hpp"
#include "core/params.hpp"
#include "core/settings.hpp"
#include "machines/fx.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

constexpr int kBlk = Engine::kBlock;
constexpr int kFrames = 1378 * kBlk;   // 2 s
float g_out[2 * kFrames];

double db(double x) { return 20.0 * std::log10(x + 1e-12); }

float hf_peak(const float* x, int from, int to, int stride) {
    const double w0 = 2.0 * 3.14159265358979 * 5000.0 / 44100.0, alpha = std::sin(w0) / (2.0 * 0.7071);
    const double c = std::cos(w0), a0 = 1.0 + alpha;
    const double b0 = (1.0 + c) / 2.0 / a0, b1 = -(1.0 + c) / a0, b2 = b0, a1 = -2.0 * c / a0, a2 = (1.0 - alpha) / a0;
    double z[2][2] = {{0, 0}, {0, 0}};
    float m = 0.0f;
    const int start = from - 2048 < 0 ? 0 : from - 2048;
    for (int i = start; i < to; i++) {
        double v = x[i * stride];
        for (int s = 0; s < 2; s++) {
            const double y = b0 * v + z[s][0];
            z[s][0] = b1 * v - a1 * y + z[s][1];
            z[s][1] = b2 * v - a2 * y;
            v = y;
        }
        if (i >= from) m = std::fabs(float(v)) > m ? std::fabs(float(v)) : m;
    }
    return m;
}

// dB over the steadier side of the HF peak in the 12 ms from `at` (both channels, the worse).
float splatter(const float* x, int at) {
    float worst = -200.0f;
    for (int ch = 0; ch < 2; ch++) {
        const float* y = x + ch;
        const float before = hf_peak(y, at - 4000, at - 8, 2);
        const float after = hf_peak(y, at + 2048, at + 6000, 2);
        const float jump = hf_peak(y, at - 8, at + 512, 2);
        float level = 0.0f;
        for (int i = at - 4000; i < at + 6000; i++) level = std::fmax(level, std::fabs(y[2 * i]));
        const float floor = std::fmax(std::fmax(before, after), 1e-3f * level);
        worst = std::fmax(worst, float(db(jump) - db(floor + 1e-9f)));
    }
    return worst;
}

using Setup = std::function<void(Engine&)>;

Command set_param(int t, int param, float v) { return cmd(Cmd::SetParam, t, 0, param, 0, 0, v); }
Command fx(int target, int field, int a, int b = 0) { return cmd(Cmd::FxSet, kFBass, field, target, a, b); }

// A held dark bass on the factory's bass track, sent to A, B, C and D so every slot hears it.
void held(Engine& e) {
    const int t = kFBass;
    // A preset on a track that is not playing its pattern plays a note (SN14b): the transport is stopped
    // here and the held note is the test's signal, so the audition is off (a new note would be the click).
    e.command(settings::command(settings::kAudition, 0));
    e.command(set_param(t, 13, 1.0f));   // SUSTAIN
    e.command(set_param(t, 4, 0.25f));   // CUTOFF ~150 Hz: little above 5 kHz, so a click stands out
    e.command(set_param(t, 5, 0.0f));    // RESO
    e.command(set_param(t, 6, 0.0f));    // ENV AMT
    e.command(set_param(t, 10, 0.0f));   // DRIVE
    e.command(set_param(t, kPDelay, 0.6f));
    e.command(set_param(t, kPReverb, 0.6f));
    e.command(set_param(t, kPChorus, 0.6f));
    e.command(fx(kFxTgtSendD, 0, 80));
    e.command(cmd(Cmd::NoteOn, t, 0, 0, 36, 100));
}

float measure(const Setup& setup, const Setup& act) {
    Engine* e = make_engine();
    held(*e);
    if (setup) setup(*e);
    const int at = (22050 / kBlk) * kBlk;
    for (int f = 0; f < kFrames; f += kBlk) {
        if (f == at) act(*e);
        e->render(g_out + 2 * f, kBlk);
    }
    const float s = splatter(g_out, at);
    if (const char* dump = std::getenv("KERN_FXCLICK_DUMP")) {   // the last render, for a look
        if (FILE* f = std::fopen(dump, "wb")) {
            std::fwrite(g_out + 2 * (at - 2048), sizeof(float), size_t(2 * 8192), f);
            std::fclose(f);
        }
    }
    delete e;
    return s;
}

constexpr float kLimit = 15.0f;   // dB of splatter a switch may make (the clean cases reach 12: the master chain's own HF)
int g_over = 0;

void check(const char* name, float rel, float limit = kLimit) {
    const bool bad = rel > limit;
    if (bad) g_over++;
    CHECK(!bad);
    if (bad || std::getenv("KERN_FXCLICK_ALL")) std::printf("  %-5s %-44s %+6.1f dB\n", bad ? "OVER" : "ok", name, rel);
}

struct Where { const char* name; int target; uint8_t where; };
const Where kWhere[] = {
    {"insert 1", kFxTgtInsert1, mach::kFxInsert}, {"master 1", kFxTgtMaster1, mach::kFxMaster},
    {"return A", kFxTgtReturnA, mach::kFxReturn}, {"return B", kFxTgtReturnB, mach::kFxReturn},
    {"return C", kFxTgtReturnC, mach::kFxReturn}, {"return D", kFxTgtReturnD, mach::kFxReturn},
};
constexpr int kTypeField = int(mach::FxField::type), kBypassField = int(mach::FxField::bypass);

// Each type on each slot it fits: OFF to it, it to OFF, it bypassed and let in again.
void switches() {
    for (const Where& w : kWhere) {
        for (int t = 1; t < mach::kFxTypes; t++) {
            if (!(mach::fx_desc(uint8_t(t)).where & w.where)) continue;
            const char* tn = mach::fx_desc(uint8_t(t)).name;
            char name[96];
            const Setup on = [&](Engine& e) { e.command(fx(w.target, kTypeField, t)); };
            std::snprintf(name, sizeof name, "%s: OFF -> %s", w.name, tn);
            check(name, measure(nullptr, on));
            std::snprintf(name, sizeof name, "%s: %s -> OFF", w.name, tn);
            check(name, measure(on, [&](Engine& e) { e.command(fx(w.target, kTypeField, 0)); }));
            std::snprintf(name, sizeof name, "%s: %s bypass", w.name, tn);
            check(name, measure(on, [&](Engine& e) { e.command(fx(w.target, kBypassField, 1)); }));
            if (mach::fx_has_hold(mach::FxType(t))) {
                std::snprintf(name, sizeof name, "%s: %s freeze", w.name, tn);
                check(name, measure(on, [&](Engine& e) {
                    e.command(fx(w.target, int(mach::FxField::p0) + 4, 127));
                }));
            }
        }
    }
}

// RETURN A-C with no type are the stock effects; bypassing one stops its feed, and letting it in starts it.
void stock_returns() {
    const Where* returns[] = {&kWhere[2], &kWhere[3], &kWhere[4]};
    for (const Where* w : returns) {
        char name[96];
        std::snprintf(name, sizeof name, "%s: STOCK bypass", w->name);
        check(name, measure(nullptr, [&](Engine& e) { e.command(fx(w->target, kBypassField, 1)); }));
        std::snprintf(name, sizeof name, "%s: STOCK bypass off", w->name);
        check(name, measure([&](Engine& e) { e.command(fx(w->target, kBypassField, 1)); },
                            [&](Engine& e) { e.command(fx(w->target, kBypassField, 0)); }));
    }
}

// One type to another on a running slot (the Q-Link's TYPE turned): a ring through the types.
void type_to_type() {
    for (const Where* w : {&kWhere[0], &kWhere[1], &kWhere[3]}) {
        int prev = 0;
        for (int t = 1; t < mach::kFxTypes; t++) {
            if (!(mach::fx_desc(uint8_t(t)).where & w->where)) continue;
            if (prev != 0) {
                char name[96];
                std::snprintf(name, sizeof name, "%s: %s -> %s", w->name, mach::fx_desc(uint8_t(prev)).name,
                              mach::fx_desc(uint8_t(t)).name);
                const int from = prev;
                check(name, measure([&](Engine& e) { e.command(fx(w->target, kTypeField, from)); },
                                    [&](Engine& e) { e.command(fx(w->target, kTypeField, t)); }));
            }
            prev = t;
        }
    }
}

// Every factory preset of every type into a running slot of that type: all the parameter bytes jump at once.
void presets() {
    for (const Where* w : {&kWhere[0], &kWhere[1], &kWhere[3]}) {
        for (int t = 1; t < mach::kFxTypes; t++) {
            if (!(mach::fx_desc(uint8_t(t)).where & w->where)) continue;
            const int n = fx_preset_count(mach::FxType(t));
            for (int i = 1; i < n; i++) {
                char name[96];
                std::snprintf(name, sizeof name, "%s: %s preset %d", w->name, mach::fx_desc(uint8_t(t)).name, i);
                check(name, measure([&](Engine& e) { e.command(fx(w->target, kTypeField, t)); },
                                    [&](Engine& e) { e.command(cmd(Cmd::FxPreset, kFBass, 0, w->target, i)); }));
            }
        }
    }
}

}  // namespace

int main() {
    if (const char* one = std::getenv("KERN_FXCLICK_ONE")) {   // one preset on insert 1, "TYPE index", for a look
        int type = 0, index = 0;
        std::sscanf(one, "%d %d", &type, &index);
        const Setup on = [=](Engine& e) { e.command(fx(kFxTgtInsert1, kTypeField, type)); };
        std::printf("%+.1f dB\n", measure(on, [=](Engine& e) { e.command(cmd(Cmd::FxPreset, kFBass, 0, kFxTgtInsert1, index)); }));
        return 0;
    }
    stock_returns();
    switches();
    type_to_type();
    presets();
    std::printf("test_engine_fxclick: %d of %d cases over %.0f dB\n", g_over, g_checks, kLimit);
    return finish("test_engine_fxclick");
}
