// KERN platform, desktop simulator: kern-ui's touchscreen inside kern-vsurface's window.
//
// With `kern-ui --embed` the UI draws into an offscreen framebuffer of the panel's size (1280x800)
// and copies every frame it draws into /dev/shm/kern-screen-<build id>; kern-vsurface (--screen)
// shows the newest frame next to the panel and sends mouse presses on it back as touches. So the
// desktop simulator is one window: panel, OLEDs and touchscreen, keyboard focus in one place.
// Nothing here runs on the Force, and nothing of the engine's shared memory (ipc/shm.hpp) changes.
//
// Frames: two buffers. The UI writes the one that is not `front`, then publishes it with `front`
// and `frames` (release). A viewer that copies slower than one UI frame can see one torn frame;
// the next frame replaces it. Rows are bottom-up (glReadPixels order), RGBA.
//
// Owner: platform agent (MVP thread); written by the desktop simulator thread, 2026-12-12.
#pragma once
#include <atomic>
#include <cstdint>
#include "ipc/shm.hpp"

namespace kern {

struct ScreenPointer {
    enum Kind : uint8_t { Down, Move, Up };
    uint8_t kind;
    uint8_t id;        // finger id as kern-ui's App::pointer_* take it
    uint16_t reserved;
    float x, y;        // logical panel coordinates, 0..1280 x 0..800
};

constexpr uint32_t kScreenW = 1280, kScreenH = 800;
constexpr uint32_t kScreenVersion = 1;

struct ScreenLayout {
    uint32_t magic;
    uint32_t version;
    uint32_t w, h;
    std::atomic<uint32_t> front;        // the buffer that holds the newest whole frame
    std::atomic<uint32_t> frames;       // frames published so far
    std::atomic<uint64_t> ui_alive_ns;  // CLOCK_MONOTONIC of kern-ui's last loop, 0 = never
    SpscRing<ScreenPointer, 256> pointer;   // kern-vsurface -> kern-ui
    uint8_t px[2][kScreenW * kScreenH * 4];
};

// kern-ui (--embed) and kern-vsurface (--screen) both call this; whichever comes first creates.
ScreenLayout* screen_create_or_attach();

}  // namespace kern
