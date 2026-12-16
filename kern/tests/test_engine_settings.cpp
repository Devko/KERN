// SETTINGS (docs/concept/23-settings.md, core/settings.hpp): the table the panel, the OLEDs and the
// screen share; Cmd::Setting on the engine (the rig's INPUT, BUFFER, BRIGHTNESS, THEME, RESET) and
// what the view says about next-start rows; session.cfg keeps them; the system readings' parsers
// with the Force's own answers (probe 2026-12-13, S27, redacted).
#include <cstdlib>
#include <cstring>
#include <unistd.h>

#include "core/settings.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"
#include "platform/posix/sysinfo.hpp"
#include "platform/posix/update_state.hpp"

using namespace kern;
using namespace kern::test;

namespace {

// Every row has one place (section, Q-Link), a name the OLED holds, a default among its values.
void test_table() {
    bool seen[settings::kSections][8] = {};
    for (int i = 0; i < settings::kRows; ++i) {
        const settings::Row& r = settings::kTable[i];
        CHECK(r.id == i);
        CHECK(r.section < settings::kSections && r.q < 8);
        CHECK(!seen[r.section][r.q]);
        seen[r.section][r.q] = true;
        CHECK(std::strlen(r.name) <= 11 && r.help && r.help[0]);
        if (r.kind == settings::Kind::Choice) {
            CHECK(r.count >= 2 && r.def < r.count && r.values != nullptr);
            for (int v = 0; v < r.count; ++v) CHECK(r.values[v] && r.values[v][0]);
        }
        CHECK(settings::row_at(r.section, r.q) == &r);
    }
    // Rows fill Q1 .. Qn without gaps (Q-Link n = row n).
    for (int s = 0; s < settings::kSections; ++s) {
        const int n = settings::rows_in(s);
        CHECK(n >= 1 && n <= 8);
        for (int q = 0; q < 8; ++q) CHECK((settings::row_at(s, q) != nullptr) == (q < n));
    }
    CHECK(settings::row_at(settings::kSections, 0) == nullptr);
    // The rows that already had a command keep it (the same as SHIFT + TAP TEMPO's Q-Links).
    CHECK(settings::command(settings::kClickOut, 1).type == Cmd::ClickOut && settings::command(settings::kClickOut, 1).a == 1);
    CHECK(settings::command(settings::kMidiClock, 3).type == Cmd::MidiClockMode);
    CHECK(settings::command(settings::kStartIn, 1).type == Cmd::StartInClip);
    CHECK(settings::command(settings::kTempoGlide, 2).type == Cmd::TempoGlide);
    const Command b = settings::command(settings::kBuffer, 9);   // clamped to the last value
    CHECK(b.type == Cmd::Setting && b.a == settings::kBuffer && b.b == settings::kBuffers - 1);
    // A Q-Link stops at the ends, the push goes round.
    CHECK(settings::step(settings::kBrightness, 9, 1, false) == 9);
    CHECK(settings::step(settings::kBrightness, 9, 1, true) == 0);
    CHECK(settings::step(settings::kBrightness, 0, -3, false) == 0);
    CHECK(settings::step(settings::kNetStatus, 0, 1, true) == 0);   // a reading has no values
    // BUFFER: the three the M2 run measured; 64 x 2 is not offered.
    CHECK(settings::buffer_index(128, 3) == 0 && settings::buffer_index(128, 2) == 1 && settings::buffer_index(64, 3) == 2);
    CHECK(settings::buffer_index(64, 2) == -1);
    CHECK(settings::brightness_percent(0) == 10 && settings::brightness_percent(9) == 100);
    CHECK(settings::brightness_sysfs(4, 255) == 128);
    // PADS (WM9): LINEAR at MIN 1 is the strike as sent; SOFT lifts, HARD lowers; MIN VEL is the floor;
    // every curve keeps 127 at 127 and rises with the strike.
    for (int v = 1; v <= 127; ++v) CHECK(settings::pad_curve(v, settings::kPadCurveDefault, 0) == v);
    CHECK(settings::pad_curve(64, 0, 0) > 64 && settings::pad_curve(64, 1, 0) > 64);
    CHECK(settings::pad_curve(64, 3, 0) < 64 && settings::pad_curve(64, 4, 0) < settings::pad_curve(64, 3, 0));
    for (int c = 0; c < settings::kPadCurves; ++c)
        for (int f = 0; f < settings::kPadFloors; ++f) {
            CHECK(settings::pad_curve(127, c, f) == 127);
            CHECK(settings::pad_curve(1, c, f) == settings::kPadFloorVel[f]);
            for (int v = 2; v <= 127; ++v) CHECK(settings::pad_curve(v, c, f) >= settings::pad_curve(v - 1, c, f));
        }
    CHECK(settings::pad_curve(0, 9, 9) == 1 && settings::pad_curve(300, 2, 0) == 127);   // clamped, defaults
    const Command pc = settings::command(settings::kPadCurve, 4);
    CHECK(pc.type == Cmd::Setting && pc.a == settings::kPadCurve && pc.b == 4);
    // PAD TEST's readings from a ring of hits.
    PadHit hits[settings::kPadHits] = {};
    char s[32], foot[32];
    settings::pad_text(hits, 0, settings::kPadRange, s, sizeof s, foot, sizeof foot);
    CHECK(std::strcmp(s, "-") == 0 && std::strstr(foot, "rows 3-8"));
    hits[0] = PadHit{20, 40, 52, 0, 0, 0, 0};
    hits[1] = PadHit{21, 127, 127, 30, 90, 0, 74};
    settings::pad_text(hits, 2, settings::kPadRange, s, sizeof s);
    CHECK(std::strcmp(s, "40-127") == 0);
    settings::pad_text(hits, 2, settings::kPadLast, s, sizeof s, foot, sizeof foot);
    CHECK(std::strcmp(s, "127 > 127") == 0 && std::strstr(foot, "pad 22"));
    settings::pad_text(hits, 2, settings::kPadFirm, s, sizeof s);
    CHECK(std::strcmp(s, "1 OF 2") == 0);
    settings::pad_text(hits, 2, settings::kPadPress, s, sizeof s, foot, sizeof foot);
    CHECK(std::strcmp(s, "30 / 90") == 0 && std::strstr(foot, "74 ms"));
}

void test_engine() {
    Engine* e = make_engine();
    EngineView* v = new EngineView{};
    e->build_view(*v);
    CHECK(v->set_input == 1 && v->set_buffer == 0 && v->set_brightness == settings::kBrightnessDefault && v->set_theme == 0);
    // The idle saver (UI35): ON after 5 MIN by default; the rows go through Cmd::Setting and the view.
    CHECK(v->set_saver == 1 && v->set_saver_time == settings::kSaverTimeDefault && settings::value(*v, settings::kSaver) == 1);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kSaver, 0));
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kSaverTime, 4));
    e->build_view(*v);
    CHECK(v->set_saver == 0 && v->set_saver_time == 4 && settings::saver_minutes(v->set_saver_time) == 20);
    CHECK(e->rig(Engine::kRigSaver) == 0 && e->rig(Engine::kRigSaverTime) == 4);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kSaver, 1));
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kSaverTime, 2));
    // Unknown until main.cpp says what this start runs with: no NEXT START tag.
    CHECK(v->run_input == 255 && !settings::pending(*v, settings::kInput));
    e->set_running_audio(true, 0);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kInput, 0));
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kBuffer, 2));
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kBrightness, 7));
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kTheme, 1));
    e->build_view(*v);
    CHECK(v->set_input == 0 && v->set_buffer == 2 && v->set_brightness == 7 && v->set_theme == 1);
    CHECK(v->run_input == 1 && v->run_buffer == 0);
    CHECK(settings::pending(*v, settings::kInput) && settings::pending(*v, settings::kBuffer));
    CHECK(!settings::pending(*v, settings::kBrightness));   // a now row is never pending
    CHECK(e->rig(Engine::kRigBrightness) == 7);              // what the storage thread reads
    // Back to what runs: no tag. An out-of-range value: the default.
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kBuffer, 0));
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kInput, 9));
    e->build_view(*v);
    CHECK(!settings::pending(*v, settings::kBuffer) && v->set_input == 1);
    // A reading or an action id that is not a rig setting changes nothing.
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kNetName, 1));
    // The readings request counts; the storage thread sees it move.
    const uint32_t w = e->readings_wanted();
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kWantReadings));
    CHECK(e->readings_wanted() == w + 1);
    // RESET: every choice to its default, the ones with their own command too.
    e->command(cmd(Cmd::ClickOut, 0, 0, 0, kClickOutBoth));
    e->command(cmd(Cmd::TempoGlide, 0, 0, 0, 2));
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kPadCurve, 0));   // PADS (WM9): in the view, reset too
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kPadFloor, 4));
    e->build_view(*v);
    CHECK(v->set_pad_curve == -2 && v->set_pad_floor == 4 && e->rig(Engine::kRigPadFloor) == 4);
    CHECK(settings::value(*v, settings::kPadCurve) == 0);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kReset));
    e->build_view(*v);
    for (int i = 0; i < settings::kRows; ++i) {
        const settings::Row& r = settings::kTable[i];
        if (r.kind == settings::Kind::Choice) CHECK(settings::value(*v, r.id) == r.def);
    }
    // The readings: published by the storage thread, read whole by the view.
    SysInfo s{};
    s.net_state = kNetOnline;
    s.net_kind = kNetKindWifi;
    s.net_signal = 58;
    s.have_name = 1;
    std::snprintf(s.net_name, sizeof s.net_name, "STUDIO");
    std::snprintf(s.net_addr, sizeof s.net_addr, "10.0.0.7");
    std::snprintf(s.kern_id, sizeof s.kern_id, "3f2a9c1d gcc 2026-12-13T08:00Z");
    s.card_free_mb = 20480;
    s.card_total_mb = 30720;
    s.seq = 3;
    e->publish_sysinfo(s);
    e->build_view(*v);
    char t[48];
    settings::text(*v, settings::kNetStatus, t, sizeof t);
    CHECK(!std::strcmp(t, "ONLINE"));
    settings::text(*v, settings::kNetName, t, sizeof t);
    CHECK(!std::strcmp(t, "STUDIO"));
    settings::text(*v, settings::kNetSignal, t, sizeof t);
    CHECK(!std::strcmp(t, "58 %"));
    settings::text(*v, settings::kBuild, t, sizeof t);
    CHECK(!std::strcmp(t, "3f2a9c1d 2026-12-13"));
    std::snprintf(s.rel_ver, sizeof s.rel_ver, "v0.01");   // a build installed from a release: its label leads
    e->publish_sysinfo(s);
    e->build_view(*v);
    settings::text(*v, settings::kBuild, t, sizeof t);
    CHECK(!std::strcmp(t, "v0.01 3f2a9c1d"));
    settings::text(*v, settings::kFree, t, sizeof t);
    CHECK(!std::strcmp(t, "20 OF 30 GB"));
    settings::text(*v, settings::kDevSsh, t, sizeof t);
    CHECK(!std::strcmp(t, "OFF"));
    // Nothing published yet: "-" everywhere, never empty.
    EngineView* blank = new EngineView{};
    for (int i = 0; i < settings::kRows; ++i) {
        settings::text(*blank, settings::Id(i), t, sizeof t);
        CHECK(t[0] != 0);
    }
    delete blank;
    delete v;
    delete e;
}

