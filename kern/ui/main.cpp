// kern-ui: the KERN touchscreen (ADR-0004): SDL3 window or KMSDRM, GLES 2, NanoVG, the KERN UI kit.
// Reads the engine's views from shared memory, sends commands and on-screen control events back.
// May crash or restart without stopping audio (ADR-0003).
//
//   kern-ui                         attach to kern-engine (retries until it appears)
//   kern-ui --demo                  synthetic engine and surface, scripted 64 s loop
//   kern-ui --demo --page step      pin a page in the demo (perform, step, sound, mixer)
//   kern-ui --rotate 270            the Force's panel transform (logical 1280x800 on 800x1280)
//   kern-ui --demo --screenshot out.png --at 12.5      offscreen render to PNG
//   kern-ui --demo --frames DIR 30 --at 12.5           30 frames at 60 fps from t = 12.5 s
//   kern-ui --demo --bench 300 --at 4                  frame cost report (offscreen)
//   kern-ui --script live.txt --screenshot end.png      drive the engine, shots on the way (data/script.hpp)
//   kern-ui --theme stage.theme     load a theme (ui/theme/README.md); desktop: reloads when the file
//                                   changes or on F10. F9: the OLED mirror
//   kern-ui --theme-dump FILE       write the built-in theme as a .theme file and exit ("-": stdout)
//
// Offscreen rendering uses SDL's offscreen video driver (EGL pbuffer, no X needed) or, with
// DISPLAY set, a hidden window (Xvfb + llvmpipe). Both draw into an FBO at the panel's size.
#include <SDL3/SDL.h>
#include <GLES2/gl2.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
#include "nanovg.h"
#define NANOVG_GLES2
#include "nanovg_gl.h"
#include "nanovg_gl_utils.h"
#include "core/settings.hpp"
#include "ui/app/app.hpp"
#include "ui/data/demo.hpp"
#include "ui/data/link.hpp"
#include "ui/data/script.hpp"
#include "platform/posix/screen_shm.hpp"
#include "platform/posix/ready.hpp"
#include "ui/kit/png.hpp"
#include "ui/kit/touch_evdev.hpp"
#include "ui/kit/xform.hpp"
#include "ui/theme/theme.hpp"

using namespace kern;
using namespace kern::ui;

namespace {

struct Options {
    bool demo = false, demo_manual = false, fullscreen = false, stats = false, play = false;
    const char* page = nullptr;
    int rotate = -1;   // -1: auto (portrait framebuffer -> 270, else 0); KERN_UI_ROTATE overrides
    const char* screenshot = nullptr;
    const char* frames_dir = nullptr;
    int frames = 0;
    int bench = 0;
    double at = 0;
    const char* assets = nullptr;
    int win_w = 0, win_h = 0;
    // Scripted touches for offscreen runs: logical x, y, down at t0, up at t1 (t1 < 0: held); with
    // x2, y2 the finger moves there in a straight line from t0 to t1 (a drag), then lifts.
    struct Touch { float x, y; double t0, t1; float x2, y2; bool move; } touch[8];
    int touches = 0;
    const char* script = nullptr;
    bool oled = false;
    bool embed = false;   // desktop simulator: draw offscreen into kern-vsurface's window
    const char* theme = nullptr;
    const char* theme_dump = nullptr;
};

void usage() {
    std::fprintf(stderr,
                 "usage: kern-ui [--demo] [--demo-manual] [--page perform|step|sound|mixer] [--rotate 0|90|180|270]\n"
                 "               [--screenshot FILE.png] [--frames DIR N] [--bench N] [--at SECONDS]\n"
                 "               [--size WxH] [--fullscreen] [--assets DIR] [--stats] [--play]\n"
                 "               [--touch X,Y,T0,T1[,X2,Y2]]  (offscreen: finger down at T0, up at T1, T1 < 0 = held;\n"
                 "                                           with X2,Y2 it drags there from T0 to T1)\n"
                 "               [--script FILE]  (timed panel events, commands and shots, ui/data/script.hpp)\n"
                 "               [--oled]  (mirror the eight Q-Link OLEDs in the strip)\n"
                 "               [--embed]  (desktop: no window; the screen shows inside kern-vsurface --screen)\n"
                 "               [--theme FILE.theme] [--theme-dump FILE|-]  (ui/theme/README.md)\n");
}

bool parse(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : nullptr; };
        if (!std::strcmp(a, "--demo")) o.demo = true;
        else if (!std::strcmp(a, "--demo-manual")) o.demo = o.demo_manual = true;
        else if (!std::strcmp(a, "--page")) { o.page = next(); if (!o.page) return false; }
        else if (!std::strcmp(a, "--rotate")) { const char* v = next(); if (!v) return false; o.rotate = std::atoi(v); }
        else if (!std::strcmp(a, "--screenshot")) { o.screenshot = next(); if (!o.screenshot) return false; }
        else if (!std::strcmp(a, "--frames")) {
            o.frames_dir = next();
            const char* n = next();
            if (!o.frames_dir || !n) return false;
            o.frames = std::max(1, std::atoi(n));
        } else if (!std::strcmp(a, "--bench")) { const char* v = next(); if (!v) return false; o.bench = std::max(1, std::atoi(v)); }
        else if (!std::strcmp(a, "--at")) { const char* v = next(); if (!v) return false; o.at = std::atof(v); }
        else if (!std::strcmp(a, "--assets")) { o.assets = next(); if (!o.assets) return false; }
        else if (!std::strcmp(a, "--size")) {
            const char* v = next();
            if (!v || std::sscanf(v, "%dx%d", &o.win_w, &o.win_h) != 2) return false;
        } else if (!std::strcmp(a, "--fullscreen")) o.fullscreen = true;
        else if (!std::strcmp(a, "--stats")) o.stats = true;
        else if (!std::strcmp(a, "--play")) o.play = true;
        else if (!std::strcmp(a, "--oled")) o.oled = true;
        else if (!std::strcmp(a, "--embed")) o.embed = true;
        else if (!std::strcmp(a, "--theme")) { o.theme = next(); if (!o.theme) return false; }
        else if (!std::strcmp(a, "--theme-dump")) { o.theme_dump = next(); if (!o.theme_dump) return false; }
        else if (!std::strcmp(a, "--script")) { o.script = next(); if (!o.script) return false; }
        else if (!std::strcmp(a, "--touch")) {
            const char* v = next();
            Options::Touch t{};
            const int n = v ? std::sscanf(v, "%f,%f,%lf,%lf,%f,%f", &t.x, &t.y, &t.t0, &t.t1, &t.x2, &t.y2) : 0;
            if (o.touches >= 8 || (n != 4 && n != 6)) return false;
            t.move = n == 6 && t.t1 > t.t0;
            o.touch[o.touches++] = t;
        }   // offscreen with the engine: press PLAY first
        else return false;
    }
    if (o.rotate == -1)
        if (const char* e = std::getenv("KERN_UI_ROTATE")) o.rotate = std::atoi(e);
    if (o.rotate != -1 && o.rotate != 0 && o.rotate != 90 && o.rotate != 180 && o.rotate != 270) return false;
    return true;
}

