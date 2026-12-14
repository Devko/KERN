#include "ui/kit/layer.hpp"
#include <GLES2/gl2.h>
#include <cmath>
#define NANOVG_GLES2
#include "nanovg_gl.h"
#include "nanovg_gl_utils.h"

namespace kern::ui {

Layer::~Layer() {
    if (fb_) nvgluDeleteFramebuffer(fb_);
}

bool Layer::begin(NVGcontext* vg, float w, float h, float scale) {
    const int pw = int(std::ceil(w * scale)), ph = int(std::ceil(h * scale));
    resized_ = false;
    if (!fb_ || pw != pw_ || ph != ph_ || vg != vg_) {
        if (fb_) nvgluDeleteFramebuffer(fb_);
        fb_ = nvgluCreateFramebuffer(vg, pw, ph, 0);
        if (!fb_) return false;
        pw_ = pw;
        ph_ = ph;
        resized_ = true;
    }
    vg_ = vg;
    w_ = w;
    h_ = h;
    scale_ = scale;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo_);
    glGetIntegerv(GL_VIEWPORT, prev_vp_);
    glBindFramebuffer(GL_FRAMEBUFFER, fb_->fbo);
    glViewport(0, 0, pw_, ph_);
    if (resized_) {
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    }
    nvgBeginFrame(vg, float(pw_), float(ph_), 1.f);
    nvgScale(vg, scale, scale);
    return true;
}

void Layer::clear(float x, float y, float w, float h) {
    // GL's origin is bottom-left; the layer is drawn top-left first.
    const int x0 = int(std::floor(x * scale_)), x1 = int(std::ceil((x + w) * scale_));
    const int y0 = int(std::floor(y * scale_)), y1 = int(std::ceil((y + h) * scale_));
    glEnable(GL_SCISSOR_TEST);
    glScissor(x0, ph_ - y1, x1 - x0, y1 - y0);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
}

void Layer::end() {
    nvgEndFrame(vg_);
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(prev_fbo_));
    glViewport(prev_vp_[0], prev_vp_[1], prev_vp_[2], prev_vp_[3]);
}

void Layer::draw_region(NVGcontext* vg, float sx, float sy, float w, float h, float dx, float dy, float alpha) const {
    if (!fb_) return;
    const NVGpaint p = nvgImagePattern(vg, dx - sx, dy - sy, float(pw_) / scale_, float(ph_) / scale_, 0, fb_->image, alpha);
    nvgShapeAntiAlias(vg, 0);
    nvgBeginPath(vg);
    nvgRect(vg, dx, dy, w, h);
    nvgFillPaint(vg, p);
    nvgFill(vg);
    nvgShapeAntiAlias(vg, 1);
}

}  // namespace kern::ui