bool file_has(const char* path, const char* s) {
    FILE* f = std::fopen(path, "r");
    char text[2048] = {};
    const size_t n = f ? std::fread(text, 1, sizeof text - 1, f) : 0;
    if (f) std::fclose(f);
    return n > 0 && std::strstr(text, s) != nullptr;
}

// session.cfg keeps the rig's settings; a file without the lines gives the defaults.
void test_session() {
    char dir[] = "/tmp/kern-settings-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    char path[600];
    std::snprintf(path, sizeof path, "%s/session.cfg", dir);
    {
        FILE* f = std::fopen(path, "w");
        std::fputs("dirty=0\nclean=1\nclock=0\n", f);   // from before SETTINGS
        std::fclose(f);
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        st.startup(*e, true);
        CHECK(e->rig(Engine::kRigInput) == 1 && e->rig(Engine::kRigBuffer) == 0);
        CHECK(e->rig(Engine::kRigBrightness) == settings::kBrightnessDefault && e->rig(Engine::kRigTheme) == 0);
        CHECK(st.rig(Engine::kRigInput) == 1);
        e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kInput, 0));
        e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kBuffer, 1));
        e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kBrightness, 9));
        e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kTheme, 1));
        e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kPadCurve, 3));   // PADS (WM9)
        e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kPadFloor, 2));
        e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kMidiIn, 2));     // MIDI IN: MULTI (SM14)
        e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kMidiThru, 3));   // MIDI THRU: BOTH (SM22)
        e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kSaver, 0));      // SAVER OFF, 10 MIN (UI35)
        e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kSaverTime, 3));
        st.poll(*e);
        delete e;
    }
    CHECK(file_has(path, "audio_input=0\n") && file_has(path, "buffer=1\n"));
    CHECK(file_has(path, "brightness=9\n") && file_has(path, "theme=1\n"));
    CHECK(file_has(path, "pad_curve=3\n") && file_has(path, "pad_floor=2\n"));
    CHECK(file_has(path, "midi_in=2\n") && file_has(path, "midi_thru=3\n"));
    CHECK(file_has(path, "saver=0\n") && file_has(path, "saver_time=3\n"));
    {
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        st.startup(*e, true);
        CHECK(e->rig(Engine::kRigInput) == 0 && e->rig(Engine::kRigBuffer) == 1);
        CHECK(e->rig(Engine::kRigBrightness) == 9 && e->rig(Engine::kRigTheme) == 1);
        CHECK(st.rig(Engine::kRigBuffer) == 1);   // main.cpp opens the audio with it
        CHECK(e->rig(Engine::kRigPadCurve) == 3 && e->rig(Engine::kRigPadFloor) == 2);
        CHECK(e->rig(Engine::kRigMidiIn) == 2 && e->rig(Engine::kRigMidiThru) == 3);
        CHECK(e->rig(Engine::kRigSaver) == 0 && e->rig(Engine::kRigSaverTime) == 3);
        delete e;
    }
    {   // out of range: the defaults
        FILE* f = std::fopen(path, "w");
        std::fputs("dirty=0\nclean=1\naudio_input=7\nbuffer=5\nbrightness=40\ntheme=3\npad_curve=9\npad_floor=-1\nmidi_in=9\nmidi_thru=-1\n", f);
        std::fclose(f);
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        st.startup(*e, true);
        CHECK(e->rig(Engine::kRigInput) == 1 && e->rig(Engine::kRigBuffer) == 0);
        CHECK(e->rig(Engine::kRigBrightness) == settings::kBrightnessDefault && e->rig(Engine::kRigTheme) == 0);
        CHECK(e->rig(Engine::kRigPadCurve) == settings::kPadCurveDefault && e->rig(Engine::kRigPadFloor) == 0);
        CHECK(e->rig(Engine::kRigMidiIn) == midi_in::kModeDefault && e->rig(Engine::kRigMidiThru) == midi_in::kThruDefault);
        CHECK(e->rig(Engine::kRigSaver) == 1 && e->rig(Engine::kRigSaverTime) == settings::kSaverTimeDefault);   // none in the file: the defaults
        delete e;
    }
}