bool file_exists(const char* p) {
    struct stat st {};
    return stat(p, &st) == 0;
}

// The fonts: --assets, $KERN_UI_ASSETS, next to the binary, the card layout (bin/ + share/assets),
// the source tree from build/<target>/.
bool find_fonts(const Options& o, char* out, size_t n) {
    const char* base = SDL_GetBasePath();
    char cand[6][512] = {};
    int k = 0;
    if (o.assets) std::snprintf(cand[k++], 512, "%s/fonts", o.assets);
    if (const char* e = std::getenv("KERN_UI_ASSETS")) std::snprintf(cand[k++], 512, "%s/fonts", e);
    if (base) {
        std::snprintf(cand[k++], 512, "%sassets/fonts", base);
        std::snprintf(cand[k++], 512, "%s../share/assets/fonts", base);
        std::snprintf(cand[k++], 512, "%s../../ui/assets/fonts", base);
    }
    std::snprintf(cand[k++], 512, "kern/ui/assets/fonts");
    for (int i = 0; i < k; ++i) {
        char probe[600];
        const size_t len = strnlen(cand[i], sizeof cand[i] - 1);
        std::memcpy(probe, cand[i], len);
        std::memcpy(probe + len, "/Inter-Bold.ttf", 16);
        if (file_exists(probe) && len < n) { std::memcpy(out, cand[i], len); out[len] = 0; return true; }
    }
    return false;
}

// The theme file: --theme, $KERN_UI_THEME, default.theme next to the binary, in the card layout
// (share/theme) or in the source tree. None found: the built-in theme (identical to default.theme).
bool find_theme(const Options& o, char* out, size_t n) {
    if (o.theme) { std::snprintf(out, n, "%s", o.theme); return true; }
    if (const char* e = std::getenv("KERN_UI_THEME")) { std::snprintf(out, n, "%s", e); return true; }
    const char* base = SDL_GetBasePath();
    if (!base) return false;
    const char* rel[] = {"default.theme", "../share/theme/default.theme", "../../ui/theme/default.theme"};
    for (const char* r : rel) {
        std::snprintf(out, n, "%s%s", base, r);
        if (file_exists(out)) return true;
    }
    return false;
}

