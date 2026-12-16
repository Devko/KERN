// Robustness of the engine against bad values from outside the audio thread (code review
// 2026-12-12, docs/reviews/2026-12-12-code-review.md): a NaN, an inf or a huge delta in Command.f
// must neither hang the audio thread nor leave the master silent (MS-1, MS-2, AU-1), and a cut or
// corrupt project file must not open or hang the reader (IO-1, IO-2), and a slot Save cannot overwrite
// a project waiting for its launch line (MS-4). A recovery offer outlives a second cut and recovers
// exactly what was offered (IO-3); session.cfg names a queued project only once it plays (IO-4).
#include <cmath>
#include <cstdlib>
#include <csignal>
#include <string>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "engine_check.hpp"
#include "core/params.hpp"
#include "engine/storage.hpp"

using namespace kern;
using namespace kern::test;

namespace {

float peak_over(Engine& e, int blocks) {
    static float buf[2 * Engine::kBlock];
    float pk = 0.0f;
    for (int i = 0; i < blocks; i++) {
        e.render(buf, Engine::kBlock);
        for (float s : buf) pk = std::fabs(s) > pk ? std::fabs(s) : pk;
    }
    return pk;
}

constexpr int kSecond = int(44100 / Engine::kBlock);

// MS-1: STEPS nudge and the step-field nudge subtracted one width per loop turn; with inf, or with
// 1e7 (1e7 - 1/32 == 1e7 in float), the loop never ended and the audio thread hung.
void test_huge_nudge_returns() {
    Engine* e = make_engine();
    const float bad[] = {1e7f, -1e7f, INFINITY, -INFINITY, NAN, 3.4e38f};
    for (float f : bad) {
        e->command(cmd(Cmd::NudgeParam, 0, 0, kPSteps, 0, 0, f));
        e->command(cmd(Cmd::NudgeLock, 0, 0, kPLength, 0, 0, f));
        e->command(cmd(Cmd::NudgeLock, 0, 0, kPNote, 0, 0, f));
    }
    const int len = track_slot(e->project(), e->project().pattern, 0).length;
    CHECK(len >= 1 && len <= kTrackSteps);
    run_blocks(*e, 4);
    delete e;
}

// AU-1 / MS-2: a NaN level, param or tempo stayed in a glide or a filter and the master was silent
// until a restart, even after a valid value followed.
void test_nan_does_not_silence() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::Play));
    CHECK(peak_over(*e, kSecond) > 0.05f);
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, NAN));
    e->command(cmd(Cmd::SetParam, 0, 0, kPVolume, 0, 0, NAN));
    e->command(cmd(Cmd::NudgeParam, 0, 0, 0, 0, 0, NAN));
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, NAN));
    e->command(cmd(Cmd::NudgeTempo, 0, 0, 0, 0, 0, INFINITY));
    e->command(cmd(Cmd::MasterNudge, 0, 0, 0, 0, 0, NAN));
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, NAN));
    CHECK(std::isfinite(e->project().bpm) && e->project().bpm >= 30.0f && e->project().bpm <= 300.0f);
    for (int t = 0; t < kMaxTracks; t++)
        for (int p = 0; p < kTrackParams; p++) CHECK(std::isfinite(e->project().tracks[t].params[p]));
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, 0.7f));
    CHECK(peak_over(*e, 3 * kSecond) > 0.05f);
    delete e;
}

// clamp01 is NaN-safe: NaN comes out 0, so a NaN can never index a table through param_index.
void test_param_index_nan() {
    for (int m = 0; m < kMachineCount; m++)
        for (int p = 0; p < kTrackParams; p++) {
            const ParamDef& d = param_def(MachineId(m), p);
            if (d.steps == 0) continue;
            const int i = param_index(d, NAN);
            CHECK(i >= 0 && i < int(d.steps));
        }
}

uint8_t g_file[kProjectFileMax];
uint8_t g_bad[kProjectFileMax];

// IO-2: a file cut anywhere before its END chunk must not open (it opened with patterns missing,
// so the .bak was never used and the next save replaced the good backup).
void test_cut_file_rejected() {
    Project* p = new Project;
    Project* q = new Project;
    factory_project(*p);
    const size_t n = project_write(*p, g_file, kProjectFileMax);
    CHECK(n > 0);
    CHECK(project_read(*q, g_file, n));
    int accepted = 0;
    for (size_t k = 0; k < n; k++)
        if (project_read(*q, g_file, k)) accepted++;
    CHECK(accepted == 0);
    std::memcpy(g_bad, g_file, n);   // the back half zeroed: zero-length chunks with tag 0
    std::memset(g_bad + n / 2, 0, n - n / 2);
    CHECK(!project_read(*q, g_bad, n));
    delete p;
    delete q;
}

