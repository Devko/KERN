// A snapshot is the live project at the block that hands it to storage. Only the
// audio thread touches either buffer until that handoff. No allocation or waiting.
#include "engine.hpp"
#include "../core/song.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <type_traits>

namespace kern {

void Engine::snapshot_to_storage(const StorageRequest& r, int busy_kind) {
    alt_ = false;   // storage_ no longer holds the previous project for UNDO
    storage_busy_ = true;
    busy_kind_ = snap_kind_ = uint8_t(busy_kind);
    snap_req_ = r;
    stage_copying_ = false;   // only one destination can own the pending bits
    snap_blocks_ = 0;
    snapshot_step();   // small saves can still reach storage immediately
}

bool Engine::snapshot_copy(Project& s, bool first) {
    if (first) {
        std::memcpy(live_->pool.pending, live_->pool.map, sizeof live_->pool.map);
        // Undo can reveal a previously unused kit while this copy is in progress.
        live_->pending_kits = (1u << kKits) - 1;
        snap_bytes_ += sizeof live_->pool.map + sizeof live_->pending_kits;
    }
    Project& p = *live_;
    // Revisit pages changed by step_at / track_put, including freed and reused pages.
    // The final map, copied below, drops pages that have since been freed.
    for (int w = 0; w < kStepPages / 64; ++w) {
        uint64_t& bits = p.pool.pending[w];
        bits &= p.pool.map[w];
        while (bits) {
            if (snap_bytes_ + int(sizeof(StepPage)) > kSnapBytes) return false;
            const int i = 64 * w + __builtin_ctzll(bits);
            s.pool.page[i] = p.pool.page[i];
            snap_bytes_ += sizeof(StepPage);
            bits &= bits - 1;
        }
    }

    // The live kit is carried by tracks. A switch requeues the outgoing kit.
    static_assert(sizeof(Kit) <= kSnapBytes);
    const uint16_t inactive = kits_used_mask(p) & ~(1u << (p.kit_live % kKits));
    for (int k = 0; k < kKits; ++k) {
        if (!(p.pending_kits & inactive & (1u << k))) continue;
        if (snap_bytes_ + int(sizeof(Kit)) > kSnapBytes) return false;
        s.kits[k] = p.kits[k];
        snap_bytes_ += sizeof(Kit);
        p.pending_kits &= ~(1u << k);
    }

    // Cover the complete object outside the two large pools, including future
    // additions. Compare in small spans so a fader edit only recopies its span.
    // A successful pass sees one instant, even if earlier passes were partial.
    static_assert(std::is_standard_layout_v<Project> && std::is_trivially_copyable_v<Project>);
    const auto sync = [&](size_t begin, size_t end) {
        const auto* src = reinterpret_cast<const unsigned char*>(&p);
        auto* dst = reinterpret_cast<unsigned char*>(&s);
        for (size_t i = begin; i < end; i += 1024) {
            const size_t n = std::min<size_t>(1024, end - i);
            if (std::memcmp(src + i, dst + i, n) == 0) continue;
            if (snap_bytes_ + int(n) > kSnapBytes) return false;
            std::memcpy(dst + i, src + i, n);
            snap_bytes_ += int(n);
        }
        return true;
    };
    constexpr size_t pages = offsetof(Project, pool) + offsetof(StepPool, page);
    return sync(0, offsetof(Project, kits)) &&
           sync(offsetof(Project, kits) + sizeof p.kits, pages) &&
           sync(pages + sizeof p.pool.page, sizeof p);
}

void Engine::snapshot_step() {
    if (snap_blocks_ < 0 || snap_stepped_) return;
    snap_stepped_ = true;
    // Even pathological bulk rewrites or a permanently full request ring must
    // eventually release storage. Never publish a partial project as a success.
    if (++snap_blocks_ > 128) {
        snap_blocks_ = -1;
        storage_busy_ = false;
        busy_kind_ = 0;
        if (snap_req_.op == StorageOp::Autosave) {
            edited_ = true;
            autosave_at_ = frame_ + uint64_t(rate_);
            if (upd_checkpoint_) {
                upd_checkpoint_ = 0;
                toast("Save busy, update cancelled");
            } else toast("Autosave busy, retrying");
        } else if (snap_req_.op == StorageOp::Export) {
            export_status.err.store(kExErrBusy, std::memory_order_relaxed);
            export_status.state.store(kExFailed, std::memory_order_release);
            toast("Export busy, try again");
        } else toast("Save busy, try again");
        return;
    }
    if (!snapshot_copy(*storage_, snap_blocks_ == 1)) return;
    if (snap_req_.op == StorageOp::Autosave || snap_req_.op == StorageOp::ProjRename) snap_req_.dirty = project_dirty();
    if (!storage_push(snap_req_, snap_kind_)) return;
    snap_blocks_ = -1;
    if (snap_req_.op == StorageOp::ProjSave) save_seq_ = edit_seq_;
    if (snap_req_.op == StorageOp::Autosave) autosave_seq_ = edit_seq_;
}

}  // namespace kern
