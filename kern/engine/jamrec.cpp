// JAM REC (the STRATA port, ST6; STRATA app/storage.hpp "jam recording"): the ring, the audio
// side (Engine::jam_command, Engine::jam_block) and the storage side (JamWriter). jamrec.hpp has
// the protocol.
#include "jamrec.hpp"
#include "audio_file.hpp"

#include <cerrno>
#include <cmath>
#include <cstring>
#include <dirent.h>
#include <new>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "engine.hpp"

namespace kern {

// --- the ring ---------------------------------------------------------------------------------------

bool JamRing::init(uint32_t frames) {
    if (frames == 0 || (frames & (frames - 1)) != 0) return false;
    auto* next = new (std::nothrow) float[size_t(frames) * 2]();
    if (!next) return false;
    delete[] buf;
    buf = next;
    cap_ = frames;
    return true;
}

JamRing::~JamRing() { delete[] buf; }

bool JamRing::push(const float* in, int frames) {
    const uint32_t wi = w.load(std::memory_order_relaxed);
    const uint32_t ri = r.load(std::memory_order_acquire);
    if (frames <= 0 || cap_ - (wi - ri) < uint32_t(frames)) {
        if (frames > 0) dropped.store(dropped.load(std::memory_order_relaxed) + uint32_t(frames), std::memory_order_relaxed);
        return false;
    }
    for (int i = 0; i < frames; i++) {
        const uint32_t at = (wi + uint32_t(i)) & (cap_ - 1);
        buf[2 * at] = in[2 * i];
        buf[2 * at + 1] = in[2 * i + 1];
    }
    w.store(wi + uint32_t(frames), std::memory_order_release);
    return true;
}

// --- the audio side ---------------------------------------------------------------------------------

// Cmd::JamRec: a = 1 start (while recording: the hint how to stop), 0 stop.
void Engine::jam_command(const Command& c) {
    if (!jam_->capacity()) return;
    JamRing& g = *jam_;
    const uint8_t s = g.state.load(std::memory_order_acquire);
    if (c.a == 1) {
        if (s == JamRing::Recording) {
            toast("JAM REC is running: SHIFT + pad 4 stops it");
        } else if (s != JamRing::Idle) {
            toast("JAM REC: still saving the last jam");
        } else {
            g.dropped.store(0, std::memory_order_relaxed);
            jam_frames_ = 0;
            jam_seen_ = JamRing::Recording;
            jam_toasted_ = false;
            g.state.store(JamRing::Recording, std::memory_order_release);
            toast("JAM REC: recording the set");
        }
    } else if (c.a == 0) {
        uint8_t expect = JamRing::Recording;
        if (g.state.compare_exchange_strong(expect, JamRing::Stopping, std::memory_order_acq_rel)) {
            jam_seen_ = JamRing::Stopping;
            toast("JAM REC: saving");
        }
    }
}

// After the safety clamp: the block as the DAC gets it.
void Engine::jam_block(const float* out, int frames) {
    JamRing& g = *jam_;
    uint8_t s = g.state.load(std::memory_order_acquire);
    if (s == JamRing::Recording && g.push(out, frames)) jam_frames_ += uint64_t(frames);
    if (s == jam_seen_) return;
    auto why_text = [&g]() {
        return g.why.load(std::memory_order_relaxed) == JamRing::NoFolder ? "cannot write the Jams folder"
                                                                          : "the card is full or gone";
    };
    if (s == JamRing::Failed) {
        // The storage side gave up: from this block on nothing more is written, so it may close.
        uint8_t expect = JamRing::Failed;
        g.state.compare_exchange_strong(expect, JamRing::Stopping, std::memory_order_acq_rel);
        toast("JAM REC stopped: %s", why_text());
        jam_toasted_ = true;
        s = JamRing::Stopping;
    } else if (s == JamRing::Idle) {
        if (!jam_toasted_) {
            if (g.why.load(std::memory_order_relaxed) != JamRing::None) {
                toast("JAM REC stopped: %s", why_text());
            } else {
                const uint32_t secs = uint32_t(jam_frames_ / uint64_t(rate_ > 0.0f ? rate_ : 44100.0f));
                const uint32_t a = g.first.load(std::memory_order_relaxed);
                const uint32_t b = g.number.load(std::memory_order_relaxed);
                if (a != b) toast("Saved Jams/jam-%03u to jam-%03u (%u:%02u:%02u)", a, b, secs / 3600, secs / 60 % 60, secs % 60);
                else toast("Saved Jams/jam-%03u.wav (%u:%02u)", b, secs / 60, secs % 60);
            }
        }
        jam_toasted_ = true;
    }
    jam_seen_ = s;
}

// --- the storage side -------------------------------------------------------------------------------

namespace {

void put16(uint8_t* p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
void put32(uint8_t* p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

// The highest NNN of jam-NNN.wav in the folder (exFAT: any case).
uint32_t highest_jam(const char* folder) {
    uint32_t hi = 0;
    DIR* d = opendir(folder);
    if (d == nullptr) return 0;
    while (const dirent* e = readdir(d)) {
        const char* n = e->d_name;
        if (strncasecmp(n, "jam-", 4) != 0) continue;
        uint32_t v = 0;
        int i = 4;
        for (; n[i] >= '0' && n[i] <= '9' && i < 12; i++) v = v * 10 + uint32_t(n[i] - '0');
        if (i == 4 || strcasecmp(n + i, ".wav") != 0) continue;
        if (v > hi) hi = v;
    }
    closedir(d);
    return hi;
}

}  // namespace

JamWriter::~JamWriter() { close_file(); }

bool JamWriter::write_header() {
    uint8_t h[44];
    const uint32_t data = uint32_t(bytes_);
    std::memcpy(h, "RIFF", 4);
    put32(h + 4, 36 + data);
    std::memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    put16(h + 20, 1);                  // PCM
    put16(h + 22, 2);                  // stereo
    put32(h + 24, rate_);
    put32(h + 28, rate_ * 6);          // bytes a second
    put16(h + 32, 6);                  // bytes a frame
    put16(h + 34, 24);
    std::memcpy(h + 36, "data", 4);
    put32(h + 40, data);
    if (std::fseek(f_, 0, SEEK_SET) != 0) return false;
    const bool ok = std::fwrite(h, 1, sizeof h, f_) == sizeof h;
    return std::fseek(f_, 0, SEEK_END) == 0 && ok && std::fflush(f_) == 0;
}

bool JamWriter::close_file() {
    if (f_ == nullptr) return true;
    bool ok = std::ferror(f_) == 0;
    if (std::fflush(f_) != 0) ok = false;
    struct stat st{};
    if (::fstat(fileno(f_), &st) == 0 && st.st_size >= 44)
        bytes_ = uint64_t(st.st_size - 44) / 6 * 6;
    else ok = false;
    std::clearerr(f_); // repair the header, retaining the original failure in ok
    if (!write_header()) ok = false;
    if (::fsync(fileno(f_)) != 0) ok = false;
    if (std::fclose(f_) != 0) ok = false;
    f_ = nullptr;
    if (!ok) mark_audio_incomplete(path_);
    return ok;
}

bool JamWriter::open_next(JamRing& g, const char* dir, uint32_t rate) {
    char folder[512], path[600];
    std::snprintf(folder, sizeof folder, "%s/Jams", dir);
    ::mkdir(folder, 0755);   // fine if it is there
    if (next_ == 0) next_ = highest_jam(folder) + 1;
    for (int tries = 0; tries < 1000; tries++, next_++) {
        std::snprintf(path, sizeof path, "%s/jam-%03u.wav", folder, next_);
        struct stat st;
        if (::stat(path, &st) == 0) continue;   // never over an earlier jam
        f_ = std::fopen(path, "wb");
        break;
    }
    if (f_ == nullptr) return false;
    std::snprintf(path_, sizeof path_, "%s", path);
    rate_ = rate;
    bytes_ = header_at_ = sync_at_ = 0;
    if (!write_header()) {
        std::fclose(f_);
        f_ = nullptr;
        mark_audio_incomplete(path_);
        return false;
    }
    if (g.first.load(std::memory_order_relaxed) == 0) g.first.store(next_, std::memory_order_relaxed);
    g.number.store(next_, std::memory_order_relaxed);
    next_++;
    return true;
}

void JamWriter::fail(JamRing& g, JamRing::Why why) {
    close_file();
    if (path_[0]) mark_audio_incomplete(path_);
    failed_ = true;
    g.why.store(why, std::memory_order_relaxed);
    uint8_t expect = JamRing::Recording;
    g.state.compare_exchange_strong(expect, JamRing::Failed, std::memory_order_acq_rel);
}

bool JamWriter::drain(JamRing& g, const char* dir, uint32_t rate) {
    const uint32_t cap = g.capacity();
    uint32_t ri = g.r.load(std::memory_order_relaxed);
    const uint32_t wi = g.w.load(std::memory_order_acquire);
    while (ri != wi) {
        uint32_t n = wi - ri;
        if (n > uint32_t(kChunk)) n = uint32_t(kChunk);
        if (bytes_ + uint64_t(n) * 6 > limit_) {          // the file is full: the next one, no gap
            uint64_t room = (limit_ - bytes_) / 6;
            if (room == 0) {
                if (!close_file()) {
                    g.why.store(JamRing::WriteFailed, std::memory_order_relaxed);
                    return false;
                }
                if (!open_next(g, dir, rate)) return false;
                continue;
            }
            n = uint32_t(room);
        }
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t at = (ri + i) & (cap - 1);
            for (int ch = 0; ch < 2; ch++) {
                float s = g.buf[2 * at + uint32_t(ch)];
                s = s > 1.0f ? 1.0f : (s < -1.0f ? -1.0f : (s == s ? s : 0.0f));
                const int32_t v = int32_t(std::lrintf(s * 8388607.0f));
                uint8_t* p = conv_ + 6 * i + 3 * uint32_t(ch);
                p[0] = uint8_t(v);
                p[1] = uint8_t(v >> 8);
                p[2] = uint8_t(v >> 16);
            }
        }
        if (std::fwrite(conv_, 6, n, f_) != n) return false;
        ri += n;
        g.r.store(ri, std::memory_order_release);
        bytes_ += uint64_t(n) * 6;
    }
    if (bytes_ - header_at_ >= uint64_t(rate_) * 6 * 2) {    // every 2 s: a playable file so far
        if (!write_header()) return false;
        header_at_ = bytes_;
    }
    if (bytes_ - sync_at_ >= uint64_t(rate_) * 6 * 10) {     // every 10 s: on the card
        if (::fdatasync(fileno(f_)) != 0) return false;
        sync_at_ = bytes_;
    }
    return true;
}

bool JamWriter::service(JamRing& g, const char* dir, uint32_t rate) {
    const uint8_t s = g.state.load(std::memory_order_acquire);
    if (s == JamRing::Idle) return false;
    if (failed_) {   // nothing more goes to the card; the ring is let go until the audio side is done
        g.r.store(g.w.load(std::memory_order_acquire), std::memory_order_release);
        if (s == JamRing::Stopping) {
            failed_ = false;
            g.state.store(JamRing::Idle, std::memory_order_release);
        }
        return true;
    }
    if (f_ == nullptr) {   // Recording or Stopping: a new jam
        g.why.store(JamRing::None, std::memory_order_relaxed);
        g.first.store(0, std::memory_order_relaxed);
        if (!open_next(g, dir, rate)) {
            fail(g, JamRing::NoFolder);
            return true;
        }
    }
    const uint32_t before = g.r.load(std::memory_order_relaxed);
    if (!drain(g, dir, rate)) {
        fail(g, g.why.load(std::memory_order_relaxed) == JamRing::WriteFailed || f_ != nullptr
                    ? JamRing::WriteFailed : JamRing::NoFolder);
        return true;
    }
    if (s == JamRing::Stopping) {   // read after the state: every frame of the jam is in
        if (!close_file()) g.why.store(JamRing::WriteFailed, std::memory_order_relaxed);
        g.state.store(JamRing::Idle, std::memory_order_release);
        return true;
    }
    return g.r.load(std::memory_order_relaxed) != before;
}

void JamWriter::shutdown(JamRing& g, const char* dir, uint32_t rate) {
    uint8_t s = g.state.load(std::memory_order_acquire);
    if (s == JamRing::Recording || s == JamRing::Failed) g.state.store(JamRing::Stopping, std::memory_order_release);
    for (int i = 0; i < 4 && g.state.load(std::memory_order_acquire) != JamRing::Idle; i++) service(g, dir, rate);
}

}  // namespace kern