// IO-1 / MS-3: a chunk length near 2^32 wrapped r.at + len on 32-bit size_t and the reader looped
// on the same chunk for ever (engine start hung on one bad file). Any huge length is rejected.
void test_huge_chunk_length() {
    Project* q = new Project;
    const size_t n = 12 + 8 + 16;
    std::memset(g_bad, 0, n);
    std::memcpy(g_bad, "KERNPROJ", 8);
    g_bad[8] = 4;   // version 4, little-endian
    std::memcpy(g_bad + 12, "XXXX", 4);
    const uint32_t lens[] = {0xFFFFFFF8u, 0xFFFFFFFFu, 0x80000000u, 17u};
    for (uint32_t len : lens) {
        std::memcpy(g_bad + 16, &len, 4);
        CHECK(!project_read(*q, g_bad, n));
    }
    delete q;
}

// IO-2: with a cut project.kern next to a good .bak, the load opens the .bak and says so.
void test_cut_file_opens_bak() {
    char dir[] = "/tmp/kern-robust-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    char path[256];
    std::snprintf(path, sizeof path, "%s/project.kern", dir);
    Project* p = new Project;
    factory_project(*p);
    const size_t n = project_write(*p, g_file, kProjectFileMax);
    CHECK(file_write_atomic(path, g_file, n, false));   // the good copy
    CHECK(file_write_atomic(path, g_file, n / 2, true));  // a cut copy on top; the good one -> .bak
    Project* q = new Project;
    bool from_bak = false;
    CHECK(project_load_file(*q, path, g_bad, kProjectFileMax, &from_bak));
    CHECK(from_bak);
    CHECK(project_write(*q, g_bad, kProjectFileMax) == n && std::memcmp(g_bad, g_file, n) == 0);
    char bak[300];
    std::snprintf(bak, sizeof bak, "%s.bak", path);
    unlink(bak);
    unlink(path);
    rmdir(dir);
    delete p;
    delete q;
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

int find_project(const EngineView& v, const char* name) {
    for (int i = 0; i < v.proj_count; i++)
        if (std::strcmp(v.proj[i].name, name) == 0) return i;
    return -1;
}

// MS-4: a slot Save (or Load) while a project waits for its launch line wrote the live project
// (or a slot file) into the storage buffer holding the queued one: at the line the "loaded"
// project was a copy of the one playing.
void test_save_while_load_queued() {
    char dir[] = "/tmp/kern-robust-q-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Engine* e = new Engine;
    e->init(44100.0f);
    Storage* st = new Storage;
    st->init(dir);
    st->startup(*e, true);
    EngineView* v = new EngineView;
    auto trip = [&](const Command& c) {
        e->command(c);
        run_blocks(*e, 1);
        while (st->poll(*e)) {}
        run_blocks(*e, 40);
        e->build_view(*v);
    };
    send_name(*e, "SLOW");
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 90.0f));
    trip(cmd(Cmd::ProjectSaveAs));
    send_name(*e, "FAST");
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 140.0f));
    trip(cmd(Cmd::ProjectSaveAs));
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 20);
    e->build_view(*v);
    e->command(cmd(Cmd::ProjectLoad, 0, 0, 0, find_project(*v, "SLOW"), int32_t(v->proj_gen)));
    run_blocks(*e, 1);
    while (st->poll(*e)) {}
    run_blocks(*e, 1);
    e->build_view(*v);
    CHECK(v->proj_queued == 2);
    e->command(cmd(Cmd::Save, 0, 0, 0, 0));   // slot 0, while SLOW waits
    run_blocks(*e, 1);
    while (st->poll(*e)) {}
    e->build_view(*v);
    CHECK(std::strstr(v->toast, "waits for bar") != nullptr);
    for (int i = 0; i < 2000 && e->project().bpm != 90.0f; i++) run_blocks(*e, 1);
    e->build_view(*v);
    CHECK(e->project().bpm == 90.0f);
    CHECK(std::strcmp(v->project_name, "SLOW") == 0);
    delete v;
    delete st;
    delete e;
    char cmdline[300];
    std::snprintf(cmdline, sizeof cmdline, "rm -rf '%s'", dir);
    CHECK(std::system(cmdline) == 0);
}


