// The browser's machine and sample levels (ui/app/browser.hpp; 14-machines.md §7, 15-sampler.md SP7):
// the category tabs and the machine column from the catalogue (every machine the engine publishes,
// 10 today and up to kMaxMachines), the fallback table without one, which machines take samples,
// the tag line; the sample folder's breadcrumb, the zones' key / velocity / root texts, the pick
// held by name across a list read again, which sample actions run when, the commands they send,
// CLEAR's two taps; the audition (v31): what a tap on a file sends, a second tap on the one heard
// stops it, leaving the level stops it, where it is heard.
#include <cstring>
#include "core/machines.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/browser.hpp"
#include "ui/app/app.hpp"
#include "ui/app/theme.hpp"

using namespace kern;
using namespace kern::ui;
using mbrowse::SAct;
using mbrowse::View;

namespace {

void entry(EngineView& ev, int i, const char* name, bool dir) {
    std::snprintf(ev.sample[i].name, kSampleEntryLen, "%s", name);
    ev.sample[i].flags = dir ? kSampleEntryDir : 0;
}
void zone(EngineView& ev, int z, const char* name, int klo, int khi, int vlo, int vhi, int root, bool loaded) {
    std::snprintf(ev.sample_zone_name[z], kSampleEntryLen, "%s", name);
    ev.sample_zone_key_lo[z] = uint8_t(klo);
    ev.sample_zone_key_hi[z] = uint8_t(khi);
    ev.sample_zone_vel_lo[z] = uint8_t(vlo);
    ev.sample_zone_vel_hi[z] = uint8_t(vhi);
    ev.sample_zone_root[z] = uint8_t(root);
    ev.sample_zone_loaded[z] = loaded ? 1 : 0;
}
// DRUMS/808 KIT on track 4 (selected, a SAMPLER): two folders, three files; two zones, one missing.
EngineView& view() {
    static EngineView ev;
    std::memset(&ev, 0, sizeof ev);
    ev.version = kViewVersion;
    std::snprintf(ev.sample_dir, kSampleDirLen, "%s", "DRUMS/808 KIT");
    ev.sample_gen = 7;
    entry(ev, 0, "ACCENTS", true);
    entry(ev, 1, "ROLLS", true);
    entry(ev, 2, "808 CLAP D#1.wav", false);
    entry(ev, 3, "808 KICK C1.wav", false);
    entry(ev, 4, "808 SNARE D1.wav", false);
    ev.sample_count = 5;
    ev.sample_track = 4;
    ev.sample_nzones = 2;
    zone(ev, 0, "808 KICK C1.wav", 0, 36, 1, 127, 36, true);
    zone(ev, 1, "808 SNARE D1.wav", 37, 127, 1, 127, 255, false);
    return ev;
}

}  // namespace

