// Storage thread only. Kit children share the publication and retirement of one slot.
#pragma once
#include "../core/sample_data.hpp"

namespace kern {
uint64_t free_kit(const SampleKit* kit);
bool expansion_present(const char* root, const char* name, const SampleKit* kit);
}
