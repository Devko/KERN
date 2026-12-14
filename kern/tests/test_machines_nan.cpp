// A NaN made inside the audio path (review AU-1b): before, the engine's final scrub zeroed the
// output but every filter, delay line and gain glide that had taken the NaN kept it, and the
// master stayed silent until a restart. Now the mixer finds the module (its chains, the drum bus,
// the sends, the master) on the next block, clears it and says which; the engine does the same for
// a machine's voices. Each case: a NaN in, then clean audio is heard again within a few blocks.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

#include "engine/engine.hpp"
#include "machines/buses.hpp"
#include "machines/chain.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::mach;
using namespace kern::test;

namespace {

constexpr int kBlk = Engine::kBlock;
constexpr float kRate = 44100.0f;

bool finite_block(const float* a, int n) {
    for (int i = 0; i < n; i++)
        if (!std::isfinite(a[i])) return false;
    return true;
}

float peak_of(const float* a, int n) {
    float p = 0.0f;
    for (int i = 0; i < n; i++) p = std::fabs(a[i]) > p ? std::fabs(a[i]) : p;
    return p;
}

struct MixRig {
    Mixer* mixer = new Mixer;
    SendSettings sends;
    MasterSettings master;
    TrackParams p{};
    ChainMix mix;
    float out[2 * kBlk];
    long at = 0;
    explicit MixRig(float send_a, float send_b, float chorus, bool long_delay, bool hall) {
        mixer->init(kRate);
        sends.delay_long = long_delay;
        sends.reverb_hall = hall;
        p.v[5] = 64;   // TON flat
        p.v[13] = 64;
        p.v[page_first(Page::fx) + 2] = uint8_t(send_a * 127.0f);
        p.v[page_first(Page::fx) + 3] = uint8_t(send_b * 127.0f);
        mix.chorus = chorus;
    }
    ~MixRig() { delete mixer; }
    // One block of a 220 Hz sine on track 1, with a NaN at frame 10 if asked.
    void block(bool nan = false) {
        mixer->prepare(sends, master);
        mixer->chain(0).prepare(p, mix, true);
        mixer->begin_block(kBlk);
        float* mono = mixer->scratch();
        for (int i = 0; i < kBlk; i++) mono[i] = 0.3f * std::sin(2.0f * 3.14159265f * 220.0f * float(at + i) / kRate);
        if (nan) mono[10] = std::nanf("");
        at += kBlk;
        mixer->add_track(0, mono);
        mixer->finish_block(out, kBlk);
    }
};

// A NaN into track 1 with the given sends: the mixer's output is non-finite for that block (the
// engine's scrub catches it), then the modules it reached are cleared and the sine comes back.
void case_mixer(const char* name, const char* want, float send_a, float send_b, float chorus, bool long_delay, bool hall) {
    MixRig r(send_a, send_b, chorus, long_delay, hall);
    for (int i = 0; i < 200; i++) r.block();
    CHECK(finite_block(r.out, 2 * kBlk) && peak_of(r.out, 2 * kBlk) > 0.01f);
    int n = 0;
    CHECK(r.mixer->take_reset(n) == nullptr);
    r.block(true);
    CHECK(r.mixer->diagnosing());
    int resets = 0;
    char first[32] = {};
    int blocks = 0;
    for (; blocks < 20; blocks++) {
        r.block();
        const char* what = r.mixer->take_reset(n);
        if (what && !first[0]) std::snprintf(first, sizeof first, "%s", what);
        resets += n;
        if (!r.mixer->diagnosing()) break;
    }
    // And it stays clean, with sound.
    bool clean = true;
    float pk = 0.0f;
    for (int i = 0; i < 400; i++) {
        r.block();
        clean = clean && finite_block(r.out, 2 * kBlk);
        pk = std::fmax(pk, peak_of(r.out, 2 * kBlk));
    }
    std::printf("  %-12s healed after %d block(s): %d reset(s), first \"%s\"; clean %d, peak after %.3f\n", name,
                blocks + 1, resets, first, int(clean), double(pk));
    CHECK(blocks < 3);
    CHECK(resets >= 1 && std::strcmp(first, want) == 0);   // the send it reached, before the master
    CHECK(clean && pk > 0.01f);
}

// The engine: a NaN out of a machine's voices for two blocks (Engine::test_nan, as a machine gone
// wrong would make it). The first reaches the chain and the master; on the second the engine finds
// the machine's block, cuts the track's voices, clears its chain and toasts "Audio reset: T1 voices".
void case_engine_voices() {
    Engine* e = make_engine(true);   // the factory set: the kick on track 1
    e->command(cmd(Cmd::PlayFromTop));
    static float buf[2 * kBlk];
    float pk = 0.0f;
    for (int i = 0; i < 400; i++) {
        e->render(buf, kBlk);
        pk = std::fmax(pk, peak_of(buf, 2 * kBlk));
    }
    CHECK(pk > 0.01f && e->audio_resets() == 0);
    e->test_nan(0, 2);
    bool clean = true;
    for (int i = 0; i < 6; i++) {
        e->render(buf, kBlk);
        clean = clean && finite_block(buf, 2 * kBlk);   // the final scrub, as before
    }
    CHECK(clean);
    CHECK(e->audio_resets() >= 1);
    char what[32];
    e->audio_reset_name(what, sizeof what);
    EngineView* v = new EngineView;
    e->build_view(*v);
    std::printf("  engine       %u reset(s), last \"%s\", toast \"%s\"\n", e->audio_resets(), what, v->toast);
    CHECK(std::strstr(v->toast, "Audio reset: T1 voices") != nullptr);
    pk = 0.0f;
    for (int i = 0; i < 2000; i++) {   // the pattern plays on: the kick is heard again
        e->render(buf, kBlk);
        clean = clean && finite_block(buf, 2 * kBlk);
        pk = std::fmax(pk, peak_of(buf, 2 * kBlk));
    }
    CHECK(clean && pk > 0.01f);
    const uint32_t n = e->audio_resets();
    for (int i = 0; i < 200; i++) e->render(buf, kBlk);
    CHECK(e->audio_resets() == n);   // nothing more to reset
    delete v;
    delete e;
}

}  // namespace

int main() {
    std::printf("NaN recovery (AU-1b):\n");
    case_mixer("dry", "master", 0.0f, 0.0f, 0.0f, false, false);
    case_mixer("delay", "delay", 0.8f, 0.0f, 0.0f, false, false);
    case_mixer("long delay", "long delay", 0.8f, 0.0f, 0.0f, true, false);
    case_mixer("reverb", "reverb", 0.0f, 0.8f, 0.0f, false, false);
    case_mixer("hall", "hall", 0.0f, 0.8f, 0.0f, false, true);
    case_mixer("chorus", "chorus", 0.0f, 0.0f, 0.8f, false, false);
    case_engine_voices();
    return finish("test_machines_nan");
}
