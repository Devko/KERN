// Stage recovery file operations. Call on the storage thread with an immutable project snapshot.
#pragma once

#include <ctime>
#include <vector>
#include "../core/projfile.hpp"

namespace kern::stage_edits {

constexpr int kKeep = 20;
struct File {
    char path[512];
    char name[kProjectNameLen];
    uint32_t modified, bytes;
};

// KERN-DATA/autosave/stage, newest first. Ignores incomplete and unrecognized files.
std::vector<File> list(const char* root);
bool preserve(const char* root, const char* name, const Project& snapshot, uint8_t* scratch,
              std::time_t now);

} // namespace kern::stage_edits
