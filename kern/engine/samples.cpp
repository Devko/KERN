// KERN: the sample bank (engine/samples.hpp).
#include "samples.hpp"
#include "expansion.hpp"
#include "sample_stream.hpp"
#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <ctime>

#include "../core/sample_zones.hpp"
#include "../core/wav.hpp"

namespace kern {

const char* sample_load_text(SampleLoad r) {
    switch (r) {
        case SampleLoad::Ok: return "";
        case SampleLoad::Unsupported: return "NOT SUPPORTED";
        case SampleLoad::NoFile: return "NOT FOUND";
        case SampleLoad::NotWav: return "NOT A WAV KERN PLAYS";
        case SampleLoad::TooLong: return "LONGER THAN 10 MIN";
        case SampleLoad::OverBudget: return "SAMPLE MEMORY FULL";
        case SampleLoad::NoMemory: return "OUT OF MEMORY";
        case SampleLoad::NoSlot: return "ALL 256 SAMPLE SLOTS USED";
    }
    return "";
}

SampleStore::~SampleStore() {
    for (int s = 0; s < kSampleSlots; s++) {
        table_.slot[s].store(nullptr);
        free_data(owned_[s]);
        owned_[s] = nullptr;
    }
    for (int i = 0; i < nretired_; i++) free_data(retired_[i].data);
    nretired_ = 0;
}

void SampleStore::free_data(SampleData* d) {
    if (d == nullptr) return;
    if (d->kit) bytes_ -= free_kit(d->kit);
    else {
        bytes_ -= uint64_t(d->frames) * uint64_t(d->channels) * sizeof(float);
        std::free(const_cast<float*>(d->data));
    }
    delete d;
}

int SampleStore::find(const char* name) const {
    if (name == nullptr || name[0] == 0) return -1;
    for (int s = 0; s < kSampleSlots; s++)
        if (owned_[s] != nullptr && std::strncmp(names_[s], name, kSamplePathLen) == 0) return s;
    return -1;
}

int SampleStore::free_slot() const {
    for (int s = 0; s < kSampleSlots; s++)
        if (owned_[s] == nullptr) return s;
    return -1;
}

// A name stays below the Samples folder: no absolute path, no ".." part.
bool sample_name_ok(const char* name) {
    if (name == nullptr || name[0] == 0 || name[0] == '/' || name[0] == '\\') return false;
    for (const char* p = name; *p; p++) {
        const bool start = p == name || p[-1] == '/' || p[-1] == '\\';
        if (start && p[0] == '.' && p[1] == '.' && (p[2] == 0 || p[2] == '/' || p[2] == '\\')) return false;
    }
    return true;
}

void SampleStore::publish_retained(const SampleUse& keep) {
    refresh_.store(false, std::memory_order_release);
    retained_seq_.fetch_add(1);
    for (int w = 0; w < kSampleSlots / 32; ++w) retained_[w].store(keep.bits[w]);
    retained_seq_.fetch_add(1);
}

void SampleStore::touch(int slot) {
    const uint32_t seq = retained_seq_.load();
    touched_[slot] = seq + (seq & 1u);   // exclude a publication already in progress
    refresh_.store(true, std::memory_order_release);
}

bool SampleStore::reclaim(bool need_bytes) {
    refresh_.store(true, std::memory_order_release);
    const uint32_t seq = retained_seq_.load();
    if (!seq || (seq & 1u)) return false;
    SampleUse keep{};
    for (int w = 0; w < kSampleSlots / 32; ++w)
        keep.bits[w] = retained_[w].load() | use_[w].load() | preview_pins_[w].load() | preview_deferred_[w].load();
    if (seq != retained_seq_.load()) return false;
    int count = 0;
    for (int slot = 0; slot < kSampleSlots; ++slot) {
        if (!owned_[slot] || keep.has(slot) || slot == aud_slot_ || touched_[slot] == seq) continue;
        retire(slot);
        if (!owned_[slot]) ++count;
    }
    // Slot reuse is immediate. Byte credit waits for the audio reader's two-block
    // grace period. Bound the wait even if audio has stopped or a voice persists.
    if (need_bytes && nretired_) {
        const timespec pause{0, 1000000};
        for (int i = 0; i < 12 && !collect(); ++i) nanosleep(&pause, nullptr);
        collect();
    }
    return count != 0;
}

int SampleStore::acquire(const char* dir, const char* name, SampleLoad& why, bool may_evict) {
    int slot = acquire_once(dir, name, why);
    if (slot < 0 && may_evict && (why == SampleLoad::NoSlot || why == SampleLoad::OverBudget) &&
        reclaim(why == SampleLoad::OverBudget))
        slot = acquire_once(dir, name, why);
    if (slot >= 0) touch(slot);
    return slot;
}

int SampleStore::acquire_once(const char* dir, const char* name, SampleLoad& why) {
    why = SampleLoad::Ok;
    if (!sample_name_ok(name)) {
        why = SampleLoad::NoFile;
        return -1;
    }
    const bool expansion = expansion_path(name);
    if (expansion && std::strlen(name) >= kSamplePathLen) {
        why = SampleLoad::Unsupported;
        return -1;
    }
    const int have = find(name);
    if (have >= 0) {
        if (expansion && !expansion_present(dir ? dir : ".", name, owned_[have]->kit)) {
            why = SampleLoad::NoFile;
            return -1;
        }
        if (have == aud_slot_) aud_slot_ = -1;   // wanted now: no longer the audition's to retire
        return have;
    }
    collect();
    const int s = free_slot();
    if (s < 0) {
        why = SampleLoad::NoSlot;
        return -1;
    }
    if (expansion) {
        why = load_expansion(s, dir ? dir : ".", name);
        return why == SampleLoad::Ok ? s : -1;
    }
    char path[512];
    std::snprintf(path, sizeof path, "%s/%s", dir ? dir : ".", name);
    why = load_file(s, path, name);
    return why == SampleLoad::Ok ? s : -1;
}

SampleLoad SampleStore::load_file(int slot, const char* path, const char* name) {
    if (slot < 0 || slot >= kSampleSlots) return SampleLoad::NoSlot;
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return SampleLoad::NoFile;
    const auto r = install(slot, nullptr, 0, name ? name : path, fd);
    close(fd);
    return r;
}

SampleLoad SampleStore::load_memory(int slot, const uint8_t* buf, size_t n, const char* name) {
    if (slot < 0 || slot >= kSampleSlots) return SampleLoad::NoSlot;
    return install(slot, buf, n, name ? name : "");
}

SampleLoad SampleStore::install(int slot, const uint8_t* buf, size_t n, const char* name, int fd) {
    WavInfo w;
    uint64_t need;
    if (fd >= 0) {
        const auto r = sample_header(fd, w, need);
        if (r != SampleLoad::Ok) return r;
    } else {
        if (!wav_parse(buf, n, w)) return SampleLoad::NotWav;
        if (uint64_t(w.frames) > uint64_t(w.rate) * kMaxSeconds) return SampleLoad::TooLong;
        need = uint64_t(w.frames) * uint64_t(w.channels) * sizeof(float);
    }
    collect();
    // File reads stream into the PCM buffer. Memory loads retain the encoded WAV as well.
    if (bytes() + need > kBudgetBytes || bytes() + need + n > decode_limit_) return SampleLoad::OverBudget;
    if (owned_[slot] != nullptr && nretired_ == kMaxRetired) return SampleLoad::NoSlot;   // nowhere to retire to
    float* data = static_cast<float*>(std::malloc(size_t(need)));
    SampleData* d = data ? new (std::nothrow) SampleData : nullptr;
    if (d == nullptr) {
        std::free(data);
        return SampleLoad::NoMemory;
    }
    if (fd < 0) wav_decode(buf, w, data);
    else if (!sample_decode(fd, w, data)) {
        std::free(data);
        delete d;
        return SampleLoad::NotWav;
    }
    // Compare the same number of frames even when one file is stereo.
    double square = 0;
    const size_t count = size_t(w.frames) * size_t(w.channels);
    for (size_t i = 0; i < count; ++i) square += double(data[i]) * data[i];
    d->rms = count ? float(std::sqrt(square / double(count))) : 0.f;
    d->data = data;
    d->serial = ++serial_;
    d->frames = w.frames;
    d->channels = w.channels;
    d->rate = w.rate;
    d->root = w.root_note;
    d->has_loop = w.has_loop;
    d->loop_start = w.loop_start;
    d->loop_end = w.loop_end;
    d->ncues = w.ncues < kSampleMaxCues ? w.ncues : kSampleMaxCues;
    for (int i = 0; i < d->ncues; i++) d->cues[i] = w.cues[i];
    if (d->ncues == 0) {   // AUTO slices without cue markers: the onsets in the audio (15 §2)
        d->ncues = sample_onsets(data, w.frames, w.channels, w.rate, d->cues, kSampleMaxCues);
        d->cues_found = d->ncues > 0;
    }
    bytes_ += need;
    retire(slot);   // what the slot held, if anything
    owned_[slot] = d;
    std::snprintf(names_[slot], kSamplePathLen, "%s", name ? name : "");
    table_.slot[slot].store(d, std::memory_order_seq_cst);
    touch(slot);
    return SampleLoad::Ok;
}

void SampleStore::retire(int slot) {
    if (slot < 0 || slot >= kSampleSlots || owned_[slot] == nullptr) return;
    if (nretired_ == kMaxRetired) collect();
    if (nretired_ == kMaxRetired) return;   // 512 retired and still held: the slot stays as it is
    table_.slot[slot].store(nullptr, std::memory_order_seq_cst);
    retired_[nretired_++] = Retired{owned_[slot], epoch_.load(std::memory_order_seq_cst), uint16_t(slot)};
    owned_[slot] = nullptr;
    names_[slot][0] = 0;
}

int SampleStore::audition(const char* dir, const char* name, SampleLoad& why) {
    const int have = find(name);
    const bool had = have >= 0;
    if (had && have == aud_slot_) {   // the same file again: keep it, still the audition's
        why = SampleLoad::Ok;
        return aud_slot_;
    }
    audition_end();
    const int s = acquire(dir, name, why);
    if (s >= 0 && !had) {
        aud_slot_ = s;
        aud_serial_ = serial(s);
    }
    return s;
}

void SampleStore::audition_end() {
    // The slot may have been retired since (a project's load made room) and taken by another
    // file: only the file this audition loaded goes.
    if (aud_slot_ >= 0 && owned_[aud_slot_] != nullptr && serial(aud_slot_) == aud_serial_) retire(aud_slot_);
    aud_slot_ = -1;
    aud_serial_ = 0;
}

int SampleStore::retire_unused(const bool keep[kSampleSlots]) {
    int n = 0;
    for (int s = 0; s < kSampleSlots; s++) {
        if (owned_[s] == nullptr || keep[s] ||
            ((preview_pins_[s >> 5].load() | preview_deferred_[s >> 5].load()) & (1u << (s & 31)))) continue;
        retire(s);
        n += owned_[s] == nullptr ? 1 : 0;
    }
    return n;
}

int SampleStore::collect() {
    const uint64_t now = epoch_.load(std::memory_order_seq_cst);
    int freed = 0;
    int k = 0;
    for (int i = 0; i < nretired_; i++) {
        const Retired& r = retired_[i];
        // Two whole blocks since the retire: a voice that took the pointer before it was cleared
        // shows in the use bits published after `now`'s block.
        const bool held = (use_[r.slot >> 5].load(std::memory_order_seq_cst) >> (r.slot & 31) & 1u) != 0;
        if (now >= r.epoch + 2 && !held) {
            free_data(r.data);
            freed++;
        } else {
            retired_[k++] = r;
        }
    }
    nretired_ = k;
    return freed;
}

void SampleStore::publish_use(const SampleUse& use) {
    for (int w = 0; w < kSampleSlots / 32; w++) use_[w].store(use.bits[w], std::memory_order_seq_cst);
    epoch_.fetch_add(1, std::memory_order_seq_cst);
}

}  // namespace kern
