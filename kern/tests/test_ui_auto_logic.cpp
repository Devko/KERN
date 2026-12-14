// The song automation lines' arithmetic (ui/app/auto_logic.hpp, SQ14a): the key under a finger on a
// scrolled lane snaps to 1/32 of a slot and stays inside the chain, the line between points matches the
// engine's rule (straight, the last value held, nothing before the first point), the nearest point
// takes a touch, the view's lines are found by target.
#include <cstring>
#include "tests/ui_check.hpp"
#include "ui/app/auto_logic.hpp"

using namespace kern;
using namespace kern::ui::autoline;

int main() {
    // key_at: slot 0 starts at x0 (scrolled: negative), 160 px a slot, chain of 4 slots.
    UCHECK(key_at(0.f, 0.f, 160.f, 4) == 0);
    UCHECK(key_at(160.f, 0.f, 160.f, 4) == kPos);
    UCHECK(key_at(80.f, 0.f, 160.f, 4) == kPos / 2);
    UCHECK(key_at(-50.f, 0.f, 160.f, 4) == 0);                              // left of the first slot
    UCHECK(key_at(5000.f, 0.f, 160.f, 4) == 4 * kPos - kSnap);              // right of the last: its last snap
    UCHECK(key_at(100.f, -160.f, 160.f, 4) == key_at(260.f, 0.f, 160.f, 4));   // a scrolled row
    UCHECK(key_at(10.f, 0.f, 160.f, 0) == -1);
    UCHECK(key_at(37.f, 0.f, 160.f, 4) % kSnap == 0);
    for (int x = 0; x < 640; x += 7) {
        const int k = key_at(float(x), 0.f, 160.f, 4);
        UCHECK(k >= 0 && k < 4 * kPos);
    }
    // key <-> x
    UNEAR(x_of(kPos, 0.f, 160.f), 160.f, 1e-3);
    UNEAR(x_of(key_of(2, 2048), -160.f, 160.f), 2.5f * 160.f - 160.f, 1e-3);
    UCHECK(key_of(3, 99999) == 3 * kPos + kPos - 1);

    // line_at: points at slot 1 start (0), slot 1 middle (255), slot 3 start (128).
    AutoPointView pt[3] = {{1, 0, 0}, {1, 255, 2048}, {3, 128, 0}};
    UCHECK(line_at(pt, 3, key_of(0, 100)) < 0.f);                            // before the first point: silent
    UNEAR(line_at(pt, 3, key_of(1, 0)), 0.f, 1e-4);
    UNEAR(line_at(pt, 3, key_of(1, 1024)), .5f, 1e-4);
    UNEAR(line_at(pt, 3, key_of(1, 2048)), 1.f, 1e-4);
    UNEAR(line_at(pt, 3, key_of(2, 0)), 1.f + (128.f / 255.f - 1.f) / 3.f, 1e-3);   // a third of the way
    UNEAR(line_at(pt, 3, key_of(3, 0)), 128.f / 255.f, 1e-4);
    UNEAR(line_at(pt, 3, key_of(3, 4000)), 128.f / 255.f, 1e-4);             // the last value held
    UCHECK(line_at(pt, 0, 0) < 0.f);

    // nearest: a lane 100 px high, value 1 at the top.
    auto y_of = [](float v) { return 100.f - v * 100.f; };
    UCHECK(nearest(pt, 3, 160.f, 100.f, 0.f, 160.f, y_of, 20.f) == 0);       // slot 1, value 0
    UCHECK(nearest(pt, 3, 160.f + 80.f, 2.f, 0.f, 160.f, y_of, 20.f) == 1);
    UCHECK(nearest(pt, 3, 400.f, 50.f, 0.f, 160.f, y_of, 20.f) == -1);       // nothing near
    UCHECK(nearest(pt, 3, 160.f + 80.f, 40.f, 0.f, 160.f, y_of, 20.f) == -1);

    // names and the view's lines
    char b[24];
    UCHECK(!std::strcmp(target_name(0, b, sizeof b), "MACRO 1"));
    UCHECK(!std::strcmp(target_name(7, b, sizeof b), "MACRO 8"));
    UCHECK(!std::strcmp(target_name(8, b, sizeof b), "FILTER"));
    UCHECK(!std::strcmp(target_name(17, b, sizeof b), "HIGH"));
    UCHECK(!std::strcmp(target_name(18, b, sizeof b), "?"));
    static EngineView v;
    std::memset(&v, 0, sizeof v);
    v.auto_target[2] = 9;
    v.auto_target[5] = 1;
    UCHECK(line_of(v, 8) == 2);
    UCHECK(line_of(v, 0) == 5);
    UCHECK(line_of(v, 3) == -1);
    return uitest_result("test_ui_auto_logic");
}
