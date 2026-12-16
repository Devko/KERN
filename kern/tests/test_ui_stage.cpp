#include "tests/ui_check.hpp"
#include "ui/app/stage_grid.hpp"

using namespace kern;
using namespace kern::ui;
int main() {
    for (int i = 0; i < 20; ++i) {
        const auto r = stage_cell({16, 200, 1248, 400}, i);
        UCHECK(stage_hit({16, 200, 1248, 400}, r.cx(), r.cy()) == i);
        UCHECK(r.h >= 44 && r.w > 120);
    }
    UCHECK(stage_hit({16, 200, 1248, 400}, 0, 0) < 0);
    UCHECK(stage_hit({16, 200, 1248, 400}, 42, 600) < 0);
    return uitest_result("test_ui_stage");
}
