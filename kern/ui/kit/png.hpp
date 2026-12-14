// KERN UI kit: PNG output for screenshots and frame sequences.
#pragma once
#include <cstdint>

namespace kern::ui {
// rgba: w*h*4 bytes, top row first. Returns false on a write error.
bool write_png(const char* path, int w, int h, const uint8_t* rgba);
}
