// Effects on the panel, the engine's side (docs/concept/25-effects.md §5, FX4): Cmd::FxSet b = 2 is
// a Q-Link's turn (a knob by its size, a choice a step a detent, SEND D); NudgeSend a = 2 is SEND C;
// the view lays the panel's eight slots out as ipc/fx_panel.hpp says (STOCK returns reach MASTER's
// delay and reverb knobs), names MASTER 2's shortcuts after a type on return A / B, and carries the
// picker's catalogue; the delay freeze holds a SPACE and a delay on return A; the stock delay and
// chorus (stockfx.hpp) stay finite and quiet after a panic-free run.
#include <cmath>
#include <cstring>

#include "core/perffx.hpp"
#include "ipc/fx_panel.hpp"
#include "machines/buses.hpp"
#include "machines/stockfx.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;

Command turn(int track, int target, int field, int detents, float size) {
    return cmd(Cmd::FxSet, track, field, target, detents, 2, size);
}

void test_turns() {
    Engine* e = make_engine(true);
    const mach::FxSlot& s = e->project().tracks[0].fx[0];
    e->command(turn(0, kFxTgtInsert1, kFxFieldType, 2, 0.f));   // two types on from OFF: TAPE
    CHECK(s.type == uint8_t(mach::FxType::tape));
    e->command(turn(0, kFxTgtInsert1, kFxFieldType, -1, 0.f));
    CHECK(s.type == uint8_t(mach::FxType::digital));
    const uint8_t tone = s.p[2];   // DIGITAL TONE, a knob: size x 127, at least a count
    e->command(turn(0, kFxTgtInsert1, kFxFieldP0 + 2, 1, 0.f));
    CHECK(s.p[2] == tone + 1);
    e->command(turn(0, kFxTgtInsert1, kFxFieldP0 + 2, 1, 0.1f));
    CHECK(s.p[2] == tone + 1 + 13);
    const uint8_t time = s.p[0];   // TIME, a choice: a division a detent
    e->command(turn(0, kFxTgtInsert1, kFxFieldP0, -1, 0.5f));
    CHECK(mach::delay_division_index(s.p[0]) == mach::delay_division_index(time) - 1);
    e->command(turn(0, kFxTgtInsert1, kFxFieldMix, -1, 0.2f));
    CHECK(s.mix == mach::fx_desc(mach::FxType::digital).mix_def - 25);
    e->command(turn(0, kFxTgtInsert1, kFxFieldBypass, 1, 0.f));
    CHECK(s.bypass == 1);
    // RETURN A from STOCK, its FEED; SEND D by a turn.
    e->command(turn(0, kFxTgtReturnA, kFxFieldFeed, 1, 0.25f));
    CHECK(e->project().fx_return[0].feed == 32 && e->project().fx_return[0].type == 0);
    e->command(turn(3, kFxTgtSendD, 0, 1, 0.05f));
    CHECK(e->project().tracks[3].send_d == 6);
    e->command(turn(3, kFxTgtSendD, 0, -1, 0.f));
    CHECK(e->project().tracks[3].send_d == 5);
    // SEND C: the chorus send, as A and B.
    e->command(cmd(Cmd::NudgeSend, 2, 0, 0, 2, 0, 0.5f));
    e->build_view(*g_view);
    CHECK(g_view->send_cd[0][2] >= 63);
    CHECK(g_view->send_cd[1][3] == 5);
    delete e;
}

void test_view() {
    Engine* e = make_engine(true);
    e->build_view(*g_view);
    const EngineView& v = *g_view;
    // STOCK A: TYPE, MASTER's DLY TIME and FDBK under TIME / FDBK, FEED on Q7, no LEVEL.
    CHECK(v.fx_type[kFxPanelReturnA] == 0);
    CHECK(std::strcmp(v.fx_knob[kFxPanelReturnA][0].text, "STOCK") == 0);
    CHECK(std::strcmp(v.fx_knob[kFxPanelReturnA][1].name, "TIME") == 0);
    CHECK(std::strcmp(v.fx_knob[kFxPanelReturnA][1].text, v.master[kMDelayTime].text) == 0);
    CHECK(std::strcmp(v.fx_knob[kFxPanelReturnA][6].name, "FEED") == 0);
    CHECK(v.fx_knob[kFxPanelReturnA][7].name[0] == 0);
    CHECK(std::strcmp(v.fx_knob[kFxPanelReturnA + 1][3].name, "TONE") == 0);   // STOCK B: REV TONE on Q4
    CHECK(v.fx_knob[kFxPanelReturnA + 2][1].name[0] == 0);                      // STOCK C: TYPE and FEED
    // OFF: TYPE alone.
    CHECK(std::strcmp(v.fx_knob[0][0].text, "OFF") == 0 && v.fx_knob[0][1].name[0] == 0);
    // A PLATE on B: its knobs, LEVEL on Q8, FEED on Q7 (Q2-Q6 its first five); the shortcuts follow it.
    e->command(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtReturnB, int(mach::FxType::plate), 0));
    e->command(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtInsert2, int(mach::FxType::eq), 0));
    e->build_view(*g_view);
    const int b = kFxPanelReturnA + 1;
    CHECK(v.fx_type[b] == uint8_t(mach::FxType::plate));
    CHECK(std::strcmp(v.fx_knob[b][0].text, "PLATE") == 0);
    CHECK(std::strcmp(v.fx_knob[b][1].name, "DECAY") == 0);
    CHECK(std::strcmp(v.fx_knob[b][5].name, "DIFF") == 0);
    CHECK(std::strcmp(v.fx_knob[b][6].name, "FEED") == 0);
    CHECK(std::strcmp(v.fx_knob[b][7].name, "LEVEL") == 0);
    CHECK(std::strcmp(v.master[kMReverbSize].name, "DECAY") == 0);
    CHECK(std::strcmp(v.master[kMReverbTone].name, "TONE") == 0);
    CHECK(std::strcmp(v.fx_knob[1][1].name, "LOW") == 0 && v.fx_knob[1][1].bipolar == 1);   // EQ on INSERT 2
    CHECK(std::strcmp(v.fx_knob[1][1].text, "0.0dB") == 0);
    CHECK(std::strcmp(v.fx_knob[1][7].name, "MIX") == 0);
    // The catalogue.
    CHECK(v.fx_types == mach::kFxTypes);
    CHECK(v.fx_type_cat[int(mach::FxType::tape)] == 0 && v.fx_type_cat[int(mach::FxType::plate)] == 1);
    CHECK(v.fx_type_cat[int(mach::FxType::comp)] == 5 && v.fx_type_cat[0] == kFxNoCategory);
    CHECK(std::strcmp(v.fx_type_name[int(mach::FxType::ensemble)], "ENSEMBLE") == 0);
    CHECK((v.fx_type_where[int(mach::FxType::space)] & mach::kFxInsert) == 0);
    delete e;
}

