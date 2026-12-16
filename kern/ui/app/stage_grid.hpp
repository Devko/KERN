#pragma once
#include "ui/kit/widget.hpp"

namespace kern::ui {
inline Rect stage_cell(Rect area, int index) {
    const float w = area.w / 4, h = area.h / 5;
    return {area.x + w * (index % 4), area.y + h * (index / 4), w, h};
}
inline int stage_hit(Rect area, float x, float y) {
    for (int i = 0; i < 20; ++i)
        if (stage_cell(area, i).contains(x, y)) return i;
    return -1;
}
} // namespace kern::ui