// connman's answer on the Force (busctl --json=short, MPC OS 3.10.1; probe 2026-12-13, redacted).
constexpr const char* kServices =
    "{\"type\":\"a(oa{sv})\",\"data\":[[[\"/net/connman/service/wifi_000000000000_5354_managed_psk\",{\"Type\":{\"type\":"
    "\"s\",\"data\":\"wifi\"},\"Security\":{\"type\":\"as\",\"data\":[\"psk\",\"wps\"]},\"State\":{\"type\":\"s\",\"data\":"
    "\"online\"},\"Strength\":{\"type\":\"y\",\"data\":58},\"Favorite\":{\"type\":\"b\",\"data\":true},\"Immutable\":{\"type\":"
    "\"b\",\"data\":false},\"AutoConnect\":{\"type\":\"b\",\"data\":true},\"Name\":{\"type\":\"s\",\"data\":\"ST\"},\"Ethernet\":"
    "{\"type\":\"a{sv}\",\"data\":{\"Method\":{\"type\":\"s\",\"data\":\"auto\"},\"Interface\":{\"type\":\"s\",\"data\":\"wlan0\"},"
    "\"Address\":{\"type\":\"s\",\"data\":\"00:00:00:00:00:00\"},\"MTU\":{\"type\":\"q\",\"data\":1500}}},\"IPv4\":{\"type\":"
    "\"a{sv}\",\"data\":{\"Method\":{\"type\":\"s\",\"data\":\"dhcp\"},\"Address\":{\"type\":\"s\",\"data\":\"10.0.0.7\"},"
    "\"Netmask\":{\"type\":\"s\",\"data\":\"255.255.255.0\"},\"Gateway\":{\"type\":\"s\",\"data\":\"10.0.0.1\"}}},"
    "\"IPv4.Configuration\":{\"type\":\"a{sv}\",\"data\":{\"Method\":{\"type\":\"s\",\"data\":\"dhcp\"}}},\"IPv6\":{\"type\":"
    "\"a{sv}\",\"data\":{\"Method\":{\"type\":\"s\",\"data\":\"auto\"},\"Address\":{\"type\":\"s\",\"data\":\"fd00::7\"}}},"
    "\"mDNS\":{\"type\":\"b\",\"data\":false},\"Provider\":{\"type\":\"a{sv}\",\"data\":{}}}]]]}";

