// KERN: the sample bank (docs/concept/15-sampler.md §1, SP2). Samples whole in RAM, in 256 slots of
// a SampleTable the SAMPLER's voices read. The storage thread loads, publishes, retires and frees;
// the audio thread only reads published slots and, once a block, says which slots its voices still
// hold (publish_use). A retired sample is freed when the audio thread has finished two blocks since
// and none of its voices holds the slot: the audio thread never allocates and never frees.
#pragma once
#include <atomic>
#include <memory>
#include <cstddef>
#include <cstdint>

#include "../core/sample_data.hpp"

namespace kern {

enum class SampleLoad : uint8_t { Ok, NoFile, NotWav, TooLong, OverBudget, NoMemory, NoSlot, Unsupported };
const char* sample_load_text(SampleLoad r);   // "NOT A WAV", ... for a toast; "" for Ok
bool expansion_path(const char* name);
bool xpm_path(const char* name);
bool sample_name_ok(const char* name);        // below Samples/: not absolute, no ".." part

struct ExpansionJob;
class SampleStore {
public:
    static constexpr uint64_t kBudgetBytes = 768ull << 20;   // 01 §3: the sample memory
    static constexpr int kMaxSeconds = 600;                  // a file over 10 minutes is refused

    SampleStore() = default;
    SampleStore(const SampleStore&) = delete;
    SampleStore& operator=(const SampleStore&) = delete;
    ~SampleStore();   // frees everything: the audio thread must be gone

    const SampleTable& table() const { return table_; }

    // --- the storage thread -------------------------------------------------------------------
    // The slot holding `name` (a path below KERN-DATA/Samples/), else loads `dir`/`name` into a free
    // slot. Returns the slot, or -1 with `why` set.
    int acquire(const char* dir, const char* name, SampleLoad& why, bool may_evict = true);
    // Loads a whole WAV file into `slot`, replacing (retiring) what it held. `name` is remembered
    // for acquire; null keeps the file path.
    SampleLoad load_file(int slot, const char* path, const char* name = nullptr);
    // The same from a file already in memory (tests, an audition buffer).
    SampleLoad load_memory(int slot, const uint8_t* buf, size_t n, const char* name);
    int find(const char* name) const;          // the slot loaded with `name`; -1 none
    int free_slot() const;                     // an empty slot; -1 none
    void retire(int slot);                     // unpublish; freed by a later collect
    int collect();                             // frees what the audio thread no longer holds; how many
    void set_decode_limit(uint64_t bytes) { decode_limit_ = bytes; }
    uint64_t bytes() const { return bytes_ + *reserved_; }  // includes retired data and staged kits
    const char* name(int slot) const { return slot >= 0 && slot < kSampleSlots ? names_[slot] : ""; }
    int retired() const { return nretired_; }
    uint32_t serial(int slot) const { return slot >= 0 && slot < kSampleSlots && owned_[slot] ? owned_[slot]->serial : 0; }
    // Retires every loaded slot `keep` does not mark (to make room for a project's samples).
    int retire_unused(const bool keep[kSampleSlots]);
    // The audition (15 SP6): acquire's slot for a file heard before it is assigned. A file this
    // loaded for itself is retired by the next audition or audition_end, unless an acquire took it
    // meanwhile (an assign of the same file, a project's samples).
    int audition(const char* dir, const char* name, SampleLoad& why);
    void audition_end();
    std::shared_ptr<ExpansionJob> prepare(const char* dir, const char* path, SampleLoad& why, uint64_t& estimate,
                                          bool may_evict = true);
    // -2 means another storage turn, -1 means failed, otherwise the published slot.
    int advance(ExpansionJob& job, bool preview, uint8_t& progress, SampleLoad& why);
    int audition_slot() const { return aud_slot_; }   // -1: none of its own

    // --- the audio thread ---------------------------------------------------------------------
    // Once a block, after the machines rendered: the slots its voices hold.
    void publish_use(const SampleUse& use);
    bool retention_requested() const { return refresh_.load(std::memory_order_acquire); }
    void publish_retained(const SampleUse& keep);
    void preview_pin(int slot) { if (slot >= 0 && slot < kSampleSlots) preview_pins_[slot >> 5].fetch_or(1u << (slot & 31)); }
    void preview_unpin() { for (auto& word : preview_pins_) word.store(0); }
    void preview_defer_unpin() {
        for (int i = 0; i < kSampleSlots / 32; i++) {
            // Publish the job's pin before removing the browser's pin: no eviction gap.
            preview_deferred_[i].fetch_or(preview_pins_[i].load());
            preview_pins_[i].store(0);
        }
    }
    void preview_release_deferred() { for (auto& word : preview_deferred_) word.store(0); }

private:
    // One writer per direction. The storage thread protects every acquired
    // slot until a subsequent complete ownership publication from the engine.
    std::atomic<bool> refresh_{false};
    std::atomic<uint32_t> retained_[kSampleSlots / 32]{};
    std::atomic<uint32_t> retained_seq_{0};
    uint32_t touched_[kSampleSlots]{};
    int acquire_once(const char* dir, const char* name, SampleLoad& why);
    void touch(int slot);
    bool reclaim(bool need_bytes);
    std::atomic<uint32_t> preview_pins_[kSampleSlots / 32]{};
    std::atomic<uint32_t> preview_deferred_[kSampleSlots / 32]{};
    struct Retired {
        SampleData* data;
        uint64_t epoch;
        uint16_t slot;
    };
    static constexpr int kMaxRetired = 2 * kSampleSlots;

    SampleLoad load_expansion(int slot, const char* dir, const char* name);
    SampleLoad install(int slot, const uint8_t* buf, size_t n, const char* name, int fd = -1);
    void free_data(SampleData* d);

    SampleTable table_;
    SampleData* owned_[kSampleSlots] = {};      // what each slot publishes (storage thread's view)
    char names_[kSampleSlots][kSamplePathLen] = {};
    Retired retired_[kMaxRetired] = {};
    int nretired_ = 0;
    uint64_t bytes_ = 0;
    uint64_t decode_limit_ = UINT64_MAX;
    // A cancelled storage job may outlive this store when the engine shuts down.
    std::shared_ptr<uint64_t> reserved_ = std::make_shared<uint64_t>(0);
    uint32_t serial_ = 0;
    int aud_slot_ = -1;          // the audition's own slot (audition)
    uint32_t aud_serial_ = 0;
    std::atomic<uint32_t> use_[kSampleSlots / 32] = {};
    std::atomic<uint64_t> epoch_{0};
};

}  // namespace kern
