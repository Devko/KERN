// KERN: EXPORT (BACKLOG SM26, docs/concept/35-export.md): the worker's side. See export.hpp.
//
// Not real-time, never on the audio thread: it renders on an Engine of its own (a worker thread
// started by the storage thread) and allocates and writes files freely.
#include "export.hpp"
#include "audio_file.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../core/song.hpp"
#include "engine.hpp"

namespace kern {

// --- the project as the export plays it ----------------------------------------------------------

bool export_prepare_project(Project& p, const ExportOptions& opt) {
    p.count_in = 0;
    p.metronome = 0;
    if (opt.source == kExportSong) {
        if (p.chain_len == 0) return false;
    } else {
        p.chain_len = 1;
        std::memset(p.chain, 0, sizeof p.chain);
        p.chain[0] = p.pattern;
        chain_sections_clear(p);
        p.section[0].repeats = opt.source == kExportPattern4 ? 4 : 1;
    }
    p.chain_on = 1;
    p.chain_end = kChainEndStop;   // the transport stops after the last slot: the song's end
    return true;
}

uint64_t export_estimate_frames(const Project& p, float rate) {
    uint64_t sixteenths = 0;
    for (int s = 0; s < p.chain_len; s++)
        sixteenths += uint64_t(pattern_master_length(p, p.chain[s] % kPatternSlots)) *
                      uint64_t(section_repeats(p.section[s]));
    const double bpm = p.bpm > 1.0f ? double(p.bpm) : 120.0;
    return uint64_t(double(sixteenths) * (double(rate) * 60.0 / bpm / 4.0));
}

// --- the folder ----------------------------------------------------------------------------------

namespace {

// A file name from a project or track name: printable ASCII, no path characters.
void clean_name(char* out, size_t n, const char* in) {
    size_t k = 0;
    for (const char* s = in; *s && k + 1 < n; s++) {
        unsigned char c = static_cast<unsigned char>(*s);
        if (c < 32 || c > 126 || std::strchr("/\\:*?\"<>|", c)) c = '_';
        out[k++] = char(c);
    }
    while (k > 0 && (out[k - 1] == ' ' || out[k - 1] == '.')) k--;   // no trailing space or dot
    if (k == 0) out[k++] = '_';
    out[k] = 0;
}

bool make_dir(const char* path) { return ::mkdir(path, 0755) == 0 || errno == EEXIST; }

}  // namespace

void export_folder_name(char* out, size_t n, const char* project) {
    clean_name(out, n, project && project[0] ? project : "KERN");
    if (n > 41) out[40] = 0;   // at most 40 characters
}

bool export_make_folder(const char* data_dir, const char* name, bool stems, char* folder, size_t n, int* seq) {
    char root[512], base[96];
    std::snprintf(root, sizeof root, "%s/Export", data_dir);
    if (!make_dir(root)) return false;
    export_folder_name(base, sizeof base, name);
    int highest = 0;
    if (DIR* d = ::opendir(root)) {
        const size_t bl = std::strlen(base);
        while (const dirent* e = ::readdir(d)) {
            if (std::strncmp(e->d_name, base, bl) != 0 || e->d_name[bl] != '-') continue;
            char* end = nullptr;
            const long v = std::strtol(e->d_name + bl + 1, &end, 10);
            if (end != e->d_name + bl + 1 && *end == 0 && v > highest) highest = int(v);
        }
        ::closedir(d);
    }
    for (int k = highest + 1; k < 1000; k++) {
        std::snprintf(folder, n, "%s/%s-%03d", root, base, k);
        if (::mkdir(folder, 0755) != 0) continue;   // taken meanwhile: the next
        if (stems) {
            char sub[560];
            std::snprintf(sub, sizeof sub, "%s/stems", folder);
            if (!make_dir(sub)) return false;
        }
        if (seq) *seq = k;
        return true;
    }
    return false;
}

// --- WAV -----------------------------------------------------------------------------------------

namespace {
void put(std::FILE* f, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; i++) std::fputc(int((v >> (8 * i)) & 0xFF), f);
}
}  // namespace