// `name` in the folder of `path` (SETTINGS' THEME switches between default.theme and graphite.theme).
bool theme_sibling(const char* path, const char* name, char* out, size_t n) {
    const char* slash = std::strrchr(path, '/');
    const int dir = slash ? int(slash - path) + 1 : 0;
    return std::snprintf(out, n, "%.*s%s", dir, path, name) < int(n);
}

// Loads `path` into the live theme. Unknown keys and bad lines are reported and skipped.
bool load_theme(const char* path, bool required) {
    Theme t;
    ThemeLog log;
    const bool read = theme_load_file(path, t, &log);
    if (!read) {
        if (required) std::fprintf(stderr, "kern-ui: theme %s: cannot read (built-in theme)\n", path);
        return false;
    }
    if (log.errors || log.unknown)
        std::fprintf(stderr, "kern-ui: theme %s: %d set, %d unknown, %d bad (%s)\n", path, log.set, log.unknown,
                     log.errors, log.first_error);
    theme_apply(t);
    return true;
}

long long file_mtime_ns(const char* p) {
    struct stat st {};
    if (stat(p, &st) != 0) return -1;
    return (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
}

double cpu_now() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return double(ts.tv_sec) + double(ts.tv_nsec) * 1e-9;
}
double wall_now() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return double(ts.tv_sec) + double(ts.tv_nsec) * 1e-9;
}

struct Renderer {
    NVGcontext* vg = nullptr;
    Gfx gfx;
    int rotate = 0;

    void frame(App& app, int fb_w, int fb_h) {
        const Affine t = panel_transform(fb_w, fb_h, rotate);
        const double p0 = cpu_now();
        app.prepare(vg, std::hypot(t.a, t.b));
        prep_s += cpu_now() - p0;
        glViewport(0, 0, fb_w, fb_h);
        glClearColor(0.043f, 0.051f, 0.063f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        nvgBeginFrame(vg, float(fb_w), float(fb_h), 1.f);
        nvgTransform(vg, t.a, t.b, t.c, t.d, t.e, t.f);
        const double c0 = cpu_now();
        app.draw(vg);
        const double c1 = cpu_now();
        nvgEndFrame(vg);
        draw_s += c1 - c0;
        submit_s += cpu_now() - c1;
    }
    double draw_s = 0, submit_s = 0, prep_s = 0;   // CPU: building paths (NanoVG) / GL submission (driver)
};

bool read_fbo_png(const char* path, int w, int h) {
    std::vector<uint8_t> px(size_t(w) * size_t(h) * 4), flip(px.size());
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    for (int y = 0; y < h; ++y)
        std::memcpy(&flip[size_t(y) * size_t(w) * 4], &px[size_t(h - 1 - y) * size_t(w) * 4], size_t(w) * 4);
    for (size_t i = 3; i < flip.size(); i += 4) flip[i] = 255;
    return write_png(path, w, h, flip.data());
}

bool load_script(const char* path, std::vector<ScriptEvent>& out) {
    FILE* fp = std::fopen(path, "r");
    if (!fp) { std::fprintf(stderr, "kern-ui: cannot read %s\n", path); return false; }
    char line[256];
    int n = 0;
    bool ok = true;
    while (std::fgets(line, sizeof line, fp)) {
        ++n;
        ScriptEvent ev[2];
        const int k = parse_script_line(line, ev);
        if (k < 0) { std::fprintf(stderr, "kern-ui: %s:%d: cannot parse: %s", path, n, line); ok = false; continue; }
        for (int i = 0; i < k; ++i) out.push_back(ev[i]);
    }
    std::fclose(fp);
    std::stable_sort(out.begin(), out.end(), [](const ScriptEvent& a, const ScriptEvent& b) { return a.t < b.t; });
    return ok;
}

}  // namespace

