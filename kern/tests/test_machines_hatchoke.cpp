// A hat choke bites at the choking hit's frame, not at the block's start (review AU-8): the
// choked hat sounds unchanged up to that frame, a hit of its own due before it is choked there,
// and one due on or after it is a later hit and rings out.
#include <cmath>

#include "engine_check.hpp"
#include "machines/hat.hpp"

using namespace kern::mach;
using namespace kern::test;

namespace {

constexpr int kB = 64;   // the engine's block

struct Pair {
    Hat a, b;   // a gets the choke, b is the same hat without it
    Pair() {
        TrackParams p{};
        for (int i = 0; i < kParams; i++) p.v[i] = 64;
        p.v[8] = 127;   // DEC: a long open hat
        p.v[9] = 0;     // CHO: the fastest choke tail
        a.init(44100.0f);
        b.init(44100.0f);
        a.prepare(p);
        b.prepare(p);
    }
    void trigger(int frame) {
        Trig t{};
        t.note = 60;
        t.velocity = 110;
        t.frame = uint32_t(frame);
        a.trigger(t);
        b.trigger(t);
    }
    // One block of each into fa / fb.
    void block(float* fa, float* fb) {
        for (int i = 0; i < kB; i++) fa[i] = fb[i] = 0.0f;
        a.render_add(fa, kB);
        b.render_add(fb, kB);
    }
    // a's and b's energy over the next `blocks` blocks.
    void energy(int blocks, double* ea, double* eb) {
        float fa[kB], fb[kB];
        *ea = *eb = 0.0;
        for (int k = 0; k < blocks; k++) {
            block(fa, fb);
            for (int i = 0; i < kB; i++) {
                *ea += double(fa[i]) * fa[i];
                *eb += double(fb[i]) * fb[i];
            }
        }
    }
};

// The first frame where the two differ (kB: none).
int first_diff(const float* fa, const float* fb) {
    for (int i = 0; i < kB; i++)
        if (fa[i] != fb[i]) return i;
    return kB;
}

void test_sounding_hit_choked_at_frame() {
    Pair h;
    h.trigger(0);
    float fa[kB], fb[kB];
    for (int k = 0; k < 8; k++) h.block(fa, fb);
    h.a.choke(40);
    h.block(fa, fb);
    const int d = first_diff(fa, fb);
    CHECK(d >= 40 && d < kB);   // unchanged up to the choke, cut from it
    double ea, eb;
    h.energy(40, &ea, &eb);
    CHECK(eb > 0.0 && ea < 0.1 * eb);
}

void test_hit_before_choke_is_choked() {
    Pair h;
    h.trigger(10);
    h.a.choke(30);
    float fa[kB], fb[kB];
    h.block(fa, fb);
    const int d = first_diff(fa, fb);
    CHECK(d >= 30 && d < kB);
    bool heard = false;
    for (int i = 10; i < 30; i++) heard = heard || fa[i] != 0.0f;
    CHECK(heard);   // it sounded until the choke
}

void test_hit_after_choke_rings() {
    Pair h;
    h.trigger(50);
    h.a.choke(20);   // an earlier choke in the same block: the hit at 50 is a later one
    float fa[kB], fb[kB];
    h.block(fa, fb);
    CHECK(first_diff(fa, fb) == kB);
    double ea, eb;
    h.energy(40, &ea, &eb);
    CHECK(eb > 0.0 && ea == eb);
}

void test_choke_target_at_trig_frame() {
    Pair h;
    Hat closed;
    closed.init(44100.0f);
    TrackParams p{};
    for (int i = 0; i < kParams; i++) p.v[i] = 64;
    closed.prepare(p);
    closed.set_choke_target(&h.a);
    h.trigger(0);
    float fa[kB], fb[kB];
    for (int k = 0; k < 4; k++) h.block(fa, fb);
    Trig t{};
    t.frame = 48;
    closed.trigger(t);
    h.block(fa, fb);
    const int d = first_diff(fa, fb);
    CHECK(d >= 48 && d < kB);
}

// A choke due on an idle hat does not bite a later hit.
void test_no_stale_choke() {
    Pair h;
    h.a.choke(40);
    float fa[kB], fb[kB];
    h.block(fa, fb);
    h.trigger(5);
    double ea, eb;
    h.energy(40, &ea, &eb);
    CHECK(eb > 0.0 && ea == eb);
}

}  // namespace

int main() {
    test_sounding_hit_choked_at_frame();
    test_hit_before_choke_is_choked();
    test_hit_after_choke_rings();
    test_choke_target_at_trig_frame();
    test_no_stale_choke();
    return finish("test_machines_hatchoke");
}