int main() {
    // ---------------------------------------------------------------- machines
    {
        // The catalogue the engine publishes: every machine, in its category.
        static MachineCatalog cat;
        machine_catalog(cat);
        set_machine_catalog(&cat);
        UCHECK(machines_known() == kMachineCount && kMachineCount >= 10);
        uint8_t rows[kMaxMachines];
        const int all = mbrowse::machines_in(mbrowse::kAll, rows, kMaxMachines);
        UCHECK(all == kMachineCount && mbrowse::category_size(mbrowse::kAll) == kMachineCount);
        bool seen[kMaxMachines] = {};
        int last_cat = -1;
        for (int i = 0; i < all; ++i) {   // each once, grouped by category in its order
            UCHECK(!seen[rows[i]]);
            seen[rows[i]] = true;
            UCHECK(machine_category(rows[i]) >= last_cat);
            last_cat = machine_category(rows[i]);
        }
        UCHECK(seen[int(MachineId::Sampler)] && seen[int(MachineId::Midi)]);   // past the old 8 tiles
        int sum = 0;
        for (int c = 0; c < kMachineCategories; ++c) {
            const int n = mbrowse::machines_in(c, rows, kMaxMachines);
            UCHECK(n == mbrowse::category_size(c));
            for (int i = 0; i < n; ++i) UCHECK(machine_category(rows[i]) == c);
            sum += n;
        }
        UCHECK(sum == kMachineCount);
        UCHECK(mbrowse::category_size(int(MachineCategory::Drum)) == 4);
        UCHECK(mbrowse::category_size(int(MachineCategory::Texture)) == 1);   // NOISE (53) is the first TEXTURE machine
        UCHECK(std::strcmp(category_label(int(MachineCategory::Sample)), "SAMPLE") == 0);
        // The tab the browser opens on, and the tab after a machine change.
        UCHECK(mbrowse::open_category(int(MachineId::Midi)) == int(MachineCategory::Synth));
        UCHECK(mbrowse::follow_category(mbrowse::kAll, int(MachineId::Kick)) == mbrowse::kAll);
        UCHECK(mbrowse::follow_category(int(MachineCategory::Drum), int(MachineId::Hat)) == int(MachineCategory::Drum));
        UCHECK(mbrowse::follow_category(int(MachineCategory::Drum), int(MachineId::Sampler)) == int(MachineCategory::Sample));
        UCHECK(mbrowse::changes_machine(0, int(MachineId::Midi)) && !mbrowse::changes_machine(3, 3));
        UCHECK(!mbrowse::changes_machine(0, kMachineCount) && !mbrowse::changes_machine(0, -1));
        // Sample machines get the SAMPLES level and open on it; the rest have presets only.
        UCHECK(mbrowse::takes_samples(int(MachineId::Sampler)) && !mbrowse::takes_samples(int(MachineId::Midi)));
        UCHECK(mbrowse::open_view(int(MachineId::Sampler), -1) == View::Samples);
        UCHECK(mbrowse::open_view(int(MachineId::Sampler), 0) == View::Presets);
        UCHECK(mbrowse::open_view(int(MachineId::PolyWerk), 1) == View::Presets);
        // Tags: the catalogue's bits by core/machines.cpp's names.
        char tags[64];
        mbrowse::tag_line(int(MachineId::PolyWerk), tags, sizeof tags);
        UCHECK(std::strcmp(tags, "WAVETABLE \xC2\xB7 POLY \xC2\xB7 WERK") == 0);
        mbrowse::tag_line(int(MachineId::PolyWerk), tags, sizeof tags, 1);
        UCHECK(std::strcmp(tags, "WAVETABLE") == 0);
        mbrowse::tag_line(int(MachineId::PolyWerk), tags, 12);   // too small: whole tags only
        UCHECK(std::strcmp(tags, "WAVETABLE") == 0);
        mbrowse::tag_line(int(MachineId::Midi), tags, sizeof tags);
        UCHECK(std::strcmp(tags, "MIDI") == 0);

        // Many machines (up to kMaxMachines): every one is in ALL, in its category.
        static MachineCatalog big;
        machine_catalog(big);
        big.generation = 9;
        for (int m = kMachineCount; m < kMaxMachines; ++m) {
            std::snprintf(big.entries[m].name, kMachineNameLen, "M%d", m);
            big.entries[m].category = uint8_t(m % kMachineCategories);
        }
        big.entries[kMaxMachines - 1].category = 200;   // a category this UI does not know
        big.count = kMaxMachines;
        set_machine_catalog(&big);
        UCHECK(mbrowse::machines_in(mbrowse::kAll, rows, kMaxMachines) == kMaxMachines);
        UCHECK(rows[kMaxMachines - 1] == kMaxMachines - 1);   // the unknown category last
        UCHECK(mbrowse::category_size(int(MachineCategory::Texture)) > 0);
        UCHECK(mbrowse::machines_in(mbrowse::kAll, rows, 5) == 5);   // held to the array

        // No catalogue: the compiled table, the same categories as the registry's.
        set_machine_catalog(nullptr);
        UCHECK(mbrowse::category_size(mbrowse::kAll) == kMachineCount);
        for (int m = 0; m < kMachineCount; ++m)
            UCHECK(machine_category(m) == int(machine_desc(MachineId(m)).category));
        for (int c = 0; c < kMachineCategories; ++c)
            UCHECK(std::strcmp(category_label(c), machine_category_name(MachineCategory(c))) == 0);
        UCHECK(mbrowse::takes_samples(int(MachineId::Sampler)));
        mbrowse::tag_line(0, tags, sizeof tags);
        UCHECK(tags[0] == 0);
    }

    // ---------------------------------------------------------------- the folder and the zones
    {
        EngineView& ev = view();
        UCHECK(mbrowse::list_read(ev) && mbrowse::sample_count(ev) == 5 && mbrowse::dir_count(ev) == 2);
        UCHECK(mbrowse::is_dir(ev, 1) && !mbrowse::is_dir(ev, 2) && !mbrowse::is_dir(ev, 9));
        char crumb[128];
        mbrowse::crumb_text(ev.sample_dir, crumb, sizeof crumb, 80);
        UCHECK(std::strcmp(crumb, "SAMPLES / DRUMS / 808 KIT") == 0);
        mbrowse::crumb_text(ev.sample_dir, crumb, sizeof crumb, 16);   // cut from the left, whole names
        UCHECK(std::strcmp(crumb, "\xE2\x80\xA6 / 808 KIT") == 0);
        mbrowse::crumb_text("", crumb, sizeof crumb, 80);
        UCHECK(std::strcmp(crumb, "SAMPLES") == 0);
        UCHECK(mbrowse::depth("") == 0 && mbrowse::depth("DRUMS") == 1 && mbrowse::depth("DRUMS/808 KIT") == 2);
        ev.sample_gen = 0;
        UCHECK(!mbrowse::list_read(ev));
        ev.sample_gen = 7;
        ev.version = 24;   // an engine before SAMPLER's view: nothing
        UCHECK(mbrowse::sample_count(ev) == 0 && mbrowse::zones(ev, 4) == 0);
        ev.version = kViewVersion;

        // Zones: only for the track the view describes.
        UCHECK(mbrowse::zones(ev, 4) == 2 && mbrowse::zones(ev, 3) == 0);
        UCHECK(!mbrowse::zone_missing(ev, 0) && mbrowse::zone_missing(ev, 1) && mbrowse::missing_count(ev, 4) == 1);
        UCHECK(mbrowse::zone_of(ev, 4, "808 KICK C1.wav") == 0 && mbrowse::zone_of(ev, 4, "808 CLAP D#1.wav") == -1);
        char t[32];
        mbrowse::key_range(0, 127, t, sizeof t);
        UCHECK(std::strcmp(t, "ALL KEYS") == 0);
        mbrowse::key_range(36, 36, t, sizeof t);
        UCHECK(std::strcmp(t, "C1") == 0);   // KERN prints MIDI 60 as C3
        mbrowse::key_range(0, 36, t, sizeof t);
        UCHECK(std::strcmp(t, "C-2\xE2\x80\x93" "C1") == 0);
        mbrowse::vel_range(1, 127, t, sizeof t);
        UCHECK(std::strcmp(t, "ALL VEL") == 0);
        mbrowse::vel_range(1, 79, t, sizeof t);
        UCHECK(std::strcmp(t, "V 1\xE2\x80\x93" "79") == 0);
        mbrowse::root_text(255, t, sizeof t);
        UCHECK(std::strcmp(t, "FILE ROOT") == 0);
        mbrowse::root_text(60, t, sizeof t);
        UCHECK(std::strcmp(t, "ROOT C3") == 0);
        UCHECK(mbrowse::zone_target_ok(ev, 4, 0) && mbrowse::zone_target_ok(ev, 4, 2) && !mbrowse::zone_target_ok(ev, 4, 3));
        ev.sample_nzones = kSampleViewZones;   // full: no zone to add
        UCHECK(mbrowse::zone_target_ok(ev, 4, 15) && !mbrowse::zone_target_ok(ev, 4, 16));
        ev.sample_nzones = 2;
    }

    // ---------------------------------------------------------------- the pick, the actions
    {
        EngineView& ev = view();
        mbrowse::Pick pick;
        UCHECK(pick.resolve(ev) == -1);
        pick.set(ev, 3);
        UCHECK(pick.resolve(ev) == 3);
        // The list read again with a file before it: the pick follows its name.
        entry(ev, 3, "808 HAT F#1.wav", false);
        entry(ev, 4, "808 KICK C1.wav", false);
        entry(ev, 5, "808 SNARE D1.wav", false);
        ev.sample_count = 6;
        ev.sample_gen = 8;
        UCHECK(pick.resolve(ev) == 4);
        // Another folder without it: the pick goes.
        ev.sample_gen = 9;
        entry(ev, 4, "OTHER.wav", false);
        UCHECK(pick.resolve(ev) == -1 && pick.index == -1);
        pick.set(ev, 99);
        UCHECK(pick.resolve(ev) == -1);

        EngineView& v = view();
        mbrowse::SCtx cx;
        cx.sampler = true;
        UCHECK(!mbrowse::s_enabled(v, 4, cx, SAct::Track) && std::strcmp(mbrowse::s_why_not(v, 4, cx, SAct::Track), "PICK A FILE") == 0);
        UCHECK(mbrowse::s_enabled(v, 4, cx, SAct::Clear));
        cx.entry = 3;   // a file
        UCHECK(mbrowse::s_enabled(v, 4, cx, SAct::Track) && !mbrowse::s_enabled(v, 4, cx, SAct::Zone));
        UCHECK(std::strcmp(mbrowse::s_why_not(v, 4, cx, SAct::Zone), "PICK A ZONE") == 0);
        cx.zone = 2;    // the zone that adds one
        UCHECK(mbrowse::s_enabled(v, 4, cx, SAct::Zone));
        v.sample[3].flags = kSampleEntryKit | kSampleEntryReadOnly;
        v.tracks[4].machine = uint8_t(MachineId::Sampler);
        Command kit_cmd{};
        UCHECK(!mbrowse::tap_audition(v, 3, kit_cmd));
        UCHECK(mbrowse::s_enabled(v, 4, cx, SAct::Track) && !mbrowse::s_enabled(v, 4, cx, SAct::Zone));
        v.tracks[4].machine = uint8_t(MachineId::Rack);
        UCHECK(!mbrowse::s_enabled(v, 4, cx, SAct::Track));
        v.sample[3].flags = 0;
        cx.entry = 1;   // a folder: the track's zones only
        UCHECK(mbrowse::s_enabled(v, 4, cx, SAct::Track) && !mbrowse::s_enabled(v, 4, cx, SAct::Zone));
        UCHECK(std::strcmp(mbrowse::s_why_not(v, 4, cx, SAct::Zone), "A FOLDER: ASSIGN TO TRACK") == 0);
        v.sample_busy = 1;   // loading: nothing until it lands
        UCHECK(!mbrowse::s_enabled(v, 4, cx, SAct::Track) && std::strcmp(mbrowse::s_why_not(v, 4, cx, SAct::Track), "LOADING SAMPLES") == 0);
        v.sample_busy = 0;
        cx.sampler = false;
        UCHECK(!mbrowse::s_enabled(v, 4, cx, SAct::Clear) && std::strcmp(mbrowse::s_why_not(v, 4, cx, SAct::Clear), "NOT A SAMPLER TRACK") == 0);
        cx.sampler = true;
        v.sample_nzones = 0;
        UCHECK(!mbrowse::s_enabled(v, 4, cx, SAct::Clear) && std::strcmp(mbrowse::s_why_not(v, 4, cx, SAct::Clear), "NO ZONES") == 0);
        v.sample_nzones = 2;

        // The commands: SampleAssign (param the entry, a the zone or -1, b the list's generation).
        const Command a = mbrowse::assign_cmd(v, 4, 3, -1);
        UCHECK(a.type == Cmd::SampleAssign && a.track == 4 && a.param == 3 && a.a == -1 && a.b == 7);
        const Command z = mbrowse::assign_cmd(v, 4, 3, 1);
        UCHECK(z.a == 1 && z.param == 3);
        const Command o = mbrowse::browse_cmd(v, 1, 0);
        UCHECK(o.type == Cmd::SampleBrowse && o.a == 1 && o.param == 0 && o.b == 7);
        UCHECK(mbrowse::browse_cmd(v, 2).a == 2 && mbrowse::browse_cmd(v, 3).a == 3);

        // CLEAR: the first tap arms, the second clears; the window runs out; another track disarms.
        mbrowse::ClearArm arm;
        UCHECK(!arm.tap(v, 4, 10.0) && arm.armed(v, 4, 10.5) && !arm.armed(v, 3, 10.5));
        UCHECK(arm.tap(v, 4, 11.0) && !arm.armed(v, 4, 11.0));
        UCHECK(!arm.tap(v, 4, 20.0) && !arm.armed(v, 4, 20.0 + kDelArmS + 0.1));
        UCHECK(!arm.tap(v, 4, 30.0) && arm.left(30.0) > 0.99f && arm.left(30.0 + kDelArmS) < 0.01f);
        v.sample_nzones = 0;   // the zones went (an assign, UNDO): nothing armed
        UCHECK(!arm.armed(v, 4, 30.1) && !arm.tap(v, 4, 30.2));
    }
    // ---------------------------------------------------------------- the audition (v31)
    {
        EngineView& v = view();
        Command c{};
        // A tap on a file plays it (a = 1, param the entry, b the list's generation).
        UCHECK(mbrowse::tap_audition(v, 3, c) && c.type == Cmd::SampleAudition && c.a == 1 && c.param == 3 && c.b == 7);
        // A folder, a row past the list: nothing.
        UCHECK(!mbrowse::tap_audition(v, 0, c) && !mbrowse::tap_audition(v, 9, c) && !mbrowse::tap_audition(v, -1, c));
        UCHECK(mbrowse::audition_of(v, 3) == mbrowse::Aud::Off && !mbrowse::auditioning(v));
        // Loading, then sounding: the row says so; a second tap on it stops (a = 0), on another
        // file plays that one from the start.
        v.sample_audition = 1;
        v.sample_audition_entry = 3;
        UCHECK(mbrowse::audition_of(v, 3) == mbrowse::Aud::Loading && mbrowse::audition_of(v, 4) == mbrowse::Aud::Off);
        UCHECK(mbrowse::tap_audition(v, 3, c) && c.a == 0);
        v.sample_audition = 2;
        UCHECK(mbrowse::audition_of(v, 3) == mbrowse::Aud::Sounding && mbrowse::auditioning(v));
        UCHECK(mbrowse::tap_audition(v, 3, c) && c.type == Cmd::SampleAudition && c.a == 0);
        UCHECK(mbrowse::tap_audition(v, 4, c) && c.a == 1 && c.param == 4);
        // Leaving the level (the sheet closes, PRESETS, another folder) stops what sounds, once.
        UCHECK(mbrowse::left_level(true, false) && !mbrowse::left_level(true, true) && !mbrowse::left_level(false, false));
        UCHECK(mbrowse::stop_on_leave(v, c) && c.type == Cmd::SampleAudition && c.a == 0);
        // Played out (the engine's state 0): a tap plays it again, leaving sends nothing.
        v.sample_audition = 0;
        v.sample_audition_entry = -1;
        UCHECK(mbrowse::tap_audition(v, 3, c) && c.a == 1 && !mbrowse::stop_on_leave(v, c));
        // Where it is heard: CLICK OUT's place (3/4: the cue; a device without 3/4 plays it as MAIN).
        v.click_out = kClickOut34;
        UCHECK(std::strcmp(mbrowse::heard_on(v), "CUE 3/4") == 0);
        v.click_out_main = 1;
        UCHECK(std::strcmp(mbrowse::heard_on(v), "MAIN") == 0);
        v.click_out_main = 0;
        v.click_out = kClickOutMain;
        UCHECK(std::strcmp(mbrowse::heard_on(v), "MAIN") == 0);
        v.click_out = kClickOutBoth;
        UCHECK(std::strcmp(mbrowse::heard_on(v), "MAIN") == 0);
        // An engine before v31: a tap only picks; nothing to stop, nothing said.
        v.version = 30;
        v.sample_audition = 2;
        v.sample_audition_entry = 3;
        UCHECK(!mbrowse::tap_audition(v, 3, c) && !mbrowse::stop_on_leave(v, c) && mbrowse::heard_on(v) == nullptr);
        UCHECK(mbrowse::audition_of(v, 3) == mbrowse::Aud::Off);
    }
    // ---------------------------------------------------------------- v33: FAV, RECENT, SEARCH, stars, LOOP
    {
        static MachineCatalog cat;
        machine_catalog(cat);
        set_machine_catalog(&cat);
        // The tab row: FAV, RECENT, ALL, the categories, SEARCH; cells and tabs round-trip.
        UCHECK(mbrowse::tab_of_cell(0) == mbrowse::kFav && mbrowse::tab_of_cell(1) == mbrowse::kRecent);
        UCHECK(mbrowse::tab_of_cell(2) == mbrowse::kAll && mbrowse::tab_of_cell(3) == 0);
        UCHECK(mbrowse::tab_of_cell(mbrowse::kTabCells - 1) == mbrowse::kSearch);
        for (int c = 0; c < mbrowse::kTabCells; ++c) UCHECK(mbrowse::cell_of_tab(mbrowse::tab_of_cell(c)) == c);
        UCHECK(std::strcmp(mbrowse::tab_label(mbrowse::kFav), "FAV") == 0 && std::strcmp(mbrowse::tab_label(mbrowse::kSearch), "SEARCH") == 0);

        // The engine's lists (v33): stars, starred presets, recent, full pools; nothing before v33.
        static EngineView ev;
        std::memset(&ev, 0, sizeof ev);
        ev.version = kViewVersion;
        std::memset(ev.machine_recent, 255, sizeof ev.machine_recent);
        ev.machine_recent[0] = uint8_t(MachineId::Loop);
        ev.machine_recent[1] = uint8_t(MachineId::Kick);
        ev.machine_recent[2] = 250;   // a machine this catalogue lacks: skipped
        ev.machine_fav = 1ull << int(MachineId::Va);
        ev.machine_fav_presets = 1ull << int(MachineId::Snare);
        ev.machine_full = 1ull << int(MachineId::PolyWerk);
        mbrowse::Lists l = mbrowse::lists_of(ev);
        uint8_t rows[kMaxMachines];
        UCHECK(mbrowse::machines_in(mbrowse::kRecent, l, rows, kMaxMachines) == 2);
        UCHECK(rows[0] == uint8_t(MachineId::Loop) && rows[1] == uint8_t(MachineId::Kick));   // newest first
        UCHECK(mbrowse::machines_in(mbrowse::kFav, l, rows, kMaxMachines) == 2);   // catalogue order
        UCHECK(rows[0] == uint8_t(MachineId::Snare) && rows[1] == uint8_t(MachineId::Va));
        UCHECK(mbrowse::starred(l, int(MachineId::Va)) && !mbrowse::starred(l, int(MachineId::Snare)));
        UCHECK(mbrowse::pool_full(l, int(MachineId::PolyWerk)) && !mbrowse::pool_full(l, 70));
        UCHECK(mbrowse::category_size(mbrowse::kAll, l) == kMachineCount);
        UCHECK(mbrowse::category_size(int(MachineCategory::Drum), l) == 4);
        ev.version = 32;
        const mbrowse::Lists old = mbrowse::lists_of(ev);
        UCHECK(mbrowse::category_size(mbrowse::kFav, old) == 0 && mbrowse::category_size(mbrowse::kRecent, old) == 0);
        UCHECK(!mbrowse::has_browse_machine(ev));
        ev.version = kViewVersion;
        UCHECK(mbrowse::has_browse_machine(ev));
        // A machine change keeps FAV / RECENT while the machine is in it, else its own category.
        UCHECK(mbrowse::follow_tab(mbrowse::kRecent, int(MachineId::Kick), l) == mbrowse::kRecent);
        UCHECK(mbrowse::follow_tab(mbrowse::kFav, int(MachineId::Kick), l) == int(MachineCategory::Drum));
        const uint8_t shown[2] = {uint8_t(MachineId::Loop), uint8_t(MachineId::Sampler)};
        UCHECK(mbrowse::follow_tab(mbrowse::kSearch, int(MachineId::Sampler), l, shown, 2) == mbrowse::kSearch);
        UCHECK(mbrowse::follow_tab(mbrowse::kSearch, int(MachineId::Hat), l, shown, 2) == int(MachineCategory::Drum));
        UCHECK(mbrowse::follow_tab(int(MachineCategory::Drum), int(MachineId::Loop), l) == int(MachineCategory::Sample));

        // Stars: the commands, and the list's flag.
        const Command sm = mbrowse::star_machine_cmd(int(MachineId::Loop));
        UCHECK(sm.type == Cmd::FavMachine && sm.a == int(MachineId::Loop));
        ev.preset_gen = 12;
        const Command sp = mbrowse::star_preset_cmd(ev, 3, 5);
        UCHECK(sp.type == Cmd::FavPreset && sp.track == 3 && sp.a == 5 && sp.b == 12);
        ev.preset[5].flags = kPresetEntryFav;
        UCHECK(mbrowse::preset_starred(ev, 5) && !mbrowse::preset_starred(ev, 4) && !mbrowse::preset_starred(ev, -1));

        // Search: machine names, categories and tags, then every factory preset in the index, then
        // the listed machine's user presets; case does not matter.
        static PresetIndex idx;
        std::memset(&idx, 0, sizeof idx);
        auto add = [&](const char* name, const char* catname, MachineId m, int i) {
            PresetIndexEntry& e = idx.e[idx.count++];
            std::snprintf(e.name, kIndexNameLen, "%s", name);
            std::snprintf(e.category, kIndexCatLen, "%s", catname);
            e.machine = uint8_t(m);
            e.index = uint16_t(i);
        };
        add("DEEP 909", "KICK", MachineId::Kick, 0);
        add("DUB LOOP", "BREAK", MachineId::Loop, 2);
        add("GLASS PAD", "PAD", MachineId::VaPoly, 7);
        idx.generation = 1;
        UCHECK(mbrowse::contains("Glass Pad", 18, "pad") && !mbrowse::contains("GLASS", 18, "") && !mbrowse::contains("GL", 2, "GLA"));
        mbrowse::Hit hits[mbrowse::kHitsMax];
        set_preset_index(nullptr);
        UCHECK(mbrowse::search("loop", ev, hits, mbrowse::kHitsMax) == 1 && hits[0].kind == mbrowse::HitKind::Machine);
        set_preset_index(&idx);
        int n = mbrowse::search("loop", ev, hits, mbrowse::kHitsMax);
        UCHECK(n == 2 && hits[0].machine == uint8_t(MachineId::Loop) && hits[1].kind == mbrowse::HitKind::Factory);
        Command c{};
        UCHECK(mbrowse::hit_cmd(hits[0], ev, 6, c) && c.type == Cmd::BrowseMachine && c.track == 6 && c.a == int(MachineId::Loop) && c.b == 0);
        UCHECK(mbrowse::hit_cmd(hits[1], ev, 6, c) && c.type == Cmd::BrowseMachine && c.b == 3);   // factory 2, +1
        UCHECK(std::strcmp(mbrowse::hit_name(hits[1], ev), "DUB LOOP") == 0 && std::strcmp(mbrowse::hit_category(hits[1]), "BREAK") == 0);
        UCHECK(std::strcmp(mbrowse::hit_name(hits[0], ev), machine_label(int(MachineId::Loop))) == 0);
        n = mbrowse::search("Pad", ev, hits, mbrowse::kHitsMax);
        UCHECK(n == 1 && hits[0].machine == uint8_t(MachineId::VaPoly) && mbrowse::hit_presets(hits, n) == 1);
        n = mbrowse::search("wavetable", ev, hits, mbrowse::kHitsMax);   // a tag
        {
            bool pw = false, all_tagged = n >= 1;
            for (int i = 0; i < n; ++i) {
                pw = pw || hits[i].machine == uint8_t(MachineId::PolyWerk);
                all_tagged = all_tagged && (machine_tags(hits[i].machine) & kTagWavetable) != 0;
            }
            UCHECK(pw && all_tagged);
        }
        n = mbrowse::search("drum", ev, hits, mbrowse::kHitsMax);       // a category: its machines
        UCHECK(n == 5 && mbrowse::hit_presets(hits, n) == 0);   // the four drums and DRUM RACK (its name says drum too)
        UCHECK(mbrowse::search("", ev, hits, mbrowse::kHitsMax) == 0 && mbrowse::search("zzzz", ev, hits, mbrowse::kHitsMax) == 0);
        // The listed machine's user presets come too, and load by list index and generation.
        ev.preset_machine = uint8_t(MachineId::Kick);
        ev.preset_factory = 1;
        ev.preset_count = 2;
        std::snprintf(ev.preset[0].name, kPresetNameLen, "%s", "DEEP 909");
        std::snprintf(ev.preset[1].name, kPresetNameLen, "%s", "MY 909");
        n = mbrowse::search("909", ev, hits, mbrowse::kHitsMax);
        UCHECK(n == 2 && hits[0].kind == mbrowse::HitKind::Factory && hits[1].kind == mbrowse::HitKind::User);
        UCHECK(mbrowse::hit_cmd(hits[1], ev, 0, c) && c.type == Cmd::PresetLoad && c.a == 1 && c.b == 12);
        UCHECK(std::strcmp(mbrowse::hit_category(hits[1]), "USER") == 0);
        ev.preset_machine = uint8_t(MachineId::Snare);   // the list moved on: no stale load
        UCHECK(!mbrowse::hit_cmd(hits[1], ev, 0, c));
        // The column: one row per machine, in hit order.
        const mbrowse::Hit many[4] = {{2, mbrowse::HitKind::Machine, -1}, {2, mbrowse::HitKind::Factory, 0},
                                      {5, mbrowse::HitKind::Factory, 1}, {5, mbrowse::HitKind::Factory, 2}};
        UCHECK(mbrowse::hit_machines(many, 4, rows, kMaxMachines) == 2 && rows[0] == 2 && rows[1] == 5);
        set_preset_index(nullptr);

        // LOOP (17): a sample machine that plays one file: SAMPLES level, files to the track only.
        UCHECK(mbrowse::takes_samples(int(MachineId::Loop)) && mbrowse::one_sample(int(MachineId::Loop)));
        UCHECK(!mbrowse::one_sample(int(MachineId::Sampler)));
        UCHECK(mbrowse::open_view(int(MachineId::Loop), -1) == View::Samples);
        EngineView& v = view();
        mbrowse::SCtx cx;
        cx.sampler = cx.one = true;
        cx.entry = 3;
        cx.zone = 2;
        UCHECK(mbrowse::s_enabled(v, 4, cx, SAct::Track) && !mbrowse::s_enabled(v, 4, cx, SAct::Zone));
        UCHECK(std::strcmp(mbrowse::s_why_not(v, 4, cx, SAct::Zone), "ONE FILE: ASSIGN TO TRACK") == 0);
        cx.entry = 1;   // a folder
        UCHECK(!mbrowse::s_enabled(v, 4, cx, SAct::Track) && std::strcmp(mbrowse::s_why_not(v, 4, cx, SAct::Track), "A FOLDER: PLAYS ONE FILE") == 0);
        set_machine_catalog(nullptr);
        UCHECK(mbrowse::one_sample(int(MachineId::Loop)) && mbrowse::one_sample(int(MachineId::Grain)) && !mbrowse::one_sample(int(MachineId::Sampler)));   // compiled table
    }
    // A real panel-theme tap picks the kit silently. TRACK replaces the instrument in one request.
    {
        Theme panel = theme_defaults();
        panel.look_panel = 1.f;
        theme_apply(panel);
        static ShmLayout shm{};
        Link link;
        link.attach_local(&shm);
        Gfx gfx;
        App app(gfx, link, false);
        Widget root;
        root.rect = {0, 0, th::W, th::H};
        Widget* sheet = make_preset_sheet(root);
        Model& m = app.model();
        m.engine = true;
        EngineView& v = m.ev;
        v.version = kViewVersion;
        v.track_count = 1;
        v.tracks[0].machine = uint8_t(MachineId::Sampler);
        v.preset_browsing = 1;
        v.sample_count = 1;
        v.sample_gen = 24;
        entry(v, 0, "Test.xpm", false);
        v.sample[0].flags = kSampleEntryKit | kSampleEntryReadOnly;
        bool alive = false;
        Frame f{gfx, nullptr, m, app.actions(), 5., .016f, &alive};
        mbrowse::open_request() = 1;
        for (int i = 0; i < 30; i++) sheet->update(f);
        PointerRouter touch;
        auto tap = [&](float x, float y) {
            touch.down(f, &root, 1, x, y);
            touch.up(f, 1, x, y);
            sheet->update(f);
        };
        Command c{};
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse);
        const float y = th::kMainY + T.psh_title_h;
        tap(T.brw_mach_w + T.brw_files_w * .5f, y + T.brw_tab_h + T.brw_view_h + T.brw_crumb_h + T.brw_file_h * .5f);
        UCHECK(!shm.ui_to_engine.pop(c));
        tap(th::W - T.psh_act_w * .5f, y + 2 * T.psh_head_h + 2.5f * T.psh_act_h);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleAssign && c.a == -1 && c.param == 0 && c.b == 24);
        // The third sample tab opens a dedicated paged program browser.
        tap(T.brw_mach_w + (th::W - T.brw_mach_w - T.psh_act_w) * .83f, y + T.brw_tab_h + T.brw_view_h * .5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 4);
        const auto xp = [&](float col, float row) {
            tap(th::W * col / 10, y + (th::kMainH - T.psh_title_h) * row / 8);
        };
        v.xp_filter = 4;
        v.xp_total = 1;
        sheet->update(f);
        xp(1, 1.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpHear && c.a == 0 && c.b == 24);
        v.xpm_preview = 1;
        v.xp_preview_row = 1;
        f.now += .5;
        sheet->update(f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpKeep);
        xp(5, 7.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpGroove);
        xp(7, 4.5f);  // audition selector
        xp(2, 2.5f);  // HOUSE
        xp(5, 7.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpGroove && c.step == 1);
        v.playing = 1;
        xp(9, 7.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleAssign && c.step == 1 && c.param == 0);
        v.xp_pending = 1;
        xp(9, 7.5f);
        UCHECK(!shm.ui_to_engine.pop(c));
        v.xp_pending = v.playing = 0;
        v.xpm_preview = 0;
        xp(5.7f, 1.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 9 && c.param == 0);
        xp(9, 7.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleAssign && c.a == -1 && c.param == 0 && c.b == 24);
        xp(9.4f,1.5f); // SIZE queries storage without a preview.
        xp(2,1.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type==Cmd::SampleBrowse && c.a==13 && c.param==0);
        UCHECK(!shm.ui_to_engine.pop(c));
        xp(9.4f,1.5f);
        xp(2.4f, .5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 5);
        v.xp_filter = 5;
        ++v.sample_gen;
        v.xpm_drum = v.xpm_kind = 1;
        v.xpm_note = 42;
        sheet->update(f);
        xp(7, 2.5f);  // search
        xp(.5f, 3.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 11 && c.param == 'Q');
        xp(9.5f, 6.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.a == 11 && c.param == 8);
        xp(9, 7.5f);  // done
        v.sample_pack_count = 2;
        xp(9.7f, 3.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 12 && c.param == 1);
        xp(7, 5.5f);  // edit
        xp(2.95f, 1.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpPad && c.a == 42 && c.step == 0 && c.b == 1);
        xp(2.95f, 3.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpShape && c.step == 0 && c.a == 42 && c.b == 1);
        touch.down(f, &root, 1, th::W*.295f, y+(th::kMainH-T.psh_title_h)*3.5f/8);
        v.xpm_note = 43;
        sheet->update(f);
        touch.up(f, 1, th::W*.295f, y+(th::kMainH-T.psh_title_h)*3.5f/8);
        UCHECK(!shm.ui_to_engine.pop(c));
        xp(9, .5f);
        v.xpm_drum = 0;
        v.xpm_kind = 2;
        xp(7, 5.5f);
        xp(4.7f, 1.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpShape && c.step == 0 && c.a == 128);
        const float field_y = y + (th::kMainH - T.psh_title_h) * 1.5f / 8;
        touch.down(f, &root, 1, th::W * .25f, field_y);
        touch.move(f, 1, th::W * .45f, field_y);
        touch.up(f, 1, th::W * .45f, field_y);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpShape && c.step == 0 && c.a == 128 && c.b == 64);
        xp(5, 6.5f); // performance
        xp(4.7f, 3.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpPerformance && c.step == 4 && c.a == 128 && c.b == 1);
        xp(9, .5f);
        xp(9, 5.5f);  // user kits
        xp(1.9f, 1.5f);  // slot 2
        xp(8, 7.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpSave && c.a == 2);
        v.xp_slots = 2;
        xp(8, 7.5f);
        UCHECK(!shm.ui_to_engine.pop(c));  // existing slot requires confirmation
        f.now += 5;
        sheet->update(f);
        xp(8, 7.5f);
        UCHECK(!shm.ui_to_engine.pop(c));  // expired confirmation
        xp(8, 7.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpSave && c.a == 2);
        v.playing = 1;
        xp(2, 7.5f);
        UCHECK(!shm.ui_to_engine.pop(c));
        v.playing = 0;
        xp(2, 7.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpLoad && c.a == 2);
        xp(9, .5f);
        v.xpm_drum = v.xpm_kind = 1;
        v.xpm_note = 42;
        xp(4.0f, .5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 6);
        v.xp_filter = 6;
        ++v.sample_gen;
        entry(v, 0, "USB/Test/Expansions/Pack/Hit.wav", false);
        v.sample[0].flags = kSampleEntryReadOnly;
        sheet->update(f);
        xp(1, 1.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpHear && c.step == 1);
        xp(8, 6.5f);  // open replacement controls
        const float vel_y = y+(th::kMainH-T.psh_title_h)*5.5f/8;
        touch.down(f, &root, 1, th::W*.15f, vel_y);
        touch.move(f, 1, th::W*.5f, vel_y);
        touch.up(f, 1, th::W*.5f, vel_y);
        xp(9.8f, 5.5f);
        xp(8, 6.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpSwap && c.step == 42 && c.a == 0 && c.f == 65);
        v.sample_count = 8;
        v.xp_total = 8;
        xp(3.5f, 7.5f);
        xp(1, 1.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpHear && c.a == 6);
        m.sv.xp_wheel_gen = v.sample_gen;
        v.xpm_preview = 1;
        v.xp_preview_row = 7; // hearing row 6, moving to row 7 (zero-based)
        v.playing = 1;
        sheet->update(f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpKeep);
        ++m.sv.xp_turn;
        sheet->update(f);
        UCHECK(!shm.ui_to_engine.pop(c)); // silent scroll
        xp(9, 7.5f);
        UCHECK(!shm.ui_to_engine.pop(c)); // cannot assign over another preview
        ++m.sv.xp_push;
        sheet->update(f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpHear && c.a == 7);
        v.xp_preview_row = 8;
        xp(9, 7.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleAssign && c.step == 1 && c.param == 7);
        v.xpm_preview = 0;
        v.xp_preview_row = 0;
        v.playing = 0;
        ++m.sv.xp_push;
        --m.sv.xp_turn;
        sheet->update(f);   // push coalesced with movement can only audition
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpHear && c.a == 6);
        UCHECK(!shm.ui_to_engine.pop(c));
        ++m.sv.xp_push;
        --m.sv.xp_wheel_gen;
        sheet->update(f);
        UCHECK(!shm.ui_to_engine.pop(c));
        touch.down(f, &root, 1, th::W*.9f, y+(th::kMainH-T.psh_title_h)*7.5f/8);
        ++v.sample_gen;
        sheet->update(f);
        touch.up(f, 1, th::W*.9f, y+(th::kMainH-T.psh_title_h)*7.5f/8);
        UCHECK(!shm.ui_to_engine.pop(c));
        v.xp_total = 256;
        xp(3.5f, 7.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 6 && c.param == 1);
        v.xp_page = 1;
        ++v.sample_gen;
        sheet->update(f);
        xp(8.5f, .5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpCancel);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 10);
        v.xp_page = 0;
        ++v.sample_gen;
        sheet->update(f);
        xp(1,1.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpHear && c.a == 0);
        xp(9.5f, .5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpCancel);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 3);

        // Jog scrolls silently. Push acts like a tap, including across a storage page.
        const auto open_expansions = [&] {
            tap(T.brw_mach_w + (th::W - T.brw_mach_w - T.psh_act_w) * .83f, y + T.brw_tab_h + T.brw_view_h * .5f);
        };
        v.xp_filter = 0;
        sheet->update(f);
        open_expansions();
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 4);
        v.xp_filter = 4;
        v.xp_total = 258;
        v.sample_count = kSampleListMax;
        for (int i = 0; i < kSampleListMax; ++i) {
            std::snprintf(v.sample[i].name, sizeof v.sample[i].name, "Kit%d.xpm", i);
            v.sample[i].flags = kSampleEntryKit;
        }
        ++v.sample_gen;
        m.sv.xp_wheel_gen = v.sample_gen;
        m.sv.xp_turn += 9;
        sheet->update(f);
        UCHECK(!shm.ui_to_engine.pop(c));
        ++m.sv.xp_push;
        sheet->update(f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::Expansion && c.param == kXpHear && c.a == 9);
        xp(1, 1.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpHear && c.a == 4);
        m.sv.xp_turn += 125;
        sheet->update(f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.param == 1);
        m.sv.xp_turn += 8;
        ++m.sv.xp_push;
        sheet->update(f);
        UCHECK(!shm.ui_to_engine.pop(c));
        v.xp_page = 1;
        ++v.sample_gen;
        sheet->update(f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpHear && c.a == 9 && c.b == int(v.sample_gen));
        m.sv.xp_wheel_gen = v.sample_gen;
        --m.sv.xp_turn;
        sheet->update(f);
        xp(9, 7.5f);  // moving off the preview disables assignment
        UCHECK(!shm.ui_to_engine.pop(c));
        xp(7, 2.5f);
        ++m.sv.xp_push;
        sheet->update(f);
        xp(9, 7.5f);  // exit search, no deferred selection
        UCHECK(!shm.ui_to_engine.pop(c));

        const float row_h = (th::kMainH - T.psh_title_h) / 8;
        const auto swipe = [&](float from, float to, double elapsed) {
            touch.down(f, &root, 1, th::W*.2f, y + from * row_h);
            f.now += elapsed;
            touch.move(f, 1, th::W*.2f, y + to * row_h);
            touch.up(f, 1, th::W*.2f, y + to * row_h);
            sheet->update(f);
        };
        swipe(6.5f, 2.5f, .08);
        UCHECK(!shm.ui_to_engine.pop(c));
        xp(1, 1.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpHear && c.a == 36);
        swipe(1.5f, 3.5f, .8);
        xp(1, 1.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpHear && c.a == 34);
        // The range slider requests only its final destination, including a short final page.
        const float bar_y = y + row_h * 7.5f;
        touch.down(f, &root, 1, th::W*.2f, bar_y);
        touch.move(f, 1, th::W*.1f, bar_y);
        touch.move(f, 1, th::W*.32f, bar_y);
        UCHECK(!shm.ui_to_engine.pop(c));
        touch.up(f, 1, th::W*.32f, bar_y);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.param == 2);
        v.xp_page = 2;
        v.sample_count = 2;
        ++v.sample_gen;
        sheet->update(f);
        m.sv.xp_wheel_gen = v.sample_gen;
        m.sv.xp_turn += 8;
        ++m.sv.xp_push;
        sheet->update(f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpHear && c.a == 1);
        m.sv.xp_turn -= 2;
        sheet->update(f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.param == 1);
        v.xp_page = 1;
        v.sample_count = kSampleListMax;
        ++v.sample_gen;
        sheet->update(f);
        xp(1, 6.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpHear && c.a == 127);
        swipe(6.5f, 2.5f, .08);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.param == 2);
        v.xp_page = 2;
        v.sample_count = 2;
        ++v.sample_gen;
        sheet->update(f);
        swipe(4.5f, 6.5f, .8);  // empty area below the two results
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.param == 1);
        v.xp_page = 1;
        v.sample_count = kSampleListMax;
        ++v.sample_gen;
        sheet->update(f);
        xp(9.5f, .5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.param == kXpCancel);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 3);

        // Rack opens straight on WAVs. Selecting never assigns until a pad is chosen.
        v.tracks[0].machine = uint8_t(MachineId::Rack);
        v.xp_page = v.xp_filter = v.xpm_drum = v.xpm_kind = 0;
        sheet->update(f);
        open_expansions();
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 6);
        v.xp_filter = 6;
        v.xp_total = v.sample_count = 1;
        entry(v, 0, "USB/Test/Expansions/Pack/Hit.wav", false);
        v.sample[0].flags = kSampleEntryReadOnly;
        ++v.sample_gen;
        m.sv.xp_wheel_gen = v.sample_gen;
        ++m.sv.xp_push;
        sheet->update(f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleAudition && c.a == 1 && c.param == 0);
        xp(9, 7.5f);
        UCHECK(!shm.ui_to_engine.pop(c));
        xp(9.75f, 5.5f);
        xp(9, 7.5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleAssign && c.a == 15 && c.param == 0 && c.step == 0);
        xp(9.5f, .5f);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleAudition && c.a == 0);
        UCHECK(shm.ui_to_engine.pop(c) && c.type == Cmd::SampleBrowse && c.a == 3);
    }
    return uitest_result("test_ui_browser");
}