int main(int argc, char** argv) {
    Options o;
    if (!parse(argc, argv, o)) { usage(); return 2; }
    if (o.theme_dump) {
        std::FILE* f = std::strcmp(o.theme_dump, "-") ? std::fopen(o.theme_dump, "w") : stdout;
        if (!f) { std::fprintf(stderr, "kern-ui: cannot write %s\n", o.theme_dump); return 1; }
        theme_write(theme_defaults(), f);
        if (f != stdout) std::fclose(f);
        return 0;
    }
    if (const char* e = std::getenv("KERN_UI_EMBED")) o.embed |= std::atoi(e) != 0;
    const bool offscreen = o.screenshot || o.frames_dir || o.bench || o.script;
    if (offscreen) o.embed = false;
    if (offscreen && !std::getenv("DISPLAY") && !std::getenv("SDL_VIDEO_DRIVER"))
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    SDL_SetHint(SDL_HINT_VIDEO_FORCE_EGL, "1");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::fprintf(stderr, "kern-ui: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    // On the Force (KMSDRM, no window system) the window is the whole panel.
    const char* vdrv = SDL_GetCurrentVideoDriver();
    const bool kmsdrm = vdrv && !std::strcmp(vdrv, "kmsdrm");
    if (kmsdrm) o.fullscreen = true;
    if (kmsdrm) o.embed = false;
    if (o.embed) o.rotate = 0;
    if (o.rotate == -1 && (offscreen || !kmsdrm)) o.rotate = 0;
    // Physical framebuffer: the panel is portrait when rotated by a quarter turn.
    const bool quarter = o.rotate == 90 || o.rotate == 270;
    const int phys_w = quarter ? 800 : 1280, phys_h = quarter ? 1280 : 800;
    int win_w = o.win_w ? o.win_w : phys_w, win_h = o.win_h ? o.win_h : phys_h;
    if (!offscreen && !o.win_w && !o.fullscreen && !quarter) { win_w = 1280; win_h = 800; }
    SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (offscreen || o.embed) flags |= SDL_WINDOW_HIDDEN;
    else flags |= SDL_WINDOW_RESIZABLE;
    if (o.fullscreen) flags |= SDL_WINDOW_FULLSCREEN;
    SDL_Window* win = SDL_CreateWindow("KERN", win_w, win_h, flags);
    if (!win) { std::fprintf(stderr, "kern-ui: SDL_CreateWindow: %s\n", SDL_GetError()); return 1; }
    SDL_GLContext gl = SDL_GL_CreateContext(win);
    if (!gl) { std::fprintf(stderr, "kern-ui: GL context: %s\n", SDL_GetError()); return 1; }
    SDL_GL_MakeCurrent(win, gl);
    if (!offscreen && !o.embed) SDL_GL_SetSwapInterval(1);   // present at vsync
    // The Force has no mouse: KMSDRM still draws SDL's default cursor (top corner) as soon as any
    // pointer-like device shows up, and touches move it. Hide it on the device and full screen.
    {
        const char* drv = SDL_GetCurrentVideoDriver();
        if (o.fullscreen || (drv && std::strcmp(drv, "kmsdrm") == 0)) SDL_HideCursor();
    }

    if (o.rotate == -1) {
        // Auto: the Force's panel is portrait (800x1280) and mounted turned [V:S12]; which quarter
        // turn is right is A31 (verify on the device, override with --rotate or KERN_UI_ROTATE).
        int fw = 0, fh = 0;
        SDL_GetWindowSizeInPixels(win, &fw, &fh);
        o.rotate = fh > fw ? 270 : 0;
        std::fprintf(stderr, "kern-ui: %s %dx%d, rotate %d\n", vdrv ? vdrv : "?", fw, fh, o.rotate);
    }
    Renderer r;
    r.rotate = o.rotate;
    r.vg = nvgCreateGLES2(NVG_ANTIALIAS | NVG_STENCIL_STROKES);
    if (!r.vg) { std::fprintf(stderr, "kern-ui: nvgCreateGLES2 failed\n"); return 1; }
    r.gfx.vg = r.vg;
    char theme_path[512] = {};
    const bool have_theme = find_theme(o, theme_path, sizeof theme_path);
    if (have_theme) load_theme(theme_path, o.theme != nullptr);
    char fonts[512];
    if (!find_fonts(o, fonts, sizeof fonts) || !r.gfx.load_fonts(fonts))
        std::fprintf(stderr, "kern-ui: fonts not found (try --assets kern/ui/assets)\n");

    std::vector<ScriptEvent> script;
    if (o.script && !load_script(o.script, script)) return 2;
    size_t script_next = 0;
    Link link;
    Demo* demo = nullptr;
    if (o.demo) {
        demo = new Demo();
        demo->set_scripted(!o.demo_manual);
        if (o.page && !demo->pin_page(o.page)) { usage(); return 2; }
        link.attach_local(demo->shm());
    } else {
        link.try_attach();
    }
    // Destroyed before the NanoVG context: widgets own layers (FBO images of that context).
    std::unique_ptr<App> app_ptr = std::make_unique<App>(r.gfx, link, o.demo);
    App* app = app_ptr.get();
    if (const char* e = std::getenv("KERN_UI_OLED")) o.oled |= std::atoi(e) != 0;
    app->set_oled_mirror(o.oled);
    if (const char* e = std::getenv("KERN_UI_ROLL")) app->set_roll_up(std::atoi(e) != 0);   // stills of the note grid
    // Theme hot reload (desktop): the file is checked a few times a second, F10 forces it. A new
    // App is built under the new theme (layout, springs and cached layers all follow) and adopts
    // the old one's state.
    long long theme_mtime = have_theme ? file_mtime_ns(theme_path) : -1;
    double theme_check_t = 0;
    bool theme_reload = false;
    const bool theme_follows = have_theme && !o.theme && !std::getenv("KERN_UI_THEME");
    int theme_seen = -1;
    auto reload_theme = [&]() {
        char fonts_before[kFontCount][64];
        for (int i = 0; i < kFontCount; ++i) std::snprintf(fonts_before[i], 64, "%s", font_file(T, Font(i)));
        if (!load_theme(theme_path, true)) return;
        bool fonts_changed = false;
        for (int i = 0; i < kFontCount; ++i) fonts_changed |= std::strcmp(fonts_before[i], font_file(T, Font(i))) != 0;
        if (fonts_changed && !r.gfx.load_fonts(fonts)) std::fprintf(stderr, "kern-ui: theme fonts: some not found\n");
        std::unique_ptr<App> fresh = std::make_unique<App>(r.gfx, link, o.demo);
        fresh->adopt(*app);
        app_ptr = std::move(fresh);
        app = app_ptr.get();
        std::fprintf(stderr, "kern-ui: theme %s reloaded\n", theme_path);
    };
    // SETTINGS > SCREEN > THEME (23 §3, EngineView v36): default.theme or graphite.theme from the
    // folder the theme came from, unless --theme or KERN_UI_THEME chose the file.
    auto follow_theme = [&]() {
        const Model& m = app->model();
        if (!theme_follows || !m.engine || m.ev.version < 36 || m.ev.set_theme == theme_seen) return;
        theme_seen = m.ev.set_theme;
        char want[512];
        if (theme_sibling(theme_path, theme_seen == settings::kThemeGraphite ? "graphite.theme" : "default.theme", want, sizeof want) &&
            std::strcmp(want, theme_path) != 0 && file_exists(want)) {
            std::snprintf(theme_path, sizeof theme_path, "%s", want);
            theme_mtime = file_mtime_ns(theme_path);
            reload_theme();
        }
    };

    // ---------------------------------------------------------------- offscreen
    if (offscreen) {
        NVGLUframebuffer* fb = nvgluCreateFramebuffer(r.vg, phys_w, phys_h, 0);
        if (!fb) { std::fprintf(stderr, "kern-ui: FBO failed\n"); return 1; }
        nvgluBindFramebuffer(fb);
        // Simulate from t = 0 at 60 fps so springs, meters and the demo script are where they
        // would be live; only the requested frames are drawn.
        const double dt = 1.0 / 60.0;
        const int warm = int(std::lround(o.at / dt));
        double t = 0;
        // With the engine, time is real: wait for it (up to 3 s), then run --at seconds of frames.
        const double w0 = wall_now();
        while (!demo && !link.attached() && wall_now() - w0 < 3.0) { link.try_attach(); usleep(20000); }
        if (!demo && o.play) link.control(Control::Play, EventKind::Press, 127), link.control(Control::Play, EventKind::Release);
        double t_prev = -1;
        auto touches = [&](double now) {
            for (int k = 0; k < o.touches; ++k) {
                const Options::Touch& tc = o.touch[k];
                if (t_prev < tc.t0 && tc.t0 <= now) app->pointer_down(10 + k, tc.x, tc.y);
                if (tc.move && tc.t0 < now && t_prev < tc.t1) {
                    const float u = float(std::min(1.0, (now - tc.t0) / (tc.t1 - tc.t0)));
                    app->pointer_move(10 + k, tc.x + (tc.x2 - tc.x) * u, tc.y + (tc.y2 - tc.y) * u);
                }
                if (tc.t1 >= 0 && t_prev < tc.t1 && tc.t1 <= now)
                    app->pointer_up(10 + k, tc.move ? tc.x2 : tc.x, tc.move ? tc.y2 : tc.y);
            }
            t_prev = now;
        };
        int rc = 0;
        // A script runs to its last event (shots on the way), at least to --at.
        const double end_t = std::max(o.at, script.empty() ? 0.0 : script.back().t);
        const int frames_total = std::max(warm, int(std::lround(end_t / dt)));
        for (int i = 0; i <= frames_total; ++i) {
            t = demo ? double(i) * dt : wall_now() - w0;
            if (!demo && t > end_t + 0.02) break;
            touches(t);
            if (demo) demo->tick(t);
            else usleep(16667);
            const bool ch = link.read(app->model(), t);
            app->update(t, ch);
            follow_theme();
            while (script_next < script.size() && script[script_next].t <= t) {
                const ScriptEvent& se = script[script_next++];
                if (se.kind == ScriptEvent::Control) link.control(se.ce.control, se.ce.kind, se.ce.value);
                else if (se.kind == ScriptEvent::Command) link.send(se.cmd);
                else {
                    r.frame(*app, phys_w, phys_h);
                    glFinish();
                    if (!read_fbo_png(se.path, phys_w, phys_h)) { std::fprintf(stderr, "kern-ui: cannot write %s\n", se.path); rc = 1; }
                    else std::printf("kern-ui: wrote %s (t=%.2fs)\n", se.path, t);
                }
            }
            if (demo && i >= warm && script_next >= script.size()) break;
        }
        if (o.screenshot) {
            r.frame(*app, phys_w, phys_h);
            glFinish();
            if (!read_fbo_png(o.screenshot, phys_w, phys_h)) { std::fprintf(stderr, "kern-ui: cannot write %s\n", o.screenshot); rc = 1; }
            else std::printf("kern-ui: wrote %s (%dx%d, t=%.2fs)\n", o.screenshot, phys_w, phys_h, o.at);
        }
        const int n = o.frames_dir ? o.frames : o.bench;
        double cpu_sum = 0, cpu_max = 0, wall_sum = 0;
        for (int k = 0; k < n; ++k) {
            t = demo ? t + dt : wall_now() - w0;
            touches(t);
            const double c0 = cpu_now(), w0 = wall_now();
            if (demo) demo->tick(t);
            const bool ch = link.read(app->model(), t);
            app->update(t, ch);
            r.frame(*app, phys_w, phys_h);
            const double c1 = cpu_now();
            glFinish();
            const double w1 = wall_now();
            cpu_sum += c1 - c0;
            cpu_max = std::max(cpu_max, c1 - c0);
            wall_sum += w1 - w0;
            if (o.frames_dir) {
                char path[700];
                std::snprintf(path, sizeof path, "%s/frame_%04d.png", o.frames_dir, k);
                if (!read_fbo_png(path, phys_w, phys_h)) { std::fprintf(stderr, "kern-ui: cannot write %s\n", path); rc = 1; break; }
            }
        }
        if (o.frames_dir) std::printf("kern-ui: wrote %d frames to %s\n", n, o.frames_dir);
        if (o.bench)
            std::printf("kern-ui: %d frames at %dx%d: UI thread CPU %.2f ms avg, %.2f ms max (update + NanoVG + GL submit); "
                        "wall incl. GPU (glFinish) %.2f ms avg\n",
                        n, phys_w, phys_h, cpu_sum / n * 1e3, cpu_max * 1e3, wall_sum / n * 1e3);
        if (o.bench)
            std::printf("kern-ui: of which layers %.2f ms, NanoVG path building %.2f ms, GL submit (driver) %.2f ms per frame\n",
                        r.prep_s / (n + (o.screenshot ? 1 : 0)) * 1e3, r.draw_s / (n + (o.screenshot ? 1 : 0)) * 1e3,
                        r.submit_s / (n + (o.screenshot ? 1 : 0)) * 1e3);
        app_ptr.reset();
        nvgluDeleteFramebuffer(fb);
        nvgDeleteGLES2(r.vg);
        delete demo;
        SDL_GL_DestroyContext(gl);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return rc;
    }

    // ---------------------------------------------------------------- interactive
    // --embed (desktop simulator): the panel is drawn into an FBO, each drawn frame is copied into
    // the screen segment (platform/posix/screen_shm.hpp) and kern-vsurface shows it; its mouse
    // presses on the screen come back as touches. Frames are paced to 60 Hz here (no vsync).
    ScreenLayout* screen = nullptr;
    NVGLUframebuffer* embed_fb = nullptr;
    if (o.embed) {
        screen = screen_create_or_attach();
        embed_fb = screen ? nvgluCreateFramebuffer(r.vg, int(kScreenW), int(kScreenH), 0) : nullptr;
        if (!embed_fb) { std::fprintf(stderr, "kern-ui: --embed: no screen segment or FBO\n"); return 1; }
        std::fprintf(stderr, "kern-ui: embedded: the screen is drawn in kern-vsurface's window\n");
    }
    double embed_next = 0;
    const double t0 = wall_now();
    double last_attach = -10, stats_t = 0, stats_cpu = 0;
    int stats_frames = 0;
    bool running = true, dirty = true;
    uint32_t ready_engine = 0;
    auto to_logical = [&](float wx, float wy, float& lx, float& ly) {
        const float dens = SDL_GetWindowPixelDensity(win);
        int fw, fh;
        SDL_GetWindowSizeInPixels(win, &fw, &fh);
        const Affine inv = panel_transform(fw, fh, r.rotate).inverse();
        inv.apply(wx * dens, wy * dens, lx, ly);
    };
    // Touch on the Force: SDL3 is built without libudev, so on KMSDRM it sees no input devices;
    // kern-ui reads the panel from evdev itself (ui/kit/touch_evdev.hpp). KERN_TOUCH_EVDEV=0 turns
    // that off, =1 turns it on under any video driver. While it runs, SDL's mouse and finger events
    // are ignored so a touch can never arrive twice.
    EvdevTouch evtouch;
    {
        const char* te = std::getenv("KERN_TOUCH_EVDEV");
        const bool want = te ? std::strcmp(te, "0") != 0 : kmsdrm;
        if (want) evtouch.open();
    }
    const bool sdl_pointer = !evtouch.is_open();
    int touch_logged = 0;
    auto poll_evdev_touch = [&]() -> bool {
        TouchEvent tev[32];
        const int n = evtouch.poll(tev, 32);
        if (!n) return false;
        int fw, fh;
        SDL_GetWindowSizeInPixels(win, &fw, &fh);
        for (int i = 0; i < n; ++i) {
            const TouchEvent& t = tev[i];
            float lx, ly;
            touch_raw_to_logical(evtouch.axes(), t.x, t.y, fw, fh, r.rotate, lx, ly);
            const int id = 1 + t.slot;
            if (t.kind == TouchEvent::Down) app->pointer_down(id, lx, ly);
            else if (t.kind == TouchEvent::Move) app->pointer_move(id, lx, ly);
            else app->pointer_up(id, lx, ly);
            // The first touches go to kern.log: raw -> panel -> logical tells whether a swap or flip
            // is needed (A31).
            if (t.kind != TouchEvent::Move && touch_logged < 16) {
                ++touch_logged;
                float px, py;
                touch_raw_to_panel(evtouch.axes(), t.x, t.y, float(fw), float(fh), px, py);
                std::fprintf(stderr, "kern-ui: touch %s slot %d raw %d,%d -> panel %.0f,%.0f (%dx%d) -> logical %.0f,%.0f (rotate %d)\n",
                             t.kind == TouchEvent::Down ? "down" : "up", t.slot, t.x, t.y, px, py, fw, fh, lx, ly, r.rotate);
            }
        }
        dirty = true;
        return true;
    };
    bool animating = true;
    while (running) {
        // A touch read here is drawn this iteration: no idle wait after it. Idle waits stay 16 ms
        // (evdev is polled once per wait; SDL cannot wake on our fd).
        bool touched = poll_evdev_touch();
        if (screen) {
            timespec ts{};
            clock_gettime(CLOCK_MONOTONIC, &ts);
            screen->ui_alive_ns.store(uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec), std::memory_order_relaxed);
            ScreenPointer sp;
            while (screen->pointer.pop(sp)) {
                if (sp.kind == ScreenPointer::Down) app->pointer_down(sp.id, sp.x, sp.y);
                else if (sp.kind == ScreenPointer::Move) app->pointer_move(sp.id, sp.x, sp.y);
                else app->pointer_up(sp.id, sp.x, sp.y);
                touched = dirty = true;
            }
            // 60 Hz: wait out the rest of this frame's slot (a hidden window has no vsync).
            const double w = embed_next - wall_now();
            if (w > 0) usleep(useconds_t(std::min(w, 0.016) * 1e6));
        }
        SDL_Event e;
        bool got = animating || touched ? SDL_PollEvent(&e) : SDL_WaitEventTimeout(&e, 16);
        while (got) {
            float lx = 0, ly = 0;
            if (!sdl_pointer && (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_MOTION ||
                                 e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_FINGER_DOWN ||
                                 e.type == SDL_EVENT_FINGER_MOTION || e.type == SDL_EVENT_FINGER_UP)) {
                got = SDL_PollEvent(&e);
                continue;
            }
            switch (e.type) {
            case SDL_EVENT_QUIT: running = false; break;
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_EXPOSED: dirty = true; break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (e.button.which == SDL_TOUCH_MOUSEID) break;
                to_logical(e.button.x, e.button.y, lx, ly);
                app->pointer_down(0, lx, ly);
                dirty = true;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (e.motion.which == SDL_TOUCH_MOUSEID || !(e.motion.state & SDL_BUTTON_LMASK)) break;
                to_logical(e.motion.x, e.motion.y, lx, ly);
                app->pointer_move(0, lx, ly);
                dirty = true;
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (e.button.which == SDL_TOUCH_MOUSEID) break;
                to_logical(e.button.x, e.button.y, lx, ly);
                app->pointer_up(0, lx, ly);
                dirty = true;
                break;
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_UP: {
                int ww, wh;
                SDL_GetWindowSize(win, &ww, &wh);
                to_logical(e.tfinger.x * float(ww), e.tfinger.y * float(wh), lx, ly);
                const int id = 1 + int(e.tfinger.fingerID % 9);
                if (e.type == SDL_EVENT_FINGER_DOWN) app->pointer_down(id, lx, ly);
                else if (e.type == SDL_EVENT_FINGER_MOTION) app->pointer_move(id, lx, ly);
                else app->pointer_up(id, lx, ly);
                dirty = true;
                break;
            }
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: {
                // Desktop convenience (two windows, KERN_DESKTOP=windows): a few panel controls on the
                // keyboard, on the same keys as kern-vsurface's map (vsurface/main.cpp key_control,
                // kern/DESKTOP.md §5), so one key means one control in both windows.
                const bool down = e.type == SDL_EVENT_KEY_DOWN;
                if (e.key.repeat) break;
                const EventKind k = down ? EventKind::Press : EventKind::Release;
                Control pc = Control::kControlCount;
                switch (e.key.key) {
                case SDLK_ESCAPE: if (down) running = false; break;
                case SDLK_SPACE: pc = Control::Play; break;
                case SDLK_BACKSPACE: pc = Control::Stop; break;
                case SDLK_R: pc = Control::Rec; break;
                case SDLK_LSHIFT: case SDLK_RSHIFT: pc = Control::Shift; break;
                case SDLK_TAB: pc = Control::Menu; break;
                case SDLK_K: pc = Control::Knobs; break;
                case SDLK_E: pc = Control::Edit; break;
                case SDLK_F1: pc = Control::StepSeq; break;
                case SDLK_F2: pc = Control::Matrix; break;
                case SDLK_F3: pc = Control::Note; break;
                case SDLK_F4: pc = Control::Clip; break;
                case SDLK_F5: pc = Control::LaunchMode; break;
                case SDLK_F6: pc = Control::Mixer; break;
                case SDLK_F7: pc = Control::Master; break;
                case SDLK_F8: pc = Control::Navigate; break;   // SHIFT + F8: XYFX (no XYFX button, A61)
                case SDLK_F9: if (down) app->set_oled_mirror(!app->oled_mirror()); break;
                case SDLK_F10: if (down && have_theme) theme_reload = true; break;
                default: break;
                }
                if (pc != Control::kControlCount) link.control(pc, k, down ? 127 : 0);
                dirty = true;
                break;
            }
            default: break;
            }
            got = SDL_PollEvent(&e);
        }
        const double now = wall_now() - t0;
        if (have_theme && now - theme_check_t > 0.25) {
            theme_check_t = now;
            const long long mt = file_mtime_ns(theme_path);
            if (mt != theme_mtime && mt >= 0) { theme_mtime = mt; theme_reload = true; }
        }
        if (theme_reload) { theme_reload = false; reload_theme(); dirty = true; }
        follow_theme();
        if (!link.attached() && !demo && now - last_attach > 0.5) { link.try_attach(); last_attach = now; }
        if (demo) demo->tick(now);
        while (script_next < script.size() && script[script_next].t <= now) {
            const ScriptEvent& se = script[script_next++];
            if (se.kind == ScriptEvent::Control) link.control(se.ce.control, se.ce.kind, se.ce.value);
            else if (se.kind == ScriptEvent::Command) link.send(se.cmd);
        }
        const double c0 = cpu_now();
        const bool changed = link.read(app->model(), now);
        if (ready_engine && (!link.attached() || !app->model().online || link.engine_pid() != ready_engine)) {
            kern::clear_process_ready();
            ready_engine = 0;
        }
        animating = app->update(now, changed);
        if (changed || animating || dirty) {
            int fw, fh;
            SDL_GetWindowSizeInPixels(win, &fw, &fh);
            if (screen) {
                nvgluBindFramebuffer(embed_fb);
                r.frame(*app, int(kScreenW), int(kScreenH));
                const uint32_t back = screen->front.load(std::memory_order_relaxed) ^ 1u;
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glReadPixels(0, 0, int(kScreenW), int(kScreenH), GL_RGBA, GL_UNSIGNED_BYTE, screen->px[back]);
                screen->front.store(back, std::memory_order_release);
                screen->frames.fetch_add(1, std::memory_order_release);
                embed_next = wall_now() + 1.0 / 60.0;
            } else {
                r.frame(*app, fw, fh);
            }
            stats_cpu += cpu_now() - c0;
            ++stats_frames;
            if (!screen) SDL_GL_SwapWindow(win);   // blocks to vsync
            if (!ready_engine && link.attached() && app->model().online && link.engine_pid()) {
                ready_engine = link.engine_pid();
                kern::publish_process_ready(ready_engine);
            }
            dirty = false;
        }
        if (o.stats && now - stats_t > 2.0) {
            if (stats_frames)
                std::printf("kern-ui: %.1f fps, UI CPU %.2f ms/frame\n", stats_frames / (now - stats_t), stats_cpu / stats_frames * 1e3);
            std::fflush(stdout);
            stats_t = now;
            stats_cpu = 0;
            stats_frames = 0;
        }
    }
    app_ptr.reset();
    if (embed_fb) nvgluDeleteFramebuffer(embed_fb);
    nvgDeleteGLES2(r.vg);
    delete demo;
    SDL_GL_DestroyContext(gl);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
