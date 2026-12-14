#include "ui/kit/widget.hpp"
#include <cmath>

namespace kern::ui {

void Widget::draw(Frame& f) {
    if (children_.empty()) return;
    const bool shifted = ox != 0 || oy != 0;
    if (shifted) { nvgSave(f.vg); nvgTranslate(f.vg, ox, oy); }
    for (auto& c : children_) if (c->visible) c->draw(f);
    if (shifted) nvgRestore(f.vg);
}

Widget* Widget::hit(float x, float y) {
    if (!visible || inert) return nullptr;
    const float lx = x - ox, ly = y - oy;
    for (auto it = children_.rbegin(); it != children_.rend(); ++it)
        if (Widget* w = (*it)->hit(lx, ly)) return w;
    return hittable() && hit_test(x, y) ? this : nullptr;
}

void Widget::origin(float& x, float& y) const {
    x = y = 0;
    for (const Widget* p = parent_; p; p = p->parent_) { x += p->ox; y += p->oy; }
}

Pointer* PointerRouter::find(int id) {
    for (auto& p : p_) if (p.id == id) return &p;
    return nullptr;
}

bool PointerRouter::any_down() const {
    for (auto& p : p_) if (p.id >= 0) return true;
    return false;
}

void PointerRouter::cancel_target(Widget* w) {
    for (auto& p : p_) if (p.target == w) p = Pointer{};
}

// Pointer coordinates handed to widgets are local to the widget's parent chain, so a widget inside
// a sliding page sees the same coordinates whether or not the page is moving.
static void localise(Pointer& p, float gx, float gy) {
    float ox, oy;
    p.target->origin(ox, oy);
    p.x = gx - ox;
    p.y = gy - oy;
}

void PointerRouter::down(Frame& f, Widget* root, int id, float x, float y) {
    if (!pointer_id_ok(id)) return;   // widgets keep per-finger state by id
    Pointer* p = find(id);
    // A second down on a live id (its up was lost): release the old target first, or the widget
    // it holds (a step pad, FILL, a Q-Link touch) stays held for good.
    if (p && p->target) {
        Widget* w = p->target;
        p->px = p->x;
        p->py = p->y;
        w->release(f, *p);
    }
    if (!p) p = find(-1);
    if (!p) return;
    *p = Pointer{};
    p->id = id;
    p->t0 = f.now;
    // Walk up from the hit widget until one captures.
    for (Widget* w = root->hit(x, y); w; w = w->parent()) {
        if (!w->hittable()) continue;
        p->target = w;
        localise(*p, x, y);
        p->x0 = p->px = p->x;
        p->y0 = p->py = p->y;
        if (w->press(f, *p)) return;
    }
    p->target = nullptr;
    p->id = id;   // keep tracking so the matching up() is swallowed
}

void PointerRouter::move(Frame& f, int id, float x, float y) {
    Pointer* p = find(id);
    if (!p || !p->target) return;
    p->px = p->x;
    p->py = p->y;
    localise(*p, x, y);
    if (!p->moved && std::hypot(p->x - p->x0, p->y - p->y0) > kSlop) p->moved = true;
    p->target->drag(f, *p);
}

void PointerRouter::up(Frame& f, int id, float x, float y) {
    Pointer* p = find(id);
    if (!p) return;
    if (p->target) {
        p->px = p->x;
        p->py = p->y;
        localise(*p, x, y);
        p->target->release(f, *p);
    }
    *p = Pointer{};
}

void PointerRouter::tick(Frame& f) {
    for (auto& p : p_) {
        if (p.id < 0 || !p.target || p.moved || p.long_fired) continue;
        f.keep_alive();   // a press is pending: keep frames coming until it resolves
        if (f.now - p.t0 >= kLongS) {
            p.long_fired = true;
            p.target->long_press(f, p);
        }
    }
}

}  // namespace kern::ui
