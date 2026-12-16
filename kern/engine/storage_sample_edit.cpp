// KERN: the storage thread's side of SAMPLE EDIT (docs/concept/32-sample-edit.md): reads the
// sample the engine named from the bank, runs the operation (core/sample_edit.hpp), writes the
// result to KERN-DATA/Samples/Edited/ as a new float WAV, loads it and answers with a SampleResult
// (audition 3). The original file and its bank slot are never touched.
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

#include <ctime>

#include "../core/sample_edit.hpp"
#include "engine.hpp"
#include "machine_bank.hpp"
#include "storage.hpp"

namespace kern {

namespace {

constexpr const char* kEditedDir = "Edited";   // below Samples/

const char* suffix_of(SampleEditOp op) {
    switch (op) {
        case SampleEditOp::Trim: return " trim";
        case SampleEditOp::Normalise: return " norm";
        case SampleEditOp::Reverse: return " rev";
        case SampleEditOp::FadeIn: return " fadein";
        case SampleEditOp::FadeOut: return " fadeout";
        case SampleEditOp::Chop: return " chop";
        default: return "";
    }
}

void push_answer(Engine& e, const SampleResult& r) {
    while (!e.from_samples.push(r)) {
        const timespec ts{0, 1000000};
        nanosleep(&ts, nullptr);
    }
}

// Prefer a file's own loop. Otherwise find the first attack and a whole number
// of bars at the detected pulse (or session tempo). Search ±3 ms for a quiet
// splice across both channels. All scanning stays on the storage thread.
bool propose_loop(const SampleData& d, float fallback, int bar16, SampleResult& r) {
    if (d.has_loop && d.loop_start < d.loop_end && d.loop_end < d.frames) {
        r.start = d.loop_start;
        r.end = d.loop_end + 1;
        return true;
    }
    const float peak = sample_peak(d.data, 0, d.frames, d.channels);
    if (peak < .0001f) return false;
    auto level = [&](uint32_t i) {
        const float* p = d.data + i * d.channels;
        return std::max(std::fabs(p[0]), std::fabs(p[d.channels - 1]));
    };
    uint32_t attack = 0;
    while (attack < d.frames && level(attack) < peak * .03f) ++attack;
    const uint32_t reach = uint32_t(d.rate) * 3 / 1000;
    r.start = attack;
    for (uint32_t i = attack; i > 0 && attack - i < reach; --i)
        if (level(i - 1) < level(r.start)) r.start = i - 1;
    if (!sample_detect_bpm(d, r.bpm, r.conf)) r.bpm = fallback;
    if (!(r.bpm > 0)) return false;
    const double beat = 60.0 * d.rate / r.bpm;
    const double available = (d.frames - r.start) * 1.01;
    double span = beat * std::max(1, bar16) * .25;
    if (span > available) span = beat;
    if (span > available) return false;
    while (2 * span <= available) span *= 2;
    const uint32_t line = std::min(d.frames, r.start + uint32_t(span + .5));
    const uint32_t lo = std::max(r.start + 1, line > reach ? line - reach : 0u);
    float best = 1e10f;
    for (uint32_t i = lo; i <= std::min(d.frames, line + reach); ++i) {
        const float cost = level(i - 1) + peak * .05f * std::fabs(float(i) - float(line)) / float(reach);
        if (cost < best) { best = cost; r.end = i; }
    }
    return r.end > r.start;
}

// "Edited/<stem><suffix>[ n].wav" below Samples/, a name no file has; false if none is free.
bool free_name(const char* root, const char* src, const char* suffix, char* rel, size_t n, char* full, size_t fn) {
    const char* base = std::strrchr(src, '/');
    base = base ? base + 1 : src;
    char stem[kSamplePathLen];
    std::snprintf(stem, sizeof stem, "%s", base);
    char* dot = std::strrchr(stem, '.');
    if (dot) *dot = 0;
    // Room for "Edited/", the suffix, " 99" and ".wav" inside kSamplePathLen - 1 characters.
    const size_t room = size_t(kSamplePathLen) - 1 - std::strlen(kEditedDir) - 1 - std::strlen(suffix) - 3 - 4;
    if (std::strlen(stem) > room) stem[room] = 0;
    for (int k = 1; k < 100; k++) {
        if (k == 1) std::snprintf(rel, n, "%s/%s%s.wav", kEditedDir, stem, suffix);
        else std::snprintf(rel, n, "%s/%s%s %d.wav", kEditedDir, stem, suffix, k);
        std::snprintf(full, fn, "%s/%s", root, rel);
        struct stat st;
        if (::stat(full, &st) != 0) return true;
    }
    return false;
}

}  // namespace

void Storage::sample_edit(Engine& e, const char* root, const StorageRequest& req) {
    SampleStore& st = e.machine_bank().samples();
    SampleResult* res = new SampleResult();
    res->audition = 3;
    res->track = req.slot;
    res->zone = int8_t(req.flag);
    res->op = req.edit.op;
    do {
        const SampleData* d = st.table().get(req.edit.bank_slot);
        if (d == nullptr || d->serial != req.edit.serial || d->data == nullptr) {
            res->err = 255;
            break;
        }
        const char* src = st.name(req.edit.bank_slot);
        if (expansion_path(src)) { res->err = 255; break; }
        const char* base = std::strrchr(src, '/');
        std::snprintf(res->what, sizeof res->what, "%s", base ? base + 1 : src);
        if (d->frames > uint32_t(d->rate) * uint32_t(kEditMaxSeconds)) {
            res->err = kEditErrTooLong;
            break;
        }
        const SampleEditOp op = SampleEditOp(req.edit.op);
        if (op == SampleEditOp::Bpm) {
            float bpm = 0.0f, conf = 0.0f;
            if (!sample_detect_bpm(*d, bpm, conf)) {
                res->err = kEditErrNoPulse;
                break;
            }
            res->bpm = bpm;
            res->conf = conf;
            res->ok = 1;
            break;
        }
        if (req.edit.preview && op == SampleEditOp::Trim) {
            res->ok = propose_loop(*d, req.edit.bpm, req.edit.amount, *res);
            if (!res->ok) res->err = kEditErrNoPoints;
            break;
        }
        SampleEditSpec spec;
        spec.op = op;
        spec.amount = req.edit.amount;
        if (op == SampleEditOp::Trim) {
            spec.start = req.edit.start;
            spec.end = req.edit.end;
        }
        uint32_t cues[kSampleMaxCues];
        int ncues = 0;
        if (op == SampleEditOp::Chop) {
            float bpm = req.edit.bpm;
            if (ChopMode(req.edit.chop) == ChopMode::Beats) {   // the sample's own tempo, else the project's
                float found = 0.0f, conf = 0.0f;
                if (sample_detect_bpm(*d, found, conf)) bpm = found;
                res->bpm = bpm;
            }
            ncues = sample_chop(*d, ChopMode(req.edit.chop), req.edit.amount, bpm, cues, kSampleMaxCues);
            if (ncues == 0) {
                res->err = kEditErrNoPoints;
                break;
            }
            if (req.edit.preview) {
                res->ncues = uint8_t(ncues);
                std::copy_n(cues, ncues, res->marks);
                res->ok = 1;
                break;
            }
        } else {
            ncues = sample_edit_cues(*d, spec, cues, kSampleMaxCues);
        }
        const uint32_t a = spec.start, b = spec.end == 0 || spec.end > d->frames ? d->frames : spec.end;
        if (op == SampleEditOp::Normalise) {
            const float pk = sample_peak(d->data, a, b, d->channels);
            res->peak_db = pk > 1e-6f ? 20.0f * std::log10(pk) : -120.0f;
        }
        const size_t samples = size_t(b > a ? b - a : 0) * size_t(d->channels);
        float* out = samples ? static_cast<float*>(std::malloc(samples * sizeof(float))) : nullptr;
        if (out == nullptr) {
            res->err = uint8_t(SampleLoad::NoMemory);
            break;
        }
        const uint32_t frames = sample_edit_render(*d, spec, out);
        if (frames == 0) {
            std::free(out);
            res->err = uint8_t(SampleLoad::NotWav);
            break;
        }
        const size_t bytes = wav_build_float(out, frames, d->channels, d->rate, d->root, cues, ncues, nullptr);
        uint8_t* wav = static_cast<uint8_t*>(std::malloc(bytes));
        if (wav == nullptr) {
            std::free(out);
            res->err = uint8_t(SampleLoad::NoMemory);
            break;
        }
        wav_build_float(out, frames, d->channels, d->rate, d->root, cues, ncues, wav);
        std::free(out);
        char rel[kSamplePathLen], full[640], dir[640];
        std::snprintf(dir, sizeof dir, "%s/%s", root, kEditedDir);
        if (::mkdir(dir, 0755) != 0 && errno != EEXIST) {
            std::free(wav);
            res->err = kEditErrWrite;
            break;
        }
        if (!free_name(root, src, suffix_of(op), rel, sizeof rel, full, sizeof full)) {
            std::free(wav);
            res->err = kEditErrWrite;
            break;
        }
        std::FILE* f = std::fopen(full, "wb");
        const bool wrote = f != nullptr && std::fwrite(wav, 1, bytes, f) == bytes;
        if (f != nullptr && std::fclose(f) != 0) {
            std::remove(full);
            std::free(wav);
            res->err = kEditErrWrite;
            break;
        }
        if (!wrote) {
            if (f != nullptr) std::remove(full);
            std::free(wav);
            res->err = kEditErrWrite;
            break;
        }
        // Loaded from the memory it was built in: no second read of the card.
        st.collect();
        const int slot = st.free_slot();
        SampleLoad why = SampleLoad::NoSlot;
        if (slot >= 0) why = st.load_memory(slot, wav, bytes, rel);
        std::free(wav);
        if (why != SampleLoad::Ok) {   // the file stays on the card; the zone keeps the old sample
            res->err = uint8_t(why);
            break;
        }
        SampleResultZone& z = res->z[0];
        std::snprintf(z.path, sizeof z.path, "%s", rel);
        z.slot = uint8_t(slot);
        z.root = req.edit.root;
        z.key_lo = 0;
        z.key_hi = 127;
        z.vel_lo = 1;
        z.vel_hi = 127;
        z.serial = st.serial(slot);
        res->n = 1;
        res->ncues = uint8_t(ncues);
        std::snprintf(res->what, sizeof res->what, "%s", std::strrchr(rel, '/') + 1);
        res->ok = 1;
    } while (false);
    push_answer(e, *res);
    delete res;
}

}  // namespace kern
