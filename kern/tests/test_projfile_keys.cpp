// Project files store machine keys (file version 6, MKEY; docs/concept/14-machines.md MR2): a
// round trip keeps every machine, a file whose numbers differ from this build's opens through its
// keys, a key this build lacks opens as a KICK at its defaults with a note for the toast, and a
// file without MKEY (v1-v5) still opens by number. Loading such a file, at start-up or from the
// project list, says so in a toast.
#include <cstdio>
#include <cstring>
#include <vector>

#include <stdlib.h>
#include <sys/stat.h>

#include "core/machines.hpp"
#include "core/projfile.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

std::vector<uint8_t> write(const Project& p) {
    std::vector<uint8_t> buf(kProjectFileMax);
    const size_t n = project_write(p, buf.data(), buf.size());
    buf.resize(n);
    return buf;
}

size_t find(const std::vector<uint8_t>& b, const char* s) {
    const size_t k = std::strlen(s);
    for (size_t i = 0; i + k <= b.size(); i++)
        if (std::memcmp(&b[i], s, k) == 0) return i;
    return size_t(-1);
}

}  // namespace

int main() {
    static Project p, q;
    project_init(p);
    p.track_count = kBankTracks;
    for (int t = 0; t < kBankTracks; t++) track_init(p.tracks[t], MachineId(t % kMachineCount), t);
    p.tracks[0].params[0] = 0.25f;
    p.tracks[1].nvoice = 1;                       // a snare voice byte and preset
    p.tracks[1].voice[0] = VoiceByte{25, 77};
    std::snprintf(p.tracks[1].preset, sizeof p.tracks[1].preset, "TEST");
    p.scenes[0].machine[0] = uint8_t(MachineId::Snare) + 1;   // scene A plays SNARE on track 0
    p.scenes[0].machine[2] = uint8_t(MachineId::Perc) + 1;

    // Round trip: every machine back where it was, and the second write is the same bytes.
    const std::vector<uint8_t> a = write(p);
    CHECK(!a.empty());
    CHECK(find(a, "MKEY") != size_t(-1));
    ProjectReadNotes notes{};
    CHECK(project_read(q, a.data(), a.size(), &notes));
    CHECK(notes.missing_tracks == 0);
    for (int t = 0; t < kBankTracks; t++) {
        CHECK(q.tracks[t].machine == p.tracks[t].machine);
        for (int i = 0; i < kTrackParams; i++) CHECK(q.tracks[t].params[i] == p.tracks[t].params[i]);
    }
    CHECK(q.tracks[1].nvoice == 1 && q.tracks[1].voice[0].value == 77);
    CHECK(q.scenes[0].machine[0] == uint8_t(MachineId::Snare) + 1);
    CHECK(q.scenes[0].machine[2] == uint8_t(MachineId::Perc) + 1);
    CHECK(write(q) == a);

    // Another build's numbering: the file says number 0 is PERC and 3 is KICK (keys swapped).
    {
        std::vector<uint8_t> b = a;
        const size_t at = find(b, "MKEY");
        const size_t kick = find(b, "\x04KICK"), perc = find(b, "\x04PERC");
        CHECK(at != size_t(-1) && kick != size_t(-1) && perc != size_t(-1));
        std::memcpy(&b[kick + 1], "PERC", 4);
        std::memcpy(&b[perc + 1], "KICK", 4);
        CHECK(project_read(q, b.data(), b.size(), &notes));
        CHECK(notes.missing_tracks == 0);
        CHECK(q.tracks[0].machine == uint8_t(MachineId::Perc));
        CHECK(q.tracks[3].machine == uint8_t(MachineId::Kick));
        CHECK(q.scenes[0].machine[2] == uint8_t(MachineId::Kick) + 1);   // the scene's PERC was the file's 3
        CHECK(q.tracks[1].machine == uint8_t(MachineId::Snare));
    }

    // A key this build lacks: those tracks open muted, as KICK at its defaults, voice and preset dropped,
    // steps and mix kept; the scene that played it plays the track's own machine; a note says so.
    {
        std::vector<uint8_t> b = a;
        const size_t snare = find(b, "\x05SNARE");
        CHECK(snare != size_t(-1));
        std::memcpy(&b[snare + 1], "ZZZZZ", 5);
        CHECK(project_read(q, b.data(), b.size(), &notes));
        int snares = 0;
        for (int t = 0; t < kBankTracks; t++) snares += p.tracks[t].machine == uint8_t(MachineId::Snare) ? 1 : 0;
        CHECK(notes.missing_tracks == snares);
        CHECK(std::strcmp(notes.missing_key, "ZZZZZ") == 0);
        CHECK(q.tracks[1].machine == uint8_t(MachineId::Kick));
        CHECK(q.tracks[1].mute == 1 && q.tracks[0].mute == 0);
        CHECK(q.tracks[1].nvoice == 0 && q.tracks[1].preset[0] == 0);
        for (int i = 0; i < kPresetParams; i++) CHECK(q.tracks[1].params[i] == param_def(MachineId::Kick, i).def);
        CHECK(std::strcmp(q.tracks[1].name, p.tracks[1].name) == 0);
        CHECK(q.scenes[0].machine[0] == 0);
        CHECK(q.tracks[0].machine == uint8_t(MachineId::Kick) && q.tracks[0].params[0] == 0.25f);
        CHECK(project_read(q, b.data(), b.size()));   // notes are optional
    }

    // A file without MKEY (v1-v5 wrote none): numbers are MachineIds, as before.
    {
        std::vector<uint8_t> b = a;
        const size_t at = find(b, "MKEY");
        std::memcpy(&b[at], "XKEY", 4);   // an unknown chunk: skipped
        CHECK(project_read(q, b.data(), b.size(), &notes));
        CHECK(notes.missing_tracks == 0);
        for (int t = 0; t < kBankTracks; t++) CHECK(q.tracks[t].machine == p.tracks[t].machine);
        CHECK(q.scenes[0].machine[0] == uint8_t(MachineId::Snare) + 1);
    }

    // The toast: a project on the card whose SNARE is "ZZZZZ", opened at start-up (the session's
    // project) and again from the project list.
    {
        std::vector<uint8_t> b = a;
        std::memcpy(&b[find(b, "\x05SNARE") + 1], "ZZZZZ", 5);
        char dir[] = "/tmp/kern-keys-XXXXXX";
        CHECK(mkdtemp(dir) != nullptr);
        char path[512];
        std::snprintf(path, sizeof path, "%s/Projects", dir);
        ::mkdir(path, 0755);
        std::snprintf(path, sizeof path, "%s/Projects/OLD", dir);
        ::mkdir(path, 0755);
        std::snprintf(path, sizeof path, "%s/Projects/OLD/project.kern", dir);
        CHECK(file_write_atomic(path, b.data(), b.size(), false));
        Engine* e = new Engine;
        e->init(44100.0f);
        Storage* st = new Storage;
        st->init(dir);
        st->startup(*e, false);
        EngineView* v = new EngineView;
        e->build_view(*v);
        int old = -1;
        for (int i = 0; i < v->proj_count; i++)
            if (std::strcmp(v->proj[i].name, "OLD") == 0) old = i;
        CHECK(old >= 0);
        e->command(cmd(Cmd::ProjectLoad, 0, 0, 0, old, int32_t(v->proj_gen)));
        run_blocks(*e, 1);
        CHECK(st->poll(*e));
        run_blocks(*e, 40);
        e->build_view(*v);
        CHECK(std::strcmp(v->project_name, "OLD") == 0);
        CHECK(std::strcmp(v->toast, "MISSING ZZZZZ: 1 track muted") == 0);
        CHECK(e->project().tracks[1].mute == 1 && e->project().tracks[1].machine == uint8_t(MachineId::Kick));

        // Start-up with OLD as the session's project: the same toast.
        st->shutdown(*e);
        Engine* e2 = new Engine;
        e2->init(44100.0f);
        Storage* st2 = new Storage;
        st2->init(dir);
        st2->startup(*e2, false);
        e2->build_view(*v);
        CHECK(std::strcmp(v->project_name, "OLD") == 0);
        CHECK(std::strcmp(v->toast, "MISSING ZZZZZ: 1 track muted") == 0);
    }

    std::printf("test_projfile_keys: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
