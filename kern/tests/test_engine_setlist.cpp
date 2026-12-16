// The set list (LV23, core/setlist.hpp): setlist.txt parses as a PC writes it (CRLF, a BOM,
// comments, blanks, at most 64 names) and as the device writes it, atomically; missing projects are
// marked and skipped; the next entry is read ahead after every open and every change of the list;
// NEXT with that preload ready waits for the line without a card read and lands on it to the
// sample; NEXT again cancels, and the next NEXT is instant again; UNDO right after brings the
// previous song back; stopped, NEXT opens at once; the end of the list says so; a restart comes back
// at the same place. Nothing allocates on the audio thread.
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <initializer_list>
#include <new>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/project_samples.hpp"
#include "core/setlist.hpp"
#include "engine/machine_bank.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

namespace {
bool g_forbid = false;
int g_allocs = 0;
}  // namespace

void* operator new(std::size_t n) {
    if (g_forbid) g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    if (g_forbid) g_allocs++;
    return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

namespace {

void make_dir(char* tmpl) { CHECK(mkdtemp(tmpl) != nullptr); }

bool exists(const char* path) {
    struct stat st;
    return ::stat(path, &st) == 0;
}

void write_text(const char* path, const char* text) {
    FILE* f = std::fopen(path, "wb");
    CHECK(f != nullptr);
    if (!f) return;
    std::fwrite(text, 1, std::strlen(text), f);
    std::fclose(f);
}

size_t read_text(const char* path, char* out, size_t cap) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return 0;
    const size_t n = std::fread(out, 1, cap - 1, f);
    std::fclose(f);
    out[n] = 0;
    return n;
}

void send_name(Engine& e, const char* name) {
    char buf[kProjectNameLen] = {};
    std::strncpy(buf, name, kProjectNameLen - 1);
    for (int k = 0; k < 3; k++) {
        Command c = cmd(Cmd::ProjectName, 0, 0, 0, k);
        std::memcpy(&c.b, buf + 8 * k, 4);
        std::memcpy(&c.f, buf + 8 * k + 4, 4);
        e.command(c);
    }
}

// The storage thread's turn (it may allocate), then the answers read on the audio thread.
void serve(Engine& e, Storage& st) {
    const bool was = g_forbid;
    g_forbid = false;
    while (st.poll(e)) {}
    g_forbid = was;
    run_blocks(e, 1);
}

void settle(Engine& e, Storage& st, EngineView& v) {   // every request served, the fades done
    for (int k = 0; k < 4; k++) {
        serve(e, st);
        run_blocks(e, 40);
    }
    e.build_view(v);
}

int find(const EngineView& v, const char* name) {
    for (int i = 0; i < v.proj_count; i++)
        if (std::strcmp(v.proj[i].name, name) == 0) return i;
    return -1;
}

// ---------------------------------------------------------------- the file, pure

void test_parse() {
    SetList s;
    int dropped = -1;
    const char text[] =
        "\xEF\xBB\xBF# my gig\r\n"
        "\r\n"
        "  OPENER  \r\n"
        "B&B #3 + more!\r\n"      // '#' inside a name is a name
        "\t# a comment after blanks\n"
        "closer\n"
        "LAST NO NEWLINE";
    CHECK(setlist_parse(text, sizeof text - 1, s, &dropped) == 4 && dropped == 0);
    CHECK(std::strcmp(s.name[0], "OPENER") == 0);
    CHECK(std::strcmp(s.name[1], "B&B #3 + more!") == 0);
    CHECK(std::strcmp(s.name[2], "closer") == 0);
    CHECK(std::strcmp(s.name[3], "LAST NO NEWLINE") == 0);
    // Longer than a name: cut at a character boundary (it matches no folder, so it shows missing).
    const char longer[] = "ABCDEFGHIJKLMNOPQRSTUV\xC3\xA9XYZ\n";   // the 23rd byte starts a 2-byte character
    CHECK(setlist_parse(longer, sizeof longer - 1, s) == 1);
    CHECK(std::strlen(s.name[0]) == 22 && std::strcmp(s.name[0], "ABCDEFGHIJKLMNOPQRSTUV") == 0);
    // 64 at most; a NUL ends the text.
    char many[100 * 8 + 8];
    size_t n = 0;
    for (int i = 0; i < 70; i++) n += size_t(std::snprintf(many + n, sizeof many - n, "S%02d\n", i));
    CHECK(setlist_parse(many, n, s, &dropped) == kSetListMax && dropped == 70 - kSetListMax);
    CHECK(std::strcmp(s.name[63], "S63") == 0);
    const char nul[] = "ONE\nTWO\0THREE\n";
    CHECK(setlist_parse(nul, sizeof nul - 1, s) == 2);
    CHECK(setlist_parse("", 0, s) == 0 && s.count == 0);

    // Written back: a header, LF endings; it reads back the same.
    setlist_parse(text, sizeof text - 1, s);
    char out[kSetListTextMax];
    const size_t w = setlist_write(s, out, sizeof out);
    CHECK(w > 0 && out[0] == '#' && std::strstr(out, "OPENER\nB&B #3 + more!\ncloser\nLAST NO NEWLINE\n") != nullptr);
    CHECK(std::strchr(out, '\r') == nullptr);
    SetList t;
    CHECK(setlist_parse(out, w, t) == 4 && std::memcmp(&t, &s, sizeof s) == 0);
    CHECK(setlist_write(s, out, 20) == 0);   // does not fit
    const char endings[] =
        "\xEF\xBB\xBF" "COLD\r\n"
        "  LONG RELEASE \t ring \r\n"
        "SLOW DROP\tFADE\t4\n"
        "SHORT DROP\tFADE\n"
        "UNKNOWN\tOTHER\t4\n";
    CHECK(setlist_parse(endings, sizeof endings - 1, s) == 5);
    CHECK(std::strcmp(s.name[1], "LONG RELEASE") == 0);
    CHECK(std::strcmp(s.name[4], "UNKNOWN") == 0);
    CHECK(s.ending[0].mode == kSetEndCut && s.ending[0].bars == 0);
    CHECK(s.ending[1].mode == kSetEndRing && s.ending[1].bars == 0);
    CHECK(s.ending[2].mode == kSetEndFade && s.ending[2].bars == 4);
    CHECK(s.ending[3].mode == kSetEndFade && s.ending[3].bars == 1);
    CHECK(s.ending[4].mode == kSetEndCut && s.ending[4].bars == 0);
    CHECK(setlist_move(s, 2, 0, nullptr) && s.ending[0].bars == 4);
    CHECK(setlist_remove(s, 1, nullptr) && s.ending[1].mode == kSetEndRing);
    const size_t with_endings = setlist_write(s, out, sizeof out);
    CHECK(with_endings > 0 && std::strstr(out, "SLOW DROP\tFADE\t4\nLONG RELEASE\tRING\n"));
    CHECK(setlist_parse(out, with_endings, t) == 4 && std::memcmp(&t, &s, sizeof s) == 0);
    SetList full;
    for (int i = 0; i < kSetListMax; i++) {
        std::snprintf(full.name[i], kProjectNameLen, "12345678901234567890 %02d", i);
        full.ending[i] = {kSetEndFade, 4};
    }
    full.count = kSetListMax;
    CHECK(setlist_write(full, out, sizeof out) > 0);   // kSetListTextMax holds 64 long names
    uint64_t fb = 1;   // the first entry missing, moved to the last place and back
    int fpos = 0;
    CHECK(setlist_move(full, 0, 63, &fpos, &fb) && fb == (uint64_t(1) << 63) && fpos == 63);
    CHECK(std::strcmp(full.name[63], "12345678901234567890 00") == 0);
    CHECK(setlist_move(full, 63, 0, &fpos, &fb) && fb == 1 && fpos == 0);
    CHECK(setlist_remove(full, 63, &fpos, &fb) && full.count == 63 && fb == 1);

    // Edits keep the position on its entry.
    SetList e;
    for (const char* nm : {"A", "B", "C", "D"}) CHECK(setlist_append(e, nm));
    CHECK(!setlist_append(e, "a/b") && e.count == 4);
    int pos = 2;   // C
    CHECK(setlist_remove(e, 0, &pos) && pos == 1 && std::strcmp(e.name[pos], "C") == 0);
    CHECK(setlist_remove(e, 1, &pos) && pos == 0 && std::strcmp(e.name[0], "B") == 0);   // C itself: B
    CHECK(setlist_append(e, "E"));   // B D E
    pos = 0;
    CHECK(setlist_move(e, 0, 2, &pos) && pos == 2 && std::strcmp(e.name[2], "B") == 0);   // D E B
    pos = 1;   // E
    CHECK(setlist_move(e, 2, 0, &pos) && pos == 2 && std::strcmp(e.name[0], "B") == 0);  // B D E
    CHECK(!setlist_move(e, 0, 3, &pos));
    CHECK(setlist_find(e, "d", 0) == 1 && setlist_find(e, "B", 1) == 0 && setlist_find(e, "X", 0) == -1);
    // The missing marks move with their entries.
    uint64_t bits = 0b0100;   // B D E, E missing
    CHECK(setlist_move(e, 2, 0, &pos, &bits) && bits == 0b0001 && std::strcmp(e.name[0], "E") == 0);   // E B D
    CHECK(setlist_move(e, 0, 2, &pos, &bits) && bits == 0b0100);                                       // B D E
    bits = 0b0110;
    CHECK(setlist_remove(e, 1, &pos, &bits) && bits == 0b0010 && e.count == 2);                        // B E
    setlist_clear(e, &pos);
    CHECK(e.count == 0 && pos == -1);
    pos = 0;
    SetList one;
    setlist_append(one, "ONLY");
    CHECK(setlist_remove(one, 0, &pos) && pos == -1 && one.count == 0);
}

// ---------------------------------------------------------------- engine and storage

struct Rig {
    char dir[64];
    Engine* e = nullptr;
    Storage* st = nullptr;
    EngineView* v = new EngineView;
    explicit Rig(const char* tmpl) {
        std::snprintf(dir, sizeof dir, "%s", tmpl);
        make_dir(dir);
    }
    void start(bool factory) {
        e = new Engine;
        e->init(44100.0f);
        st = new Storage;
        st->init(dir);
        st->startup(*e, factory);
        run_blocks(*e, 1);
        e->build_view(*v);
    }
    void stop(bool clean) {
        if (clean) st->shutdown(*e);
        delete st;
        delete e;
        st = nullptr;
        e = nullptr;
    }
    ~Rig() {
        if (e) stop(false);
        delete v;
    }
    void path(const char* file, char* out, size_t n) const { std::snprintf(out, n, "%s/%s", dir, file); }
    void view() { e->build_view(*v); }
    void save_as(const char* name, float bpm) {
        e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, bpm));
        send_name(*e, name);
        e->command(cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0));
        settle(*e, *st, *v);
        CHECK(std::strcmp(v->project_name, name) == 0);
    }
    void open_now(const char* name) {
        view();
        const int i = find(*v, name);
        CHECK(i >= 0);
        e->command(cmd(Cmd::ProjectLoad, 0, 1, 0, i, int32_t(v->proj_gen)));
        settle(*e, *st, *v);
        CHECK(std::strcmp(v->project_name, name) == 0);
    }
};

