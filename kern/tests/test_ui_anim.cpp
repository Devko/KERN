// UI kit animation primitives: springs settle in their budget without overshoot when critically
// damped, keep position and velocity when retargeted mid-flight, tweens retarget from where they
// are, meters attack instantly and release.
#include "tests/ui_check.hpp"
#include "ui/kit/anim.hpp"

using namespace kern::ui;

int main() {
    // Critically damped: monotonic approach, settled within ~6.6/omega (+ a frame).
    {
        Spring s(0.f, 40.f, 1.f);
        s.set(1.f);
        float prev = 0, t = 0;
        bool mono = true, over = false;
        while (s.step(1.f / 60) && t < 2) {
            t += 1.f / 60;
            mono &= s.x >= prev - 1e-6f;
            over |= s.x > 1.0005f;
            prev = s.x;
        }
        UCHECK(mono);
        UCHECK(!over);
        UCHECK(t < 0.30f);              // navigation springs must finish well under 200 ms + tail
        UNEAR(s.x, 1.f, 1e-6);
        // 99 % within ~6.6/omega
        Spring q(0.f, 40.f, 1.f);
        q.set(1.f);
        float tt = 0;
        while (q.x < 0.99f) { q.step(1.f / 240); tt += 1.f / 240; }
        UCHECK(tt < 0.18f);
    }
    // Underdamped overshoots (things that land).
    {
        Spring s(0.f, 26.f, 0.55f);
        s.set(1.f);
        float mx = 0;
        for (int i = 0; i < 120; ++i) { s.step(1.f / 60); mx = std::max(mx, s.x); }
        UCHECK(mx > 1.02f);
        UNEAR(s.x, 1.f, 0.01);
    }
    // Retarget mid-flight: position continuous, velocity kept (no jump, no stop).
    {
        Spring s(0.f, 30.f, 1.f);
        s.set(1.f);
        for (int i = 0; i < 4; ++i) s.step(1.f / 60);
        const float x = s.x, v = s.v;
        s.set(-1.f);
        UNEAR(s.x, x, 0);
        UNEAR(s.v, v, 0);
        s.step(1.f / 60);
        UCHECK(std::fabs(s.x - x) < 0.1f);   // continues smoothly
        for (int i = 0; i < 120; ++i) s.step(1.f / 60);
        UNEAR(s.x, -1.f, 1e-3);
    }
    // Frame-rate independence: 30 fps and 144 fps land on similar curves.
    {
        Spring a(0.f, 36.f, 1.f), b(0.f, 36.f, 1.f);
        a.set(1); b.set(1);
        for (int i = 0; i < 3; ++i) a.step(1.f / 30);
        for (int i = 0; i < 14; ++i) b.step(1.f / 144);
        UNEAR(a.x, b.x, 0.02);
    }
    // A stalled frame does not explode.
    {
        Spring s(0.f, 60.f, 1.f);
        s.set(1);
        s.step(5.f);
        UCHECK(std::isfinite(s.x) && s.x <= 1.01f);
    }
    // Tween retarget starts from the current value.
    {
        Tween t;
        t.snap(0);
        t.retarget(1, 0.f, 0.1f);
        const float mid = t.value(0.05f);
        UCHECK(mid > 0.f && mid < 1.f);
        t.retarget(0.3f, 0.05f, 0.1f);
        UNEAR(t.value(0.05f), mid, 1e-6);
        UNEAR(t.value(0.2f), 0.3f, 1e-6);
        UCHECK(!t.active(0.2f));
    }
    // Meter: instant attack, release, peak hold.
    {
        Meter m;
        m.step(0.8f, 1.f / 60);
        UNEAR(m.level, 0.8f, 1e-6);
        for (int i = 0; i < 30; ++i) m.step(0, 1.f / 60);
        UCHECK(m.level < 0.8f * 0.2f);
        UNEAR(m.hold, 0.8f, 1e-6);      // held for 0.8 s
        for (int i = 0; i < 300; ++i) m.step(0, 1.f / 60);
        UCHECK(m.hold < 0.01f && m.level == 0.f);
    }
    UNEAR(decay(0, 0.06f), 1, 1e-6);
    UCHECK(decay(0.15f, 0.06f) < 0.1f);
    UNEAR(decay(-1, 0.06f), 0, 0);
    return uitest_result("test_ui_anim");
}
