// KERN: SETTINGS, MENU's page 3 (docs/concept/23-settings.md). One table of the rig's settings and
// readings, shared by the engine (storage, Cmd::Setting), the STEP control map (pads, Q-Links, jog,
// OLEDs) and kern-ui (the SETTINGS screen). Header-only and constexpr: no allocation, safe on the
// surface thread.
//
// Seven sections of up to eight rows; row q of a section is Q-Link q. A row is a choice (a value
// from a list, stored in session.cfg), a reading (shown, never changed) or an action (push twice).
// Four choices are older settings with commands of their own (MIDI CLOCK, CLICK OUT, START IN,
// TEMPO GLIDE); the rest go through Cmd::Setting.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "crossfade.hpp"
#include "../ipc/commands.hpp"
#include "../ipc/views.hpp"
#include "midi_in.hpp"
#include "midi_timing.hpp"

namespace kern::settings {

enum Section : uint8_t { kAudio, kMidi, kSet, kScreen, kNetwork, kCard, kSystem, kPads, kSections };

enum Id : uint8_t {
    kInput, kBuffer, kClickOut,          // AUDIO
    kXfCurve, kCueOut,                   // AUDIO (LV38 crossfader curve, AU9 cue pair)
    kMidiClock,                          // MIDI
    kStartIn, kTempoGlide,               // SET
    kBrightness, kTheme,                 // SCREEN
    kNetStatus, kNetName, kNetSignal, kNetAddress, kDevSsh, kClock,   // NETWORK
    kBuild, kFree, kUpdate,              // CARD
    kMpc, kReset,                        // SYSTEM
    kPadCurve, kPadFloor, kPadLast, kPadRange, kPadFirm, kPadPress, kPadClear,   // PADS (PAD TEST, WM9)
    kMidiIn, kMidiThru,                  // MIDI (after the PADS rows: the table is indexed by id)
    kMidiDelay, kMidiOffset,             // MIDI timing (SM12, SM5)
    kExSource, kExFormat, kExStems, kExMidi, kExGo, kExState,   // SET: EXPORT (SM26, 35-export.md)
    kMidiChan, kMidiLearn, kMidiMapClear,   // MIDI CH, MIDI LEARN, CLEAR MAP (SM20, MI8, MI9)
    kResume,                             // SYSTEM: RESUME after an engine restart (LV32; SET is full)
    kSaver, kSaverTime,                  // SCREEN: the idle saver (UI35, 46-idle-saver.md)
    kRender,                             // AUDIO: RENDER, the cores that render tracks (AU6, 49-render-workers.md)
    kAudition,                           // AUDIO: AUDITION, a preset load plays a note while the track is silent (SN14b)
    kUpdCheck, kUpdGet, kUpdInstall, kUpdPrev, kUpdLocal,   // CARD: the card updater's actions (SE7/SE10, 54-online-update.md)
    kUpdChannel,                         // SYSTEM: UPDATES, the release channel: STABLE or DEV (52 §4)
    kKeepIns,                            // AUDIO: KEEP INSERTS, a preset load leaves the track's inserts alone (FX7b, 13 §8)
    kRows,
    kWantReadings = 200,                 // Cmd::Setting a: the panel shows SETTINGS (no row)
};

enum class Kind : uint8_t { Choice, Reading, Action };
enum class Apply : uint8_t { Now, NextStart };

// BUFFER: the ALSA period and periods. 64 x 2 is left out: M2's soaks found its queue too short
// for a spinning audio thread (S25, S26; A04). The round trips are S23's.
constexpr int kBuffers = 3;
constexpr int kBufferPeriod[kBuffers] = {128, 128, 64};
constexpr int kBufferPeriods[kBuffers] = {3, 2, 3};
constexpr int kBufferDefault = 0;
inline int buffer_index(int period, int periods) {   // -1: not one of the three
    for (int i = 0; i < kBuffers; ++i)
        if (kBufferPeriod[i] == period && kBufferPeriods[i] == periods) return i;
    return -1;
}

constexpr int kBrightnessSteps = 10;     // 10 % .. 100 %
constexpr int kBrightnessDefault = 4;    // 50 % (the boot level without MPC is unknown, A89)
inline int brightness_percent(int i) { return (i < 0 ? 0 : i >= kBrightnessSteps ? kBrightnessSteps - 1 : i) * 10 + 10; }
inline int brightness_sysfs(int i, int max) { return (brightness_percent(i) * max + 50) / 100; }   // 0..max

// The card updater's commands, as the audio thread hands them to the storage thread (Engine::take_update_request):
// platform/posix/update_state.hpp UpdateRun::Command + 1, 0 none.
constexpr uint8_t kUpdReqCheck = 1, kUpdReqStage = 2, kUpdReqScan = 3, kUpdReqApply = 4, kUpdReqRollback = 5;

constexpr int kThemePanel = 0, kThemeGraphite = 1, kThemes = 2;

// The idle saver (UI35): ON or OFF, and the minutes without input (with the transport stopped) before
// it starts. 5 MIN is the owner's (2026-12-14).
constexpr int kSaverTimes = 6;
constexpr int kSaverTimeDefault = 2;
constexpr uint8_t kSaverMinutes[kSaverTimes] = {1, 2, 5, 10, 20, 30};
inline int saver_minutes(int i) { return kSaverMinutes[i >= 0 && i < kSaverTimes ? i : kSaverTimeDefault]; }

// PADS (BACKLOG WM9, SE8; 23 §9): the velocity curve every played pad goes through, and the softest
// velocity a hit gives. CURVE is an exponent on the strike's velocity: SOFT+ and SOFT lift light
// hits, HARD and HARD+ need more force for the same level (firm hits stay 127 either way [A75]).
// MIN VEL maps the strike's 1..127 onto MIN..127, so a glancing touch is never near silent.
constexpr int kPadCurves = 5;
constexpr int kPadCurveDefault = 2;                     // LINEAR: the strike's velocity as sent
constexpr float kPadCurveExp[kPadCurves] = {0.5f, 0.7f, 1.0f, 1.5f, 2.2f};
constexpr int kPadFloors = 5;
constexpr int kPadFloorDefault = 0;
constexpr uint8_t kPadFloorVel[kPadFloors] = {1, 16, 32, 48, 64};
// The velocity a strike of hw (1..127) plays at under CURVE c and MIN VEL f (indices; out of range:
// the defaults). LINEAR at MIN 1 is the identity.
inline int pad_curve(int hw, int c, int f) {
    if (hw < 1) hw = 1;
    if (hw > 127) hw = 127;
    if (c < 0 || c >= kPadCurves) c = kPadCurveDefault;
    if (f < 0 || f >= kPadFloors) f = kPadFloorDefault;
    if (c == kPadCurveDefault && f == 0) return hw;
    const float x = float(hw - 1) / 126.f;
    float y = x;
    if (c != kPadCurveDefault) y = x <= 0.f ? 0.f : std::pow(x, kPadCurveExp[c]);
    const int lo = kPadFloorVel[f];
    const int v = lo + int(y * float(127 - lo) + 0.5f);
    return v < 1 ? 1 : v > 127 ? 127 : v;
}

// PAD TEST (the PADS section's pads, rows 3-8): the last hits as the control map saw them, for the
// OLEDs and the screen (SurfaceView.pad_hits). A hit is one press: its pad, the strike's velocity as
// the surface sent it, the velocity it plays at (the curve), and its pressure (poly aftertouch): the
// first value, how long after the press it came, and the highest while held.
constexpr int kPadHits = 16;
constexpr uint32_t kPadsViewVersion = 43;   // EngineView set_pad_*, SurfaceView pad_hits
constexpr uint32_t kExViewVersion = 51;     // EngineView ex_* (EXPORT, SM26)

namespace detail {
inline constexpr const char* kOffOn[] = {"OFF", "ON"};
inline constexpr const char* kBuffer[] = {"128 x 3", "128 x 2", "64 x 3"};
inline constexpr const char* kBufferMs[] = {"9.6 MS", "6.7 MS", "5.3 MS"};   // S23 round trips
inline constexpr const char* kClick[] = {"MAIN", "3/4", "BOTH"};
inline constexpr const char* kXfCurveNames[] = {"LINEAR", "EXPO", "LOG"};
inline constexpr const char* kCueOuts[] = {"3/4", "1/2"};
inline constexpr const char* kClock[] = {"INT", "SEND", "FOLLOW", "FOLLOW+SEND"};
inline constexpr const char* kStart[] = {"STEP SEQ", "CLIP"};
inline constexpr const char* kGlide[] = {"OFF", "1 BAR", "2 BARS", "4 BARS"};
inline constexpr const char* kBright[] = {"10 %", "20 %", "30 %", "40 %", "50 %", "60 %", "70 %", "80 %", "90 %", "100 %"};
inline constexpr const char* kTheme[] = {"PANEL", "GRAPHITE"};
inline constexpr const char* kCurve[] = {"SOFT+", "SOFT", "LINEAR", "HARD", "HARD+"};
inline constexpr const char* kFloor[] = {"1", "16", "32", "48", "64"};
inline constexpr const char* kMidiIn[] = {"OFF", "SELECTED", "MULTI"};
inline constexpr const char* kMidiThru[] = {"OFF", "DIN>USB", "USB>DIN", "BOTH"};
inline constexpr const char* kMidiDelay[] = {
    "AUTO", "0 MS", "2 MS", "4 MS", "6 MS", "8 MS", "10 MS", "12 MS", "14 MS", "16 MS", "18 MS", "20 MS",
    "22 MS", "24 MS", "26 MS", "28 MS", "30 MS", "32 MS", "34 MS", "36 MS", "38 MS", "40 MS",
};
inline constexpr const char* kMidiOffset[] = {
    "-20 MS", "-19 MS", "-18 MS", "-17 MS", "-16 MS", "-15 MS", "-14 MS", "-13 MS", "-12 MS", "-11 MS",
    "-10 MS", "-9 MS", "-8 MS", "-7 MS", "-6 MS", "-5 MS", "-4 MS", "-3 MS", "-2 MS", "-1 MS", "0 MS",
    "+1 MS", "+2 MS", "+3 MS", "+4 MS", "+5 MS", "+6 MS", "+7 MS", "+8 MS", "+9 MS", "+10 MS", "+11 MS",
    "+12 MS", "+13 MS", "+14 MS", "+15 MS", "+16 MS", "+17 MS", "+18 MS", "+19 MS", "+20 MS",
};
inline constexpr const char* kExSource[] = {"SONG", "PATTERN", "PATTERN X4"};
inline constexpr const char* kExFormat[] = {"24 BIT", "16 BIT", "32 FLOAT"};
inline constexpr const char* kMidiChan[] = {"ALL", "1", "2", "3", "4", "5", "6", "7", "8",
                                            "9", "10", "11", "12", "13", "14", "15", "16"};
inline constexpr const char* kResume[] = {"OFF", "NEXT BAR"};
inline constexpr const char* kChannel[] = {"STABLE", "DEV"};
inline constexpr const char* kSaverTime[] = {"1 MIN", "2 MIN", "5 MIN", "10 MIN", "20 MIN", "30 MIN"};
inline constexpr const char* kRender[] = {"1 CORE", "AUTO", "2 CORES", "3 CORES"};
}  // namespace detail

struct Row {
    Id id;
    Section section;
    uint8_t q;               // 0-7: its Q-Link (and OLED) in the section
    Kind kind;
    Apply apply;
    const char* name;        // OLED and screen, up to 11 characters
    uint8_t count;           // choices: how many values
    uint8_t def;             // choices: the default's index
    const char* const* values;
    const char* help;        // one line for the screen
};

inline constexpr Row kTable[kRows] = {
    {kInput, kAudio, 0, Kind::Choice, Apply::NextStart, "INPUT", 2, 1, detail::kOffOn,
     "Inputs 1/2 for RESAMPLE's INPUT. KERN_AUDIO_INPUT still wins"},
    {kBuffer, kAudio, 1, Kind::Choice, Apply::NextStart, "BUFFER", kBuffers, kBufferDefault, detail::kBuffer,
     "ALSA period x periods; round trip 9.6 / 6.7 / 5.3 ms (M2)"},
    {kClickOut, kAudio, 2, Kind::Choice, Apply::Now, "CLICK OUT", kClickOuts, kClickOutDefault, detail::kClick,
     "Where the click and count-in play (also SHIFT + TAP TEMPO, Q7)"},
    {kXfCurve, kAudio, 3, Kind::Choice, Apply::Now, "XF CURVE", kXfCurves, kXfCurveDefault, detail::kXfCurveNames,
     "How the crossfader opens A / B tracks: LINEAR, EXPO (middle cut), LOG (both loud)"},
    {kCueOut, kAudio, 4, Kind::Choice, Apply::Now, "CUE OUT", 2, 0, detail::kCueOuts,
     "The jacks the cue mix leaves on: 3/4, or 1/2 when the jacks are the other way round (Q11)"},
    {kMidiClock, kMidi, 0, Kind::Choice, Apply::Now, "MIDI CLOCK", kClockModes, kClockInternal, detail::kClock,
     "Rear MIDI port: send, follow or both (also SHIFT + TAP TEMPO, Q6)"},
    {kStartIn, kSet, 0, Kind::Choice, Apply::NextStart, "START IN", 2, 0, detail::kStart,
     "The pads' mode when KERN starts"},
    {kTempoGlide, kSet, 1, Kind::Choice, Apply::Now, "TEMPO GLIDE", kTempoGlides, kTempoGlideOff, detail::kGlide,
     "A project change glides the tempo over these bars (also SHIFT + TAP TEMPO, Q8)"},
    {kBrightness, kScreen, 0, Kind::Choice, Apply::Now, "BRIGHTNESS", kBrightnessSteps, kBrightnessDefault,
     detail::kBright, "The touchscreen's backlight"},
    {kTheme, kScreen, 1, Kind::Choice, Apply::Now, "THEME", kThemes, kThemePanel, detail::kTheme,
     "PANEL: warm ink. GRAPHITE: brighter labels and beat marks"},
    {kNetStatus, kNetwork, 0, Kind::Reading, Apply::Now, "STATUS", 0, 0, nullptr,
     "Networks are joined in MPC's Wi-Fi settings; KERN reuses them"},
    {kNetName, kNetwork, 1, Kind::Reading, Apply::Now, "NETWORK", 0, 0, nullptr, "The network the Force is on"},
    {kNetSignal, kNetwork, 2, Kind::Reading, Apply::Now, "SIGNAL", 0, 0, nullptr, "Wi-Fi signal strength"},
    {kNetAddress, kNetwork, 3, Kind::Reading, Apply::Now, "ADDRESS", 0, 0, nullptr, "The Force's IPv4 address"},
    {kDevSsh, kNetwork, 4, Kind::Reading, Apply::Now, "DEV SSH", 0, 0, nullptr,
     "kern-devssh on port 2222: on when the card holds a key"},
    {kClock, kNetwork, 5, Kind::Reading, Apply::Now, "CLOCK", 0, 0, nullptr, "The Force's clock, set over the network"},
    {kBuild, kCard, 0, Kind::Reading, Apply::Now, "BUILD", 0, 0, nullptr, "The card's kern.id: build id, compiler, build date"},
    {kFree, kCard, 1, Kind::Reading, Apply::Now, "FREE", 0, 0, nullptr, "Free space on the card"},
    {kUpdate, kCard, 2, Kind::Reading, Apply::Now, "UPDATE", 0, 0, nullptr, "A new build waiting on the card"},
    {kMpc, kSystem, 0, Kind::Action, Apply::Now, "AKAI MPC", 0, 0, nullptr,
     "Push twice: save, stop KERN, start MPC"},
    {kReset, kSystem, 1, Kind::Action, Apply::Now, "RESET", 0, 0, nullptr,
     "Push twice: every setting back to its default"},
    {kPadCurve, kPads, 0, Kind::Choice, Apply::Now, "CURVE", kPadCurves, kPadCurveDefault, detail::kCurve,
     "How hard a hit must be: SOFT lifts light hits, HARD needs more force. Hit rows 3-8 to try"},
    {kPadFloor, kPads, 1, Kind::Choice, Apply::Now, "MIN VEL", kPadFloors, kPadFloorDefault, detail::kFloor,
     "The softest velocity a hit plays at: the strike's range is scaled onto MIN..127"},
    {kPadLast, kPads, 2, Kind::Reading, Apply::Now, "LAST HIT", 0, 0, nullptr,
     "The last hit: the strike's velocity as the pad sent it, and what it plays at"},
    {kPadRange, kPads, 3, Kind::Reading, Apply::Now, "RANGE", 0, 0, nullptr,
     "Softest and hardest strike of the last 16 hits: a narrow range means the pads barely respond"},
    {kPadFirm, kPads, 4, Kind::Reading, Apply::Now, "AT 127", 0, 0, nullptr,
     "How many of the last 16 hits came in at 127"},
    {kPadPress, kPads, 5, Kind::Reading, Apply::Now, "PRESSURE", 0, 0, nullptr,
     "The last hit's first pressure value, how long after the strike, and its highest"},
    {kPadClear, kPads, 6, Kind::Action, Apply::Now, "CLEAR", 0, 0, nullptr, "Push: forget the hits and start over"},
    {kMidiIn, kMidi, 1, Kind::Choice, Apply::Now, "MIDI IN", midi_in::kModes, midi_in::kModeDefault, detail::kMidiIn,
     "A keyboard on the MIDI In or USB: SELECTED plays the selected track, MULTI plays track n on channel n"},
    {kMidiThru, kMidi, 2, Kind::Choice, Apply::Now, "MIDI THRU", midi_in::kThrus, midi_in::kThruDefault,
     detail::kMidiThru, "Copy what arrives on one port to the other (DIN is the rear port): notes, controllers, no clock"},
    {kMidiDelay, kMidi, 6, Kind::Choice, Apply::Now, "MIDI DELAY", midi_timing::kDelayValues, midi_timing::kDelayDefault,
     detail::kMidiDelay, "MIDI notes wait this long so they land with KERN's audio. AUTO: the output buffer (BUFFER)"},
    {kMidiOffset, kMidi, 7, Kind::Choice, Apply::Now, "CLK OFFSET", midi_timing::kOffsetValues,
     midi_timing::kOffsetDefault, detail::kMidiOffset,
     "MIDI clock is sent this much later (+) or earlier (-) than MIDI DELAY puts it. For a drum machine that sits early or late"},
    {kExSource, kSet, 2, Kind::Choice, Apply::Now, "EXP SOURCE", 3, 0, detail::kExSource,
     "EXPORT renders the chain (SONG) or the selected pattern, once or four times"},
    {kExFormat, kSet, 3, Kind::Choice, Apply::Now, "EXP FORMAT", 3, 0, detail::kExFormat,
     "The WAV files' sample format at 44.1 kHz stereo"},
    {kExStems, kSet, 4, Kind::Choice, Apply::Now, "EXP STEMS", 2, 1, detail::kOffOn,
     "A stem WAV for each track, and FX.wav for the rest of the mix"},
    {kExMidi, kSet, 5, Kind::Choice, Apply::Now, "MIDI FILE", 2, 1, detail::kOffOn,
     "A MIDI file of the notes the sequencer played, a MIDI track a track"},
    {kExGo, kSet, 6, Kind::Action, Apply::Now, "EXPORT", 0, 0, nullptr,
     "Push twice: render to KERN-DATA/Export/ while stopped (again while it runs: cancel)"},
    {kExState, kSet, 7, Kind::Reading, Apply::Now, "EXP STATE", 0, 0, nullptr,
     "The export's progress, or the last one's folder number"},
    {kMidiChan, kMidi, 3, Kind::Choice, Apply::Now, "MIDI CH", midi_in::kChans, midi_in::kChanAll, detail::kMidiChan,
     "SELECTED listens to one channel (a keyboard on a busy cable). Not MULTI. Learned controllers ignore it"},
    {kMidiLearn, kMidi, 4, Kind::Choice, Apply::Now, "MIDI LEARN", 2, 0, detail::kOffOn,
     "ON: touch a knob (a Q-Link, a macro, a MASTER knob), then move a controller. DELETE + touch unmaps. Not kept"},
    {kMidiMapClear, kMidi, 5, Kind::Action, Apply::Now, "CLEAR MAP", 0, 0, nullptr,
     "Push twice: every learned controller forgotten"},
    {kResume, kSystem, 2, Kind::Choice, Apply::Now, "RESUME", 2, 0, detail::kResume,
     "After an engine restart that cut a running set: NEXT BAR plays again from the pattern's first bar line, no PLAY press"},
    {kSaver, kScreen, 2, Kind::Choice, Apply::Now, "SAVER", 2, 1, detail::kOffOn,
     "ON: after the idle time without input and with the transport stopped, the pads, OLEDs and screen draw a calm animation. Any input wakes it and does nothing else"},
    {kSaverTime, kScreen, 3, Kind::Choice, Apply::Now, "SAVER TIME", kSaverTimes, kSaverTimeDefault, detail::kSaverTime,
     "Minutes without a touch, pad, knob or button before the saver starts"},
    {kRender, kAudio, 5, Kind::Choice, Apply::NextStart, "RENDER", 4, 1, detail::kRender,
     "Cores that render tracks. 1 CORE: the audio thread alone. AUTO: cores 2 and 1 help while the set is heavy. 2 / 3 CORES: always"},
    {kAudition, kAudio, 6, Kind::Choice, Apply::Now, "AUDITION", 2, 1, detail::kOffOn,
     "ON: loading a preset (browser, - / +, FX presets) plays one note on the track when it is not playing its pattern, so a preset can be heard with the transport stopped"},
    {kUpdCheck, kCard, 3, Kind::Action, Apply::Now, "CHECK", 0, 0, nullptr,
     "Push twice: ask the update server whether a newer KERN is out (needs Wi-Fi joined in MPC)"},
    {kUpdGet, kCard, 4, Kind::Action, Apply::Now, "DOWNLOAD", 0, 0, nullptr,
     "Push twice: fetch the newer KERN, check KERN's signature on it and keep it on the card. Changes nothing until INSTALL"},
    {kUpdInstall, kCard, 5, Kind::Action, Apply::Now, "INSTALL", 0, 0, nullptr,
     "Push twice, transport stopped: save, restart KERN on the downloaded build. The old build stays on the card as the way back"},
    {kUpdPrev, kCard, 6, Kind::Action, Apply::Now, "PREVIOUS", 0, 0, nullptr,
     "Push twice, transport stopped: save, restart KERN on the build it replaced"},
    {kUpdLocal, kCard, 7, Kind::Action, Apply::Now, "FROM STICK", 0, 0, nullptr,
     "Push twice: take a release from KERN-DATA/Update or a USB stick's KERN-UPDATE folder, no network"},
    {kUpdChannel, kSystem, 3, Kind::Choice, Apply::Now, "UPDATES", 2, 0, detail::kChannel,
     "Which releases CARD > CHECK looks for. STABLE: only releases that were tested and promoted. DEV: every build, as it is made"},
    {kKeepIns, kAudio, 7, Kind::Choice, Apply::Now, "KEEP INSERT", 2, 0, detail::kOffOn,
     "OFF: a preset load sets the track's two inserts to the preset's (none included). ON: loading a preset leaves them as they are, so a chain you built stays while you browse sounds"},
};

constexpr const char* kSectionNames[kSections] = {"AUDIO", "MIDI", "SET", "SCREEN", "NETWORK", "CARD", "SYSTEM", "PADS"};
inline const char* section_name(int s) { return s >= 0 && s < kSections ? kSectionNames[s] : ""; }

inline const Row& row(Id id) { return kTable[id < kRows ? id : 0]; }

// The row at Q-Link q of a section; nullptr when the section has no such row.
inline const Row* row_at(int section, int q) {
    for (const Row& r : kTable)
        if (r.section == section && r.q == q) return &r;
    return nullptr;
}
inline int rows_in(int section) {
    int n = 0;
    for (const Row& r : kTable) n += r.section == section;
    return n;
}

// The stored value of a choice, as the engine publishes it.
inline int value(const EngineView& v, Id id) {
    switch (id) {
    case kInput: return v.set_input;
    case kBuffer: return v.set_buffer;
    case kClickOut: return v.click_out;
    case kXfCurve: return v.version >= 53 ? v.set_xf_curve : kXfCurveDefault;
    case kCueOut: return v.version >= 53 ? v.set_cue_out : 0;
    case kMidiClock: return v.clock_mode;
    case kStartIn: return v.start_clip;
    case kTempoGlide: return v.tempo_glide;
    case kExSource: return v.version >= kExViewVersion ? v.ex_source : 0;
    case kExFormat: return v.version >= kExViewVersion ? v.ex_format : 0;
    case kExStems: return v.version >= kExViewVersion ? v.ex_stems : 1;
    case kExMidi: return v.version >= kExViewVersion ? v.ex_midi : 1;
    case kBrightness: return v.set_brightness;
    case kTheme: return v.set_theme;
    case kPadCurve: return v.version >= kPadsViewVersion ? v.set_pad_curve + kPadCurveDefault : kPadCurveDefault;
    case kPadFloor: return v.version >= kPadsViewVersion ? v.set_pad_floor : kPadFloorDefault;
    case kMidiIn: return v.set_midi_in;
    case kMidiThru: return v.set_midi_thru;
    case kMidiDelay: return v.set_midi_delay;
    case kMidiOffset: return v.set_midi_offset + midi_timing::kOffsetDefault;
    case kMidiChan: return v.set_midi_chan;
    case kMidiLearn: return v.learn_state != 0 ? 1 : 0;   // not kept: the engine's, off at every start
    case kResume: return v.set_resume;
    case kSaver: return v.version >= 62 ? v.set_saver : 0;
    case kSaverTime: return v.version >= 62 ? v.set_saver_time : kSaverTimeDefault;
    case kRender: return v.set_render;
    case kAudition: return v.version >= 66 ? v.set_audition : 1;
    case kUpdChannel: return v.version >= 70 ? (v.sys.upd_channel ? 1 : 0) : 0;
    case kKeepIns: return v.version >= 68 ? v.set_keep_ins : 0;
    default: return 0;
    }
}

// A next-start choice: the value this start runs with, -1 when it is not known or not one of the
// row's values. Now rows: their stored value.
inline int running(const EngineView& v, Id id) {
    switch (id) {
    case kInput: return v.run_input <= 1 ? v.run_input : -1;
    case kBuffer: return v.run_buffer < kBuffers ? v.run_buffer : -1;
    case kStartIn: return -1;   // START IN only matters at the start: nothing runs "with" it
    case kRender: return v.run_render < 4 ? v.run_render : -1;
    default: return value(v, id);
    }
}
// True when a next-start row's stored value differs from what runs now (the NEXT START tag).
inline bool pending(const EngineView& v, Id id) {
    const Row& r = row(id);
    if (r.kind != Kind::Choice || r.apply != Apply::NextStart) return false;
    const int run = running(v, id);
    return run >= 0 && run != value(v, id);
}

inline const char* value_name(Id id, int i) {
    const Row& r = row(id);
    if (r.kind != Kind::Choice || r.count == 0) return "";
    return r.values[i >= 0 && i < r.count ? i : r.def];
}

// The command that sets a choice to value i (clamped to the row's values).
inline Command command(Id id, int i) {
    const Row& r = row(id);
    if (i < 0) i = 0;
    if (r.count && i >= r.count) i = r.count - 1;
    Command c{};
    c.a = int16_t(i);
    switch (id) {
    case kClickOut: c.type = Cmd::ClickOut; break;
    case kMidiClock: c.type = Cmd::MidiClockMode; break;
    case kStartIn: c.type = Cmd::StartInClip; break;
    case kTempoGlide: c.type = Cmd::TempoGlide; break;
    case kMidiLearn: c.type = Cmd::MidiLearn; break;   // a = 0 off, 1 on (midi_learn::kOpOff, kOpOn)
    default:
        c.type = Cmd::Setting;
        c.a = int16_t(id);
        c.b = i;
        break;
    }
    return c;
}

// A choice stepped by d values, clamped at the ends (a Q-Link); wrap: round (the jog's push).
inline int step(Id id, int from, int d, bool wrap) {
    const Row& r = row(id);
    if (r.kind != Kind::Choice || r.count == 0) return from;
    int i = from + d;
    if (wrap) i = ((i % r.count) + r.count) % r.count;
    else i = i < 0 ? 0 : i >= r.count ? r.count - 1 : i;
    return i;
}

inline const char* net_state_name(int s) {
    switch (s) {
    case kNetOff: return "WI-FI OFF";
    case kNetNone: return "NO NETWORK";
    case kNetConnecting: return "CONNECTING";
    case kNetConnected: return "CONNECTED";
    case kNetOnline: return "ONLINE";
    default: return "-";
    }
}

// A reading's text (and a choice's value name), for the OLEDs and the screen. Never empty: "-" for
// nothing known.
// The card updater's reading (UPDATE, CARD q3): what kern-update's state says, in the words of the row.
// have: the engine has published readings. A FAILED state names its reason (NETWORK, SIGNATURE, ...).
inline void update_text(const SysInfo& s, bool have, char* out, size_t n) {
    if (!have) { std::snprintf(out, n, "-"); return; }
    if (s.upd_state == kUpdOff) { std::snprintf(out, n, "NOT HERE"); return; }
    if (s.upd_busy && s.upd_state != kUpdDownloading) {
        std::snprintf(out, n, "WORKING"); return;
    }
    switch (s.upd_state) {
    case kUpdNone: std::snprintf(out, n, "NOT CHECKED"); break;
    case kUpdChecking: std::snprintf(out, n, "CHECKING"); break;
    case kUpdUpToDate: std::snprintf(out, n, "UP TO DATE"); break;
    case kUpdAvailable: std::snprintf(out, n, "%s NEW", s.upd_ver[0] ? s.upd_ver : "A BUILD"); break;
    case kUpdDownloading:
        if (s.upd_pct <= 100) std::snprintf(out, n, "DOWNLOAD %u %%", unsigned(s.upd_pct));
        else std::snprintf(out, n, "DOWNLOADING");
        break;
    case kUpdStaged: std::snprintf(out, n, "%s READY", s.upd_ver[0] ? s.upd_ver : "A BUILD"); break;
    case kUpdFailed: std::snprintf(out, n, "%s", s.upd_msg[0] ? s.upd_msg : "FAILED"); break;
    case kUpdApplied: std::snprintf(out, n, "UPDATED %s", s.upd_ver); break;
    case kUpdRolledBack: std::snprintf(out, n, "%s", s.upd_msg[0] ? s.upd_msg : "OLD BUILD"); break;
    default: std::snprintf(out, n, "-"); break;
    }
}

// What an update action row's value says: what a push would do now, or why it would do nothing.
// The engine decides again when the command arrives; this is only the label.
inline const char* update_action_text(const SysInfo& s, Id id) {
    if (s.upd_state == kUpdOff) return "NOT HERE";
    if (s.upd_busy) return "WORKING";
    switch (id) {
    case kUpdGet: return s.upd_state == kUpdStaged ? "READY" : s.upd_state == kUpdUpToDate ? "UP TO DATE" : "PUSH TWICE";
    case kUpdInstall: return s.upd_state == kUpdStaged ? "PUSH TWICE" : "NOTHING READY";
    case kUpdPrev: return s.upd_prev ? "PUSH TWICE" : "NO OLD BUILD";
    default: return "PUSH TWICE";
    }
}

inline void text(const EngineView& v, Id id, char* out, size_t n) {
    if (n == 0) return;
    const SysInfo& s = v.sys;
    const bool have = s.seq != 0;
    out[0] = 0;
    switch (id) {
    case kNetStatus: std::snprintf(out, n, "%s", have ? net_state_name(s.net_state) : "-"); break;
    case kNetName:
        std::snprintf(out, n, "%s", have && s.net_name[0] ? s.net_name : s.net_kind == kNetKindWired ? "WIRED" : "-");
        break;
    case kNetSignal:
        if (have && s.net_signal <= 100) std::snprintf(out, n, "%d %%", s.net_signal);
        else std::snprintf(out, n, "-");
        break;
    case kNetAddress: std::snprintf(out, n, "%s", have && s.net_addr[0] ? s.net_addr : "-"); break;
    case kDevSsh: std::snprintf(out, n, "%s", !have ? "-" : s.ssh_on ? "ON :2222" : "OFF"); break;
    case kClock:
        if (have && s.clock[0])
            std::snprintf(out, n, "%s %s", s.clock, s.clock_synced == 1 ? "SYNCED" : s.clock_synced == 0 ? "NOT SYNCED" : "");
        else std::snprintf(out, n, "-");
        break;
    case kBuild: {
        // kern.id: "<build id> <compiler> <date>" (Makefile dist): the id and the date's day
        if (!have || !s.kern_id[0]) { std::snprintf(out, n, "%s", have ? "DESKTOP" : "-"); break; }
        char id[16] = {}, cc[16] = {}, date[24] = {};
        if (std::sscanf(s.kern_id, "%15s %15s %23s", id, cc, date) >= 3) {
            date[10] = 0;
            if (v.version >= 70 && s.rel_ver[0]) std::snprintf(out, n, "%s %s", s.rel_ver, id);   // a release build: its version label leads
            else std::snprintf(out, n, "%s %s", id, date);
        } else {
            std::snprintf(out, n, "%.20s", s.kern_id);
        }
        break;
    }
    case kFree:
        if (have && s.card_total_mb) {
            if (s.card_total_mb >= 10240)
                std::snprintf(out, n, "%u OF %u GB", unsigned(s.card_free_mb / 1024), unsigned(s.card_total_mb / 1024));
            else
                std::snprintf(out, n, "%.1f OF %.1f GB", double(s.card_free_mb) / 1024.0, double(s.card_total_mb) / 1024.0);
        } else {
            std::snprintf(out, n, "-");
        }
        break;
    case kUpdate: update_text(s, have, out, n); break;
    case kExGo: std::snprintf(out, n, "PUSH TWICE"); break;
    case kExState: {   // engine/export.hpp kEx*: 1 running, 2 done, 3 failed, 4 cancelled
        static const char* const kErr[] = {"", "NO CHAIN", "NO FOLDER", "WRITE FAILED", "NO MEMORY", "BUSY", "MISSING SAMPLES"};
        if (v.version < kExViewVersion) break;
        if (v.ex_state == 1) std::snprintf(out, n, "%u %%", unsigned(v.ex_percent));
        else if (v.ex_state == 2) std::snprintf(out, n, "%s -%03u", v.ex_capped ? "CAPPED" : "DONE", unsigned(v.ex_seq));
        else if (v.ex_state == 3) std::snprintf(out, n, "%s", kErr[v.ex_err < 7 ? v.ex_err : 5]);
        else if (v.ex_state == 4) std::snprintf(out, n, "CANCELLED");
        else if (v.playing) std::snprintf(out, n, "STOP FIRST");
        else std::snprintf(out, n, "READY");
        break;
    }
    case kMpc: std::snprintf(out, n, "PUSH TWICE"); break;
    case kUpdCheck: case kUpdGet: case kUpdInstall: case kUpdPrev: case kUpdLocal:
        std::snprintf(out, n, "%s", update_action_text(s, id)); break;
    case kReset: std::snprintf(out, n, "PUSH TWICE"); break;
    case kMidiMapClear: std::snprintf(out, n, "%u MAPPED", unsigned(v.learn_maps)); break;
    default: std::snprintf(out, n, "%s", value_name(id, value(v, id))); break;
    }
    if (!out[0]) std::snprintf(out, n, "-");
}

// PADS' readings (PAD TEST): from the control map's hits (SurfaceView.pad_hits / pad_hit_seq:
// the newest at (seq - 1) % kPadHits). foot (may be null): a second line for the OLED's foot.
inline void pad_text(const PadHit* hits, unsigned seq, Id id, char* out, size_t n, char* foot = nullptr, size_t fn = 0) {
    if (n == 0) return;
    out[0] = 0;
    if (foot && fn) foot[0] = 0;
    const int count = seq < unsigned(kPadHits) ? int(seq) : kPadHits;
    if (count == 0) {
        std::snprintf(out, n, "-");
        if (foot && fn) std::snprintf(foot, fn, "hit pads in rows 3-8");
        return;
    }
    const PadHit& last = hits[(seq - 1u) % kPadHits];
    switch (id) {
    case kPadLast:
        std::snprintf(out, n, "%u > %u", unsigned(last.vel), unsigned(last.out));
        if (foot && fn) std::snprintf(foot, fn, "pad %u: in > plays", unsigned(last.pad) + 1);
        break;
    case kPadRange: {
        int lo = 127, hi = 0;
        for (int i = 0; i < count; ++i) {
            const int v = hits[i].vel;
            lo = v < lo ? v : lo;
            hi = v > hi ? v : hi;
        }
        std::snprintf(out, n, "%d-%d", lo, hi);
        if (foot && fn) std::snprintf(foot, fn, "of the last %d hits", count);
        break;
    }
    case kPadFirm: {
        int k = 0;
        for (int i = 0; i < count; ++i) k += hits[i].vel >= 127;
        std::snprintf(out, n, "%d OF %d", k, count);
        if (foot && fn) std::snprintf(foot, fn, "hits at 127");
        break;
    }
    case kPadPress:
        if (last.press_first == 0 && last.press_max == 0) {
            std::snprintf(out, n, "NONE");
            if (foot && fn) std::snprintf(foot, fn, "hold the pad longer");
        } else {
            std::snprintf(out, n, "%u / %u", unsigned(last.press_first), unsigned(last.press_max));
            if (foot && fn) std::snprintf(foot, fn, "first after %u ms / max", unsigned(last.first_ms));
        }
        break;
    case kPadClear: std::snprintf(out, n, "PUSH"); break;
    default: std::snprintf(out, n, "-"); break;
    }
    if (!out[0]) std::snprintf(out, n, "-");
}

}  // namespace kern::settings