// The file as the storage thread reads and writes it: missing names, the device's edits, the
// atomic write, a cut in the middle of one.
void test_storage_file() {
    Rig r("/tmp/kern-setlist-file-XXXXXX");
    r.start(true);
    r.save_as("ALPHA", 100.0f);
    r.save_as("BRAVO", 120.0f);
    r.save_as("CHARLIE", 140.0f);
    char path[200];
    r.path("setlist.txt", path, sizeof path);
    CHECK(!exists(path) && r.v->setlist_count == 0);
    write_text(path, "\xEF\xBB\xBF# the gig\r\nalpha\r\nBRAVO\r\n\r\nGONE\r\nCHARLIE\r\n");
    r.e->command(cmd(Cmd::ProjectRescan));
    settle(*r.e, *r.st, *r.v);
    CHECK(r.v->setlist_count == 4 && r.v->setlist_missing == (1u << 2));
    CHECK(std::strcmp(r.v->setlist_name[0], "ALPHA") == 0);   // the folder's spelling (exFAT is case-blind)
    CHECK(std::strcmp(r.v->setlist_name[2], "GONE") == 0);
    // CHARLIE is open: the set is there, ALPHA's turn would come round again only by a Go.
    CHECK(r.v->setlist_pos == 3 && r.v->setlist_at == 3 && r.v->setlist_next == 255);

    // Append from the project list (COPY + project pad): file rewritten, nothing left beside it.
    r.view();
    r.e->command(cmd(Cmd::SetListAppend, 0, 0, 0, find(*r.v, "BRAVO"), int32_t(r.v->proj_gen)));
    settle(*r.e, *r.st, *r.v);
    CHECK(std::strcmp(r.v->toast, "Added BRAVO to the set, #5") == 0);
    CHECK(r.v->setlist_count == 5 && std::strcmp(r.v->setlist_name[4], "BRAVO") == 0);
    char text[2048], tmp[220];
    read_text(path, text, sizeof text);
    CHECK(std::strstr(text, "ALPHA\nBRAVO\nGONE\nCHARLIE\nBRAVO\n") != nullptr && std::strchr(text, '\r') == nullptr);
    std::snprintf(tmp, sizeof tmp, "%s.tmp", path);
    CHECK(!exists(tmp));
    r.e->command(cmd(Cmd::SetListAppend, 0, 0, 0, 0, int32_t(r.v->proj_gen - 1)));   // stale list
    run_blocks(*r.e, 1);
    r.view();
    CHECK(std::strcmp(r.v->toast, "List changed, try again") == 0);
    // Remove and move (DELETE + entry; SHIFT + jog).
    r.e->command(cmd(Cmd::SetListRemove, 0, 0, 0, 2));   // GONE
    settle(*r.e, *r.st, *r.v);
    CHECK(std::strcmp(r.v->toast, "GONE out of the set") == 0);
    CHECK(r.v->setlist_count == 4 && r.v->setlist_missing == 0 && r.v->setlist_pos == 2);   // CHARLIE moved up
    r.e->command(cmd(Cmd::SetListMove, 0, 0, 0, 2, 0));   // CHARLIE first
    settle(*r.e, *r.st, *r.v);
    CHECK(std::strcmp(r.v->toast, "CHARLIE now #1 in the set") == 0);
    CHECK(std::strcmp(r.v->setlist_name[0], "CHARLIE") == 0 && r.v->setlist_pos == 0 && r.v->setlist_next == 1);
    read_text(path, text, sizeof text);
    CHECK(std::strstr(text, "CHARLIE\nALPHA\nBRAVO\nBRAVO\n") != nullptr);
    const uint32_t ending_gen = r.v->setlist_gen;
    r.e->command(cmd(Cmd::SetListEnd, 0, 4, kSetEndFade, 3, int32_t(ending_gen)));
    settle(*r.e, *r.st, *r.v);
    CHECK(r.v->setlist_end[2] == kSetEndCut && r.v->setlist_end[3] == kSetEndFade && r.v->setlist_end_bars[3] == 4);
    CHECK(r.v->setlist_pos == 0 && r.v->setlist_next == 1);
    read_text(path, text, sizeof text);
    CHECK(std::strstr(text, "BRAVO\nBRAVO\tFADE\t4\n"));
    r.e->command(cmd(Cmd::SetListEnd, 0, 0, kSetEndRing, 2, int32_t(ending_gen)));
    settle(*r.e, *r.st, *r.v);
    CHECK(r.v->setlist_end[2] == kSetEndCut && r.v->setlist_end[3] == kSetEndFade);
    // A cut in the middle of the write: the file is the old list or the new one, never half.
    for (int step = 1; step <= 6; step++) {
        file_fault_inject(step);
        r.e->command(cmd(Cmd::SetListRemove, 0, 0, 0, 3));
        settle(*r.e, *r.st, *r.v);
        SetList s;
        read_text(path, text, sizeof text);
        const int n = setlist_parse(text, std::strlen(text), s);
        CHECK(n == 4 || n == 3);
        CHECK(std::strcmp(s.name[0], "CHARLIE") == 0 && std::strcmp(s.name[2], "BRAVO") == 0);
        file_fault_inject(0);
        if (r.v->setlist_count == 3) {   // put it back for the next step
            r.view();
            r.e->command(cmd(Cmd::SetListAppend, 0, 0, 0, find(*r.v, "BRAVO"), int32_t(r.v->proj_gen)));
            settle(*r.e, *r.st, *r.v);
            CHECK(r.v->setlist_count == 4);
        }
    }
    r.e->command(cmd(Cmd::SetListClear));
    settle(*r.e, *r.st, *r.v);
    CHECK(r.v->setlist_count == 0 && r.v->setlist_at == 255 && std::strcmp(r.v->toast, "Set list cleared") == 0);
    r.e->command(cmd(Cmd::SetListNext));
    run_blocks(*r.e, 1);
    r.view();
    CHECK(std::strcmp(r.v->toast, "Set list: empty") == 0 && r.v->proj_queued == 0);
}

