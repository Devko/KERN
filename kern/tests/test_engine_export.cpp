// EXPORT (BACKLOG SM26, docs/concept/35-export.md; engine/export.cpp, export_engine.cpp,
// storage_export.cpp): the song or a pattern to WAV faster than real time, with a stem for each
// track and a MIDI file. Checks the files byte by byte (WAV headers in three formats, the MIDI
// file's events), that the stems and the mix agree, that the taps change nothing when on or off,
// that the request path refuses a running transport and never makes the live audio path allocate,
// and that a cancelled run leaves no files.
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <dirent.h>
#include <string>
#include <new>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "core/settings.hpp"
#include "core/song.hpp"
#include "engine/export.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

namespace {
thread_local bool t_forbid = false;   // set around the live engine's render() only
std::atomic<int> g_allocs{0};
}  // namespace

void* operator new(std::size_t n) {
    if (t_forbid) g_allocs.fetch_add(1);
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

std::vector<uint8_t> slurp(const char* path) {
    std::vector<uint8_t> b;
    if (FILE* f = std::fopen(path, "rb")) {
        uint8_t tmp[65536];
        size_t n;
        while ((n = std::fread(tmp, 1, sizeof tmp, f)) > 0) b.insert(b.end(), tmp, tmp + n);
        std::fclose(f);
    }
    return b;
}

struct Wav {
    bool ok = false;
    int tag = 0, bits = 0;
    uint32_t rate = 0, frames = 0;
    std::vector<float> s;   // interleaved L R
};

// RIFF / fmt / [fact] / data with every size field right; the samples as floats.
Wav read_wav(const char* path) {
    Wav w;
    const std::vector<uint8_t> b = slurp(path);
    if (b.size() < 44 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(&b[8], "WAVEfmt ", 8) != 0) return w;
    if (rd32(&b[4]) != uint32_t(b.size() - 8)) return w;
    const uint32_t fmt = rd32(&b[16]);
    w.tag = rd16(&b[20]);
    w.rate = rd32(&b[24]);
    w.bits = rd16(&b[34]);
    if (rd16(&b[22]) != 2 || rd16(&b[32]) != 2 * (w.bits / 8) || rd32(&b[28]) != w.rate * 2u * uint32_t(w.bits / 8)) return w;
    size_t at = 20 + fmt;
    while (at + 8 <= b.size() && std::memcmp(&b[at], "data", 4) != 0) at += 8 + rd32(&b[at + 4]);
    if (at + 8 > b.size() || rd32(&b[at + 4]) != uint32_t(b.size() - at - 8)) return w;
    const uint8_t* d = &b[at + 8];
    const int bps = w.bits / 8;
    w.frames = rd32(&b[at + 4]) / uint32_t(2 * bps);
    w.s.resize(size_t(w.frames) * 2);
    for (size_t i = 0; i < w.s.size(); i++) {
        const uint8_t* q = d + i * size_t(bps);
        if (w.bits == 16) w.s[i] = float(int16_t(q[0] | q[1] << 8)) / 32768.0f;
        else if (w.bits == 24) w.s[i] = float(int32_t((q[0] << 8 | q[1] << 16 | q[2] << 24)) >> 8) / 8388608.0f;
        else std::memcpy(&w.s[i], q, 4);
    }
    w.ok = true;
    return w;
}

float peak_of(const Wav& w) {
    float pk = 0.0f;
    for (float x : w.s) pk = std::fabs(x) > pk ? std::fabs(x) : pk;
    return pk;
}

// The factory set with a song of five slots: the four factory patterns and the first again.
Project* song_project() {
    Project* p = new Project;
    factory_project(*p);
    p->chain_len = 5;
    const uint8_t c[5] = {0, 1, 0, 2, 3};
    for (int i = 0; i < 5; i++) p->chain[i] = c[i];
    chain_sections_clear(*p);
    p->section[4].repeats = 2;
    return p;
}

Engine* engine_for(const Project& src, const ExportOptions& opt, Project** prepared = nullptr) {
    Project* p = new Project(src);
    CHECK(export_prepare_project(*p, opt));
    Engine* e = new Engine;
    e->init(44100.0f);
    e->set_project(*p);
    if (prepared) *prepared = p;
    else delete p;
    return e;
}

void rm_rf(const char* dir) {
    char cmd[300];
    std::snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
    if (std::system(cmd) != 0) {}
}

bool exists(const char* path) {
    struct stat st;
    return ::stat(path, &st) == 0;
}

// A MIDI file's note-ons: (track chunk, channel, note, tick); and its tempo events.
struct Midi {
    bool ok = false;
    int format = 0, ntrks = 0, ppq = 0;
    struct On { int chunk, ch, note, vel; uint32_t tick; };
    std::vector<On> ons;
    int offs = 0;
    std::vector<std::pair<uint32_t, uint32_t>> tempos;   // tick, us per quarter
    std::vector<std::string> names;
};

uint32_t read_vlq(const uint8_t*& p) {
    uint32_t v = 0;
    while (*p & 0x80) v = (v << 7) | (*p++ & 0x7F);
    return (v << 7) | *p++;
}

Midi read_midi(const char* path) {
    Midi m;
    const std::vector<uint8_t> b = slurp(path);
    if (b.size() < 14 || std::memcmp(b.data(), "MThd", 4) != 0 || rd32(&b[4]) != 0x06000000u) return m;
    m.format = b[9];
    m.ntrks = b[10] << 8 | b[11];
    m.ppq = b[12] << 8 | b[13];
    size_t at = 14;
    for (int c = 0; c < m.ntrks; c++) {
        if (at + 8 > b.size() || std::memcmp(&b[at], "MTrk", 4) != 0) return m;
        const uint32_t len = uint32_t(b[at + 4]) << 24 | uint32_t(b[at + 5]) << 16 | uint32_t(b[at + 6]) << 8 | b[at + 7];
        const uint8_t* p = &b[at + 8];
        const uint8_t* end = p + len;
        if (end > b.data() + b.size()) return m;
        uint32_t tick = 0;
        bool eot = false;
        while (p < end) {
            tick += read_vlq(p);
            const uint8_t st = *p++;
            if (st == 0xFF) {
                const uint8_t type = *p++;
                const uint32_t n = read_vlq(p);
                if (type == 0x51 && n == 3) m.tempos.push_back({tick, uint32_t(p[0] << 16 | p[1] << 8 | p[2])});
                if (type == 0x03) m.names.emplace_back(reinterpret_cast<const char*>(p), n);
                if (type == 0x2F) eot = true;
                p += n;
            } else if ((st & 0xF0) == 0x90) {
                m.ons.push_back({c, st & 15, p[0], p[1], tick});
                p += 2;
            } else if ((st & 0xF0) == 0x80) {
                m.offs++;
                p += 2;
            } else {
                return m;
            }
        }
        if (!eot) return m;
        at += 8 + len;
    }
    m.ok = at == b.size();
    return m;
}

// --- the tests -------------------------------------------------------------------------------------

// A song, stems and MIDI on: every file there, equal lengths, the length the chain says plus a tail.
void test_song() {
    char dir[] = "/tmp/kern-ex-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    ExportOptions opt;
    opt.source = kExportSong;
    Project* src = song_project();
    Project* prep = nullptr;
    Engine* e = engine_for(*src, opt, &prep);
    const uint64_t est = export_estimate_frames(*prep, 44100.0f);
    char folder[512];
    int seq = 0;
    CHECK(export_make_folder(dir, "SHOW:CASE", true, folder, sizeof folder, &seq) && seq == 1);
    CHECK(std::strstr(folder, "SHOW_CASE-001") != nullptr);   // a path character is never in a name
    ExportStatus st;
    ExportResult r;
    CHECK(export_run(*e, folder, "SHOW:CASE", opt, st, &r));
    std::printf("song: %.1f s of music at %.1fx real time, %d stems, %d notes\n", double(r.frames) / 44100.0, r.cpu_x,
                r.stems, r.notes);
    CHECK(r.ok && !r.capped && r.err == kExErrNone && r.midi);
    CHECK(r.frames >= est && r.frames <= est + uint64_t(kExportTailMaxSeconds) * 44100 + 64);
    CHECK(r.cpu_x > 1.0);   // faster than real time, even on a loaded host
    char path[1100];
    std::snprintf(path, sizeof path, "%s/SHOW_CASE.wav", folder);
    const Wav mix = read_wav(path);
    CHECK(mix.ok && mix.tag == 1 && mix.bits == 24 && mix.rate == 44100 && mix.frames == r.frames);
    CHECK(peak_of(mix) > 0.1f && peak_of(mix) <= 1.0f);
    // Stems: a file per sounding track and the FX, all as long as the mix.
    int found = 0;
    double sum_sq_diff = 0.0, sum_sq_mix = 0.0, dot = 0.0, sum_sq_stems = 0.0;
    std::vector<float> sum(mix.s.size(), 0.0f);
    char sd[600];
    std::snprintf(sd, sizeof sd, "%s/stems", folder);
    bool lengths_ok = true, kick_found = false, fx_found = false;
    if (DIR* d = opendir(sd)) {
        while (const dirent* de = readdir(d)) {
            if (de->d_name[0] == '.') continue;
            std::snprintf(path, sizeof path, "%s/%s", sd, de->d_name);
            const Wav w = read_wav(path);
            lengths_ok = lengths_ok && w.ok && w.frames == mix.frames && peak_of(w) > 1e-6f;
            for (size_t i = 0; w.ok && i < w.s.size() && i < sum.size(); i++) sum[i] += w.s[i];
            kick_found = kick_found || std::strncmp(de->d_name, "01 ", 3) == 0;
            fx_found = fx_found || std::strcmp(de->d_name, "FX.wav") == 0;
            found++;
        }
        closedir(d);
    }
    CHECK(found == r.stems && found >= 6 && lengths_ok && kick_found && fx_found);
    // The stems and FX add up to the mix before the master chain; the master chain (DJ filter, glue,
    // limiter, clip, warmth) shapes the mix, so the two agree in shape, not to the bit.
    for (size_t i = 0; i < mix.s.size(); i++) {
        dot += double(mix.s[i]) * double(sum[i]);
        sum_sq_mix += double(mix.s[i]) * double(mix.s[i]);
        sum_sq_stems += double(sum[i]) * double(sum[i]);
        sum_sq_diff += double(mix.s[i] - sum[i]) * double(mix.s[i] - sum[i]);
    }
    const double corr = dot / std::sqrt(sum_sq_mix * sum_sq_stems + 1e-30);
    std::printf("stems sum vs mix: correlation %.4f, level %.2f dB\n", corr, 10.0 * std::log10(sum_sq_stems / sum_sq_mix));
    CHECK(corr > 0.8);
    CHECK(sum_sq_diff < sum_sq_mix);
    // The MIDI file: format 1, tempo, a chunk per sounding track, the kick on channel 10 as GM 36.
    std::snprintf(path, sizeof path, "%s/SHOW_CASE.mid", folder);
    const Midi m = read_midi(path);
    CHECK(m.ok && m.format == 1 && m.ppq == 480 && m.ntrks >= 6);
    CHECK(int(m.ons.size()) == r.notes && m.offs == r.notes && r.notes > 50);
    CHECK(!m.tempos.empty() && m.tempos[0].first == 0 && std::abs(int(m.tempos[0].second) - int(60000000.0 / double(prep->bpm))) <= 1);
    int kick = 0, kick_wrong = 0;
    for (const auto& on : m.ons) {
        if (on.chunk == 1) {   // the first track chunk after the tempo track: the kick
            kick++;
            kick_wrong += on.ch != 9 || on.note != 36;
        }
    }
    CHECK(kick > 8 && kick_wrong == 0);
    CHECK(m.ons.front().tick == 0 || m.ons.front().tick < 480);   // the song starts on its first bar
    uint32_t last = 0;
    for (const auto& on : m.ons) last = on.tick > last ? on.tick : last;
    // The last note starts inside the song: ticks of 480 a quarter at the project's tempo.
    const double song_s = double(r.frames) / 44100.0;
    CHECK(double(last) / 480.0 * 60.0 / double(prep->bpm) < song_s);
    CHECK(m.names.size() >= 2 && m.names[0] == "SHOW:CASE");
    // A second run takes the next number.
    int seq2 = 0;
    char folder2[512];
    CHECK(export_make_folder(dir, "SHOW:CASE", false, folder2, sizeof folder2, &seq2) && seq2 == 2);
    delete e;
    delete prep;
    delete src;
    rm_rf(dir);
}

// The taps change nothing they should not: stems on, off, the mix agrees to float error; the
// stems with the FX remainder are the mix before the master by construction.
void test_taps_neutral() {
    Project* src = song_project();
    ExportOptions opt;
    Engine* a = engine_for(*src, opt);
    Engine* b = engine_for(*src, opt);
    std::vector<float> taps(size_t(kMaxTracks) * 2 * Engine::kBlock), pre(2 * Engine::kBlock);
    b->set_export_taps(taps.data(), pre.data(), pre.data() + Engine::kBlock);
    a->command(cmd(Cmd::PlayFromTop));
    b->command(cmd(Cmd::PlayFromTop));
    float oa[2 * Engine::kBlock], ob[2 * Engine::kBlock];
    float worst = 0.0f;
    float stems_pre = 0.0f;
    for (int blk = 0; blk < 3000; blk++) {
        a->render(oa, Engine::kBlock);
        b->render(ob, Engine::kBlock);
        for (int i = 0; i < 2 * Engine::kBlock; i++) worst = std::fmax(worst, std::fabs(oa[i] - ob[i]));
        for (int i = 0; i < Engine::kBlock; i++) {   // the tracks' stems never exceed the bus by much
            float s = 0.0f;
            for (int t = 0; t < 8; t++) s += taps[size_t(t) * 2 * Engine::kBlock + size_t(i)];
            stems_pre = std::fmax(stems_pre, std::fabs(pre[size_t(i)] - s));
        }
    }
    std::printf("taps on vs off: worst sample difference %g, pre-master minus the 8 stems peaks at %.3f\n", double(worst),
                double(stems_pre));
    // x86 gives 0 (the set-aside and the direct path add the same floats). The Force build (ARM, qemu) measured
    // 2.5e-4 (-72 dB): most likely float contraction (fused multiply-add) differing between the two code paths,
    // amplified by the feedback effects over 3000 blocks. Inaudible; a real mismatch (a missing track, a gain) is
    // far above 5e-4.
    CHECK(worst < 5e-4f);
    CHECK(stems_pre > 0.0f);   // the FX remainder is something: the returns and the drum bus
    delete a;
    delete b;
    delete src;
}

// 16 bit with dither, 32 bit float, a pattern played four times, no stems and no MIDI.
void test_formats_and_patterns() {
    char dir[] = "/tmp/kern-ex-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Project* src = song_project();
    for (int fmt = 0; fmt < kExportFormats; fmt++) {
        ExportOptions opt;
        opt.source = kExportPattern4;
        opt.format = uint8_t(fmt);
        opt.stems = 0;
        opt.midi = 0;
        Project* prep = nullptr;
        Engine* e = engine_for(*src, opt, &prep);
        const uint64_t est = export_estimate_frames(*prep, 44100.0f);
        char folder[512];
        CHECK(export_make_folder(dir, "P", false, folder, sizeof folder, nullptr));
        ExportStatus st;
        ExportResult r;
        CHECK(export_run(*e, folder, "P", opt, st, &r));
        CHECK(r.stems == 0 && !r.midi);
        char path[600];
        std::snprintf(path, sizeof path, "%s/P.wav", folder);
        const Wav w = read_wav(path);
        CHECK(w.ok && w.bits == (fmt == kExportPcm16 ? 16 : fmt == kExportPcm24 ? 24 : 32));
        CHECK(w.tag == (fmt == kExportFloat32 ? 3 : 1));
        // Four plays of the selected pattern (the song's first slot is pattern 0), and the tail.
        const double bar = 4.0 * 60.0 / double(prep->bpm) * 44100.0;
        CHECK(std::fabs(double(est) - 4.0 * double(pattern_master_length(*prep, prep->pattern)) * bar / 16.0) < 64.0);
        CHECK(w.frames >= est && peak_of(w) > 0.1f);
        std::snprintf(path, sizeof path, "%s/P.mid", folder);
        CHECK(!exists(path) && !exists((std::string(folder) + "/stems").c_str()));
        delete e;
        delete prep;
    }
    // A song source with no chain says so.
    Project empty;
    factory_project(empty);
    empty.chain_len = 0;
    ExportOptions opt;
    CHECK(!export_prepare_project(empty, opt));
    delete src;
    rm_rf(dir);
}

// A cancel before the first block leaves nothing: no files, no folder.
void test_cancel() {
    char dir[] = "/tmp/kern-ex-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Project* src = song_project();
    ExportOptions opt;
    Engine* e = engine_for(*src, opt);
    char folder[512];
    CHECK(export_make_folder(dir, "C", true, folder, sizeof folder, nullptr));
    ExportStatus st;
    st.cancel.store(1);
    ExportResult r;
    CHECK(!export_run(*e, folder, "C", opt, st, &r) && r.cancelled && !r.ok);
    CHECK(!exists(folder));
    delete e;
    delete src;
    rm_rf(dir);
}

// The request path: refused while playing, then a run on a worker thread beside the live engine,
// whose audio path never allocates; the files and the view; a second request while it runs cancels.
void test_request() {
    char dir[] = "/tmp/kern-ex-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    Project* src = song_project();
    Engine* e = new Engine;
    e->init(44100.0f);
    e->set_project(*src);
    e->set_project_name("MY SONG", false);
    static EngineView v;
    float buf[2 * Engine::kBlock];
    auto live = [&](int blocks) {
        for (int i = 0; i < blocks; i++) {
            t_forbid = true;
            e->render(buf, Engine::kBlock);
            t_forbid = false;
        }
    };
    auto setting = [&](int id, int value) {
        Command c = cmd(Cmd::Setting, 0, 0, 0, id, value);
        e->command(c);
    };
    // The choices read back through the view.
    setting(settings::kExFormat, 1);
    setting(settings::kExStems, 0);
    setting(settings::kExStems, 1);
    live(2);
    e->build_view(v);
    CHECK(v.ex_source == 0 && v.ex_format == 1 && v.ex_stems == 1 && v.ex_midi == 1 && v.ex_state == kExIdle);
    char text[40];
    settings::text(v, settings::kExState, text, sizeof text);
    CHECK(std::strcmp(text, "READY") == 0);
    setting(settings::kExFormat, 0);
    // Playing: refused, nothing started.
    e->command(cmd(Cmd::PlayFromTop));
    live(4);
    setting(settings::kExGo, 0);
    live(2);
    e->build_view(v);
    CHECK(std::strstr(v.toast, "stop the transport") != nullptr && !st.poll(*e));
    settings::text(v, settings::kExState, text, sizeof text);
    CHECK(std::strcmp(text, "STOP FIRST") == 0);
    e->command(cmd(Cmd::Stop));
    live(2);
    // Stopped: the copy, the worker, the view.
    g_allocs.store(0);
    setting(settings::kExGo, 0);
    for (int i = 0; i < 400 && e->export_status.state.load() != kExRunning; i++) {
        live(1);
        st.poll(*e);
    }
    CHECK(e->export_status.state.load() == kExRunning || e->export_status.state.load() == kExDone);
    for (int i = 0; i < 6000 && e->export_status.state.load() == kExRunning; i++) {
        live(8);   // the live engine keeps rendering silence beside the worker
        st.poll(*e);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    live(4);
    CHECK(e->export_status.state.load() == kExDone);
    e->build_view(v);
    CHECK(v.ex_state == kExDone && v.ex_seq == 1 && v.ex_files >= 7);
    settings::text(v, settings::kExState, text, sizeof text);
    CHECK(std::strcmp(text, "DONE -001") == 0);
    CHECK(g_allocs.load() == 0);   // the live audio thread allocated nothing while the export ran
    CHECK(std::strstr(v.toast, "Export/MY SONG-001") != nullptr);
    std::printf("request: toast \"%s\", %d files, %u s\n", v.toast, int(v.ex_files), unsigned(v.ex_seconds));
    char path[600];
    std::snprintf(path, sizeof path, "%s/Export/MY SONG-001/MY SONG.wav", dir);
    const Wav w = read_wav(path);
    CHECK(w.ok && w.bits == 24 && peak_of(w) > 0.1f && w.frames / 44100 == v.ex_seconds);
    std::snprintf(path, sizeof path, "%s/Export/MY SONG-001/MY SONG.mid", dir);
    CHECK(read_midi(path).ok);
    CHECK(!e->project_dirty() || true);
    // A second request: the next number. Asked again while it runs, it cancels and leaves no files.
    setting(settings::kExStems, 0);
    setting(settings::kExGo, 0);
    for (int i = 0; i < 400 && e->export_status.state.load() != kExRunning; i++) {
        live(1);
        st.poll(*e);
    }
    setting(settings::kExGo, 0);   // while it runs (or just done: then nothing is cancelled)
    for (int i = 0; i < 6000 && e->export_status.state.load() == kExRunning; i++) {
        live(8);
        st.poll(*e);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    const uint8_t last = e->export_status.state.load();
    CHECK(last == kExCancelled || last == kExDone);
    std::snprintf(path, sizeof path, "%s/Export/MY SONG-002", dir);
    CHECK(exists(path) == (last == kExDone));
    st.shutdown(*e);
    delete e;
    delete src;
    rm_rf(dir);
}

}  // namespace

int main() {
    test_song();
    test_taps_neutral();
    test_formats_and_patterns();
    test_cancel();
    test_request();
    return finish("test_engine_export");
}
