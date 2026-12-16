#pragma once
#include "ui/app/app.hpp"
#include "ui/app/live_row.hpp"
#include "ui/app/song_return.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui::song_return {

inline constexpr float kHeight = 48;
inline Rect button(Rect r) { return {r.r() - 128, r.y, 128, r.h}; }

inline void tap(Frame& f) {
    if (available(f.m.ev)) f.act.cmd(Cmd::Song, 0, 0, kSongBack, 2);
}

inline void draw(Frame& f, Rect r) {
    const EngineView& v = f.m.ev;
    if (!available(v)) return;
    Gfx& g = f.g;
    const auto b = button(r);
    const bool queued = waiting(v);
    const auto paper = hex(panel_look() ? T.bg : T.recess);
    const auto ink = hex(T.text);
    const auto secondary = hex(T.text2);
    const auto amber = hex(T.queue);
    g.rect(r.x, r.y, r.w, r.h, paper);
    g.hrule(r.x, r.y, r.w, hex(T.rule_faint));
    g.ruled_cell(b.x, b.y, b.w, b.h);
    if (queued) g.pending(b.x + 1, b.y + 1, b.w - 2, b.h - 2);
    char held[128], target[128], timing[32], line[144];
    held_text(v, held, sizeof held);
    target_text(v, target, sizeof target);
    timing_text(v, timing, sizeof timing);
    const float x = r.x + 8, w = b.x - x - 8;
    std::snprintf(line, sizeof line, "%s%s", held[0] ? "HAND  " : "RETURN QUEUED", held);
    live_text(g, x, r.y + 10, w, kSansSemi, T.fs13, T.fs12, NVG_ALIGN_LEFT, ink, line);
    live_text(g, x, r.y + 28, w, kSansSemi, T.fs13, T.fs12, NVG_ALIGN_LEFT, secondary, target);
    g.legend(b.cx(), r.y + 10, queued ? "CANCEL RETURN" : "BACK TO SONG", queued ? amber : ink, NVG_ALIGN_CENTER);
    g.legend(b.cx(), r.y + 28, timing, queued ? amber : secondary, NVG_ALIGN_CENTER);
}

}  // namespace kern::ui::song_return