// NEXT through a set, the preload, cancels, UNDO, the end, stopped, a restart.
void test_outgoing_ending(bool ring, bool cancel, bool monitor = false, int bars = 2, bool send = false) {
    Rig r("/tmp/kern-ending-XXXXXX");
    r.start(true);
    r.save_as("ALPHA", 120.f);
    r.save_as("BRAVO", 120.f);
    char path[200];
    r.path("setlist.txt", path, sizeof path);
    write_text(path, ring ? "ALPHA\tRING\nBRAVO\n" : bars == 4 ? "ALPHA\tFADE\t4\nBRAVO\n" :
                     bars == 1 ? "ALPHA\tFADE\t1\nBRAVO\n" : "ALPHA\tFADE\t2\nBRAVO\n");
    Engine& e = *r.e;
    e.command(cmd(Cmd::ProjectRescan));
    settle(e, *r.st, *r.v);
    r.open_now("ALPHA");
    settle(e, *r.st, *r.v);
    CHECK(r.v->setlist_end[0] == (ring ? kSetEndRing : kSetEndFade));
    const auto start = e.frame();
    e.command(cmd(Cmd::PlayFromTop));
    run_blocks(e, 64);
    e.command(cmd(Cmd::SetListNext));
    float input[2 * Engine::kBlock], out[2 * Engine::kBlock];
    for (int i = 0; i < 2 * Engine::kBlock; ++i) input[i] = (i & 32) ? .18f : -.18f;
    if (monitor) {
        e.set_input(input);
        e.command(cmd(Cmd::InputMonitor, 0, 0, kInputMonitorEnabled, 0, 0, 1.f));
        if (send) e.command(cmd(Cmd::InputMonitor, 0, 0, kInputMonitorSendB, 0, 0, 1.f));
    }
    const auto until = [&](unsigned frames) {
        while (e.frame() - start < frames) {
            if (monitor) e.set_input(input);
            e.render(out, Engine::kBlock);
        }
        r.view();
    };
    until(2 * 44100 + 2048);
    CHECK(!std::strcmp(r.v->project_name, "ALPHA"));
    if (!ring) CHECK(e.switch_gain() > .90f && e.switch_gain() < 1.f);
    until((2 + bars) * 44100);
    if (monitor) {
        CHECK(e.last_peak() > .01f);
        until(4 * 44100 + 2048);
        CHECK(!std::strcmp(r.v->project_name, "BRAVO"));
    }
    if (!ring) CHECK(e.switch_gain() > .48f && e.switch_gain() < .52f);
    if (cancel) {
        e.command(cmd(Cmd::ProjectCancel));
        until(7 * 44100);
        CHECK(!std::strcmp(r.v->project_name, "ALPHA") && e.switch_gain() == 1.f);
    } else {
        until(6 * 44100 + 4096);
        CHECK(!std::strcmp(r.v->project_name, "BRAVO") && e.switch_gain() == 1.f);
    }
}