// One engine process on a data folder: start-up, commands with the storage thread's turns, and the
// two ways it ends (a cut: no shutdown; a clean exit).
struct Run {
    Engine* e = new Engine;
    Storage* st = new Storage;
    EngineView* v = new EngineView;
    explicit Run(const char* dir, bool factory = false) {
        e->init(44100.0f);
        st->init(dir);
        st->startup(*e, factory);
        e->build_view(*v);
    }
    void trip(const Command& c) {
        e->command(c);
        run_blocks(*e, 1);
        while (st->poll(*e)) {}
        run_blocks(*e, 40);
        while (st->poll(*e)) {}
        e->build_view(*v);
    }
    void autosave_tempo(float bpm) {   // an edit, then the autosave it causes
        e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, bpm));
        run_blocks(*e, int(Engine::kAutosaveFrames / Engine::kBlock) + 2);
        while (st->poll(*e)) {}
        run_blocks(*e, 1);
        e->build_view(*v);
    }
    void end(bool clean) {
        if (clean) st->shutdown(*e);
        delete v;
        delete st;
        delete e;
    }
};

void remove_dir(const char* dir) {
    char cmdline[300];
    std::snprintf(cmdline, sizeof cmdline, "rm -rf '%s'", dir);
    CHECK(std::system(cmdline) == 0);
}

// IO-3: the recovery offer lapsed at a second cut before it was answered (session.cfg said dirty=0
// once the saved file had opened), and RECOVER loaded the newest autosave, by then the new
// session's own.
void test_offer_survives_second_cut() {
    char dir[] = "/tmp/kern-robust-offer-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    {
        Run r(dir, true);
        send_name(*r.e, "GIG");
        r.e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 100.0f));
        r.trip(cmd(Cmd::ProjectSaveAs));
        r.autosave_tempo(140.0f);
        CHECK(r.v->project_dirty == 1);
        r.end(false);   // cut
    }
    {
        Run r(dir);
        CHECK(r.st->recovery_offered() && r.e->project().bpm == 100.0f);
        r.end(false);   // cut again, the offer unanswered
    }
    {
        Run r(dir);
        CHECK(r.st->recovery_offered());
        CHECK(r.v->recovery == 1 && r.e->project().bpm == 100.0f);
        for (int k = 0; k < Storage::kAutosaves; k++) r.autosave_tempo(150.0f + float(k));   // the whole rotation
        r.trip(cmd(Cmd::ProjectRecover, 0, 0, 0, 1));
        CHECK(r.e->project().bpm == 140.0f);   // the offered autosave, not this session's
        CHECK(std::strcmp(r.v->toast, "Recovered GIG") == 0);
        CHECK(r.v->recovery == 0 && r.v->project_dirty == 1);
        r.end(true);
    }
    {
        Run r(dir);
        CHECK(!r.st->recovery_offered() && r.e->project().bpm == 140.0f);   // answered: not again
        r.trip(cmd(Cmd::ProjectRecover, 0, 0, 0, 0));
        r.end(false);
    }
    {
        Run r(dir);   // a cut after a clean start with unsaved edits offers the exit autosave
        CHECK(r.st->recovery_offered());
        r.trip(cmd(Cmd::ProjectRecover, 0, 0, 0, 0));   // DISMISS
        r.end(false);
    }
    {
        Run r(dir);
        CHECK(!r.st->recovery_offered());   // dismissed: not again after a cut
        r.end(true);
    }
    remove_dir(dir);
}

// IO-4: session.cfg named a launch-quantized project as soon as its file was read. A cut before
// the line then reopened the queued project, and the playing one's unsaved edits were not offered.
void test_queued_load_not_in_session() {
    char dir[] = "/tmp/kern-robust-sess-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    {
        Run r(dir, true);
        send_name(*r.e, "ONE");
        r.e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 90.0f));
        r.trip(cmd(Cmd::ProjectSaveAs));
        send_name(*r.e, "TWO");
        r.e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 140.0f));
        r.trip(cmd(Cmd::ProjectSaveAs));
        r.trip(cmd(Cmd::ProjectLoad, 0, 0, 0, find_project(*r.v, "ONE"), int32_t(r.v->proj_gen)));
        CHECK(std::strcmp(r.v->project_name, "ONE") == 0);
        r.autosave_tempo(95.0f);
        r.e->command(cmd(Cmd::PlayFromTop));
        run_blocks(*r.e, 20);
        r.e->build_view(*r.v);
        r.e->command(cmd(Cmd::ProjectLoad, 0, 0, 0, find_project(*r.v, "TWO"), int32_t(r.v->proj_gen)));
        run_blocks(*r.e, 1);
        while (r.st->poll(*r.e)) {}
        run_blocks(*r.e, 1);
        r.e->build_view(*r.v);
        CHECK(r.v->proj_queued == 2);   // TWO read, waiting for the line
        r.end(false);                   // cut before the line
    }
    {
        Run r(dir);
        CHECK(std::strcmp(r.v->project_name, "ONE") == 0);
        CHECK(r.st->recovery_offered() && r.e->project().bpm == 90.0f);
        r.trip(cmd(Cmd::ProjectRecover, 0, 0, 0, 1));
        CHECK(r.e->project().bpm == 95.0f);
        r.end(true);
    }
    remove_dir(dir);
}

