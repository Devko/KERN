// KERN on the desktop: no power key (a laptop's must never power the host off).
#include <atomic>
#include "../platform.hpp"

namespace kern::sys {
void watch_power_key(std::atomic<bool>&, std::atomic<bool>&) {}
}  // namespace kern::sys