void test_freeze(mach::FxType type) {
    Engine* e = make_engine(true);
    e->command(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtReturnD, int(type), 0));
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 50);
    CHECK(e->mixer().return_d().on() && !e->mixer().return_d().engine()->holds());
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::echo_freeze), 127));
    run_blocks(*e, 600);   // the effect glides in
    CHECK(e->mixer().return_d().engine()->holds());
    CHECK(e->project().fx_return[3].p[type == mach::FxType::space ? 5 : 4] == 0);
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, 0, 0));
    run_blocks(*e, 600);
    CHECK(!e->mixer().return_d().engine()->holds());
    delete e;
}

// The stock delay and chorus on their own: a click comes back at the time, the loop decays, the
// chorus is about as loud as its input, nothing turns to NaN at full feedback.
void test_stock_dsp() {
    constexpr float kRate = 44100.0f;
    constexpr int n = 64;
    mach::StockDelay d;
    d.init(2.0f, kRate);
    d.set(0.1f, 0.95f, 1.0f, false);
    d.state_.current = d.state_.target;
    float in[n] = {}, zero[n] = {}, ol[n], orr[n];
    in[0] = 1.0f;
    int first = -1;
    float peak_late = 0.0f;
    for (int blk = 0; blk < 2000; blk++) {
        std::memset(ol, 0, sizeof ol);
        std::memset(orr, 0, sizeof orr);
        d.process(blk == 0 ? in : zero, blk == 0 ? in : zero, ol, orr, n, 1.0f);
        for (int i = 0; i < n; i++) {
            if (first < 0 && std::fabs(ol[i]) > 0.3f) first = blk * n + i;
            if (blk > 1500) peak_late = std::fmax(peak_late, std::fabs(ol[i]));
            CHECK(std::isfinite(ol[i]) && std::isfinite(orr[i]));
        }
    }
    CHECK(first >= 4408 && first <= 4412);   // 100 ms
    CHECK(peak_late < 0.05f);                 // the low cut and TONE take it down
    // A hot loop: the soft clip keeps it bounded.
    float hot[n];
    for (int i = 0; i < n; i++) hot[i] = 0.9f * std::sin(float(i) * 0.3f);
    float worst = 0.0f;
    for (int blk = 0; blk < 3000; blk++) {
        std::memset(ol, 0, sizeof ol);
        std::memset(orr, 0, sizeof orr);
        d.process(hot, hot, ol, orr, n, 1.0f);
        for (int i = 0; i < n; i++) worst = std::fmax(worst, std::fabs(ol[i]));
    }
    CHECK(worst < 3.0f);
    mach::StockChorus c;
    c.init(kRate);
    c.set(0.5f, 0.55f);
    double ein = 0.0, eout = 0.0;
    for (int blk = 0; blk < 4000; blk++) {
        float x[n];
        for (int i = 0; i < n; i++) x[i] = std::sin(float(blk * n + i) * 0.0627f);   // 440 Hz
        std::memset(ol, 0, sizeof ol);
        std::memset(orr, 0, sizeof orr);
        c.process(x, x, ol, orr, n, 1.0f);
        if (blk < 100) continue;
        for (int i = 0; i < n; i++) {
            ein += double(x[i]) * x[i];
            eout += 0.5 * (double(ol[i]) * ol[i] + double(orr[i]) * orr[i]);
        }
    }
    const double db = 10.0 * std::log10(eout / ein);
    std::printf("  stock chorus level against its input: %.2f dB\n", db);
    CHECK(db > -3.0 && db < 3.0);
}

}  // namespace

int main() {
    test_turns();
    test_view();
    for (auto type : {mach::FxType::space, mach::FxType::huge, mach::FxType::shimmer, mach::FxType::night})
        test_freeze(type);
    test_stock_dsp();
    return finish("test_engine_fxpanel");
}
