// KERN: the sample bank (docs/concept/15-sampler.md §1, SP2). Samples whole in RAM, in 256 slots of
// a SampleTable the SAMPLER's voices read. The storage thread loads, publishes, retires and frees;
// the audio thread only reads published slots and, once a block, says which slots its voices still
// hold (publish_use). A retired sample is freed when the audio thread has finished two blocks since
// and none of its voices holds the slot: the audio thread never allocates and never frees.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "../core/sample_data.hpp"

namespace kern {

enum class SampleLoad : uint8_t { Ok, NoFile, NotWav, TooLong, OverBudget, NoMemory, NoSlot };
const char* sample_load_text(SampleLoad r);   // "NOT A WAV", ... for a toast; "" for Ok
bool sample_name_ok(const char* name);        // below Samples/: not absolute, no ".." part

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
    int acquire(const char* dir, const char* name, SampleLoad& why);
    // Loads a whole WAV file into `slot`, replacing (retiring) what it held. `name` is remembered
    // for acquire; null keeps the file path.
    SampleLoad load_file(int slot, const char* path, const char* name = nullptr);
    // The same from a file already in memory (tests, an audition buffer).
    SampleLoad load_memory(int slot, const uint8_t* buf, size_t n, const char* name);
    int find(const char* name) const;          // the slot loaded with `name`; -1 none
    int free_slot() const;                     // an empty slot; -1 none
    void retire(int slot);                     // unpublish; freed by a later collect
    int collect();                             // frees what the audio thread no longer holds; how many
    uint64_t bytes() const { return bytes_; }  // sample data loaded, retired ones included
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
    int audition_slot() const { return aud_slot_; }   // -1: none of its own

    // --- the audio thread ---------------------------------------------------------------------
    // Once a block, after the machines rendered: the slots its voices hold.
    void publish_use(const SampleUse& use);

private:
    struct Retired {
        SampleData* data;
        uint64_t epoch;
        uint16_t slot;
    };
    static constexpr int kMaxRetired = 2 * kSampleSlots;

    SampleLoad install(int slot, const uint8_t* buf, size_t n, const char* name);
    void free_data(SampleData* d);

    SampleTable table_;
    SampleData* owned_[kSampleSlots] = {};      // what each slot publishes (storage thread's view)
    char names_[kSampleSlots][kSamplePathLen] = {};
    Retired retired_[kMaxRetired] = {};
    int nretired_ = 0;
    uint64_t bytes_ = 0;
    uint32_t serial_ = 0;
    int aud_slot_ = -1;          // the audition's own slot (audition)
    uint32_t aud_serial_ = 0;
    std::atomic<uint32_t> use_[kSampleSlots / 32] = {};
    std::atomic<uint64_t> epoch_{0};
};

}  // namespace kern