void ExportWav::header() {
    const uint32_t bps = format_ == kExportPcm16 ? 2u : format_ == kExportPcm24 ? 3u : 4u;
    const uint64_t data64 = frames_ * 2u * bps;
    const uint32_t data = data64 > 0xFFFFFF00ull ? 0xFFFFFF00u : uint32_t(data64);
    const bool fl = format_ == kExportFloat32;
    std::fwrite("RIFF", 1, 4, f_);
    put(f_, (fl ? 50u : 36u) + data, 4);
    std::fwrite("WAVEfmt ", 1, 8, f_);
    put(f_, fl ? 18u : 16u, 4);
    put(f_, fl ? 3u : 1u, 2);          // PCM, or IEEE float
    put(f_, 2, 2);
    put(f_, rate_, 4);
    put(f_, rate_ * 2u * bps, 4);
    put(f_, 2u * bps, 2);
    put(f_, bps * 8u, 2);
    if (fl) {
        put(f_, 0, 2);                 // cbSize
        std::fwrite("fact", 1, 4, f_);
        put(f_, 4, 4);
        put(f_, uint32_t(frames_), 4);
    }
    std::fwrite("data", 1, 4, f_);
    put(f_, data, 4);
}

bool ExportWav::open(const char* path, int format, uint32_t rate) {
    close();
    f_ = std::fopen(path, "wb");
    if (f_ == nullptr) {
        failed_ = true;
        return false;
    }
    std::setvbuf(f_, nullptr, _IOFBF, 1 << 16);
    format_ = format < kExportFormats ? format : kExportPcm24;
    rate_ = rate;
    frames_ = 0;
    failed_ = false;
    std::snprintf(path_, sizeof path_, "%s", path);
    header();
    const bool header_ok = std::ferror(f_) == 0;
    if (std::fflush(f_) != 0 || !header_ok) {
        failed_ = true;
        close();
        return false;
    }
    return true;
}

bool ExportWav::write(const float* l, const float* r, int frames) {
    if (f_ == nullptr || failed_) return false;
    uint8_t buf[64 * 8];
    for (int done = 0; done < frames;) {
        const int n = std::min(frames - done, 64);
        uint8_t* o = buf;
        for (int i = 0; i < n; i++) {
            const float s[2] = {l[done + i], r[done + i]};
            for (float v : s) {
                if (format_ == kExportFloat32) {
                    std::memcpy(o, &v, 4);   // little-endian hosts (x86, ARM)
                    o += 4;
                    continue;
                }
                v = v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v);
                if (format_ == kExportPcm16) {
                    rng_ = rng_ * 1664525u + 1013904223u;
                    const float a = float(rng_ >> 8) * (1.0f / 16777216.0f);
                    rng_ = rng_ * 1664525u + 1013904223u;
                    const float b = float(rng_ >> 8) * (1.0f / 16777216.0f);
                    float q = v * 32767.0f + (a - b);   // TPDF, +-1 LSB
                    q = q > 32767.0f ? 32767.0f : (q < -32768.0f ? -32768.0f : q);
                    const int16_t x = int16_t(std::lrint(q));
                    o[0] = uint8_t(x & 0xFF);
                    o[1] = uint8_t((x >> 8) & 0xFF);
                    o += 2;
                } else {
                    const int32_t x = int32_t(std::lrint(v * 8388607.0f));
                    o[0] = uint8_t(x & 0xFF);
                    o[1] = uint8_t((x >> 8) & 0xFF);
                    o[2] = uint8_t((x >> 16) & 0xFF);
                    o += 3;
                }
            }
        }
        const size_t bytes = size_t(o - buf);
        if (std::fwrite(buf, 1, bytes, f_) != bytes) {
            failed_ = true;
            return false;
        }
        done += n;
        frames_ += uint64_t(n);
    }
    return true;
}

