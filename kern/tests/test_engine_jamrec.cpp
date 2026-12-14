// JAM REC (the STRATA port, ST6; engine/jamrec.hpp): the set as heard, through the storage thread,
// to <data>/Jams/jam-NNN.wav. The file holds exactly the frames the DAC got, in 24-bit; a jam never
// overwrites an earlier one; a slow card drops whole blocks and says so; a full file goes on in the
// next number without a gap; a folder that cannot be written stops the jam with a toast; and an
// exit while recording still leaves a closed file.
#include <cmath>
#include <cstdlib>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "engine/jamrec.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

struct Wav {
    bool ok = false;
    uint32_t rate = 0, frames = 0;
    std::vector<int32_t> s;   // interleaved
};

uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

Wav read_wav(const char* path) {
    Wav w;
    FILE* f = std::fopen(path, "rb");
    if (f == nullptr) return w;
    std::vector<uint8_t> b;
    uint8_t tmp[4096];
    size_t n;
    while ((n = std::fread(tmp, 1, sizeof tmp, f)) > 0) b.insert(b.end(), tmp, tmp + n);
    std::fclose(f);
    if (b.size() < 44 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(b.data() + 8, "WAVEfmt ", 8) != 0) return w;
    if (rd16(&b[20]) != 1 || rd16(&b[22]) != 2 || rd16(&b[34]) != 24 || rd16(&b[32]) != 6) return w;
    if (rd32(&b[4]) != uint32_t(b.size() - 8) || rd32(&b[40]) != uint32_t(b.size() - 44)) return w;
    w.rate = rd32(&b[24]);
    w.frames = rd32(&b[40]) / 6;
    w.s.resize(size_t(w.frames) * 2);
    for (size_t i = 0; i < w.s.size(); i++) {
        const uint8_t* p = &b[44 + 3 * i];
        int32_t v = p[0] | p[1] << 8 | p[2] << 16;
        if (v & 0x800000) v -= 0x1000000;
        w.s[i] = v;
    }
    w.ok = true;
    return w;
}

void path_of(char* out, size_t n, const char* dir, int number) {
    std::snprintf(out, n, "%s/Jams/jam-%03d.wav", dir, number);
}

// Renders `blocks`, keeping what the DAC got; serves the storage thread every `every` blocks.
void play(Engine& e, Storage& st, int blocks, int every, std::vector<float>* keep) {
    float out[2 * Engine::kBlock];
    for (int i = 0; i < blocks; i++) {
        e.render(out, Engine::kBlock);
        if (keep) keep->insert(keep->end(), out, out + 2 * Engine::kBlock);
        if (every > 0 && (i + 1) % every == 0) st.poll(e);
    }
}

void settle(Engine& e, Storage& st) {   // until the storage side lets go, the engine seeing it
    for (int i = 0; i < 50 && e.jam().state.load() != JamRing::Idle; i++) {
        st.poll(e);
        run_blocks(e, 1);
    }
    run_blocks(e, 1);
}

void test_a_jam_is_the_output() {
    char dir[] = "/tmp/kern-jam-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    char path[600];
    // An earlier jam in the folder, other case: the new one comes after it and leaves it alone.
    std::snprintf(path, sizeof path, "%s/Jams", dir);
    ::mkdir(path, 0755);
    std::snprintf(path, sizeof path, "%s/Jams/JAM-006.WAV", dir);
    FILE* f = std::fopen(path, "wb");
    std::fputs("not touched", f);
    std::fclose(f);

    Storage st;
    st.init(dir);
    Engine* e = make_engine();
    EngineView* v = new EngineView;
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 10);
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 1));
    std::vector<float> heard;
    play(*e, st, 1, 0, &heard);   // the block the start lands in is the first of the jam
    e->build_view(*v);
    CHECK(v->jam_state == 1);
    CHECK(std::strcmp(v->toast, "JAM REC: recording the set") == 0);
    play(*e, st, 3000, 7, &heard);   // ~4.4 s, the storage thread every ~10 ms
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 1));   // a second tap only says how to stop
    run_blocks(*e, 1);
    e->build_view(*v);
    CHECK(std::strncmp(v->toast, "JAM REC is running", 18) == 0);
    CHECK(v->jam_state == 1 && v->jam_number == 7);
    CHECK(v->jam_seconds == 4);
    // A command acts at once: the stop's block is not in the jam, the hint's block is (it is not
    // in `heard`, which is compared as the file's head).
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 0));
    run_blocks(*e, 1);
    e->build_view(*v);
    CHECK(v->jam_state == 2);
    settle(*e, st);
    e->build_view(*v);
    CHECK(v->jam_state == 0);
    CHECK(std::strcmp(v->toast, "Saved Jams/jam-007.wav (0:04)") == 0);
    CHECK(v->jam_dropped == 0);

    path_of(path, sizeof path, dir, 7);
    const Wav w = read_wav(path);
    CHECK(w.ok);
    CHECK(w.rate == 44100);
    CHECK(w.frames == 3002u * Engine::kBlock);   // the 3001 blocks of `heard` and the hint's
    double err = 0.0, peak = 0.0;
    for (size_t i = 0; i < heard.size() && i < w.s.size(); i++) {
        err = std::fmax(err, std::fabs(double(w.s[i]) / 8388607.0 - double(heard[i])));
        peak = std::fmax(peak, std::fabs(double(heard[i])));
    }
    CHECK(peak > 0.05);          // the factory set is playing
    CHECK(err < 1.0 / 8388607.0);   // the same samples, 24-bit
    std::snprintf(path, sizeof path, "%s/Jams/JAM-006.WAV", dir);
    struct stat sb;
    CHECK(::stat(path, &sb) == 0 && sb.st_size == 11);

    // Another jam takes the next number.
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 1));
    play(*e, st, 100, 5, nullptr);
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 0));
    // A start while the last one is still being saved is refused.
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 1));
    run_blocks(*e, 1);
    e->build_view(*v);
    CHECK(std::strcmp(v->toast, "JAM REC: still saving the last jam") == 0);
    settle(*e, st);
    e->build_view(*v);
    CHECK(v->jam_number == 8);
    path_of(path, sizeof path, dir, 8);
    CHECK(read_wav(path).frames == 100u * Engine::kBlock);
    delete v;
    delete e;
}