void test_next() {
    Rig r("/tmp/kern-setlist-next-XXXXXX");
    r.start(true);
    r.save_as("ALPHA", 100.0f);
    r.save_as("BRAVO", 120.0f);
    r.save_as("CHARLIE", 140.0f);
    char path[200];
    r.path("setlist.txt", path, sizeof path);
    write_text(path, "ALPHA\nBRAVO\nGONE\nCHARLIE\n");
    r.e->command(cmd(Cmd::ProjectRescan));
    settle(*r.e, *r.st, *r.v);
    r.open_now("ALPHA");
    settle(*r.e, *r.st, *r.v);
    // Opened: the set is at ALPHA; BRAVO was read ahead.
    CHECK(r.v->setlist_pos == 0 && r.v->setlist_next == 1);
    CHECK(r.v->setlist_preload == 2 && r.v->setlist_preload_entry == 1);
    CHECK(r.st->set_pos() == 0);

    Engine& e = *r.e;
    Storage& st = *r.st;
    EngineView& v = *r.v;
    const uint64_t f0 = e.frame();
    e.command(cmd(Cmd::PlayFromTop));
    const double sf100 = 44100.0 * 60.0 / (100.0 * 4.0);
    while (double(e.frame() - f0) < 3.0 * sf100) run_blocks(e, 1);

    g_forbid = true;
    g_allocs = 0;
    // NEXT (SHIFT + MENU): BRAVO waits for the line at once, without a card read.
    e.command(cmd(Cmd::SetListNext));
    run_blocks(e, 1);
    g_forbid = false;
    CHECK(!st.poll(e));   // nothing asked of the storage thread
    g_forbid = true;
    e.build_view(v);
    CHECK(v.proj_queued == 2 && v.proj_queued_setlist == 1 && std::strcmp(v.proj_queued_name, "BRAVO") == 0);
    CHECK(v.proj_queued_bpm == 120.0f && v.proj_queued_bar == 1);
    CHECK(std::strcmp(v.toast, "NEXT: BRAVO at bar 2") == 0);
    CHECK(v.project_busy == 0 && v.proj_undo_back == 0);
    // ALPHA plays on to the line; BRAVO from its top exactly on it.
    const double line = double(f0) + 16.0 * sf100;
    float buf[2 * Engine::kBlock];
    float quiet = 0.0f;
    while (e.project().bpm != 120.0f && double(e.frame()) < line + 4096.0) {
        e.render(buf, Engine::kBlock);
        // The last 60 frames before the line: the tracks silent (LV29: the sends' tails ring on).
        const double end = double(e.frame());   // the block just rendered: [end - kBlock, end)
        if (end > line - 60.0 && end - Engine::kBlock < line && e.project().bpm == 100.0f)
            quiet = std::max(quiet, e.switch_gain());
    }
    CHECK(e.project().bpm == 120.0f && quiet < 1e-6f);   // the tracks silent at the swap
    run_blocks(e, 2);
    e.build_view(v);
    CHECK(std::strcmp(v.project_name, "BRAVO") == 0 && v.proj_queued == 0);
    int fired = -1;
    for (int t = 0; t < e.project().track_count && fired < 0; t++)
        if (step_at(e.project(), e.project().pattern, t, 0).trig()) fired = t;
    CHECK(fired >= 0);
    if (fired >= 0) CHECK(std::fabs(double(v.tracks[fired].last_trig_frame) - line) <= 1.0);
    CHECK(v.proj_undo_back == 1 && std::strcmp(v.proj_back_name, "ALPHA") == 0);
    CHECK(v.setlist_pos == 1);   // at once, before the storage thread has heard

    // The storage thread hears (Opened names entry 1); the next one, past GONE, is read ahead.
    serve(e, st);
    serve(e, st);
    e.build_view(v);
    CHECK(st.set_pos() == 1 && v.setlist_at == 1 && v.setlist_next == 3);
    CHECK(v.setlist_preload == 2 && v.setlist_preload_entry == 3);
    CHECK(v.proj_undo_back == 1);   // the preload took nothing from UNDO

    // NEXT: CHARLIE, saying GONE was skipped; NEXT again cancels; a third NEXT is instant again.
    run_blocks(e, 40);   // the switch's fade in is over (a NEXT during it waits for its end)
    e.command(cmd(Cmd::SetListNext));
    e.build_view(v);
    CHECK(v.proj_queued == 2 && std::strcmp(v.proj_queued_name, "CHARLIE") == 0);
    CHECK(std::strcmp(v.toast, "GONE missing: skipped") == 0);
    e.command(cmd(Cmd::SetListNext));
    run_blocks(e, 1);
    e.build_view(v);
    CHECK(v.proj_queued == 0 && std::strcmp(v.toast, "Set list cancelled") == 0);
    CHECK(v.proj_undo_back == 1 && std::strcmp(v.proj_back_name, "ALPHA") == 0);   // UNDO still there
    CHECK(v.setlist_preload == 2 && v.setlist_preload_entry == 3);                // still in hand
    e.command(cmd(Cmd::SetListNext));
    run_blocks(e, 1);
    g_forbid = false;
    CHECK(!st.poll(e));
    g_forbid = true;
    e.build_view(v);
    CHECK(v.proj_queued == 2 && v.proj_queued_setlist == 1 && std::strcmp(v.proj_queued_name, "CHARLIE") == 0);
    e.command(cmd(Cmd::ProjectCancel));   // MENU's cancel cancels it too
    run_blocks(e, 1);
    e.build_view(v);
    CHECK(v.proj_queued == 0 && std::strcmp(v.toast, "Set list cancelled") == 0 && v.setlist_preload == 2);
    run_blocks(e, 2000);   // past several lines: BRAVO plays on
    CHECK(e.project().bpm == 120.0f);

    // UNDO right after the set's change: ALPHA comes back at the line, as after any load.
    e.command(cmd(Cmd::Undo));
    e.build_view(v);
    CHECK(v.proj_queued == 2 && v.proj_queued_back == 1 && std::strcmp(v.proj_queued_name, "ALPHA") == 0);
    for (int b = 0; b < 3000 && e.project().bpm != 100.0f; b++) run_blocks(e, 1);
    run_blocks(e, 40);
    e.build_view(v);
    CHECK(std::strcmp(v.project_name, "ALPHA") == 0 && std::strcmp(v.toast, "Back to ALPHA") == 0);
    // The storage thread learns it (an autosave) and the set is back at ALPHA; BRAVO is read again.
    for (int k = 0; k < 4; k++) serve(e, st);
    e.build_view(v);
    CHECK(st.set_pos() == 0 && v.setlist_pos == 0 && v.setlist_next == 1);
    CHECK(v.setlist_preload == 2 && v.setlist_preload_entry == 1);

    // The list changes: the preload follows the new next entry.
    e.command(cmd(Cmd::SetListMove, 0, 0, 0, 3, 1));   // ALPHA CHARLIE BRAVO GONE
    for (int k = 0; k < 4; k++) serve(e, st);
    e.build_view(v);
    CHECK(std::strcmp(v.setlist_name[1], "CHARLIE") == 0 && v.setlist_next == 1);
    CHECK(v.setlist_preload == 2 && v.setlist_preload_entry == 1);

    // Not read ahead yet (the read is still on its way): NEXT reads it, then waits as MENU's load.
    e.command(cmd(Cmd::SetListMove, 0, 0, 0, 2, 1));   // ALPHA BRAVO CHARLIE GONE
    serve(e, st);   // the edit: the engine asks for BRAVO and does not have it yet
    e.build_view(v);
    CHECK(v.setlist_next == 1 && v.setlist_preload == 1);
    e.command(cmd(Cmd::SetListNext));
    run_blocks(e, 1);
    e.build_view(v);
    CHECK(v.proj_queued == 1 && v.proj_queued_setlist == 1 && std::strcmp(v.proj_queued_name, "BRAVO") == 0);
    serve(e, st);   // the preload, then the load
    e.build_view(v);
    CHECK(v.proj_queued == 2 && std::strncmp(v.toast, "NEXT: BRAVO at bar ", 19) == 0);
    for (int b = 0; b < 3000 && e.project().bpm != 120.0f; b++) run_blocks(e, 1);
    run_blocks(e, 40);
    for (int k = 0; k < 4; k++) serve(e, st);
    e.build_view(v);
    CHECK(std::strcmp(v.project_name, "BRAVO") == 0 && v.setlist_pos == 1 && v.setlist_next == 2);
    CHECK(v.setlist_preload == 2 && v.setlist_preload_entry == 2);

    // Stopped: NEXT opens at once, at the switch fade.
    e.command(cmd(Cmd::Stop));
    run_blocks(e, 2);
    e.command(cmd(Cmd::SetListNext));
    run_blocks(e, 1);
    g_forbid = false;
    CHECK(!st.poll(e));
    g_forbid = true;
    run_blocks(e, 40);
    e.build_view(v);
    CHECK(std::strcmp(v.project_name, "CHARLIE") == 0 && e.project().bpm == 140.0f && !e.playing());
    CHECK(v.proj_undo_back == 1 && std::strcmp(v.proj_back_name, "BRAVO") == 0);
    for (int k = 0; k < 4; k++) serve(e, st);
    e.build_view(v);
    // The end: only GONE is left.
    CHECK(v.setlist_pos == 2 && v.setlist_next == 255);
    e.command(cmd(Cmd::SetListNext));
    e.build_view(v);
    CHECK(std::strcmp(v.toast, "GONE missing: skipped") == 0 && v.proj_queued == 0);
    e.command(cmd(Cmd::SetListGo, 0, 0, 0, 3));
    e.build_view(v);
    CHECK(std::strcmp(v.toast, "GONE missing: skipped") == 0);
    e.command(cmd(Cmd::SetListRemove, 0, 0, 0, 3));
    for (int k = 0; k < 3; k++) serve(e, st);
    e.command(cmd(Cmd::SetListNext));
    e.build_view(v);
    CHECK(std::strcmp(v.toast, "Set list: end") == 0);
    // A Go to an entry by its pad, SHIFT: now.
    e.command(cmd(Cmd::SetListGo, 0, 1, 0, 0));
    settle(e, st, v);
    e.build_view(v);
    CHECK(std::strcmp(v.project_name, "ALPHA") == 0 && v.setlist_pos == 0);
    g_forbid = false;
    CHECK(g_allocs == 0);

    // A restart comes back at the same place in the set (session.cfg setpos=).
    e.command(cmd(Cmd::SetListGo, 0, 1, 0, 1));
    settle(e, st, v);
    e.build_view(v);
    CHECK(std::strcmp(v.project_name, "BRAVO") == 0 && st.set_pos() == 1);
    char cfg[2048];
    r.path("session.cfg", path, sizeof path);
    read_text(path, cfg, sizeof cfg);
    CHECK(std::strstr(cfg, "setpos=1\n") != nullptr);
    r.stop(true);
    r.start(false);
    r.view();
    CHECK(std::strcmp(r.v->project_name, "BRAVO") == 0 && r.st->set_pos() == 1);
    CHECK(r.v->setlist_pos == 1 && r.v->setlist_next == 2 && r.v->setlist_preload == 1);
    // A save while the preload is on its way: served after that one read.
    Engine& e2 = *r.e;
    Storage& s2 = *r.st;
    e2.command(cmd(Cmd::SetParam, 0, 0, 4, 0, 0, 0.3f));
    e2.command(cmd(Cmd::ProjectSave));
    serve(e2, s2);
    r.view();
    CHECK(std::strcmp(r.v->toast, "Saved BRAVO") == 0 && r.v->setlist_preload == 2 && r.v->project_dirty == 0);
    // A NEXT while an autosave is on the card waits for it, then goes (stopped: at once).
    e2.command(cmd(Cmd::SetParam, 0, 0, 4, 0, 0, 0.6f));
    g_forbid = true;
    run_blocks(e2, int(Engine::kAutosaveFrames / Engine::kBlock) + 2);   // the copy is done, the request waits
    e2.command(cmd(Cmd::SetListNext));
    run_blocks(e2, 1);
    r.view();
    CHECK(std::strcmp(r.v->toast, "NEXT: CHARLIE after the card") == 0 && r.v->project_busy == 0);
    CHECK(std::strcmp(r.v->project_name, "BRAVO") == 0);
    settle(e2, s2, *r.v);
    g_forbid = false;
    CHECK(g_allocs == 0);
    CHECK(std::strcmp(r.v->project_name, "CHARLIE") == 0 && r.v->setlist_pos == 2);
    CHECK(r.v->proj_undo_back == 1 && std::strcmp(r.v->proj_back_name, "BRAVO") == 0);
}

