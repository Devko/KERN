// KERN: a project's samples (docs/concept/15-sampler.md SP5). The project names each sample once
// (Project::sample_path); a SAMPLER track's zones point at those names by index. These helpers
// keep the table and turn a track's zones into the machine's (bank slots). None allocate.
#pragma once
#include "project.hpp"

namespace kern {

// The index of `path` in the project's table, added if new (a full table first drops the names
// no track uses). -1: empty path, or 128 names in use.
int project_sample_add(Project& p, const char* path);
// Reserve the whole incoming map at once. No path or pad changes on failure.
bool project_samples_add(Project& p, const char* const* paths, int count, uint8_t* indices);
// Drops the names no track's zones use; how many.
int project_samples_gc(Project& p);
// Whether a name is in use by any track's zones.
bool project_sample_used(const Project& p, int index);
// Track t's zones as the machine plays them: bank slot and serial for each (kNoSample where the
// sample is not loaded).
void project_sample_map(const Project& p, int t, SampleMap& out);

}  // namespace kern
