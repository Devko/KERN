// kern-vsurface: minimal PNG writer for screenshots (RGBA8, stored deflate blocks, no zlib needed).
#pragma once
#include <cstdint>

namespace kern::vs {
bool write_png(const char* path, const uint8_t* rgba, int w, int h);   // rows top to bottom
}
