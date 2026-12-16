#include "engine.hpp"

#include <cstring>

namespace kern {

bool Engine::stage_needed() const {
    if (switch_back_ || !project_dirty() || (pq_state_ < 2 && switch_state_ != 1)) return false;
    return switch_result_.op == StorageOp::ProjLoad || switch_result_.op == StorageOp::ProjNew ||
           switch_result_.op == StorageOp::StageOpen || switch_result_.op == StorageOp::ProjEarlierOpen;
}

bool Engine::stage_ready() const {
    if (!stage_needed() || (stage_saved_ && stage_saved_revision_ == edit_seq_)) return true;
    if (stage_revision_ != edit_seq_) return false;
    // A live launch can use a complete, immutable snapshot already owned by the worker.
    // The buffer stays pinned until its reply, even after the swap. Stopped loads still
    // wait for durable confirmation. A newer edit must first get its own snapshot.
    return stage_failed_ || (playing_ && pq_state_ >= 2 && stage_inflight_ &&
                             stage_request_activation_ == stage_activation_ && !stage_ignore_failure_);
}

void Engine::stage_checkpoint_step() {
    if (!stage_needed()) {
        stage_part_ = -1;
        return;
    }
    if (stage_ready() || stage_inflight_) return;
    if (stage_part_ < 0 || stage_revision_ != edit_seq_) {
        stage_part_ = 0;
        stage_failed_ = false;
        stage_revision_ = edit_seq_;
    }
    for (int bytes = 0; stage_part_ < kSnapStages && bytes < kSnapBytes;)
        bytes += snapshot_stage(stage_part_++, *stage_project_);
    if (stage_part_ < kSnapStages) return;
    StorageRequest req{};
    req.op = StorageOp::StageWrite;
    std::memcpy(req.name, proj_name_, sizeof req.name);
    if (!to_storage.push(req)) return;
    stage_inflight_ = true;
    stage_ignore_failure_ = false;
    stage_request_activation_ = stage_activation_;
    stage_part_ = -1;
}

void Engine::stage_result(const StorageResult& r) {
    stage_inflight_ = false;
    if (!r.ok && !stage_ignore_failure_) {
        stage_warning_until_ = frame_ + uint64_t(10.f * rate_);
        std::memcpy(stage_warning_name_, r.name, sizeof stage_warning_name_);
        stage_warning_name_[sizeof stage_warning_name_ - 1] = 0;
    }
    if (stage_request_activation_ != stage_activation_) {
        if (!r.ok && !stage_ignore_failure_) toast("Stage edits not kept: %s", r.name[0] ? r.name : "Untitled");
        return;
    }
    stage_failed_ = !r.ok && !stage_ignore_failure_;
    if (r.ok) {
        stage_saved_ = true;
        stage_saved_revision_ = stage_revision_;
    }
}

void Engine::stage_reset() {
    ++stage_activation_;
    stage_part_ = -1;
    stage_saved_ = stage_failed_ = false;
}

} // namespace kern