// A stalled storage consumer must release the busy state without claiming success.
void test_snapshot_queue_timeout() {
    auto* e = make_engine(false);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 111.0f));
    StorageRequest req{};
    req.op = StorageOp::Load;
    while (e->to_storage.push(req)) {}
    e->command(cmd(Cmd::Save));
    run_blocks(*e, 132);
    EngineView v{};
    e->build_view(v);
    CHECK(!v.project_busy && std::strstr(v.toast, "Save busy"));
    while (e->to_storage.pop(req)) CHECK(req.op == StorageOp::Load);
    e->command(cmd(Cmd::Save));
    run_blocks(*e, 4);
    CHECK(e->to_storage.pop(req) && req.op == StorageOp::Save);
    CHECK(e->storage_project().bpm == 111.f);
    delete e;
}

// AU-5: a full bank of kits and 2048 pages must make progress under continuous edits.
void test_snapshot_spread_over_blocks() {
    char dir[] = "/tmp/kern-robust-snap-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Run r(dir, true);
    {
        Project* big = new Project;
        project_init(*big);
        big->track_count = kMaxTracks;
        static TrackPattern tp;
        track_pattern_clear(tp);
        tp.length = kMaxSteps;
        for (int s = 0; s < kMaxSteps; s++) {
            tp.steps[s].flags = kStepTrig;
            tp.steps[s].velocity = 100;
            tp.steps[s].note = uint8_t(36 + s);
        }
        for (int pat = 0; pat < kPatterns; pat++)
            for (int t = 0; t < kMaxTracks; t++) CHECK(track_put(*big, pat, t, tp));
        CHECK(big->pool.used == 2048u);
        for (int k = 1; k < kKits; ++k) {
            big->bank_kit[k] = uint8_t(k);
            big->kits[k].tracks[0].params[0] = float(k) / kKits;
        }
        r.e->set_project(*big);
        delete big;
    }
    run_blocks(*r.e, 1);
    CHECK(r.e->project().track_count == kMaxTracks);
    r.e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 111.0f));
    r.e->command(cmd(Cmd::Save, 0, 0, 0, 0));   // slot 1
    run_blocks(*r.e, 1);
    CHECK(!r.st->poll(*r.e));                    // still copying: nothing asked of the storage thread yet
    CHECK(r.e->last_snapshot_bytes() <= Engine::kSnapBytes);
    r.e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 122.0f));
    int blocks = 0;
    while (!r.st->poll(*r.e) && blocks < 100) {
        r.e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, blocks % 2 ? .4f : .5f));
        r.e->command(cmd(Cmd::ToggleStep, 0, 0));
        run_blocks(*r.e, 1);
        CHECK(r.e->last_snapshot_bytes() <= Engine::kSnapBytes);
        blocks++;
    }
    CHECK(blocks >= 6 && blocks < 20);
    run_blocks(*r.e, 2);
    Project* q = new Project;
    char path[512];
    CHECK(r.st->slot_path(0, path, sizeof path));
    uint8_t* buf = new uint8_t[kProjectFileMax];
    CHECK(project_load_file(*q, path, buf, kProjectFileMax));
    const Project& p = r.e->project();
    CHECK(q->bpm == 122.0f && q->track_count == kMaxTracks);
    for (int k = 1; k < kKits; ++k) CHECK(q->kits[k].tracks[0].params[0] == float(k) / kKits);
    bool same = std::memcmp(q->tracks, p.tracks, sizeof(Track) * kMaxTracks) == 0;
    static TrackPattern a, b;
    for (int pat = 0; pat < kPatternSlots; pat++)
        for (int t = 0; t < kMaxTracks; t++) {
            track_get(*q, pat, t, a);
            track_get(p, pat, t, b);
            same = same && std::memcmp(&a, &b, sizeof a) == 0;
        }
    CHECK(same);
    delete[] buf;
    delete q;
    r.end(true);
    remove_dir(dir);
}

