// Storage-thread helpers for earlier saves. Archives are immutable and carry the sequence and
// saved revision in their names. The current save and its emergency .bak keep their usual paths.
#pragma once

#include <cstddef>
#include <cstdint>
#include "../ipc/views.hpp"

namespace kern {
struct Project;
struct ProjectReadNotes;

namespace project_history {
struct File {
    char path[512];
    ProjectEarlierEntry details;
    uint64_t revision;
    ProjectEarlierCue cue;
};

// Archive the saved file before replacing it. The list excludes the currently saved revision,
// so an interrupted save does not insert a duplicate or evict an older revision.
bool preserve(const char* primary, Project& scratch, uint8_t* bytes);
bool matches(const char* path, const uint8_t* bytes, size_t size, uint64_t& revision);
void discard_checkpoint(const char* primary, uint64_t revision);
void prune(const char* primary);
int list(const char* primary, File (&files)[kProjectEarlierMax], Project& scratch, uint8_t* bytes);
bool read_file(const char* path, Project& p, uint8_t* bytes, size_t& size, ProjectReadNotes* notes = nullptr);
}  // namespace project_history
}  // namespace kern