bool ExportWav::close() {
    if (f_ == nullptr) return !failed_;
    if (std::ferror(f_)) failed_ = true;
    if (std::fflush(f_) != 0) failed_ = true;
    const uint32_t frame_bytes = format_ == kExportPcm16 ? 4 : format_ == kExportPcm24 ? 6 : 8;
    const int header_bytes = format_ == kExportFloat32 ? 58 : 44;
    struct stat actual{};
    if (::fstat(fileno(f_), &actual) != 0 || actual.st_size < header_bytes) failed_ = true;
    else frames_ = uint64_t(actual.st_size - header_bytes) / frame_bytes;
    std::clearerr(f_);
    if (std::fseek(f_, 0, SEEK_SET) != 0) failed_ = true;
    else header();
    if (std::ferror(f_)) failed_ = true;
    if (std::fflush(f_) != 0) failed_ = true;
    if (::fsync(fileno(f_)) != 0) failed_ = true;
    if (std::fclose(f_) != 0) failed_ = true;
    f_ = nullptr;
    if (failed_) mark_audio_incomplete(path_);
    return !failed_;
}

void ExportWav::discard(const char* path) {
    if (f_) {
        std::fclose(f_);
        f_ = nullptr;
    }
    ::unlink(path);
}

// --- MIDI ----------------------------------------------------------------------------------------

uint8_t ExportMidi::drum_note(int machine) {
    switch (MachineId(machine)) {
    case MachineId::Kick: return 36;
    case MachineId::Snare: return 38;
    case MachineId::Hat: return 42;
    default: return 39;   // PERC: the hand clap
    }
}

int ExportMidi::channel_of(int track, bool drum) {
    if (drum) return 9;
    const int c = track % 15;   // 0..14, skipping channel 10 (index 9)
    return c >= 9 ? c + 1 : c;
}

void ExportMidi::tempo(double tick96, float bpm) {
    if (!(bpm > 1.0f)) return;
    Tempo t;
    t.tick = uint32_t(std::max(0.0, tick96) * (kPpq / 96.0) + 0.5);
    t.us = uint32_t(60000000.0 / double(bpm) + 0.5);
    if (!tempos_.empty() && tempos_.back().tick == t.tick) tempos_.back() = t;
    else tempos_.push_back(t);
}

void ExportMidi::note(int track, int machine, uint8_t n, uint8_t velocity, double tick96, double len96) {
    if (track < 0 || track >= kMaxTracks || tick96 < 0.0) return;
    Lane& l = lanes_[track];
    const bool drum = machine >= 0 && machine < kMachineCount && machine_is_drum(MachineId(machine));
    l.drum = drum;
    Note x;
    x.tick = uint32_t(tick96 * (kPpq / 96.0) + 0.5);
    const double len = len96 > 0.0 ? len96 : 24.0;   // no gate (a held or tied note): a sixteenth
    x.len = std::max<uint32_t>(1u, uint32_t(len * (kPpq / 96.0) + 0.5));
    x.note = drum ? drum_note(machine) : uint8_t(n & 0x7F);
    x.vel = velocity < 1 ? 1 : velocity > 127 ? 127 : velocity;
    l.notes.push_back(x);
    notes_++;
}

void ExportMidi::name_track(int track, const char* name) {
    if (track < 0 || track >= kMaxTracks) return;
    std::snprintf(lanes_[track].name, sizeof lanes_[track].name, "%s", name);
}

namespace {
void vlq(std::vector<uint8_t>& o, uint32_t v) {
    uint8_t b[5];
    int n = 0;
    b[n++] = uint8_t(v & 0x7F);
    while ((v >>= 7) != 0) b[n++] = uint8_t(0x80 | (v & 0x7F));
    while (n > 0) o.push_back(b[--n]);
}
void be32(std::vector<uint8_t>& o, uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) o.push_back(uint8_t(v >> s));
}
void meta(std::vector<uint8_t>& o, uint32_t delta, uint8_t type, const uint8_t* data, size_t n) {
    vlq(o, delta);
    o.push_back(0xFF);
    o.push_back(type);
    vlq(o, uint32_t(n));
    o.insert(o.end(), data, data + n);
}
void chunk(std::vector<uint8_t>& file, const std::vector<uint8_t>& body) {
    file.insert(file.end(), {'M', 'T', 'r', 'k'});
    be32(file, uint32_t(body.size()));
    file.insert(file.end(), body.begin(), body.end());
}
}  // namespace

