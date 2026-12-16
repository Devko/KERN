// RESAMPLE (BACKLOG SM2, docs/concept/22-resample.md): the audio side (Engine::resample_*), on
// JAM REC's ring, and the storage side (TakeWriter). resample.hpp has the protocol.
#include "resample.hpp"
#include "audio_file.hpp"

#include <cmath>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../core/machines.hpp"
#include "engine.hpp"
#include "input_looper.hpp"
#include "machine_bank.hpp"
#include "sample_browser.hpp"
#include "samples.hpp"

namespace kern {

namespace {

constexpr uint8_t kNoTrack = 0xFF;   // TakeRing::track: the take's track plays no samples: file only

bool takes_samples(const Project& p, int t) {
    return t >= 0 && t < p.track_count && machine_has(MachineId(p.tracks[t].machine), kMachSampleMap);
}

// A track tap is isolated. The master includes every track and the audition bus.
// Recheck before writing each block in case the source changes mid-take.
bool expansion_source(const Project& p, int source, int preview, bool audition) {
    if (source == kTakeLooper || source == kResampleInput) return false;
    const bool master = source == kResampleMaster;
    const int track = source - kResampleTrack0;
    if ((preview >= 0 && (master || track == preview)) || (master && audition)) return true;
    const int end = master ? p.track_count : track + 1;
    if (end > p.track_count) return true;
    for (int t = master ? 0 : track; t < end; ++t) {
        const auto& map = p.tracks[t].smap;
        for (int i = 0; i < map.nzones; ++i) {
            const auto idx = map.zones[i].slot;
            if (idx < kProjectSamples && expansion_path(p.sample_path[idx])) return true;
        }
    }
    return false;
}

void source_name(char* out, size_t n, int src) {
    if (src == kTakeLooper) std::snprintf(out, n, "LOOPER");
    else if (src == kResampleMaster) std::snprintf(out, n, "MASTER");
    else if (src == kResampleInput) std::snprintf(out, n, "INPUT");
    else std::snprintf(out, n, "T%d", src - kResampleTrack0 + 1);
}

}  // namespace

// --- the audio side ---------------------------------------------------------------------------------

void Engine::set_input(const float* stereo) {
    in_ = stereo;
    if (!stereo && input_present_) {
        input_monitor_enabled_ = false;
        input_monitor_dirty_ = true;
        if (il_) il_->pause_monitor();
        rs_in_peak_ = 0.0f;
    }
    input_present_ = stereo != nullptr;
}

// The track whose bounce tap the mixer fills this block, or -1.
int Engine::rs_tap_track() const {
    if (rs_phase_ != 1 && rs_phase_ != 2) return -1;
    const int t = rs_src_ - kResampleTrack0;
    return t >= 0 && t < live_->track_count ? t : -1;
}

// The frame of a bar line (384 ticks from PLAY) inside this block, or -1. A block holds at most one.
int Engine::rs_bar_line(double st0, int frames) const {
    if (!playing_) return -1;
    const double tpb = 1.0 / double(tick_frames());   // ticks a frame
    const double next = std::ceil(st0 / bar_ticks());
    if (next < 0.0) return -1;   // a count-in's bar lines come before PLAY's first bar
    const double at = (next * bar_ticks() - st0) / tpb;
    return at >= 0.0 && at < double(frames) ? int(at) : -1;
}

void Engine::rs_end(bool drop) {
    TakeRing& g = *take_;
    g.abort.store(drop ? 1 : 0, std::memory_order_relaxed);
    uint8_t expect = JamRing::Recording;
    if (!g.state.compare_exchange_strong(expect, JamRing::Stopping, std::memory_order_acq_rel)) {
        expect = JamRing::Failed;
        g.state.compare_exchange_strong(expect, JamRing::Stopping, std::memory_order_acq_rel);
    }
    rs_phase_ = 3;
    if (drop) toast("RESAMPLE: take dropped");
    else toast("RESAMPLE: saving");
}

uint8_t Engine::rs_destination(int t) const {
    if (rs_file_only_) return kTakeFile;
    if (!takes_samples(*live_, t)) return kTakeNoSamples;
    const auto& tr = live_->tracks[t];
    if (MachineId(tr.machine) == MachineId::Rack) {
        for (int pad = 0; pad < kRackPads; ++pad)
            if (sample_zone_pad(tr.smap, kRackFirstNote + pad) < 0) return kTakeAssign;
        return kTakeRackFull;
    }
    if (tr.smap.nzones == 1) {
        const int index = tr.smap.zones[0].slot;
        if (index < kProjectSamples && xpm_path(live_->sample_path[index])) return kTakeMulti;
    }
    return tr.smap.nzones > 1 ? kTakeMulti : kTakeAssign;
}

void Engine::rs_arm_target(int t) {
    rs_instrument_ = false;
    rs_track_ = uint8_t(t);
    rs_destination_ = rs_destination(t);
    rs_machine_ = uint8_t(live_->tracks[t].machine);
    rs_map_ = live_->tracks[t].smap;
}

// An edit made between arming and the storage reply must survive the recording.
uint8_t Engine::rs_current_target() const {
    if (rs_destination_ != kTakeAssign) return rs_destination_;
    if (rs_track_ >= live_->track_count || (rs_instrument_ && rs_instrument_edit_ != edit_seq_)) return kTakeChanged;
    const auto& tr = live_->tracks[rs_track_];
    return uint8_t(tr.machine) == rs_machine_ && !std::memcmp(&tr.smap, &rs_map_, sizeof rs_map_)
        ? kTakeAssign : kTakeChanged;
}

void Engine::resample_command(const Command& c) {
    if (!take_->capacity()) return;
    const Project& p = *live_;
    if (c.type == Cmd::ResampleSet) {
        int v = c.b == 1 ? (c.param == kResampleSource ? rs_source_ : c.param == kResampleLength ? rs_len_ : rs_start_) + c.a : c.a;
        char name[16];
        switch (c.param) {
            case kResampleDestination:
                if (rs_phase_) { toast("CAPTURE: destination locked"); return; }
                rs_file_only_ = c.a != 0;
                toast(rs_file_only_ ? "CAPTURE: file only" : "CAPTURE: assign when safe");
                return;
            case kResampleSource: {
                const int hi = kResampleTrack0 + p.track_count - 1;
                v = v < 0 ? 0 : (v > hi ? hi : v);
                if (v == rs_source_) return;
                rs_source_ = uint8_t(v);
                source_name(name, sizeof name, v);
                toast("Resample source: %s", name);
                return;
            }
            case kResampleLength:
                v = v < 0 ? 0 : (v >= kResampleLengths ? kResampleLengths - 1 : v);
                if (v == rs_len_) return;
                rs_len_ = uint8_t(v);
                toast("Resample length: %s", resample_length_name(v));
                return;
            case kResampleStart:
                v = v < 0 ? 0 : (v >= kResampleStarts ? kResampleStarts - 1 : v);
                if (v == rs_start_) return;
                rs_start_ = uint8_t(v);
                toast("Resample start: %s", resample_start_name(v));
                return;
            default: return;
        }
    }
    TakeRing& g = *take_;
    const bool instrument = c.param == kResampleInstrument;
    if (instrument && rs_phase_) return;
    switch (rs_phase_) {
        case 0: {   // idle: arm
            if (c.a != 1) return;
            if (g.state.load(std::memory_order_acquire) != JamRing::Idle) {
                toast("RESAMPLE: still saving the last take");
                return;
            }
            const int source = instrument ? kResampleTrack0 + c.track : rs_source_;
            if (instrument && c.track >= p.track_count) return;
            if (source == kResampleInput && !input_present_) {
                toast("RESAMPLE: no audio input");
                return;
            }
            if (source >= kResampleTrack0 && source - kResampleTrack0 >= p.track_count) {
                toast("RESAMPLE: no track %d", rs_source_ - kResampleTrack0 + 1);
                return;
            }
            if (expansion_source(p, source, hear_.track, aud_state_ && aud_entry_ >= 0)) {
                toast("RESAMPLE: expansion or preview in source");
                return;
            }
            const int t = instrument ? sample_free_track(c.track) :
                          c.track < p.track_count ? c.track : (p.selected < p.track_count ? p.selected : 0);
            if (t < 0) { toast("No empty track for instrument"); return; }
            rs_arm_target(t);
            if (instrument) {
                rs_instrument_ = true;
                rs_instrument_edit_ = edit_seq_;
                rs_destination_ = kTakeAssign;
            }
            rs_src_ = uint8_t(source);
            rs_take_start_ = rs_start_;
            rs_take_len_ = rs_len_;
            rs_phase_ = 1;
            char name[16];
            source_name(name, sizeof name, rs_src_);
            const char* when = rs_start_ == kResampleNow ? "now"
                             : rs_start_ == kResampleLevelStart ? "at the level"
                             : (playing_ ? "at the bar" : "with PLAY");
            if (rs_destination_ == kTakeAssign) toast("RESAMPLE %s into T%d %s", name, t + 1, when);
            else toast("RESAMPLE %s %s (file only)", name, when);
            return;
        }
        case 1:   // armed: any press lets it go
            rs_phase_ = 0;
            toast("RESAMPLE: cancelled");
            return;
        case 2:   // recording
            if (c.a == 2) {
                rs_end(true);
            } else if (c.a == 1 && rs_grid_ && playing_ && !rs_ending_) {
                rs_bars_left_ = 1;   // the next bar line ends it: whole bars
                rs_ending_ = true;
                toast("RESAMPLE: ends at the bar (again: now)");
            } else {
                rs_end(false);
            }
            return;
        default:
            if (c.a == 1) toast("RESAMPLE: still saving");
            return;
    }
}

// After the clamp, with JAM REC: `out` the block as the DAC gets it; the track's tap and the input
// as this block left them; `st0` the block's first tick.
void Engine::resample_block(const float* out, int frames, double st0) {
    if (in_ != nullptr) {   // the input meter, whatever the source
        float pk = rs_in_peak_;
        for (int i = 0; i < 2 * frames; i++) {
            const float a = std::fabs(in_[i]);
            pk = a > pk ? a : pk;
        }
        rs_in_peak_ = pk;
    }
    TakeRing& g = *take_;
    const uint8_t s = g.state.load(std::memory_order_acquire);
    if (s == JamRing::Failed && (rs_phase_ == 2 || rs_phase_ == 3)) {
        // The storage side gave up: from this block on nothing more is written, so it may let go.
        uint8_t expect = JamRing::Failed;
        g.state.compare_exchange_strong(expect, JamRing::Stopping, std::memory_order_acq_rel);
        rs_phase_ = 3;
        toast("RESAMPLE stopped: %s", g.why.load(std::memory_order_relaxed) == JamRing::NoFolder
                                          ? "cannot write Samples/Resample"
                                          : "the card is full or gone");
        return;
    }
    if (rs_phase_ == 3) {   // saving: the storage thread answers through from_samples, then Idle
        if (s == JamRing::Idle) rs_phase_ = 0;
        return;
    }
    if (rs_phase_ == 0) return;
    if (expansion_source(*live_, rs_src_, hear_.track, aud_state_ && aud_entry_ >= 0)) {
        if (rs_phase_ == 2) rs_end(true);
        else rs_phase_ = 0;
        toast("RESAMPLE: expansion or preview in source");
        return;
    }

    // The source's block, interleaved L R.
    const float* src = out;
    if (rs_src_ == kResampleInput) {
        if (in_ != nullptr) {
            src = in_;
        } else {
            std::memset(rs_mix_, 0, sizeof(float) * size_t(2 * frames));
            src = rs_mix_;
        }
    } else if (rs_src_ == kTakeLooper) {
        src = il_raw_;   // the loop's layers at unity, from the block the looper just made
    } else if (rs_src_ >= kResampleTrack0) {
        const float* l = rs_tap_;
        const float* r = rs_tap_ + kBlock;
        for (int i = 0; i < frames; i++) {
            rs_mix_[2 * i] = l[i];
            rs_mix_[2 * i + 1] = r[i];
        }
        src = rs_mix_;
    }

    const int bar = rs_bar_line(st0, frames);
    int from = 0;
    if (rs_phase_ == 1) {   // armed: does it start in this block?
        int at = -1;
        if (rs_take_start_ == kStartLoop) {   // the looper's export: the frame the loop reads its first
            if (il_ == nullptr || !il_->has_loop()) {
                rs_phase_ = 0;
                toast("LOOPER: export cancelled, no loop");
                return;
            }
            at = il_->wrap_frame();
        } else if (rs_take_start_ == kResampleNow) {
            at = 0;
        } else if (rs_take_start_ == kResampleBar) {
            at = bar;
        } else {
            for (int i = 0; i < frames && at < 0; i++)
                if (std::fabs(src[2 * i]) > kResampleLevel || std::fabs(src[2 * i + 1]) > kResampleLevel) at = i;
        }
        if (at < 0) return;
        const bool loop_take = rs_take_start_ == kStartLoop;
        const int bars = loop_take ? il_->bars() : kResampleBars[rs_take_len_ < kResampleLengths ? rs_take_len_ : 0];
        rs_grid_ = rs_take_start_ == kResampleBar;
        rs_bars_left_ = rs_grid_ ? bars : 0;
        // a loop's export is exactly one cycle: its frames, whatever the tempo is now
        rs_target_ = loop_take ? uint64_t(il_->length()) : (rs_grid_ ? 0 : uint64_t(double(bars) * bar_ticks() * double(tick_frames()) + 0.5));
        rs_bar_frames_ = loop_take ? float(il_->length()) : float(bar_ticks()) * tick_frames();
        rs_ending_ = false;
        rs_frames_ = 0;
        g.dropped.store(0, std::memory_order_relaxed);
        g.why.store(JamRing::None, std::memory_order_relaxed);
        g.abort.store(0, std::memory_order_relaxed);
        g.track.store(rs_current_target() == kTakeAssign ? rs_track_ : kNoTrack, std::memory_order_relaxed);
        g.bars.store((rs_grid_ || (loop_take && il_->grid())) ? uint8_t(bars) : 0, std::memory_order_relaxed);
        g.bpm_x10.store(uint16_t((loop_take ? il_->bpm() : tempo()) * 10.0f + 0.5f), std::memory_order_relaxed);
        g.state.store(JamRing::Recording, std::memory_order_release);
        rs_phase_ = 2;
        from = at;
        char name[16];
        source_name(name, sizeof name, rs_src_);
        toast("RESAMPLE: recording %s", name);
    } else if (rs_grid_ && bar >= 0 && rs_bars_left_ > 0 && --rs_bars_left_ == 0) {
        rs_stop_at_ = bar;   // its last bar line: the take ends here
    }

    int to = frames;
    bool end = false;
    if (rs_grid_ && !playing_) {   // STOP: the take on the bar grid ends where the transport did
        to = from;
        end = true;
    } else if (rs_stop_at_ >= 0) {
        to = rs_stop_at_ > from ? rs_stop_at_ : from;
        end = true;
    } else if (rs_target_ > 0 && rs_frames_ + uint64_t(to - from) >= rs_target_) {
        to = from + int(rs_target_ - rs_frames_);
        end = true;
    }
    const uint64_t most = uint64_t(SampleStore::kMaxSeconds) * uint64_t(rate_ > 0.0f ? rate_ : 44100.0f);
    if (rs_frames_ + uint64_t(to - from) >= most) {
        to = from + int(most - rs_frames_);
        end = true;
    }
    rs_stop_at_ = -1;
    if (to > from && g.push(src + 2 * from, to - from)) rs_frames_ += uint64_t(to - from);
    if (end) rs_end(false);
}

// The storage thread's answer: the take loaded (z[0]), saved only (n 0), or a failure.
void Engine::resample_result(const SampleResult& r) {
    const char* base = std::strrchr(r.z[0].path, '/');
    base = base ? base + 1 : r.what;
    if (!r.ok) {
        if (r.err == uint8_t(SampleLoad::NoFile)) toast("RESAMPLE: nothing recorded");
        else toast("RESAMPLE %.24s: %s", r.what, sample_load_text(SampleLoad(r.err)));
        return;
    }
    if (r.n == 0 || rs_current_target() != kTakeAssign || r.track != rs_track_) {
        if (rs_destination_ == kTakeNoSamples) toast("Saved %.24s (T%d: no samples)", r.what, int(rs_track_) + 1);
        else toast("Saved %.24s (file only)", r.what);
        return;
    }
    if (rs_instrument_) {
        if (sample_free_track(rs_src_ - kResampleTrack0) != rs_track_ ||
            !sample_instrument(r, rs_track_, false)) toast("Saved %.24s (file only)", base);
        return;
    }
    const int placed = sample_place(r);
    if (placed < 0) {   // the track changed machine meanwhile: the file stays on the card
        toast("Saved %.24s (T%d: no samples)", base, int(r.track) + 1);
        return;
    }
    if (placed == 0) return;   // no room in the project (said)
    toast("%s: %.24s", track_shown(*live_, r.track).s, base);
}

void Engine::build_view_resample(EngineView& v) {
    const TakeRing& g = *take_;
    v.rs_state = rs_phase_;
    v.rs_source = rs_source_;
    v.rs_length = rs_len_;
    v.rs_start = rs_start_;
    v.rs_track = rs_track_;
    v.rs_file_only = rs_file_only_ && !(rs_phase_ && rs_instrument_);
    v.rs_destination = rs_phase_ ? rs_current_target() : rs_destination(live_->selected);
    v.rs_input = input_present_ ? 1 : 0;
    v.rs_number = uint16_t(g.number.load(std::memory_order_relaxed));
    v.rs_frames = uint32_t(rs_frames_);
    v.rs_dropped = g.dropped.load(std::memory_order_relaxed);
    v.rs_bars_done = rs_bar_frames_ > 0.0f ? float(double(rs_frames_) / double(rs_bar_frames_)) : 0.0f;
    v.rs_in_peak = rs_in_peak_;
    v.rs_take_source = rs_src_;
    v.rs_take_length = rs_take_len_;
    v.rs_take_start = rs_take_start_;
    v.rs_take_flags = 0;
    if (rs_phase_ != 0) {
        const bool armed = rs_phase_ == 1;
        if (rs_src_ == kTakeLooper) v.rs_take_flags |= kResampleTakeLoop;
        if (armed ? rs_take_start_ == kResampleBar : rs_grid_) v.rs_take_flags |= kResampleTakeGrid;
        if (!armed && rs_ending_) v.rs_take_flags |= kResampleTakeEnding;
        if (rs_current_target() == kTakeAssign && (armed || g.track.load(std::memory_order_relaxed) != kNoTrack))
            v.rs_take_flags |= kResampleTakeAssign;
    }
    rs_in_peak_ = 0.0f;
}

// --- the storage side -------------------------------------------------------------------------------

namespace {

void put16(uint8_t* p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
void put32(uint8_t* p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

// The highest NNN of rs-NNN*.wav in the folder (exFAT: any case).
uint32_t highest_take(const char* folder) {
    uint32_t hi = 0;
    DIR* d = opendir(folder);
    if (d == nullptr) return 0;
    while (const dirent* e = readdir(d)) {
        const char* n = e->d_name;
        if (strncasecmp(n, "rs-", 3) != 0) continue;
        const size_t len = std::strlen(n);
        if (len < 8 || strcasecmp(n + len - 4, ".wav") != 0) continue;
        uint32_t v = 0;
        int i = 3;
        for (; n[i] >= '0' && n[i] <= '9' && i < 11; i++) v = v * 10 + uint32_t(n[i] - '0');
        if (i == 3) continue;
        if (v > hi) hi = v;
    }
    closedir(d);
    return hi;
}

constexpr int kHeader = 58;   // RIFF, fmt (18: float), fact, data

}  // namespace

TakeWriter::~TakeWriter() { close_file(); }

bool TakeWriter::write_header() {
    uint8_t h[kHeader];
    const uint32_t data = uint32_t(bytes_);
    std::memcpy(h, "RIFF", 4);
    put32(h + 4, kHeader - 8 + data);
    std::memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 18);
    put16(h + 20, 3);                  // IEEE float
    put16(h + 22, 2);                  // stereo
    put32(h + 24, rate_);
    put32(h + 28, rate_ * 8);          // bytes a second
    put16(h + 32, 8);                  // bytes a frame
    put16(h + 34, 32);
    put16(h + 36, 0);                  // no extension
    std::memcpy(h + 38, "fact", 4);
    put32(h + 42, 4);
    put32(h + 46, data / 8);           // frames
    std::memcpy(h + 50, "data", 4);
    put32(h + 54, data);
    if (std::fseek(f_, 0, SEEK_SET) != 0) return false;
    const bool ok = std::fwrite(h, 1, sizeof h, f_) == sizeof h;
    return std::fseek(f_, 0, SEEK_END) == 0 && ok && std::fflush(f_) == 0;
}

bool TakeWriter::close_file() {
    if (f_ == nullptr) return true;
    bool ok = std::ferror(f_) == 0;
    if (std::fflush(f_) != 0) ok = false;
    struct stat st{};
    if (::fstat(fileno(f_), &st) == 0 && st.st_size >= kHeader)
        bytes_ = uint64_t(st.st_size - kHeader) / 8 * 8;
    else ok = false;
    std::clearerr(f_);
    if (!write_header()) ok = false;
    if (::fsync(fileno(f_)) != 0) ok = false;
    if (std::fclose(f_) != 0) ok = false;
    f_ = nullptr;
    if (!ok) mark_audio_incomplete(path_);
    return ok;
}

bool TakeWriter::open_next(TakeRing& g, const char* dir, uint32_t rate) {
    char folder[512];
    std::snprintf(folder, sizeof folder, "%s/Samples", dir);
    ::mkdir(folder, 0755);   // fine if it is there
    std::snprintf(folder, sizeof folder, "%s/Samples/%s", dir, kFolder);
    ::mkdir(folder, 0755);
    if (next_ == 0) next_ = highest_take(folder) + 1;
    // A take on the bar grid says its tempo in the name ("rs-012-120bpm.wav"), for LOOP (17 LO5).
    char tail[24] = ".wav";
    const uint32_t bpm = g.bpm_x10.load(std::memory_order_relaxed);
    if (g.bars.load(std::memory_order_relaxed) > 0 && bpm > 0) {
        if (bpm % 10 == 0) std::snprintf(tail, sizeof tail, "-%ubpm.wav", bpm / 10);
        else std::snprintf(tail, sizeof tail, "-%u.%ubpm.wav", bpm / 10, bpm % 10);
    }
    for (int tries = 0; tries < 1000; tries++, next_++) {
        std::snprintf(rel_, sizeof rel_, "%s/rs-%03u%s", kFolder, next_, tail);
        std::snprintf(path_, sizeof path_, "%s/Samples/%s", dir, rel_);
        struct stat st;
        if (::stat(path_, &st) == 0) continue;   // never over an earlier take
        f_ = std::fopen(path_, "wb");
        break;
    }
    if (f_ == nullptr) return false;
    rate_ = rate;
    bytes_ = header_at_ = 0;
    if (!write_header()) {
        std::fclose(f_);
        f_ = nullptr;
        mark_audio_incomplete(path_);
        return false;
    }
    g.number.store(next_, std::memory_order_relaxed);
    next_++;
    return true;
}

void TakeWriter::fail(TakeRing& g, JamRing::Why why) {
    close_file();
    if (path_[0]) mark_audio_incomplete(path_);
    failed_ = true;
    g.why.store(why, std::memory_order_relaxed);
    uint8_t expect = JamRing::Recording;
    if (!g.state.compare_exchange_strong(expect, JamRing::Failed, std::memory_order_acq_rel)) {
        expect = JamRing::Stopping;   // the take had ended: the audio side still hears why
        g.state.compare_exchange_strong(expect, JamRing::Failed, std::memory_order_acq_rel);
    }
}

bool TakeWriter::drain(TakeRing& g) {
    const uint32_t cap = g.capacity();
    uint32_t ri = g.r.load(std::memory_order_relaxed);
    const uint32_t wi = g.w.load(std::memory_order_acquire);
    while (ri != wi) {
        uint32_t n = wi - ri;
        if (n > uint32_t(kChunk)) n = uint32_t(kChunk);
        for (uint32_t i = 0; i < 2 * n; i++) {
            float s = g.buf[2 * ((ri + i / 2) & (cap - 1)) + (i & 1)];
            // A track's tap is before the fader and may run hot: kept, up to +18 dB; no NaN or inf.
            s = s > 8.0f ? 8.0f : (s < -8.0f ? -8.0f : (s == s ? s : 0.0f));
            conv_[i] = s;
        }
        if (std::fwrite(conv_, 8, n, f_) != n) return false;
        ri += n;
        g.r.store(ri, std::memory_order_release);
        bytes_ += uint64_t(n) * 8;
    }
    if (bytes_ - header_at_ >= uint64_t(rate_) * 8 * 2) {   // every 2 s: a playable file so far
        if (!write_header()) return false;
        header_at_ = bytes_;
    }
    return true;
}

// The take is over and the ring empty: the file closed, then dropped, kept or loaded and answered.
void TakeWriter::finish(Engine& e, TakeRing& g, const char* dir, bool load) {
    const bool empty = bytes_ == 0;
    if (!close_file()) {
        fail(g, JamRing::WriteFailed);
        return;
    }
    const bool drop = g.abort.load(std::memory_order_relaxed) != 0;
    if (drop || empty) ::unlink(path_);
    if (!drop && load) {
        SampleResult* res = new SampleResult();
        res->audition = 2;   // a take (Engine::sample_result)
        res->zone = -1;
        const char* base = std::strrchr(rel_, '/');
        const char* name = base ? base + 1 : rel_;
        size_t k = 0;
        for (; name[k] && k + 1 < sizeof res->what; k++) res->what[k] = name[k];
        res->what[k] = 0;
        const uint8_t t = g.track.load(std::memory_order_relaxed);
        res->track = t;
        if (empty) {
            res->err = uint8_t(SampleLoad::NoFile);
        } else if (t == kNoTrack) {
            res->ok = 1;   // saved; no track to put it on
        } else {
            char root[512];
            std::snprintf(root, sizeof root, "%s/Samples", dir);
            SampleStore& st = e.machine_bank().samples();
            SampleLoad why = SampleLoad::Ok;
            const int s = st.acquire(root, rel_, why);
            res->err = uint8_t(why);
            if (s >= 0) {
                SampleResultZone& z = res->z[0];
                std::snprintf(z.path, sizeof z.path, "%s", rel_);
                z.slot = uint8_t(s);
                z.root = kZoneFileRoot;
                z.key_lo = 0;
                z.key_hi = 127;
                z.vel_lo = 1;
                z.vel_hi = 127;
                z.serial = st.serial(s);
                res->n = 1;
                res->ok = 1;
            }
        }
        while (!e.from_samples.push(*res)) {
            const timespec ts{0, 1000000};
            nanosleep(&ts, nullptr);
        }
        delete res;
    }
    rel_[0] = 0;
    path_[0] = 0;
    g.state.store(JamRing::Idle, std::memory_order_release);
}

bool TakeWriter::service(Engine& e, const char* dir) {
    TakeRing& g = e.take();
    const uint8_t s = g.state.load(std::memory_order_acquire);
    if (s == JamRing::Idle) return false;
    if (failed_) {   // nothing more goes to the card; the ring is let go until the audio side is done
        g.r.store(g.w.load(std::memory_order_acquire), std::memory_order_release);
        if (s == JamRing::Stopping) {
            failed_ = false;
            rel_[0] = 0;
            g.state.store(JamRing::Idle, std::memory_order_release);
        }
        return true;
    }
    if (f_ == nullptr && rel_[0] == 0) {   // Recording or Stopping: a new take
        if (!open_next(g, dir, uint32_t(e.rate() + 0.5f))) {
            fail(g, JamRing::NoFolder);
            return true;
        }
    }
    if (f_ == nullptr || !drain(g)) {
        fail(g, JamRing::WriteFailed);
        return true;
    }
    if (s == JamRing::Stopping) {   // read after the state: every frame of the take is in
        finish(e, g, dir, true);
        return true;
    }
    return true;
}

void TakeWriter::shutdown(Engine& e, const char* dir) {
    TakeRing& g = e.take();
    uint8_t s = g.state.load(std::memory_order_acquire);
    if (s == JamRing::Idle) return;
    if (s == JamRing::Recording || s == JamRing::Failed) g.state.store(JamRing::Stopping, std::memory_order_release);
    if (failed_) {
        failed_ = false;
        g.state.store(JamRing::Idle, std::memory_order_release);
        return;
    }
    if (f_ == nullptr && rel_[0] == 0 && !open_next(g, dir, uint32_t(e.rate() + 0.5f))) {
        g.state.store(JamRing::Idle, std::memory_order_release);
        return;
    }
    if (f_ != nullptr && !drain(g)) {
        fail(g, JamRing::WriteFailed);
        return;
    }
    finish(e, g, dir, false);   // on the card for the next session; nothing is loaded
}

}  // namespace kern
