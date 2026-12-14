#include "ui/app/presets.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include "core/params.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

#include "core/polywerk_presets.inc"

// The size (down to type.fit_squeeze of `size`) at which s[0, len) fits max_w; in steps, as
// NanoVG's advances do not scale in proportion with the size.
float fit_size(Gfx& g, float max_w, float size, const char* s, std::size_t len) {
    const float min_size = size * T.fit_squeeze;
    float w = g.measure(kSansBold, size, s, s + len);
    while (w > max_w && size > min_size) {
        size = std::max(min_size, std::min(size * 0.96f, size * max_w / w));
        w = g.measure(kSansBold, size, s, s + len);
    }
    return size;
}

// s[0, len) at `size` within max_w, cut with an ellipsis when it is still too wide.
void fit_line(Gfx& g, float x, float y, float max_w, float size, NVGcolor c, const char* s, std::size_t len) {
    char line[48];
    std::snprintf(line, sizeof line, "%.*s", int(std::min<std::size_t>(len, sizeof line - 4)), s);
    float w = g.measure(kSansBold, size, line);
    for (std::size_t n = std::strlen(line); w > max_w && n > 1; --n) {
        while (n > 1 && line[n - 1] == ' ') --n;
        std::snprintf(line + n - 1, sizeof line - (n - 1), "\xE2\x80\xA6");
        w = g.measure(kSansBold, size, line);
    }
    g.text(x, y, kSansBold, size, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, c, line);
}

}  // namespace

const char* value_name(const Model& m, int track, int param, float value, const char* text) {
    if (track < 0 || track >= kMaxTracks || param != 0) return nullptr;
    if (m.ev.tracks[track].machine != uint8_t(MachineId::PolyWerk)) return nullptr;
    const int i = std::clamp(int(std::clamp(value, 0.f, 1.f) * float(KERN_POLYWERK_PRESETS)), 0, KERN_POLYWERK_PRESETS - 1);
    const char* name = kPolyWerkPresetNames[i];
    // The engine's text is the name's first characters; another text: not this table's preset.
    if (text && text[0] && std::strncmp(name, text, std::strlen(text)) != 0) return nullptr;
    return name;
}

void draw_value_name(Gfx& g, float x, float baseline, float max_w, float size, float size2, NVGcolor c, const char* s) {
    const std::size_t n = std::strlen(s);
    if (size2 <= 0 || g.measure(kSansBold, size, s) <= max_w || !std::strchr(s, ' ')) {
        fit_line(g, x, baseline, max_w, fit_size(g, max_w, size, s, n), c, s, n);
        return;
    }
    // Two lines at one size: split at the space nearest the middle.
    std::size_t cut = 0;
    for (std::size_t i = 1; i + 1 < n; ++i)
        if (s[i] == ' ' && (!cut || (i > n / 2 ? i - n / 2 : n / 2 - i) < (cut > n / 2 ? cut - n / 2 : n / 2 - cut))) cut = i;
    const float sz = std::min(fit_size(g, max_w, size2, s, cut), fit_size(g, max_w, size2, s + cut + 1, n - cut - 1));
    const float lead = sz * T.cap_h + T.grid_unit;
    fit_line(g, x, baseline - lead, max_w, sz, c, s, cut);
    fit_line(g, x, baseline, max_w, sz, c, s + cut + 1, n - cut - 1);
}

}  // namespace kern::ui