std::vector<uint8_t> ExportMidi::build(const char* project_name) const {
    int used = 0;
    for (const Lane& l : lanes_)
        if (!l.notes.empty()) used++;
    std::vector<uint8_t> f;
    f.insert(f.end(), {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1});
    f.push_back(uint8_t((used + 1) >> 8));
    f.push_back(uint8_t((used + 1) & 0xFF));
    f.push_back(uint8_t(kPpq >> 8));
    f.push_back(uint8_t(kPpq & 0xFF));
    {   // track 0: name, 4/4, the tempo map
        std::vector<uint8_t> t;
        const char* nm = project_name && project_name[0] ? project_name : "KERN";
        meta(t, 0, 0x03, reinterpret_cast<const uint8_t*>(nm), std::strlen(nm));
        // nn dd cc bb: beats, the beat's note as a power of two (4 -> 2, 8 -> 3, 16 -> 4), MIDI clocks a
        // metronome click (a beat: 24, 12, 6) and 32nds in a quarter (8). 4/4: 4 2 24 8, as before SQ13.
        const int dix = meter_den_clamp(meter_den_);
        const uint8_t sig[4] = {uint8_t(meter_num_clamp(meter_num_)), uint8_t(2 + dix), uint8_t(6 * meter_beat16(dix)), 8};
        meta(t, 0, 0x58, sig, 4);
        uint32_t at = 0;
        if (tempos_.empty() || tempos_[0].tick != 0) {
            const uint8_t d[3] = {0x07, 0xA1, 0x20};   // 120 BPM
            meta(t, 0, 0x51, d, 3);
        }
        for (const Tempo& x : tempos_) {
            const uint8_t d[3] = {uint8_t(x.us >> 16), uint8_t(x.us >> 8), uint8_t(x.us)};
            meta(t, x.tick - at, 0x51, d, 3);
            at = x.tick;
        }
        meta(t, 0, 0x2F, nullptr, 0);
        chunk(f, t);
    }
    for (int tr = 0; tr < kMaxTracks; tr++) {
        const Lane& l = lanes_[tr];
        if (l.notes.empty()) continue;
        struct Ev {
            uint32_t tick;
            uint8_t on, note, vel;
        };
        std::vector<Ev> ev;
        ev.reserve(l.notes.size() * 2);
        for (const Note& n : l.notes) {
            ev.push_back({n.tick, 1, n.note, n.vel});
            ev.push_back({n.tick + n.len, 0, n.note, 0});
        }
        // Ends before starts at one tick, so a repeated note is off, on; the rest keep their order.
        std::stable_sort(ev.begin(), ev.end(), [](const Ev& a, const Ev& b) {
            return a.tick != b.tick ? a.tick < b.tick : a.on < b.on;
        });
        std::vector<uint8_t> t;
        const char* nm = l.name[0] ? l.name : "TRACK";
        meta(t, 0, 0x03, reinterpret_cast<const uint8_t*>(nm), std::strlen(nm));
        const uint8_t ch = uint8_t(channel_of(tr, l.drum));
        uint32_t at = 0;
        for (const Ev& e : ev) {
            vlq(t, e.tick - at);
            at = e.tick;
            t.push_back(uint8_t((e.on ? 0x90 : 0x80) | ch));
            t.push_back(e.note);
            t.push_back(e.vel);
        }
        meta(t, 0, 0x2F, nullptr, 0);
        chunk(f, t);
    }
    return f;
}

// --- the run -------------------------------------------------------------------------------------

namespace {

struct Run {
    ExportMidi* midi;
};

void sink_note(void* user, int track, int machine, uint8_t note, uint8_t velocity, double tick, double len) {
    static_cast<Run*>(user)->midi->note(track, machine, note, velocity, tick, len);
}
void sink_tempo(void* user, double tick, float bpm) { static_cast<Run*>(user)->midi->tempo(tick, bpm); }

}  // namespace