// The card falls behind for longer than the ring: whole blocks are dropped and counted, the rest
// is in the file.
void test_a_slow_card_drops_and_counts() {
    char dir[] = "/tmp/kern-jam-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    Engine* e = make_engine();
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 1));
    const int cap_blocks = int(e->jam().capacity() / Engine::kBlock);
    play(*e, st, cap_blocks + 50, 0, nullptr);   // nobody reads
    EngineView* v = new EngineView;
    e->build_view(*v);
    CHECK(v->jam_dropped == 50u * Engine::kBlock);
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 0));
    settle(*e, st);
    char path[600];
    path_of(path, sizeof path, dir, 1);
    CHECK(read_wav(path).frames == uint32_t(cap_blocks) * Engine::kBlock);
    delete v;
    delete e;
}

// A full file: the next number goes on without a gap.
void test_a_full_file_goes_on_in_the_next() {
    char dir[] = "/tmp/kern-jam-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    st.set_jam_limit(1000 * 6);   // 1000 frames a file
    Engine* e = make_engine();
    e->command(cmd(Cmd::PlayFromTop));
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 1));
    std::vector<float> heard;
    play(*e, st, 40, 3, &heard);   // 2560 frames: 1000 + 1000 + 560
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 0));
    settle(*e, st);
    EngineView* v = new EngineView;
    e->build_view(*v);
    CHECK(std::strncmp(v->toast, "Saved Jams/jam-001 to jam-003", 29) == 0);
    std::vector<int32_t> all;
    const uint32_t want[3] = {1000, 1000, 560};
    for (int k = 1; k <= 3; k++) {
        char path[600];
        path_of(path, sizeof path, dir, k);
        const Wav w = read_wav(path);
        CHECK(w.ok && w.frames == want[k - 1]);
        all.insert(all.end(), w.s.begin(), w.s.end());
    }
    double err = 0.0;
    for (size_t i = 0; i < heard.size() && i < all.size(); i++)
        err = std::fmax(err, std::fabs(double(all[i]) / 8388607.0 - double(heard[i])));
    CHECK(err < 1.0 / 8388607.0);
    delete v;
    delete e;
}

// The Jams folder cannot be made (a file has its name): the jam stops with a toast, and the next
// start is possible again.
void test_no_folder_stops_with_a_toast() {
    char dir[] = "/tmp/kern-jam-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    char path[600];
    std::snprintf(path, sizeof path, "%s/Jams", dir);
    FILE* f = std::fopen(path, "wb");
    std::fclose(f);
    Storage st;
    st.init(dir);
    Engine* e = make_engine();
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 1));
    play(*e, st, 4, 1, nullptr);
    settle(*e, st);
    EngineView* v = new EngineView;
    e->build_view(*v);
    CHECK(v->jam_state == 0);
    CHECK(std::strcmp(v->toast, "JAM REC stopped: cannot write the Jams folder") == 0);
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 1));
    run_blocks(*e, 1);
    e->build_view(*v);
    CHECK(v->jam_state == 1);
    delete v;
    delete e;
}

// An exit while recording: Storage::shutdown writes the rest and closes the file.
void test_exit_while_recording_closes_the_file() {
    char dir[] = "/tmp/kern-jam-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    Engine* e = make_engine();
    e->command(cmd(Cmd::JamRec, 0, 0, 0, 1));
    play(*e, st, 30, 4, nullptr);
    st.shutdown(*e);
    CHECK(e->jam().state.load() == JamRing::Idle);
    char path[600];
    path_of(path, sizeof path, dir, 1);
    CHECK(read_wav(path).frames == 30u * Engine::kBlock);
    delete e;
}

}  // namespace

int main() {
    test_a_jam_is_the_output();
    test_a_slow_card_drops_and_counts();
    test_a_full_file_goes_on_in_the_next();
    test_no_folder_stops_with_a_toast();
    test_exit_while_recording_closes_the_file();
    return finish("test_engine_jamrec");
}