void test_parsers() {
    SysInfo s{};
    CHECK(sys::parse_connman_services(kServices, s));
    CHECK(s.net_state == kNetOnline && s.net_kind == kNetKindWifi && s.net_signal == 58);
    CHECK(s.have_name == 1 && !std::strcmp(s.net_name, "ST"));
    CHECK(!std::strcmp(s.net_addr, "10.0.0.7"));   // IPv4's, not the MAC in Ethernet before it
    // A wired service that is only ready (no internet check passed), no strength, no name.
    const char* wired =
        "{\"type\":\"a(oa{sv})\",\"data\":[[[\"/net/connman/service/ethernet_000000000000_cable\",{\"Type\":{\"type\":\"s\","
        "\"data\":\"ethernet\"},\"State\":{\"type\":\"s\",\"data\":\"ready\"},\"IPv4\":{\"type\":\"a{sv}\",\"data\":{\"Address\":"
        "{\"type\":\"s\",\"data\":\"192.168.1.20\"}}}}]]]}";
    SysInfo w{};
    CHECK(sys::parse_connman_services(wired, w));
    CHECK(w.net_state == kNetConnected && w.net_kind == kNetKindWired && w.net_signal == 255 && w.have_name == 0);
    CHECK(!std::strcmp(w.net_addr, "192.168.1.20"));
    // No service: false, untouched.
    SysInfo n{};
    n.net_state = kNetOff;
    CHECK(!sys::parse_connman_services("{\"type\":\"a(oa{sv})\",\"data\":[[]]}", n) && n.net_state == kNetOff);
    CHECK(!sys::parse_connman_services(nullptr, n));
    // /proc/net/wireless on the Force: quality 49 of 70.
    const char* wl =
        "Inter-| sta-|   Quality        |   Discarded packets               | Missed | WE\n"
        " face | tus | link level noise |  nwid  crypt   frag  retry   misc | beacon | 22\n"
        " wlan0: 0000   49.  -61.  -256        0      0      0      2      0        0\n";
    CHECK(sys::parse_wireless_quality(wl, "wlan0") == 70);
    CHECK(sys::parse_wireless_quality(wl, "wlan1") == -1);
    // /proc/net/tcp: 2222 = 0x08AE listening (0A); 22 established (01) does not count.
    const char* tcp =
        "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
        "   0: 00000000:08AE 00000000:0000 0A 00000000:00000000 00:00000000 00000000     0        0 1 1 0 100 0 0 10 0\n"
        "   1: 0700000A:0016 0100000A:D431 01 00000000:00000000 02:000A7E5E 00000000     0        0 2 4 0 20 4 30 10 -1\n";
    CHECK(sys::parse_tcp_listening(tcp, 2222));
    CHECK(!sys::parse_tcp_listening(tcp, 22));
    CHECK(!sys::parse_tcp_listening(tcp, 80));
}

}  // namespace