bool export_run(Engine& e, const char* folder, const char* name, const ExportOptions& opt, ExportStatus& st,
                ExportResult* res) {
    ExportResult local;
    ExportResult& r = res ? *res : local;
    r = ExportResult{};
    std::snprintf(r.folder, sizeof r.folder, "%s", folder);
    const Project& p = e.project();
    const int nt = p.track_count;
    const uint32_t rate = uint32_t(e.rate() + 0.5f);
    constexpr int B = Engine::kBlock;
    const uint64_t estimate = std::max<uint64_t>(1, export_estimate_frames(p, e.rate()));
    const uint64_t cap = uint64_t(std::max(1u, std::min(opt.max_seconds, uint32_t(kExportMaxSeconds)))) * rate;
    const bool stems = opt.stems != 0;

    char base[96];
    export_folder_name(base, sizeof base, name);
    char path[640];

    ExportWav mix;
    std::snprintf(path, sizeof path, "%s/%s.wav", folder, base);
    if (!mix.open(path, opt.format, rate)) {
        r.err = kExErrWrite;
        return false;
    }
    // A stem's file opens at the track's first sound (silence before it is written then), so a track
    // that never sounds costs the card nothing: 64 tracks at 24 bit are 17 MB of card per second of music.
    struct Stem {
        ExportWav w;
        char path[640];
        float peak = 0.0f;
        uint64_t lead = 0;   // silent frames before the file opened
        bool on = false;
    };
    std::vector<Stem> sw(stems ? size_t(nt) + 1 : 0);   // the tracks, then FX
    for (int t = 0; stems && t <= nt; t++) {
        Stem& s = sw[size_t(t)];
        if (t < nt) {
            char tn[kNameLen], cn[48];
            track_shown_name(p.tracks[t], t, tn);
            clean_name(cn, sizeof cn, tn);
            std::snprintf(s.path, sizeof s.path, "%s/stems/%02d %s.wav", folder, t + 1, cn);
        } else {
            std::snprintf(s.path, sizeof s.path, "%s/stems/FX.wav", folder);
        }
    }

    ExportMidi midi;
    midi.set_meter(p.meter_num, p.meter_den);
    for (int t = 0; t < nt; t++) {
        char tn[kNameLen];
        track_shown_name(p.tracks[t], t, tn);
        midi.name_track(t, tn);
    }
    Run run{&midi};
    Engine::ExportSink sink{&sink_note, &sink_tempo, &run};
    std::vector<float> taps(size_t(kMaxTracks) * 2u * size_t(B)), pre(size_t(2 * B));
    if (opt.midi) e.set_export_sink(&sink);
    if (stems) e.set_export_taps(taps.data(), pre.data(), pre.data() + B);

    float buf[2 * B], ml[B], mr[B], fl[B], fr[B];
    uint64_t frames = 0;
    uint8_t last_pct = 0;
    bool write_ok = true;
    auto emit = [&](int n, float* peak_out) {
        float peak = 0.0f;
        for (int i = 0; i < n; i++) {
            ml[i] = buf[2 * i];
            mr[i] = buf[2 * i + 1];
            peak = std::max(peak, std::max(std::fabs(ml[i]), std::fabs(mr[i])));
        }
        *peak_out = peak;
        write_ok = mix.write(ml, mr, n) && write_ok;
        if (!stems) return;
        for (int i = 0; i < n; i++) {
            fl[i] = pre[size_t(i)];
            fr[i] = pre[size_t(B + i)];
        }
        auto put = [&](Stem& s, const float* l, const float* r) {
            float pk = 0.0f;
            for (int i = 0; i < n; i++) pk = std::max(pk, std::max(std::fabs(l[i]), std::fabs(r[i])));
            if (!s.on) {
                if (pk < 1e-7f) {
                    s.lead += uint64_t(n);
                    return;
                }
                if (!s.w.open(s.path, opt.format, rate)) {
                    write_ok = false;
                    return;
                }
                s.on = true;
                static const float zero[B] = {};
                for (uint64_t k = 0; k < s.lead && write_ok; k += uint64_t(B))
                    write_ok = s.w.write(zero, zero, int(std::min<uint64_t>(uint64_t(B), s.lead - k))) && write_ok;
            }
            s.peak = std::max(s.peak, pk);
            write_ok = s.w.write(l, r, n) && write_ok;
        };
        for (int t = 0; t < nt; t++) {
            const float* sl = taps.data() + size_t(t) * 2u * size_t(B);
            const float* sr = sl + B;
            for (int i = 0; i < n; i++) {
                fl[i] -= sl[i];
                fr[i] -= sr[i];
            }
            put(sw[size_t(t)], sl, sr);
        }
        put(sw[size_t(nt)], fl, fr);
    };

    const auto t0 = std::chrono::steady_clock::now();
    Command play{};
    play.type = Cmd::PlayFromTop;
    e.command(play);
    // The song: until the chain's end stops the transport.
    while (e.playing() && frames < cap && write_ok) {
        if (st.cancel.load(std::memory_order_relaxed)) {
            r.cancelled = true;
            break;
        }
        float pk;
        e.render(buf, B);
        emit(B, &pk);
        frames += B;
        const uint8_t pct = uint8_t(std::min<uint64_t>(99, frames * 100u / estimate));
        if (pct != last_pct) {
            last_pct = pct;
            st.percent.store(pct, std::memory_order_relaxed);
        }
    }
    r.capped = e.playing() && frames >= cap;
    if (e.playing()) {   // cancelled or capped: end the notes, let them ring out
        Command stop{};
        stop.type = Cmd::Stop;
        e.command(stop);
    }
    // The tail: what rings after the last bar, until it has been quiet for a while.
    if (!r.cancelled && write_ok) {
        const uint64_t tail_max = uint64_t(kExportTailMaxSeconds) * rate;
        const uint64_t quiet_need = uint64_t(kExportQuietSeconds * float(rate));
        uint64_t tail = 0, quiet = 0;
        while (tail < tail_max && quiet < quiet_need && write_ok) {
            float pk;
            e.render(buf, B);
            emit(B, &pk);
            frames += B;
            tail += B;
            quiet = pk < kExportTailFloor ? quiet + B : 0;
        }
    }
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    r.cpu_x = secs > 0.0 ? (double(frames) / double(rate)) / secs : 0.0;
    e.set_export_sink(nullptr);
    e.set_export_taps(nullptr, nullptr, nullptr);

    r.frames = frames;
    bool closed = mix.close();
    for (Stem& s : sw) {
        if (!s.on) continue;
        closed = s.w.close() && closed;
        r.stems++;
    }
    if (!write_ok || !closed) r.err = kExErrWrite;
    if (r.err == kExErrNone && opt.midi && !r.cancelled) {
        const std::vector<uint8_t> bytes = midi.build(name);
        std::snprintf(path, sizeof path, "%s/%s.mid", folder, base);
        std::FILE* f = std::fopen(path, "wb");
        if (f == nullptr || std::fwrite(bytes.data(), 1, bytes.size(), f) != bytes.size()) r.err = kExErrWrite;
        if (f && std::fflush(f) != 0) r.err = kExErrWrite;
        if (f && ::fsync(fileno(f)) != 0) r.err = kExErrWrite;
        if (f && std::fclose(f) != 0) r.err = kExErrWrite;
        r.midi = r.err == kExErrNone;
        r.notes = midi.notes();
    }
    if (r.capped && r.err == kExErrNone && !r.cancelled) {
        std::snprintf(path, sizeof path, "%s/CAPPED.txt", folder);
        FILE* label = std::fopen(path, "wb");
        if (!label) r.err = kExErrWrite;
        else {
            if (std::fprintf(label, "Partial export: duration limit reached.\nRendered %llu frames at %u Hz (%.3f seconds including tail).\n",
                             static_cast<unsigned long long>(r.frames), rate, double(r.frames) / rate) < 0)
                r.err = kExErrWrite;
            if (std::fflush(label) != 0) r.err = kExErrWrite;
            if (::fsync(fileno(label)) != 0) r.err = kExErrWrite;
            if (std::fclose(label) != 0) r.err = kExErrWrite;
        }
    }
    if (r.err != kExErrNone) {
        r.cancelled = false; // a write failure retains recoverable partial files
        std::snprintf(path, sizeof path, "%s/%s.wav", folder, base);
        mark_audio_incomplete(path);
    }
    if (r.cancelled) {   // a successfully cancelled export leaves nothing behind
        std::snprintf(path, sizeof path, "%s/%s.wav", folder, base);
        ::unlink(path);
        for (Stem& s : sw)
            if (s.on) ::unlink(s.path);
        std::snprintf(path, sizeof path, "%s/stems", folder);
        ::rmdir(path);
        ::rmdir(folder);
        r.stems = 0;
    }
    r.ok = r.err == kExErrNone && !r.cancelled;
    return r.ok;
}

}  // namespace kern