// The third buffer: its size is what the set list costs in RAM (one more Project).
// ---------------------------------------------------------------- samples read ahead (15 SP5)

std::vector<uint8_t> wav16(int frames) {   // a 16-bit mono WAV at 0.5
    std::vector<uint8_t> b;
    auto u16 = [&](uint32_t x) { b.push_back(uint8_t(x)); b.push_back(uint8_t(x >> 8)); };
    auto u32 = [&](uint32_t x) { u16(x & 0xFFFF); u16(x >> 16); };
    auto id = [&](const char* t) { for (int i = 0; i < 4; i++) b.push_back(uint8_t(t[i])); };
    id("RIFF"); u32(uint32_t(36 + 2 * frames)); id("WAVE");
    id("fmt "); u32(16); u16(1); u16(1); u32(44100); u32(88200); u16(2); u16(16);
    id("data"); u32(uint32_t(2 * frames));
    for (int i = 0; i < frames; i++) u16(uint16_t(16384));
    return b;
}

// ALPHA (no samples) and SAMP (a SAMPLER track on Samples/Kit/hit.wav), set list ALPHA, SAMP;
// ALPHA open. `fill`: every sample slot taken first by samples ALPHA does not name.
void samples_rig(Rig& r, bool fill) {
    r.start(true);
    char path[200];
    r.path("Samples/Kit", path, sizeof path);
    CHECK(::mkdir(path, 0755) == 0);
    r.path("Samples/Kit/hit.wav", path, sizeof path);
    const std::vector<uint8_t> w = wav16(4410);
    if (FILE* f = std::fopen(path, "wb")) {
        std::fwrite(w.data(), 1, w.size(), f);
        std::fclose(f);
    }
    Project* p = new Project;
    project_init(*p);
    track_init(p->tracks[0], MachineId::Sampler, 0);
    SampleMap& m = p->tracks[0].smap;
    SampleZone z = kZoneDefault;
    z.slot = uint8_t(project_sample_add(*p, "Kit/hit.wav"));
    m.zones[m.nzones++] = z;
    r.e->set_project(*p);
    r.save_as("SAMP", 120.0f);
    project_init(*p);
    r.e->set_project(*p);
    delete p;
    r.save_as("ALPHA", 100.0f);
    if (fill) {
        SampleStore& store = r.e->machine_bank().samples();
        const std::vector<uint8_t> tiny = wav16(16);
        char name[32];
        for (int i = 0; i < kSampleSlots; i++) {
            std::snprintf(name, sizeof name, "Other/%03d.wav", i);
            if (store.find(name) < 0) CHECK(store.load_memory(i, tiny.data(), tiny.size(), name) == SampleLoad::Ok);
        }
    }
    r.path("setlist.txt", path, sizeof path);
    write_text(path, "ALPHA\nSAMP\n");
    r.e->command(cmd(Cmd::ProjectRescan));
    settle(*r.e, *r.st, *r.v);
    r.open_now("ALPHA");
    settle(*r.e, *r.st, *r.v);
}

