// Storage thread only. Kit children share the publication and retirement of one slot.
#pragma once
#include "../core/sample_data.hpp"
#include <memory>

namespace kern {
bool expansion_relink(const char* root, const char* missing, char out[kSamplePathLen]);
uint64_t expansion_estimate(const char* root, const char* name);
struct ExpansionJob;
uint64_t free_kit(const SampleKit* kit);
bool expansion_present(const char* root, const char* name, const SampleKit* kit);
}
