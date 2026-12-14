// KERN UI kit: a small retained widget tree. Widgets persist across frames and keep their own
// animation state (springs); the tree is laid out once for the fixed 1280 x 800 logical canvas and
// again only if a page changes its structure. Input arrives in logical coordinates (the panel
// rotation is already undone, kit/xform.hpp).
//
// Per frame: update() on every visible widget (advance springs, read the model), then draw().
// A widget that is still moving calls Frame::keep_alive() so the loop renders the next frame;
// when nothing does and no data changed, the loop sleeps (idle costs nearly nothing, 02 §7).
#pragma once
#include <memory>
#include <vector>
#include "ui/kit/gfx.hpp"

namespace kern::ui {

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    Rect inset(float d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
    Rect inset(float dx, float dy) const { return {x + dx, y + dy, w - 2 * dx, h - 2 * dy}; }
    float r() const { return x + w; }
    float b() const { return y + h; }
    float cx() const { return x + w * .5f; }
    float cy() const { return y + h * .5f; }
    // Slices, layout helpers: take `n` px off one side and return it; `this` keeps the rest.
    Rect take_left(float n) { Rect s{x, y, n, h}; x += n; w -= n; return s; }
    Rect take_right(float n) { w -= n; return {x + w, y, n, h}; }
    Rect take_top(float n) { Rect s{x, y, w, n}; y += n; h -= n; return s; }
    Rect take_bottom(float n) { h -= n; return {x, y + h, w, n}; }
    // Cell i of n equal columns/rows with `gap` between.
    Rect col(int i, int n, float gap = 0) const {
        const float cw = (w - gap * float(n - 1)) / float(n);
        return {x + float(i) * (cw + gap), y, cw, h};
    }
    Rect row(int i, int n, float gap = 0) const {
        const float rh = (h - gap * float(n - 1)) / float(n);
        return {x, y + float(i) * (rh + gap), w, rh};
    }
};

struct Model;
class Actions;

struct Frame {
    Gfx& g;
    NVGcontext* vg;
    const Model& m;
    Actions& act;
    double now;      // seconds, monotonic (virtual time when rendering offscreen)
    float dt;        // seconds since the previous frame
    bool* alive;     // set by keep_alive()
    float px_scale = 1.f;   // device pixels per logical pixel (for offscreen layers)
    void keep_alive() const { *alive = true; }
};

// Pointer ids: 0 the mouse, 1..9 fingers (SDL finger, evdev slot + 1), 10..17 scripted touches
// (offscreen runs). The router takes no other id, so per-finger state is an array by id.
constexpr int kPointerIds = 18;
inline bool pointer_id_ok(int id) { return id >= 0 && id < kPointerIds; }

// Per-finger state, indexed by Pointer::id; an id out of range lands in a spare slot.
template <class T>
struct PerPointer {
    T v[kPointerIds + 1];
    explicit PerPointer(const T& init = T{}) { for (T& x : v) x = init; }
    T& operator[](int id) { return v[pointer_id_ok(id) ? id : kPointerIds]; }
    const T& operator[](int id) const { return v[pointer_id_ok(id) ? id : kPointerIds]; }
    T* begin() { return v; }
    T* end() { return v + kPointerIds; }
    const T* begin() const { return v; }
    const T* end() const { return v + kPointerIds; }
};

struct Pointer {
    int id = -1;
    float x = 0, y = 0;       // logical, current
    float x0 = 0, y0 = 0;     // at press
    float px = 0, py = 0;     // previous event
    double t0 = 0;
    bool moved = false;       // beyond the tap slop
    bool long_fired = false;
    class Widget* target = nullptr;
};

class Widget {
public:
    Rect rect;
    bool visible = true;
    bool inert = false;       // drawn but takes no input (a page leaving under a slide)
    float ox = 0, oy = 0;     // content offset applied to children (scrolling, page slides)

    virtual ~Widget() = default;

    template <class W, class... A>
    W* add(A&&... a) {
        children_.push_back(std::make_unique<W>(static_cast<A&&>(a)...));
        children_.back()->parent_ = this;
        return static_cast<W*>(children_.back().get());
    }
    const std::vector<std::unique_ptr<Widget>>& children() const { return children_; }
    Widget* parent() const { return parent_; }

    // Called by the owner when the rect is set; place children here.
    virtual void layout() {}
    virtual void update(Frame& f) { for (auto& c : children_) if (c->visible) c->update(f); }
    // Before the main frame, outside it: re-render offscreen layers (kit/layer.hpp) that changed.
    virtual void prepare(Frame& f) { for (auto& c : children_) if (c->visible) c->prepare(f); }
    virtual void draw(Frame& f);
    // Input. press() returns true to capture the pointer; the captor gets drag/long/release.
    virtual bool press(Frame&, Pointer&) { return false; }
    virtual void drag(Frame&, Pointer&) {}
    virtual void long_press(Frame&, Pointer&) {}
    virtual void release(Frame&, Pointer&) {}
    // Frontmost descendant under the point that is visible, not inert and accepts input.
    virtual bool hittable() const { return false; }
    // Whether the point (parent coordinates) is this widget's to take: its rect, or more where a
    // finger-sized hit area reaches past the drawn bounds (app/touch.hpp).
    virtual bool hit_test(float x, float y) const { return rect.contains(x, y); }
    Widget* hit(float x, float y);
    // Logical position of this widget's local origin (sum of the ancestors' content offsets).
    void origin(float& x, float& y) const;

private:
    std::vector<std::unique_ptr<Widget>> children_;
    Widget* parent_ = nullptr;
};

// Routes pointers to widgets: capture on press, tap slop, long press after `long_s`.
class PointerRouter {
public:
    static constexpr float kSlop = 14.f;      // logical px before a press becomes a drag
    static constexpr float kLongS = 0.45f;

    void down(Frame& f, Widget* root, int id, float x, float y);
    void move(Frame& f, int id, float x, float y);
    void up(Frame& f, int id, float x, float y);
    void tick(Frame& f);      // fires long presses; call once per frame
    bool any_down() const;
    void cancel_target(Widget* w);   // a widget going away

private:
    static constexpr int kMax = 10;
    Pointer p_[kMax];
    Pointer* find(int id);
};

}  // namespace kern::ui