void test_preload_samples() {
    {   // Room: the next song's sample is in RAM before NEXT.
        Rig r("/tmp/kern-setlist-smp-XXXXXX");
        samples_rig(r, false);
        CHECK(std::strcmp(r.v->project_name, "ALPHA") == 0 && r.v->setlist_next == 1);
        CHECK(r.v->setlist_preload == 2);
        CHECK(r.e->machine_bank().samples().find("Kit/hit.wav") >= 0);
    }
    {   // No room without retiring what plays: the preload fails, nothing is retired; NEXT reads
        // SAMP at the press and makes the room then, as MENU's load does.
        Rig r("/tmp/kern-setlist-full-XXXXXX");
        samples_rig(r, true);
        SampleStore& store = r.e->machine_bank().samples();
        CHECK(r.v->setlist_preload == 3);
        CHECK(store.find("Kit/hit.wav") < 0 && store.find("Other/000.wav") >= 0 && store.find("Other/255.wav") >= 0);
        r.e->command(cmd(Cmd::SetListNext));   // stopped: at once
        settle(*r.e, *r.st, *r.v);
        CHECK(std::strcmp(r.v->project_name, "SAMP") == 0);
        CHECK(store.find("Kit/hit.wav") >= 0);
    }
}

// A project copied onto the card from a PC while KERN runs shows after a Rescan (a page opening
// asks): no busy flag, nothing published when the card is as the list had it (the generation
// stays, so the screen does not cascade the rows again), the set list follows its file.
void copy_file(const char* from, const char* to) {
    FILE* in = std::fopen(from, "rb");
    FILE* out = std::fopen(to, "wb");
    CHECK(in != nullptr && out != nullptr);
    if (in && out) {
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, in)) > 0) std::fwrite(buf, 1, n, out);
    }
    if (in) std::fclose(in);
    if (out) std::fclose(out);
}