// IO-6: after a cut between an autosave and its session.cfg write the count is one behind, and the
// slot it calls newest is not: start-up carried on with older edits.
void test_newest_autosave_after_interrupted_session() {
    char dir[] = "/tmp/kern-robust-auto-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    {
        Run r(dir, true);
        send_name(*r.e, "GIG");
        r.e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 100.0f));
        r.trip(cmd(Cmd::ProjectSaveAs));
        r.autosave_tempo(110.0f);
        r.autosave_tempo(120.0f);
        r.e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 130.0f));
        run_blocks(*r.e, 1);
        const uint32_t count = r.st->autosave_count();
        r.end(true);   // the exit autosave: 130, the newest slot
        // The files' times as they would be minutes apart (here they share a clock tick).
        for (int k = 0; k < Storage::kAutosaves; k++) {
            char ap[512];
            std::snprintf(ap, sizeof ap, "%s/autosave/auto-%d.kern", dir, k + 1);
            const timespec ts[2] = {{0, UTIME_OMIT}, {1700000000 + (k == int(count % 3) ? 600 : 60 * k), 0}};
            CHECK(utimensat(AT_FDCWD, ap, ts, 0) == 0);
        }
        char path[512];
        std::snprintf(path, sizeof path, "%s/session.cfg", dir);
        uint8_t session[4096];
        const size_t n = file_read(path, session, sizeof session);
        CHECK(n > 0);
        std::string text(reinterpret_cast<char*>(session), n);
        const size_t at = text.find("autosaves=");
        CHECK(at != std::string::npos);
        if (at != std::string::npos) {
            text.replace(at, text.find('\n', at) - at, "autosaves=" + std::to_string(count));
            // Stale publication, with the real ownership metadata retained.
            CHECK(file_write_atomic(path, reinterpret_cast<const uint8_t*>(text.data()), text.size(), false));
        }
        char pp[512];
        std::snprintf(pp, sizeof pp, "%s/Projects/GIG/project.kern", dir);
        const timespec tp[2] = {{0, UTIME_OMIT}, {1600000000, 0}};
        CHECK(utimensat(AT_FDCWD, pp, tp, 0) == 0);
    }
    {
        Run r(dir);
        CHECK(r.e->project().bpm == 130.0f);
        CHECK(r.v->project_dirty == 1);
        r.end(true);
    }
    remove_dir(dir);
}

// IO-9: DUPLICATE copied a cut project.kern byte for byte and ignored its good .bak.
void test_duplicate_uses_bak() {
    char dir[] = "/tmp/kern-robust-dup-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Run r(dir, true);
    send_name(*r.e, "GIG");
    r.e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 100.0f));
    r.trip(cmd(Cmd::ProjectSaveAs));
    r.e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 105.0f));
    r.trip(cmd(Cmd::ProjectSave));   // project.kern 105, .bak 100
    char path[512];
    CHECK(r.st->project_path("GIG", path, sizeof path));
    CHECK(truncate(path, 40) == 0);  // cut
    r.trip(cmd(Cmd::ProjectRescan));
    r.trip(cmd(Cmd::ProjectDuplicate, 0, 0, 0, find_project(*r.v, "GIG"), int32_t(r.v->proj_gen)));
    CHECK(std::strcmp(r.v->toast, "Duplicated as GIG 2") == 0);
    Project* q = new Project;
    uint8_t* buf = new uint8_t[kProjectFileMax];
    char dup[512];
    CHECK(r.st->project_path("GIG 2", dup, sizeof dup));
    bool from_bak = true;
    CHECK(project_load_file(*q, dup, buf, kProjectFileMax, &from_bak));
    CHECK(!from_bak && q->bpm == 100.0f);   // the copy is whole: the .bak's content
    delete[] buf;
    delete q;
    r.end(true);
    remove_dir(dir);
}

}  // namespace

int main() {
    alarm(600);   // a hang is a failure, not a stuck test run; qemu-arm needs ~80 s (60 was too tight)
    test_huge_nudge_returns();
    test_nan_does_not_silence();
    test_param_index_nan();
    test_cut_file_rejected();
    test_huge_chunk_length();
    test_cut_file_opens_bak();
    test_save_while_load_queued();
    test_offer_survives_second_cut();
    test_queued_load_not_in_session();
    test_snapshot_spread_over_blocks();
    test_snapshot_queue_timeout();
    test_newest_autosave_after_interrupted_session();
    test_duplicate_uses_bak();
    return finish("test_engine_robust");
}
