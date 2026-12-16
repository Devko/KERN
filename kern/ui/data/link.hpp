// KERN UI: the link to kern-engine through shared memory (ADR-0003). Reads EngineView, SurfaceView
// and SurfaceOut through their seqlocks once per frame; sends Commands (touch edits) on
// ui_to_engine and ControlEvents (on-screen equivalents of hardware controls) on ui_controls.
// The machine catalogue (14 MR5) is read once after attaching and again only when it changes.
// The demo source writes into a private ShmLayout, so the UI reads it through the same path.
#pragma once
#include <cstdint>
#include "ipc/shm.hpp"
#include "ui/data/model.hpp"

namespace kern::ui {

class Link {
public:
    ~Link();
    void attach_local(ShmLayout* shm) {
        detach();
        shm_ = shm; owned_map_ = false; cat_seq_ = 0; cat_read_ = false;
    }
    // Non-blocking attach to the engine's segment (platform shm_attach); retried by the caller.
    bool try_attach();
    bool attached() const { return shm_ != nullptr; }
    uint32_t engine_pid() const { return shm_ ? shm_->header.engine_pid : 0; }

    // Copies the views into `m` and updates the derived time base. Returns true when anything the
    // screen shows changed (frame counter, publish counters and tiny CPU jitter excluded), so an
    // idle screen sleeps while the engine keeps publishing.
    bool read(Model& m, double now);

    bool control(ControlEvent e);
    bool send(const Command& c);
    bool control(Control c, EventKind k, int16_t value = 0);
    uint32_t dropped() const { return dropped_; }

private:
    void detach();
    ShmLayout* shm_ = nullptr;
    bool owned_map_ = false;
    uint64_t heartbeat_ = 0;
    double heartbeat_t_ = 0;
    uint32_t dropped_ = 0;
    uint32_t ev_seq_ = 0, sv_seq_ = 0, so_seq_ = 0;
    bool ev_read_ = false;
    // The machine catalogue: read once after attaching, then only when its seqlock counter moves
    // (the engine writes it once at start, again only if its list changes).
    uint32_t cat_seq_ = 0;
    bool cat_read_ = false;
    int cpu_pct_ = -1;
    // Previous EngineView for change detection; static storage, no per-frame allocation.
    EngineView prev_{};
    // Seqlock reads land here and reach the model only when consistent: a failed read used to
    // leave a half-copied mix of two versions in the model, drawn until the next good read.
    EngineView ev_tmp_{};
    SurfaceView sv_tmp_{};
    SurfaceOut so_tmp_{};
    MachineCatalog cat_tmp_{};
    // The preset index (14 §7 search): like the catalogue, read after attaching and when it moves.
    uint32_t pidx_seq_ = 0;
    bool pidx_read_ = false;
    PresetIndex pidx_tmp_{};
};

}  // namespace kern::ui
