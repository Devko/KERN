// Stage recovery file operations. Call on the storage thread with an immutable project snapshot.
#pragma once

#include <ctime>
#include <vector>
#include "../core/projfile.hpp"
#include "../ipc/views.hpp"

namespace kern::stage_edits {

constexpr int kKeep = kProjectStageMax;
struct File {
    char path[512];
    char name[kProjectNameLen];
    uint32_t modified, bytes;
    uint64_t device, inode;
    int64_t modified_ns;
};

// KERN-DATA/autosave/stage, newest first. Ignores incomplete and unrecognized files.
std::vector<File> list(const char* root);
bool unchanged(const File& file);
bool discard(const char* root, const File& file);
bool preserve(const char* root, const char* name, const Project& snapshot, uint8_t* scratch,
              std::time_t now);

} // namespace kern::stage_edits