void test_rescan() {
    Rig r("/tmp/kern-setlist-rescan-XXXXXX");
    r.start(true);
    r.save_as("ALPHA", 100.0f);
    r.save_as("BRAVO", 120.0f);
    r.view();
    const uint32_t gen0 = r.v->proj_gen, set0 = r.v->setlist_gen;
    const int n0 = r.v->proj_count;
    CHECK(find(*r.v, "ALPHA") >= 0 && find(*r.v, "BRAVO") >= 0);

    // The card is as the list had it: asked and answered, nothing busy, nothing published.
    r.e->command(cmd(Cmd::ProjectRescan));
    run_blocks(*r.e, 1);
    r.view();
    CHECK(r.v->project_busy == 0);
    settle(*r.e, *r.st, *r.v);
    CHECK(r.v->project_busy == 0 && r.v->proj_gen == gen0 && r.v->setlist_gen == set0 && r.v->proj_count == n0);

    // A copy from a PC: a new folder with a project file in it.
    char from[200], dir[200], to[200];
    r.path("Projects/BRAVO/project.kern", from, sizeof from);
    r.path("Projects/CHARLIE", dir, sizeof dir);
    r.path("Projects/CHARLIE/project.kern", to, sizeof to);
    CHECK(::mkdir(dir, 0755) == 0);
    copy_file(from, to);
    r.e->command(cmd(Cmd::ProjectRescan));
    settle(*r.e, *r.st, *r.v);
    CHECK(r.v->proj_count == n0 + 1 && find(*r.v, "CHARLIE") >= 0 && r.v->proj_gen != gen0);
    CHECK(r.v->project_busy == 0 && std::strcmp(r.v->project_name, "BRAVO") == 0);

    // setlist.txt written on a PC: the list follows it, the project list stays as it is.
    const uint32_t gen1 = r.v->proj_gen, set1 = r.v->setlist_gen;
    char sl[200];
    r.path("setlist.txt", sl, sizeof sl);
    write_text(sl, "ALPHA\nCHARLIE\n");
    r.e->command(cmd(Cmd::ProjectRescan));
    settle(*r.e, *r.st, *r.v);
    CHECK(r.v->setlist_count == 2 && r.v->setlist_gen != set1 && r.v->proj_gen == gen1);
}

void test_memory() {
    std::printf("set list: the preload buffer is one Project, %zu bytes\n", sizeof(Project));
    CHECK(sizeof(Project) < 8u * 1024 * 1024);
    CHECK(sizeof(SetListData) < 2048);
    CHECK(offsetof(EngineView, start_clip) - offsetof(EngineView, setlist_count) < 1700);   // the set list's block (v26), up to v27's
}

}  // namespace

int main() {
    test_parse();
    test_storage_file();
    test_outgoing_ending(false, true);
    test_outgoing_ending(false, false);
    test_outgoing_ending(true, false);
    test_outgoing_ending(true, false, true);
    test_outgoing_ending(true, false, true, 2, true);
    test_outgoing_ending(false, true, false, 1);
    test_outgoing_ending(false, true, false, 4);
    test_next();
    test_rescan();
    test_preload_samples();
    test_memory();
    return finish("test_engine_setlist");
}