// The card updater's rows, readings and commands (SE7/SE10, docs/concept/54-online-update.md).
void test_update() {
    // CARD holds BUILD, FREE, UPDATE and the five actions: full, Q1 .. Q8.
    CHECK(settings::rows_in(settings::kCard) == 8);
    CHECK(settings::row_at(settings::kCard, 3)->id == settings::kUpdCheck);
    CHECK(settings::row_at(settings::kCard, 7)->id == settings::kUpdLocal);
    // kern-update's state file into the view's fields.
    SysInfo s{};
    CHECK(sys::parse_update_state("state=AVAILABLE\nseq=12\nversion=0.12.0\nmsg=\nnotes=Fixes\nt=1\n", s));
    CHECK(s.upd_state == kUpdAvailable && s.upd_seq == 12 && !std::strcmp(s.upd_ver, "0.12.0") && s.upd_msg[0] == 0);
    CHECK(sys::parse_update_state("state=FAILED\nseq=\nversion=\nmsg=old firmware\nnotes=\n", s));
    CHECK(s.upd_state == kUpdFailed && !std::strcmp(s.upd_msg, "OLD FIRMWARE") && s.upd_seq == 0);
    CHECK(sys::parse_update_state("state=ROLLED_BACK\nmsg=DID NOT START\n", s) && s.upd_state == kUpdRolledBack);
    s.upd_state = kUpdNone;
    CHECK(!sys::parse_update_state("state=SOMETHING ELSE\n", s) && s.upd_state == kUpdNone);   // unknown: untouched
    CHECK(!sys::parse_update_state("", s));
    CHECK(sys::parse_update_state("state=STAGED\nversion=0.123456789ABCDEF\n", s) && std::strlen(s.upd_ver) == 11);   // cut, never overrun
    // The reading and the action labels, every state.
    char t[48];
    EngineView* v = new EngineView{};
    v->version = kViewVersion;
    SysInfo p{};
    p.seq = 1;
    p.upd_pct = 255;
    struct Row { uint8_t state; const char* text; };
    const Row rows[] = {{kUpdNone, "NOT CHECKED"}, {kUpdChecking, "CHECKING"}, {kUpdUpToDate, "UP TO DATE"}, {kUpdAvailable, "0.3.0 NEW"},
                        {kUpdStaged, "0.3.0 READY"}, {kUpdFailed, "NETWORK"}, {kUpdApplied, "UPDATED 0.3.0"}, {kUpdRolledBack, "DID NOT START"},
                        {kUpdOff, "NOT HERE"}};
    for (const Row& r : rows) {
        p.upd_state = r.state;
        std::snprintf(p.upd_ver, sizeof p.upd_ver, "0.3.0");
        std::snprintf(p.upd_msg, sizeof p.upd_msg, "%s", r.state == kUpdRolledBack ? "DID NOT START" : "NETWORK");
        v->sys = p;
        settings::text(*v, settings::kUpdate, t, sizeof t);
        CHECK(!std::strcmp(t, r.text));
        CHECK(std::strlen(t) <= 16);   // the OLED's value width
    }
    p.upd_state = kUpdDownloading;
    p.upd_pct = 45;
    v->sys = p;
    settings::text(*v, settings::kUpdate, t, sizeof t);
    CHECK(!std::strcmp(t, "DOWNLOAD 45 %"));
    p.upd_state = kUpdAvailable;
    p.upd_busy = 1;
    v->sys = p;
    settings::text(*v, settings::kUpdate, t, sizeof t);
    CHECK(!std::strcmp(t, "WORKING"));
    delete v;

    // Cmd::Setting for each action: the engine decides, the storage thread takes the request once.
    Engine* e = make_engine();
    EngineView* ev = new EngineView{};
    SysInfo q{};
    q.seq = 1;
    q.upd_pct = 255;
    auto publish = [&](uint8_t state, uint8_t prev, uint8_t busy) {
        q.upd_state = state;
        q.upd_prev = prev;
        q.upd_busy = busy;
        q.seq++;
        e->publish_sysinfo(q);
        e->build_view(*ev);
    };
    publish(kUpdOff, 0, 0);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdCheck));
    CHECK(e->take_update_request() == 0);   // no updater on this card
    publish(kUpdNone, 0, 0);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdCheck));
    CHECK(e->take_update_request() == settings::kUpdReqCheck && e->take_update_request() == 0);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdLocal));
    CHECK(e->take_update_request() == settings::kUpdReqScan);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdGet));
    CHECK(e->take_update_request() == settings::kUpdReqStage);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdInstall));
    CHECK(e->take_update_request() == 0);   // nothing downloaded
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdPrev));
    CHECK(e->take_update_request() == 0);   // no old build
    publish(kUpdStaged, 1, 0);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdGet));
    CHECK(e->take_update_request() == 0);   // already downloaded
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdInstall));
    CHECK(e->take_update_request() == 0);   // waits for a successful storage checkpoint
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdPrev));
    CHECK(e->take_update_request() == 0);   // cannot overwrite a pending install
    run_blocks(*e, 5);
    StorageRequest pending{};
    CHECK(e->to_storage.pop(pending) && pending.op == StorageOp::Autosave);
    StorageResult failed{};
    failed.op = StorageOp::Autosave;
    CHECK(e->from_storage.push(failed));
    run_blocks(*e, 1);
    CHECK(e->take_update_request() == 0);
    publish(kUpdStaged, 1, 1);   // a run is going: nothing new starts
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdCheck));
    CHECK(e->take_update_request() == 0);
    // INSTALL and PREVIOUS restart KERN: never with the transport running.
    publish(kUpdStaged, 1, 0);
    e->command(cmd(Cmd::Play, 0, 0, 0));
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdInstall));
    CHECK(e->take_update_request() == 0);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdPrev));
    CHECK(e->take_update_request() == 0);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdCheck));   // checking and downloading are fine while playing
    CHECK(e->take_update_request() == settings::kUpdReqCheck);
    // UPDATES: STABLE by default, DEV on request, kept like every rig setting; the view shows it at once.
    e->build_view(*ev);
    CHECK(e->rig(Engine::kRigUpdChannel) == 0 && settings::value(*ev, settings::kUpdChannel) == 0);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kUpdChannel, 1));
    e->build_view(*ev);
    CHECK(e->rig(Engine::kRigUpdChannel) == 1 && settings::value(*ev, settings::kUpdChannel) == 1 && ev->sys.upd_channel == 1);
    CHECK(settings::row(settings::kUpdChannel).section == settings::kSystem && settings::rows_in(settings::kSystem) == 4);
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kReset));
    CHECK(e->rig(Engine::kRigUpdChannel) == 0);   // RESET: back to STABLE
    CHECK(!e->update_restart_requested());
    e->request_update_restart();
    CHECK(e->update_restart_requested());
    delete ev;
    delete e;
}

int main() {
    test_table();
    test_engine();
    test_session();
    test_parsers();
    test_update();
    return finish("test_engine_settings");
}
