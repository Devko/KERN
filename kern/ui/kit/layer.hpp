// KERN UI kit: an offscreen layer (FBO) for content that changes rarely. Draw-call count, not
// geometry, is what costs CPU in a GLES driver (llvmpipe here, panfrost on the Mali-T760 [A37]):
// the step lanes are ~700 calls when drawn every frame and ~10 as cached images. Regions of the
// layer are re-rendered only when their content key changes; the per-frame overlays (playhead,
// flashes, meters) are drawn on top in the main pass.
//
// Use: in Widget::prepare (outside the main NanoVG frame) call begin(), clear() and draw the dirty
// regions, then end(); in draw() blit regions with draw_region().
#pragma once
#include <cstdint>
#include "nanovg.h"

struct NVGLUframebuffer;

namespace kern::ui {

class Layer {
public:
    ~Layer();
    // Ensures a w x h (logical) layer at `scale` device pixels per logical pixel, binds it and starts
    // a NanoVG frame on it. False when no FBO is available (caller then draws directly).
    bool begin(NVGcontext* vg, float w, float h, float scale);
    // Clears a logical region to transparent (immediately; before the frame's geometry).
    void clear(float x, float y, float w, float h);
    void end();
    // Draws the layer region (sx, sy, w, h) at (dx, dy) in the current frame.
    void draw_region(NVGcontext* vg, float sx, float sy, float w, float h, float dx, float dy, float alpha = 1.f) const;
    bool valid() const { return fb_ != nullptr; }
    bool resized() const { return resized_; }

private:
    NVGcontext* vg_ = nullptr;
    NVGLUframebuffer* fb_ = nullptr;
    int pw_ = 0, ph_ = 0;
    float w_ = 0, h_ = 0, scale_ = 1;
    int prev_fbo_ = 0;
    int prev_vp_[4] = {};
    bool resized_ = false;
};

// FNV-1a over raw bytes, for layer content keys.
inline uint64_t fnv(const void* p, unsigned n, uint64_t h = 1469598103934665603ull) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (unsigned i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}

}  // namespace kern::ui
