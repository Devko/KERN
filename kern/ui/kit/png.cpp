#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "ui/kit/ext/stb_image_write.h"
#pragma GCC diagnostic pop
#include "ui/kit/png.hpp"

namespace kern::ui {
bool write_png(const char* path, int w, int h, const uint8_t* rgba) {
    return stbi_write_png(path, w, h, 4, rgba, w * 4) != 0;
}
}  // namespace kern::ui
