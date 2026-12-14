// KERN: the power key acts only when held (RV6, the owner's pick on 2026-12-12: a 1.5 s hold).
// One press used to end the set, and the key is easy to bump in a live set. Pure, host-tested
// (tests/test_platform_power.cpp); platform/force/power_key.cpp feeds it the key's events.
#pragma once
#include <cstdint>

namespace kern::sys {

class PowerHold {
public:
    static constexpr uint64_t kHoldNs = 1500000000ull;   // 1.5 s

    // A KEY_POWER event: value 1 press, 0 release, 2 autorepeat (ignored: timed here).
    void key(int value, uint64_t now_ns) {
        if (value == 1 && !down_) { down_ = true; t0_ = now_ns; }
        else if (value == 0) down_ = false;
    }
    // True once, when the key has been down for kHoldNs. Call on every event and every poll tick.
    bool due(uint64_t now_ns) {
        if (!down_ || fired_ || now_ns - t0_ < kHoldNs) return false;
        fired_ = true;
        return true;
    }
    bool down() const { return down_; }

private:
    bool down_ = false, fired_ = false;
    uint64_t t0_ = 0;
};

}  // namespace kern::sys
