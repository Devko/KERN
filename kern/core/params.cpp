// KERN: the parameter tables. Byte targets and curves follow the harvested machines
// (machines/*.cpp prepare()); the display curves below are the same formulas, so "2.4kHz" on the
// screen is the cutoff the filter runs at.
#include "params.hpp"

#include "machine_tables.hpp"
#include "machines.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace kern {

namespace {

constexpr float b(int byte) { return float(byte) / 127.0f; }

const char* const kFilterModes[] = {"OFF", "LP12", "LP24", "BP12", "BP24", "HP12", "HP24"};
const uint8_t kFilterModeBytes[] = {0, 19, 37, 55, 74, 92, 110};   // chain mode_from: byte*7/128
const char* const kVaModes[] = {"LP24", "LP12", "BP12", "HP12"};
const uint8_t kVaModeBytes[] = {0, 64, 96, 112};                   // va_mode_from
const char* const kClap[] = {"OFF", "CLAP 3", "CLAP 4"};
const uint8_t kClapBytes[] = {0, 64, 100};                         // snare: <43, <85, else
const char* const kGroups[] = {"NONE", "GRP 1", "GRP 2", "GRP 3", "GRP 4"};
const uint8_t kGroupBytes[] = {0, 38, 64, 89, 115};                // hat: byte*5/128
const char* const kOnOff[] = {"OFF", "ON"};
const char* const kChordNames[kChords] = {"OFF", "MINOR", "MAJOR", "MIN7", "MAJ7", "SUS2", "SUS4", "MIN9", "FIFTH", "OCTAVE"};
const int8_t kChordNotes[kChords][4] = {
    {0, 0, 0, 0}, {3, 7, 0, 0}, {4, 7, 0, 0}, {3, 7, 10, 0}, {4, 7, 11, 0},
    {2, 7, 0, 0}, {5, 7, 0, 0}, {3, 7, 10, 14}, {7, 12, 0, 0}, {12, 0, 0, 0},
};

#define P(name, fmt, tgt, steps, bip, def) {name, Fmt::fmt, uint8_t(tgt), steps, bip, def, 0, 0, nullptr, nullptr}
#define PC(name, fmt, tgt, def, lo, oct) {name, Fmt::fmt, uint8_t(tgt), 0, 0, def, lo, oct, nullptr, nullptr}
#define PE(name, tgt, names, bytes, def) {name, Fmt::Enum, uint8_t(tgt), uint8_t(sizeof(names) / sizeof(names[0])), 0, def, 0, 0, names, bytes}
#define NONE {"", Fmt::None, kTgtNone, 0, 0, 0.0f, 0, 0, nullptr, nullptr}

// Banks 2 and 3: the same on every machine.
#define COMMON_FX                                                              \
    P("DELAY", Percent, 14, 0, 0, 0.0f), P("REVERB", Percent, 15, 0, 0, 0.0f), \
    P("CHORUS", Percent, kTgtChorus, 0, 0, 0.0f), P("PAN", Pan, 13, 0, 1, 0.5f),  \
    P("DUCK", Percent, kTgtDuck, 0, 0, 0.0f),                                 \
    {"LFO RATE", Fmt::LfoRate, kTgtLfoRate, kLfoRates, 0, 0.5625f, 0, 0, nullptr, nullptr}, \
    P("LFO DEPTH", Bipolar, kTgtLfoDepth, 0, 1, 0.5f),                         \
    {"LFO DEST", Fmt::LfoDest, kTgtLfoDest, kLfoDests, 0, 0.0f, 0, 0, nullptr, nullptr}
#define COMMON_TRIG                                                            \
    P("NOTE", Note, kTgtNote, 128, 0, (60.0f + 0.5f) / 128.0f),                \
    P("VELOCITY", Velocity, kTgtVelocity, 127, 0, (99.0f + 0.5f) / 127.0f),    \
    P("LENGTH", Length, kTgtLength, kLengths, 0, (kDefaultLengthIndex + 0.5f) / kLengths), \
    P("PROB", Prob, kTgtProb, 101, 0, 1.0f),                                   \
    {"SLIDE", Fmt::OnOff, kTgtSlide, 2, 0, 0.25f, 0, 0, kOnOff, nullptr},      \
    {"ACCENT", Fmt::OnOff, kTgtAccent, 2, 0, 0.25f, 0, 0, kOnOff, nullptr},    \
    P("STEPS", Steps, kTgtSteps, kTrackSteps, 0, (15.0f + 0.5f) / kTrackSteps),    \
    P("TRANSPOSE", Semis, kTgtTranspose, 49, 1, 0.5f)
// Bank 1 of the drums: the insert chain (chain.cpp: 4 DRV 5 CUT 6 RES 7 MOD 12 LOF), WIDTH, VOLUME.
#define DRUM_FILTER(drv)                                                       \
    {"DRIVE", Fmt::Drive, 4, 0, 0, b(drv), 0, 0, nullptr, nullptr},           \
    PC("CUTOFF", Hz, 5, 1.0f, 20.0f, 9.8138f), P("RESO", Percent, 6, 0, 0, b(20)), \
    PE("F.MODE", 7, kFilterModes, kFilterModeBytes, 0.5f / 7.0f),             \
    {"LOFI", Fmt::Lofi, 12, 0, 0, 0.0f, 0, 0, nullptr, nullptr},              \
    P("WIDTH", Percent, kTgtWidth, 0, 0, 0.0f), NONE,                          \
    P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f)

// KICK's SOUND bank is the kick's body, beater and punch (KERN, 2026-12-12): SWEEP / SWP TIME
// the pitch drop, CLICK the beater (machines/kick.cpp CLK + TCK), DIRT a real drive on the body,
// PUNCH the knock layer (KNK, which was a hidden byte). LEVEL moved to bank 1's free knob 7
// (core/projfile.cpp moves it in older files).
#define DRUM_FILTER_LEVEL(drv, level)                                          \
    {"DRIVE", Fmt::Drive, 4, 0, 0, b(drv), 0, 0, nullptr, nullptr},           \
    PC("CUTOFF", Hz, 5, 1.0f, 20.0f, 9.8138f), P("RESO", Percent, 6, 0, 0, b(20)), \
    PE("F.MODE", 7, kFilterModes, kFilterModeBytes, 0.5f / 7.0f),             \
    {"LOFI", Fmt::Lofi, 12, 0, 0, 0.0f, 0, 0, nullptr, nullptr},              \
    P("WIDTH", Percent, kTgtWidth, 0, 0, 0.0f), P("LEVEL", Percent, 11, 0, 0, b(level)), \
    P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f)
}  // namespace
namespace machine_tables {
const ParamDef kKick[kTrackParams] = {
    PC("TUNE", Hz, 0, b(55), 25.0f, 2.2572390f), P("SWEEP", Percent, 1, 0, 0, b(80)),
    PC("SWP TIME", Ms, 2, b(48), 8.0f, 4.0f), P("CLICK", Percent, 3, 0, 0, b(88)),
    P("DECAY", Percent, 8, 0, 0, b(82)), P("TONE", Percent, 9, 0, 0, b(64)),
    P("DIRT", Percent, 10, 0, 0, b(40)), P("PUNCH", Percent, 24, 0, 0, b(110)),
    DRUM_FILTER_LEVEL(28, 108), COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
namespace {
}  // namespace
namespace machine_tables {
const ParamDef kSnare[kTrackParams] = {
    PC("TUNE", Hz, 0, b(64), 90.0f, 2.2860100f), P("SNAPPY", Percent, 1, 0, 0, b(70)),
    {"TONE", Fmt::Semis, 2, 0, 1, b(70), 24.0f, 0, nullptr, nullptr},
    PE("CLAP", 3, kClap, kClapBytes, 0.5f / 3.0f),
    P("DECAY", Percent, 8, 0, 0, b(50)), PC("SPREAD", Ms, 9, b(28), 0, 0),
    P("BODY", Percent, 10, 0, 0, b(40)), P("LEVEL", Percent, 11, 0, 0, b(100)),
    DRUM_FILTER(0), COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
namespace {
}  // namespace
namespace machine_tables {
const ParamDef kHat[kTrackParams] = {
    PC("TUNE", Hz, 0, b(64), 180.0f, 2.3844930f), P("TONE", Percent, 1, 0, 0, b(110)),
    P("NOISE", Percent, 2, 0, 0, b(90)), P("DETUNE", Percent, 3, 0, 0, b(64)),
    P("DECAY", Percent, 8, 0, 0, b(22)), PC("CHOKE", Ms, 9, b(64), 2.0f, 5.9068906f),
    PE("GROUP", 10, kGroups, kGroupBytes, 2.5f / 5.0f), P("LEVEL", Percent, 11, 0, 0, b(77)),
    DRUM_FILTER(0), COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
namespace {
}  // namespace
namespace machine_tables {
const ParamDef kPerc[kTrackParams] = {
    PC("TUNE", Hz, 0, b(76), 48.0f, 5.2463700f), P("RATIO", Percent, 1, 0, 0, b(48)),
    P("INDEX", Percent, 2, 0, 0, b(45)), PC("IDX DECAY", Ms, 3, b(20), 2.0f, 7.6438562f),
    PC("DECAY", Ms, 8, b(16), 4.0f, 7.2288187f), {"SWEEP", Fmt::Semis, 9, 0, 0, b(30), -84.0f, 0, nullptr, nullptr},
    PC("SWP TIME", Ms, 10, b(10), 1.0f, 7.6438562f), P("LEVEL", Percent, 11, 0, 0, b(106)),
    DRUM_FILTER(0), COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
namespace {
// VA: va.cpp 0 TUN 1 MOD 2 CUT 3 RES 4 FDE 8 DEC 9 ENV 10 GLD 11 LVL, ASR 24-27, OSC 28-31.
#define VA_SOUND(third, last)                                                  \
    {"TUNE", Fmt::Semis, 0, 0, 1, 0.5f, 24.0f, 0, nullptr, nullptr},          \
    {"WAVE", Fmt::Pulse, 28, 0, 0, 0.0f, 0, 0, nullptr, nullptr},             \
    {"OSC 2", Fmt::Osc2, 29, 0, 0, 0.0f, 0, 0, nullptr, nullptr},             \
    third, PC("CUTOFF", Hz, 2, b(58), 35.0f, 8.4214f), \
    P("RESO", Percent, 3, 0, 0, b(56)),                                        \
    {"ENV AMT", Fmt::Semis, 9, 0, 0, b(72), -66.0f, 0, nullptr, nullptr}, last
#define VA_FILTER                                                              \
    PE("F.MODE", 1, kVaModes, kVaModeBytes, 0.125f),                           \
    PC("FLT DECAY", Ms, 4, b(45), 15.0f, 7.3219f), P("DRIVE", Percent, 31, 0, 0, b(30)), \
    PC("ATTACK", Ms, 24, 0.0f, 2.5f, 10.9658f), PC("DECAY", Ms, 8, b(46), 15.0f, 7.3219f), \
    P("SUSTAIN", Percent, 25, 0, 0, 0.0f), PC("RELEASE", Ms, 26, 0.0f, 60.0f, 7.0589f), \
    P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f)

}  // namespace
namespace machine_tables {
const ParamDef kVa[kTrackParams] = {
    VA_SOUND(P("SUB", Percent, 30, 0, 0, b(80)), PC("GLIDE", Ms, 10, 0.0f, 4.0f, 7.0f)), VA_FILTER, COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
namespace {
}  // namespace
namespace machine_tables {
const ParamDef kVaPoly[kTrackParams] = {
    // A sub under every voice of a chord is mud: VA POLY's third knob is the CHORD instead.
    VA_SOUND(PE("CHORD", kTgtChord, kChordNames, nullptr, 0.5f / kChords),
             P("DETUNE", Percent, 10, 0, 0, b(28))),
    VA_FILTER, COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
namespace {

// POLYWERK (machines/werk/polywerk.hpp, docs/concept/12 section 4): PRESET picks one of PolyWerk's
// factory presets (the engine reads its index, kTgtPreset); the other 14 knobs move the preset's
// values and leave it exactly as it is at their centre: TrackParams bytes 0-3, 8, 9, 11 and 24-30
// (PolyWerk::kKnobByte), curves in PolyWerk::apply_knob. WAVE and UNISON start with the preset's
// own; each of their steps sends the middle of its byte range, as PolyWerk::wave_byte does (core
// includes no machine header).
#include "polywerk_presets.inc"
// Names as pf::builtinName gives them (third_party/polywerk/dsp/wavetable.cpp), upper case, at most
// 10 characters (Square Sync and Reso Square shortened).
const char* const kPwWaves[37] = {
    "PRESET", "SINE", "TRIANGLE", "SAW", "SQUARE", "PULSE", "NOISE", "CLASSIC", "PWM", "SYNC", "FORMANT",
    "SQR SYNC", "RESO SAW", "RESO SQR", "HARMONICS", "COMB SAW", "FOLD", "PHASE DIST", "CZ RESO",
    "FM RATIO 1", "FM RATIO 2", "FM RATIO 3", "FM TINE", "DIGITAL", "BITCRUSH", "CHIP", "VOWELS",
    "CHOIR", "GROWL", "ORGAN", "E-PIANO", "STRINGS", "BRASS", "REED", "PLUCK", "MALLET", "BELL",
};
#define PW_WAVE_BYTE(i) uint8_t(((i) * 128 + 64) / 37)
#define PW_WAVE_ROW(i) PW_WAVE_BYTE(i), PW_WAVE_BYTE(i + 1), PW_WAVE_BYTE(i + 2), PW_WAVE_BYTE(i + 3), \
                       PW_WAVE_BYTE(i + 4), PW_WAVE_BYTE(i + 5)
const uint8_t kPwWaveBytes[37] = {PW_WAVE_ROW(0), PW_WAVE_ROW(6), PW_WAVE_ROW(12), PW_WAVE_ROW(18),
                                  PW_WAVE_ROW(24), PW_WAVE_ROW(30), PW_WAVE_BYTE(36)};
const char* const kPwUnison[5] = {"PRESET", "1", "2", "3", "4"};
const uint8_t kPwUnisonBytes[5] = {12, 38, 64, 89, 115};   // the middle of byte * 5 / 128
constexpr int kPwDefaultPreset = 2;                         // INIT POLY
#define PW_OFFSET(name, tgt) P(name, Bipolar, tgt, 0, 1, 0.5f)
}  // namespace
namespace machine_tables {
const ParamDef kPolyWerk[kTrackParams] = {
    {"PRESET", Fmt::Enum, kTgtPreset, uint8_t(KERN_POLYWERK_PRESETS), 0, (kPwDefaultPreset + 0.5f) / KERN_POLYWERK_PRESETS,
     0, 0, kPolyWerkPresetNames, nullptr},
    {"TUNE", Fmt::Semis, 0, 0, 1, 0.5f, 24.0f, 0, nullptr, nullptr},
    PE("WAVE", 1, kPwWaves, kPwWaveBytes, 0.5f / 37.0f),
    PW_OFFSET("POSITION", 2), PW_OFFSET("DETUNE", 3),
    PE("UNISON", 8, kPwUnison, kPwUnisonBytes, 0.5f / 5.0f),
    PW_OFFSET("OSC 2", 9), PW_OFFSET("DRIVE", 11),
    {"CUTOFF", Fmt::Semis, 24, 0, 1, 0.5f, 48.0f, 0, nullptr, nullptr},   // +-4 octaves
    PW_OFFSET("RESO", 25), PW_OFFSET("ENV AMT", 26),
    PW_OFFSET("ATTACK", 27), PW_OFFSET("DECAY", 28), PW_OFFSET("SUSTAIN", 29), PW_OFFSET("RELEASE", 30),
    P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f),
    COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
namespace {
static_assert(KERN_POLYWERK_PRESETS <= 255, "ParamDef::steps is a byte");

// SUBWERK (machines/werk/subwerk.hpp, docs/concept/12 section 4): PRESET picks one of SubWerk's 108
// factory presets (kTgtPreset); the other 14 knobs move the preset's values and leave it exactly as it
// is at their centre, in the bytes POLYWERK uses (SubWerk::kKnobByte), curves in SubWerk::apply_knob.
#include "subwerk_presets.inc"
constexpr int kSwDefaultPreset = 1;   // INIT BASS
}  // namespace
namespace machine_tables {
const ParamDef kSubWerk[kTrackParams] = {
    {"PRESET", Fmt::Enum, kTgtPreset, uint8_t(KERN_SUBWERK_PRESETS), 0, (kSwDefaultPreset + 0.5f) / KERN_SUBWERK_PRESETS,
     0, 0, kSubWerkPresetNames, nullptr},
    {"TUNE", Fmt::Semis, 0, 0, 1, 0.5f, 24.0f, 0, nullptr, nullptr},
    PW_OFFSET("WAVE 1", 1), PW_OFFSET("WAVE 2", 2), PW_OFFSET("OSC 2", 3),
    PW_OFFSET("SUB", 8), PW_OFFSET("NOISE", 9), PW_OFFSET("FEEDBACK", 11),
    {"CUTOFF", Fmt::Semis, 24, 0, 1, 0.5f, 48.0f, 0, nullptr, nullptr},   // +-4 octaves
    PW_OFFSET("RESO", 25), PW_OFFSET("ENV AMT", 26), PW_OFFSET("DRIVE", 27),
    PW_OFFSET("ATTACK", 28), PW_OFFSET("DECAY", 29), PW_OFFSET("RELEASE", 30),
    P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f),
    COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
namespace {
static_assert(KERN_SUBWERK_PRESETS <= 255, "ParamDef::steps is a byte");
// SAMPLER (machines/sampler.hpp, docs/concept/15-sampler.md §2): bytes 0-3 and 8-11 the sound,
// 24-27 the amp envelope; the insert chain's filter on 5-7 as on the drums. Enums without byte
// tables: the machine reads byte * steps / 128.
const char* const kSmpModes[] = {"ONE", "SLICE", "MULTI"};
const char* const kSmpSlices[] = {"AUTO", "2", "4", "8", "12", "16", "24", "32", "48", "64"};
const char* const kSmpPlay[] = {"ONE SHOT", "GATE", "LOOP", "REVERSE"};
}  // namespace
namespace machine_tables {
const ParamDef kSampler[kTrackParams] = {
    {"TUNE", Fmt::Semis, 0, 49, 1, 0.5f, 24.0f, 0, nullptr, nullptr},
    {"FINE", Fmt::Semis, 1, 0, 1, 0.5f, 0.5f, 0, nullptr, nullptr},
    PE("MODE", 2, kSmpModes, nullptr, 0.5f / 3.0f),
    PE("SLICES", 3, kSmpSlices, nullptr, 0.5f / 10.0f),
    P("START", Percent, 8, 0, 0, 0.0f), P("LENGTH", Percent, 9, 0, 0, 1.0f),
    PE("PLAY", 10, kSmpPlay, nullptr, 0.5f / 4.0f),
    P("VEL>LEVEL", Percent, 11, 0, 0, b(64)),
    PC("ATTACK", Ms, 24, 0.0f, 0.5f, 12.0f), PC("DECAY", Ms, 25, b(64), 5.0f, 10.0f),
    P("SUSTAIN", Percent, 26, 0, 0, 1.0f), PC("RELEASE", Ms, 27, b(40), 5.0f, 10.0f),
    PC("CUTOFF", Hz, 5, 1.0f, 20.0f, 9.8138f), P("RESO", Percent, 6, 0, 0, b(20)),
    PE("F.MODE", 7, kFilterModes, kFilterModeBytes, 0.5f / 7.0f),
    P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f),
    COMMON_FX, COMMON_TRIG,
};
// RACK (docs/concept/55-drum-rack.md §2): the SAMPLER's voice with a pad a zone. The knobs are the whole
// rack's (the pads' own tune, level, pan, decay, play mode, start and choke group live with the zones and
// are edited by Cmd::RackPad); the SAMPLER's MODE .. PLAY are unmapped. TUNE and FINE move every pad.
const ParamDef kRack[kTrackParams] = {
    {"TUNE", Fmt::Semis, 0, 49, 1, 0.5f, 24.0f, 0, nullptr, nullptr},
    {"FINE", Fmt::Semis, 1, 0, 1, 0.5f, 0.5f, 0, nullptr, nullptr},
    P("VEL>LEVEL", Percent, 11, 0, 0, b(64)),
    NONE, NONE, NONE, NONE, NONE,
    PC("ATTACK", Ms, 24, 0.0f, 0.5f, 12.0f), PC("DECAY", Ms, 25, b(64), 5.0f, 10.0f),
    P("SUSTAIN", Percent, 26, 0, 0, 1.0f), PC("RELEASE", Ms, 27, b(40), 5.0f, 10.0f),
    PC("CUTOFF", Hz, 5, 1.0f, 20.0f, 9.8138f), P("RESO", Percent, 6, 0, 0, b(20)),
    PE("F.MODE", 7, kFilterModes, kFilterModeBytes, 0.5f / 7.0f),
    P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f),
    COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
namespace {
// MIDI (machines/midi.hpp): bytes 0-3 channel, program, PRG SEND, bend; 8-11 the four CC lanes'
// values; 24-27 their numbers; 28 the port. Every discrete knob has a byte table, so the machine
// reads the value itself (channel 16 is byte 15, program 128 byte 127) and never rounds
// byte * steps / 128. The defaults send nothing: no program, the bend at its centre, every lane off.
struct IdentityBytes {
    uint8_t v[128];
    constexpr IdentityBytes() : v() {
        for (int i = 0; i < 128; i++) v[i] = uint8_t(i);
    }
};
constexpr IdentityBytes kMidiIndexBytes{};   // index i sends byte i
const char* const kMidiPorts[] = {"DIN", "USB", "DIN+USB"};
const uint8_t kMidiPortBytes[] = {1, 2, 3};  // ipc/commands.hpp kMidiDestDin, Usb, Both
#define MIDI_CC_VAL(name, tgt) {name, Fmt::CcVal, tgt, 0, 0, 0.0f, 0, 0, nullptr, nullptr}
#define MIDI_CC_NUM(name, tgt) {name, Fmt::CcNum, tgt, 121, 0, 0.5f / 121.0f, 0, 0, nullptr, kMidiIndexBytes.v}
}  // namespace
namespace machine_tables {
const ParamDef kMidi[kTrackParams] = {
    {"CHANNEL", Fmt::Steps, 0, 16, 0, 0.5f / 16.0f, 0, 0, nullptr, kMidiIndexBytes.v},
    {"PROGRAM", Fmt::Steps, 1, 128, 0, 0.5f / 128.0f, 0, 0, nullptr, kMidiIndexBytes.v},
    {"PRG SEND", Fmt::OnOff, 2, 2, 0, 0.25f, 0, 0, kOnOff, kMidiIndexBytes.v},
    P("BEND", Bipolar, 3, 0, 1, 0.5f),
    MIDI_CC_VAL("CC A", 8), MIDI_CC_VAL("CC B", 9), MIDI_CC_VAL("CC C", 10), MIDI_CC_VAL("CC D", 11),
    MIDI_CC_NUM("CC A NUM", 24), MIDI_CC_NUM("CC B NUM", 25), MIDI_CC_NUM("CC C NUM", 26),
    MIDI_CC_NUM("CC D NUM", 27),
    PE("PORT", 28, kMidiPorts, kMidiPortBytes, 0.5f / 3.0f),
    NONE, NONE,
    P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f),
    COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
namespace {
// LOOP (machines/loop.hpp, docs/concept/17-loop.md): bytes 0-3 and 8-11 the loop, 24-27 grain and
// level; the insert chain's filter on 5-7 as on the SAMPLER. Every discrete knob sends its index
// as the byte (the MIDI machine's identity table), so the machine never rounds byte * steps / 128.
const char* const kLoopSyncNames[] = {"REPITCH", "BEATS", "SMOOTH"};
const char* const kLoopBeatNames[] = {"AUTO", "1 BEAT", "2 BEATS", "3 BEATS", "4 BEATS", "6 BEATS", "8 BEATS",
                                      "12 BEATS", "16 BEATS", "24 BEATS", "32 BEATS", "48 BEATS", "64 BEATS"};
const char* const kLoopLengthNames[] = {"ALL", "1/4 BEAT", "1/2 BEAT", "1 BEAT", "2 BEATS", "3 BEATS", "4 BEATS",
                                        "6 BEATS", "8 BEATS", "12 BEATS", "16 BEATS", "24 BEATS", "32 BEATS",
                                        "48 BEATS", "64 BEATS"};
const char* const kLoopSliceNames[] = {"2", "4", "8", "16", "32", "64"};
const char* const kLoopPlayNames[] = {"LOOP", "LOOP REV", "GATE", "GATE REV"};
const char* const kLoopGrainNames[] = {"1/32", "1/16", "1/8", "1/4"};
#define LOOP_E(name, tgt, names, at) \
    PE(name, tgt, names, kMidiIndexBytes.v, (float(at) + 0.5f) / float(sizeof(names) / sizeof(names[0])))
}  // namespace
namespace machine_tables {
const ParamDef kLoop[kTrackParams] = {
    {"TUNE", Fmt::Semis, 0, 49, 1, 0.5f, 24.0f, 0, nullptr, nullptr},
    {"FINE", Fmt::Semis, 1, 0, 1, 0.5f, 0.5f, 0, nullptr, nullptr},
    LOOP_E("SYNC", 2, kLoopSyncNames, 1), LOOP_E("BEATS", 3, kLoopBeatNames, 0),
    {"START", Fmt::Beat16, 8, 128, 0, 0.5f / 128.0f, 0, 0, nullptr, kMidiIndexBytes.v},
    LOOP_E("LENGTH", 9, kLoopLengthNames, 0), LOOP_E("SLICES", 10, kLoopSliceNames, 3),
    LOOP_E("PLAY", 11, kLoopPlayNames, 0),
    LOOP_E("GRAIN", 27, kLoopGrainNames, 1),
    PC("ATTACK", Ms, 24, 0.0f, 1.0f, 11.0f), PC("RELEASE", Ms, 25, b(30), 5.0f, 10.0f),
    P("VEL>LEVEL", Percent, 26, 0, 0, b(64)),
    PC("CUTOFF", Hz, 5, 1.0f, 20.0f, 9.8138f), P("RESO", Percent, 6, 0, 0, b(20)),
    PE("F.MODE", 7, kFilterModes, kFilterModeBytes, 0.5f / 7.0f),
    P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f),
    COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
#undef LOOP_E
namespace {
// GRAIN (machines/grain.hpp, docs/concept/18-grain.md): bytes 0-3 and 8-11 the grains, 24-27 the
// stream's envelope, PLAY and WINDOW; the insert chain's filter on 5-7 as on the SAMPLER. The two
// discrete knobs send their index as the byte, as LOOP's do.
const char* const kGrainPlayNames[] = {"GATE", "HOLD", "GATE REV", "HOLD REV"};
const char* const kGrainWindowNames[] = {"SMOOTH", "PERC", "FLAT"};
#define GRAIN_E(name, tgt, names, at) \
    PE(name, tgt, names, kMidiIndexBytes.v, (float(at) + 0.5f) / float(sizeof(names) / sizeof(names[0])))
}  // namespace
namespace machine_tables {
const ParamDef kGrain[kTrackParams] = {
    {"TUNE", Fmt::Semis, 0, 49, 1, 0.5f, 24.0f, 0, nullptr, nullptr},
    P("POSITION", Percent, 1, 0, 0, 0.0f), P("SPRAY", Percent, 2, 0, 0, b(25)),
    PC("SIZE", Ms, 3, b(72), 5.0f, 7.6439f),
    PC("DENSITY", Hz, 8, b(78), 1.0f, 7.0f), P("SCAN", Bipolar, 9, 0, 1, 0.5f),
    P("PITCH RND", Percent, 10, 0, 0, 0.0f), P("SPREAD", Percent, 11, 0, 0, b(64)),
    PC("ATTACK", Ms, 24, b(50), 1.0f, 11.0f), PC("RELEASE", Ms, 25, b(75), 5.0f, 10.0f),
    GRAIN_E("PLAY", 26, kGrainPlayNames, 0), GRAIN_E("WINDOW", 27, kGrainWindowNames, 0),
    PC("CUTOFF", Hz, 5, 1.0f, 20.0f, 9.8138f), P("RESO", Percent, 6, 0, 0, b(20)),
    PE("F.MODE", 7, kFilterModes, kFilterModeBytes, 0.5f / 7.0f),
    P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f),
    COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
#undef GRAIN_E
#undef MIDI_CC_VAL
#undef MIDI_CC_NUM
namespace {
// The middle byte of each of N equal bins (byte * N / 128): what a machine that decodes a discrete
// knob by `byte * N >> 7` reads back as the same index.
template <int N>
struct BinBytes {
    uint8_t v[N];
    constexpr BinBytes() : v() {
        for (int i = 0; i < N; i++) v[i] = uint8_t((i * 128 + 64) / N);
    }
};
// WAVE MONO and WAVE POLY (machines/va.cpp's WAVE pair, docs/concept/19-fm4-wave.md): VA MONO and
// VA POLY with a wavetable where the two oscillators were. Bytes as va.cpp's table: 0 TBL 1 POS
// 2 CUT 3 RES 4 FDE 8 DEC 9 ENV 10 MOT 11 LVL; ASR 24-26; OSC 28 WRP 29 DET 30 SUB 31 GLD (MONO)
// or DRV (POLY); SCN 40 MOD 41 SPD 42 END 43 CRV. The voice filter is LP24, fixed.
// Table names as machines/wavetable.cpp kRecipes (core includes no machine header).
const char* const kWaveTableNames[16] = {
    "CLASSIC", "PWM", "SYNC", "FORMANT", "RESO SAW", "HARMONICS", "FOLD", "PHASE DIST",
    "FM RATIO", "FM TINE", "DIGITAL", "VOWELS", "GROWL", "E-PIANO", "PLUCK", "MALLET",
};
constexpr BinBytes<16> kWaveTableBytes{};   // va_wave_table: byte >> 3
// SCN's modes (machines/va.hpp ScanMode; the byte is the mode's number).
const char* const kScanModeNames[10] = {"OFF", "FORWARD", "REVERSE", "LOOP", "LOOP REV",
                                        "PING-PONG", "RETURN", "SINE", "RANDOM", "DRIFT"};
// SCN SPD: the tempo-synced half of the LFO's RAT (machines/lfo.cpp kSyncNames), longest first;
// byte 64 + 4 i + 2, the middle of each division's four counts. The free-running half (bytes
// 0-63) is left out on purpose: a scan that keeps the bar is the one a groovebox wants.
const char* const kScanRateNames[16] = {"8 BARS", "4 BARS", "2 BARS", "1 BAR", "1/2.", "1/2", "1/4.", "1/2T",
                                        "1/4", "1/8.", "1/4T", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
const uint8_t kScanRateBytes[16] = {66, 70, 74, 78, 82, 86, 90, 94, 98, 102, 106, 110, 114, 118, 122, 126};
#define WAVE_SOUND(third, last)                                                \
    PE("TABLE", 0, kWaveTableNames, kWaveTableBytes.v, 0.5f / 16.0f),          \
    P("POSITION", Percent, 1, 0, 0, 0.0f),                                     \
    PE("SCAN", 40, kScanModeNames, kMidiIndexBytes.v, 0.5f / 10.0f), third,    \
    PC("CUTOFF", Hz, 2, b(70), 35.0f, 8.4214f), P("RESO", Percent, 3, 0, 0, b(30)), \
    {"ENV AMT", Fmt::Semis, 9, 0, 0, b(50), -66.0f, 0, nullptr, nullptr}, last
#define WAVE_FILTER(last_env)                                                  \
    PE("SCAN RATE", 41, kScanRateNames, kScanRateBytes, 3.5f / 16.0f),         \
    P("SCAN END", Percent, 42, 0, 0, 1.0f), P("WARP", Percent, 28, 0, 0, 0.0f), \
    P("DETUNE", Percent, 29, 0, 0, 0.0f),                                      \
    PC("ATTACK", Ms, 24, 0.0f, 2.5f, 10.9658f), PC("DECAY", Ms, 8, b(60), 15.0f, 7.3219f), \
    last_env, P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f)

// FM4 (machines/fm4.hpp, KERN's own): 0 ALG 1 RTA 2 RTB 3 IDX 8 DEC 9 MDC 10 FBK 11 LVL, 24 ATK
// 25 SUS 26 REL 27 MAT 28 DET 29 RTC 30 MSU 31 VIX, 40 TLT; the insert chain's filter on 5-7.
const char* const kFm4Algos[8] = {"4>3>2>1", "3+4>2>1", "3>2+4>1", "4>3+2>1", "4>3, 2>1", "4>1,2,3", "4>3, 1, 2",
                                  "1+2+3+4"};
constexpr BinBytes<8> kFm4AlgoBytes{};
// fm4.cpp kFm4RatioTable, as the screen says them.
const char* const kFm4Ratios[24] = {"x0.25", "x0.5", "x0.75", "x1", "x1.41", "x1.5", "x2", "x2.5",
                                    "x2.76", "x3", "x3.5", "x4", "x4.5", "x5", "x5.41", "x6",
                                    "x7", "x8", "x9", "x10", "x11", "x12", "x14", "x16"};
constexpr BinBytes<24> kFm4RatioBytes{};
#define FM4_RATIO(name, tgt, at) PE(name, tgt, kFm4Ratios, kFm4RatioBytes.v, (float(at) + 0.5f) / 24.0f)

// The keys machines (machines/keys.hpp, docs/concept/33-keys-acid.md) and ACID (machines/acid.hpp, 33 §5).
const char* const kEpTypeNames[2] = {"TINE", "REED"};
constexpr BinBytes<2> kEpTypeBytes{};
const char* const kLeslieNames[3] = {"STOP", "SLOW", "FAST"};
constexpr BinBytes<3> kLeslieBytes{};
const char* const kPercNames[5] = {"OFF", "2ND FAST", "2ND SLOW", "3RD FAST", "3RD SLOW"};
constexpr BinBytes<5> kPercBytes{};
// A drawbar's nine positions: the byte each sends (machines/keys.cpp org_bar_gain reads byte * 8 / 127).
const uint8_t kDrawbarBytes[9] = {0, 16, 32, 48, 63, 79, 95, 111, 127};
#define DRAWBAR(name, tgt, at) {name, Fmt::Drawbar, uint8_t(tgt), 9, 0, (float(at) + 0.5f) / 9.0f, 0, 0, nullptr, kDrawbarBytes}
#define KEYS_VOLUME P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f)
}  // namespace
namespace machine_tables {
const ParamDef kWave[kTrackParams] = {
    WAVE_SOUND(P("SUB", Percent, 30, 0, 0, b(60)), PC("GLIDE", Ms, 31, 0.0f, 4.0f, 7.0f)),
    WAVE_FILTER(P("SUSTAIN", Percent, 25, 0, 0, 0.0f)), COMMON_FX, COMMON_TRIG,
};
const ParamDef kWavePoly[kTrackParams] = {
    // CHORD third, as VA POLY; a pad wants its RELEASE where SUSTAIN's is held.
    WAVE_SOUND(PE("CHORD", kTgtChord, kChordNames, nullptr, 0.5f / kChords),
               PC("RELEASE", Ms, 26, b(50), 60.0f, 7.0589f)),
    WAVE_FILTER(P("SUSTAIN", Percent, 25, 0, 0, b(90))), COMMON_FX, COMMON_TRIG,
};
const ParamDef kFm4[kTrackParams] = {
    PE("ALGO", 0, kFm4Algos, kFm4AlgoBytes.v, 0.5f / 8.0f),
    FM4_RATIO("RATIO A", 1, 3), FM4_RATIO("RATIO B", 2, 3),
    PE("CHORD", kTgtChord, kChordNames, nullptr, 0.5f / kChords),
    P("INDEX", Percent, 3, 0, 0, b(50)), PC("MOD DECAY", Ms, 9, b(70), 5.0f, 9.9658f),
    P("FEEDBACK", Percent, 10, 0, 0, 0.0f), FM4_RATIO("RATIO C", 29, 3),
    PC("CUTOFF", Hz, 5, 1.0f, 20.0f, 9.8138f), P("RESO", Percent, 6, 0, 0, b(20)),
    PE("F.MODE", 7, kFilterModes, kFilterModeBytes, 1.5f / 7.0f),
    PC("ATTACK", Ms, 24, 0.0f, 1.0f, 12.2877f), PC("DECAY", Ms, 8, b(80), 10.0f, 9.6439f),
    P("SUSTAIN", Percent, 25, 0, 0, 0.0f), PC("RELEASE", Ms, 26, b(60), 5.0f, 10.6439f),
    P("VOLUME", Db, kTgtVolume, 0, 0, 0.7071f),
    COMMON_FX, COMMON_TRIG,
};
const ParamDef kEpiano[kTrackParams] = {
    PE("TYPE", 0, kEpTypeNames, kEpTypeBytes.v, 0.25f), P("TONE", Percent, 1, 0, 0, b(70)),
    P("BARK", Percent, 2, 0, 0, b(50)), PE("CHORD", kTgtChord, kChordNames, nullptr, 0.5f / kChords),
    PC("DECAY", Ms, 8, b(70), 250.0f, 5.8f), P("BELL", Percent, 9, 0, 0, b(60)),
    P("HAMMER", Percent, 10, 0, 0, b(45)), PC("RELEASE", Ms, 26, b(60), 10.0f, 8.2f),
    PC("CUTOFF", Hz, 5, 1.0f, 20.0f, 9.8138f), P("RESO", Percent, 6, 0, 0, b(20)),
    PE("F.MODE", 7, kFilterModes, kFilterModeBytes, 1.5f / 7.0f),
    PC("TREM RATE", RateHz, 28, b(60), 0.3f, 5.06f), P("TREM DEPTH", Percent, 29, 0, 0, 0.0f),
    P("VEL>TONE", Percent, 31, 0, 0, b(80)), P("KEYTRACK", Percent, 40, 0, 0, b(45)), KEYS_VOLUME,
    COMMON_FX, COMMON_TRIG,
};
const ParamDef kOrgan[kTrackParams] = {
    DRAWBAR("16'", 0, 8), DRAWBAR("5 1/3'", 1, 0), DRAWBAR("8'", 2, 8), DRAWBAR("4'", 3, 0),
    DRAWBAR("2 2/3'", 40, 0), DRAWBAR("2'", 41, 0), DRAWBAR("1'", 30, 0),
    PE("CHORD", kTgtChord, kChordNames, nullptr, 0.5f / kChords),
    PE("PERC", 8, kPercNames, kPercBytes.v, 0.5f / 5.0f), P("CLICK", Percent, 9, 0, 0, b(40)),
    P("DRIVE", Percent, 10, 0, 0, b(20)), PE("LESLIE", 27, kLeslieNames, kLeslieBytes.v, 2.5f / 3.0f),
    P("LES DEPTH", Percent, 28, 0, 0, b(90)), PC("ATTACK", Ms, 24, b(20), 1.0f, 5.9f),
    PC("RELEASE", Ms, 26, b(40), 5.0f, 8.2f), KEYS_VOLUME,
    COMMON_FX, COMMON_TRIG,
};
const ParamDef kStrings[kTrackParams] = {
    P("VIOLIN", Percent, 0, 0, 0, b(100)), P("VIOLA", Percent, 1, 0, 0, b(70)), P("CELLO", Percent, 2, 0, 0, b(50)),
    PE("CHORD", kTgtChord, kChordNames, nullptr, 0.5f / kChords),
    P("BRIGHT", Percent, 8, 0, 0, b(64)), P("DETUNE", Percent, 10, 0, 0, b(40)),
    PC("ATTACK", Ms, 24, b(40), 3.0f, 10.0f), PC("RELEASE", Ms, 26, b(60), 20.0f, 7.97f),
    PC("CUTOFF", Hz, 5, 1.0f, 20.0f, 9.8138f), P("RESO", Percent, 6, 0, 0, b(20)),
    PE("F.MODE", 7, kFilterModes, kFilterModeBytes, 1.5f / 7.0f),
    P("ENSEMBLE", Percent, 28, 0, 0, b(90)), PC("ENS RATE", RateHz, 29, b(50), 0.1f, 4.9f),
    P("ENS DEPTH", Percent, 30, 0, 0, b(70)), P("VIBRATO", Percent, 31, 0, 0, b(40)), KEYS_VOLUME,
    COMMON_FX, COMMON_TRIG,
};
const ParamDef kAcid[kTrackParams] = {
    P("WAVE", Percent, 0, 0, 0, 0.0f), PC("CUTOFF", Hz, 1, b(45), 40.0f, 7.49f),
    P("RESO", Percent, 2, 0, 0, b(80)), {"ENV MOD", Fmt::Semis, 3, 0, 0, b(80), -54.0f, 0, nullptr, nullptr},
    PC("DECAY", Ms, 8, b(30), 200.0f, 3.46f), P("ACCENT", Percent, 9, 0, 0, b(100)),
    PC("SLIDE", Ms, 10, b(40), 20.0f, 3.64f), P("SUB", Percent, 30, 0, 0, 0.0f),
    {"DRIVE", Fmt::Percent, 28, 0, 0, 0.0f, 0, 0, nullptr, nullptr}, {"TUNE", Fmt::Semis, 29, 0, 1, 0.5f, 12.0f, 0, nullptr, nullptr},
    P("ACC SWEEP", Percent, 31, 0, 0, b(70)), PC("ATTACK", Ms, 24, b(10), 0.5f, 5.9f),
    PC("RELEASE", Ms, 26, b(40), 5.0f, 6.9f), P("KEYTRACK", Percent, 25, 0, 0, 0.0f), NONE, KEYS_VOLUME,
    COMMON_FX, COMMON_TRIG,
};
const ParamDef kPluck[kTrackParams] = {
    P("EXCITE", Percent, 0, 0, 0, b(40)), P("TONE", Percent, 1, 0, 0, b(70)), P("PICK", Percent, 2, 0, 0, b(25)),
    PE("CHORD", kTgtChord, kChordNames, nullptr, 0.5f / kChords),
    PC("DECAY", Ms, 8, b(70), 50.0f, 9.2f), P("DAMP", Percent, 9, 0, 0, b(40)), P("BODY", Percent, 10, 0, 0, 0.0f),
    PC("RELEASE", Ms, 26, b(60), 20.0f, 7.0f),
    PC("CUTOFF", Hz, 5, 1.0f, 20.0f, 9.8138f), P("RESO", Percent, 6, 0, 0, b(20)),
    PE("F.MODE", 7, kFilterModes, kFilterModeBytes, 1.5f / 7.0f),
    P("VEL>TONE", Percent, 31, 0, 0, b(80)), P("KEYTRACK", Percent, 25, 0, 0, 0.0f),
    {"TUNE", Fmt::Semis, 29, 0, 1, 0.5f, 12.0f, 0, nullptr, nullptr}, P("STRETCH", Percent, 30, 0, 0, 0.0f),
    KEYS_VOLUME,
    COMMON_FX, COMMON_TRIG,
};
const ParamDef kSuper[kTrackParams] = {
    P("DETUNE", Percent, 0, 0, 0, b(70)), P("MIX", Percent, 1, 0, 0, b(80)), P("SUB", Percent, 2, 0, 0, 0.0f),
    PE("CHORD", kTgtChord, kChordNames, nullptr, 0.5f / kChords),
    PC("DECAY", Ms, 8, b(70), 20.0f, 7.97f), P("SUSTAIN", Percent, 25, 0, 0, b(100)),
    PC("ATTACK", Ms, 24, b(20), 0.5f, 12.0f), PC("RELEASE", Ms, 26, b(40), 5.0f, 9.97f),
    PC("CUTOFF", Hz, 9, b(100), 35.0f, 8.4214f), P("RESO", Percent, 10, 0, 0, b(25)),
    {"ENV AMT", Fmt::Semis, 27, 0, 1, 0.5f, 72.0f, 0, nullptr, nullptr}, PC("F.DECAY", Ms, 28, b(60), 20.0f, 7.2f),
    P("KEYTRACK", Percent, 40, 0, 0, b(50)), P("VEL>FLT", Percent, 31, 0, 0, b(40)), P("DRIVE", Percent, 30, 0, 0, 0.0f),
    KEYS_VOLUME,
    COMMON_FX, COMMON_TRIG,
};
const ParamDef kNoise[kTrackParams] = {
    P("COLOR", Percent, 0, 0, 0, b(40)), {"SWEEP", Fmt::Semis, 1, 0, 1, 0.5f, 84.0f, 0, nullptr, nullptr},
    P("DUST", Percent, 2, 0, 0, 0.0f), P("TUNED", Percent, 3, 0, 0, 0.0f),
    PC("ATTACK", Ms, 24, b(30), 1.0f, 13.0f), PC("DECAY", Ms, 8, b(60), 20.0f, 8.97f),
    P("SUSTAIN", Percent, 25, 0, 0, b(100)), PC("RELEASE", Ms, 26, b(60), 5.0f, 10.97f),
    PC("CUTOFF", Hz, 9, b(90), 35.0f, 8.4214f), P("RESO", Percent, 10, 0, 0, b(20)), P("MODE", Percent, 27, 0, 0, 0.0f),
    PC("TIME", Ms, 28, b(60), 50.0f, 8.97f), P("KEYTRACK", Percent, 40, 0, 0, 0.0f),
    P("SPREAD", Percent, 30, 0, 0, b(127)), P("MOTION", Percent, 31, 0, 0, 0.0f),
    KEYS_VOLUME,
    COMMON_FX, COMMON_TRIG,
};
}  // namespace machine_tables
#undef WAVE_SOUND
#undef WAVE_FILTER
#undef FM4_RATIO
#undef DRAWBAR
#undef KEYS_VOLUME
namespace {

const MasterDef kMaster[kMasterParams] = {
    {"VOLUME", 0.85f, 0}, {"SWING", 0.0f, 0}, {"FILTER", 0.5f, 1}, {"COMP", 0.35f, 0},
    {"DLY TIME", (4.0f + 0.5f) / kDelayDivs, 0}, {"DLY FDBK", 0.45f, 0},
    {"REV SIZE", 0.62f, 0}, {"REV TONE", 0.43f, 0},
};
const char* const kDelayDivNames[kDelayDivs] = {"1/32", "1/16", "1/16D", "1/8", "1/8D", "1/4", "1/4D", "1/2"};
const float kDelayDivBeats[kDelayDivs] = {0.125f, 0.25f, 0.375f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f};
const char* const kLfoRateNames[kLfoRates] = {"1/16", "1/8", "1/4", "1/2", "1 BAR", "2 BARS", "4 BARS", "8 BARS"};
const float kLfoRateBars[kLfoRates] = {1.0f / 16, 1.0f / 8, 1.0f / 4, 1.0f / 2, 1, 2, 4, 8};
const float kLengthSteps[kLengths] = {0.125f, 0.25f, 0.5f, 0.75f, 1, 1.5f, 2, 3, 4, 6, 8, 12, 16, 24, 32, -1};

float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN comes out 0

void hz_text(float hz, char* out, int n) {
    if (hz >= 1000.0f) std::snprintf(out, size_t(n), "%.*fkHz", hz >= 10000.0f ? 1 : 2, double(hz / 1000.0f));
    else std::snprintf(out, size_t(n), "%.0fHz", double(hz));
}
void ms_text(float ms, char* out, int n) {
    if (ms >= 1000.0f) std::snprintf(out, size_t(n), "%.2fs", double(ms / 1000.0f));
    else if (ms >= 10.0f) std::snprintf(out, size_t(n), "%.0fms", double(ms));
    else std::snprintf(out, size_t(n), "%.1fms", double(ms));
}

}  // namespace

int polywerk_preset_count() { return KERN_POLYWERK_PRESETS; }
const char* polywerk_preset_name(int i) { return i >= 0 && i < KERN_POLYWERK_PRESETS ? kPolyWerkPresetNames[i] : ""; }
const char* polywerk_preset_category(int i) {
    return i >= 0 && i < KERN_POLYWERK_PRESETS ? kPolyWerkPresetCategories[i] : "";
}

int subwerk_preset_count() { return KERN_SUBWERK_PRESETS; }
const char* subwerk_preset_name(int i) { return i >= 0 && i < KERN_SUBWERK_PRESETS ? kSubWerkPresetNames[i] : ""; }
const char* subwerk_preset_category(int i) {
    return i >= 0 && i < KERN_SUBWERK_PRESETS ? kSubWerkPresetCategories[i] : "";
}

const ParamDef& param_def(MachineId m, int id) {
    static const ParamDef none = NONE;
    const ParamDef* table = machine_desc(m).params;
    if (table == nullptr || id < 0 || id >= kTrackParams) return none;
    return table[id];
}

int param_index(const ParamDef& d, float v) {
    if (d.steps == 0) return 0;
    const int i = int(clamp01(v) * float(d.steps));
    return i >= d.steps ? d.steps - 1 : i;
}
float param_value_of_index(const ParamDef& d, int index) {
    if (d.steps == 0) return 0.0f;
    if (index < 0) index = 0;
    if (index >= d.steps) index = d.steps - 1;
    return (float(index) + 0.5f) / float(d.steps);
}
float param_quantize(const ParamDef& d, float v) {
    return d.steps == 0 ? clamp01(v) : param_value_of_index(d, param_index(d, v));
}
uint8_t param_byte(const ParamDef& d, float v) {
    if (d.bytes != nullptr) return d.bytes[param_index(d, v)];
    return uint8_t(clamp01(v) * 127.0f + 0.5f);
}

int chord_intervals(int chord, int* out) {
    if (chord < 0 || chord >= kChords) return 0;
    int n = 0;
    for (int k = 0; k < 4; k++)
        if (kChordNotes[chord][k] != 0) out[n++] = kChordNotes[chord][k];
    return n;
}

float lfo_rate_bars(int i) { return kLfoRateBars[i < 0 ? 0 : (i >= kLfoRates ? kLfoRates - 1 : i)]; }
float length_steps(int i) { return kLengthSteps[i < 0 ? 0 : (i >= kLengths ? kLengths - 1 : i)]; }
float delay_div_beats(int i) { return kDelayDivBeats[i < 0 ? 0 : (i >= kDelayDivs ? kDelayDivs - 1 : i)]; }
float swing_amount(float v) { return 0.5f + 0.25f * clamp01(v); }

double swing_depth(float knob, int grid) {
    return (double(swing_amount(knob)) - 0.5) * (grid == kSwingGrid8 ? 96.0 : 48.0);
}

double swing_offset(double x, double depth, int grid) {
    if (depth == 0.0) return 0.0;
    const double period = grid == kSwingGrid8 ? 96.0 : 48.0, half = 0.5 * period;
    const double ph = x - std::floor(x / period) * period;
    return ph <= half ? depth * (ph / half) : depth * ((period - ph) / half);
}
const MasterDef& master_def(int id) { return kMaster[id < 0 ? 0 : (id >= kMasterParams ? kMasterParams - 1 : id)]; }
// 0.3: the level WRM was fixed at before it had a Q-Link (buses.hpp), so old projects sound the same.
const MasterDef kMaster2[kMaster2Params] = {{"WARMTH", 0.3f, 0}, {"LOW", 0.5f, 1}, {"MID", 0.5f, 1}, {"HIGH", 0.5f, 1}};
// The same law as STRATA's kill EQ bytes (machines/buses.cpp master_value_from_byte): a square
// law below the centre, down to a kill (-12 dB half way), linear above it to +6 dB.
float kill_eq_gain(float v) {
    v = clamp01(v);
    if (v >= 0.5f) return 1.0f + (v - 0.5f) * 2.0f;
    const float u = v * 2.0f;
    return u * u;
}
const MasterDef& master2_def(int id) { return kMaster2[id < 0 ? 0 : (id >= kMaster2Params ? kMaster2Params - 1 : id)]; }
void master2_text(int id, float v, char* out, int n) {
    v = clamp01(v);
    if (id == kM2Warmth && v <= 0.0f) std::snprintf(out, size_t(n), "OFF");
    else if (id >= kM2Low && id <= kM2High) {
        const float g = kill_eq_gain(v);
        if (g <= 0.0f) std::snprintf(out, size_t(n), "KILL");
        else {
            const float db = 20.0f * std::log10(g);
            if (db > -0.05f && db < 0.05f) std::snprintf(out, size_t(n), "0 dB");
            else std::snprintf(out, size_t(n), "%+.1f dB", double(db));
        }
    } else std::snprintf(out, size_t(n), "%d%%", int(v * 100.0f + 0.5f));
}

void note_name(int note, char* out, int n) {
    static const char* const names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    if (note < 0) note = 0;
    if (note > 127) note = 127;
    std::snprintf(out, size_t(n), "%s%d", names[note % 12], note / 12 - 2);
}

void param_text(MachineId m, int id, float v, char* out, int n) {
    const ParamDef& d = param_def(m, id);
    v = clamp01(v);
    const int byte = int(v * 127.0f + 0.5f);
    switch (d.fmt) {
        case Fmt::None: out[0] = 0; return;
        case Fmt::Percent: std::snprintf(out, size_t(n), "%d%%", int(v * 100.0f + 0.5f)); return;
        case Fmt::Bipolar: std::snprintf(out, size_t(n), "%+d%%", int(std::lround((v - 0.5f) * 200.0f))); return;
        case Fmt::Hz: hz_text(d.lo * std::exp2(d.oct * float(byte) / 127.0f), out, n); return;
        case Fmt::Ms:
            if (d.lo == 0.0f) {   // snare SPREAD: linear 2-40 ms
                ms_text(2.0f + 38.0f * v, out, n);
            } else if (d.target == 4 && byte == 0) {   // VA FLT DECAY 0: tied to DECAY
                std::snprintf(out, size_t(n), "AUTO");
            } else if ((d.target == 10 || d.target == 31) && d.oct == 7.0f) {   // VA, WAVE GLIDE: 0 is off
                if (byte == 0) std::snprintf(out, size_t(n), "OFF");
                else ms_text(1000.0f * 0.004f * (std::exp2(7.0f * float(byte) / 127.0f) - 1.0f), out, n);
            } else {
                ms_text(d.lo * std::exp2(d.oct * float(byte) / 127.0f), out, n);
            }
            return;
        case Fmt::Sec: std::snprintf(out, size_t(n), "%.2fs", double(d.lo * std::exp2(d.oct * v))); return;
        case Fmt::Semis:
            if (d.lo < 0.0f) {   // unipolar semitone range (ENV AMT, SWEEP)
                std::snprintf(out, size_t(n), "%+.0fst", double(-d.lo * v));
            } else if (d.steps) {
                std::snprintf(out, size_t(n), "%+dst", param_index(d, v) - d.steps / 2);
            } else {
                std::snprintf(out, size_t(n), "%+.1fst", double((v - 0.5f) * 2.0f * d.lo));
            }
            return;
        case Fmt::Enum: std::snprintf(out, size_t(n), "%s", d.names[param_index(d, v)]); return;
        case Fmt::OnOff: std::snprintf(out, size_t(n), "%s", kOnOff[param_index(d, v)]); return;
        case Fmt::Db: {
            const float g = 2.0f * v * v;
            const float db = g < 0.0001f ? -99.0f : 20.0f * std::log10(g);
            if (g < 0.0001f) std::snprintf(out, size_t(n), "-inf");
            else if (db > -0.05f && db < 0.05f) std::snprintf(out, size_t(n), "0.0dB");
            else std::snprintf(out, size_t(n), "%+.1fdB", double(db));
            return;
        }
        case Fmt::Pan: {
            const int p = int(std::lround((v - 0.5f) * 100.0f));
            if (p == 0) std::snprintf(out, size_t(n), "C");
            else std::snprintf(out, size_t(n), "%c%d", p < 0 ? 'L' : 'R', p < 0 ? -p : p);
            return;
        }
        case Fmt::Note: note_name(param_index(d, v), out, n); return;
        case Fmt::Velocity: std::snprintf(out, size_t(n), "%d", param_index(d, v) + 1); return;
        case Fmt::Prob: std::snprintf(out, size_t(n), "%d%%", param_index(d, v)); return;
        case Fmt::Length: {
            const float s = length_steps(param_index(d, v));
            if (s < 0.0f) std::snprintf(out, size_t(n), "INF");
            else if (s < 1.0f) std::snprintf(out, size_t(n), "1/%d", int(1.0f / s + 0.5f));
            else std::snprintf(out, size_t(n), "%g st", double(s));
            return;
        }
        case Fmt::Steps: std::snprintf(out, size_t(n), "%d", param_index(d, v) + 1); return;
        case Fmt::LfoRate: std::snprintf(out, size_t(n), "%s", kLfoRateNames[param_index(d, v)]); return;
        case Fmt::LfoDest: {
            const int i = param_index(d, v);
            if (i == 0) std::snprintf(out, size_t(n), "OFF");
            else std::snprintf(out, size_t(n), "%s", param_def(m, i - 1).name);
            return;
        }
        case Fmt::Drive:
            if (byte == 0) std::snprintf(out, size_t(n), "OFF");
            else std::snprintf(out, size_t(n), "+%.0fdB", double(24.0f * float(byte) / 127.0f));
            return;
        case Fmt::Lofi:
            if (byte == 0) std::snprintf(out, size_t(n), "OFF");
            else std::snprintf(out, size_t(n), "%d%%", int(v * 100.0f + 0.5f));
            return;
        case Fmt::Osc2:   // va.cpp: 0 off, 1-63 detune (square law to 60 cents), 64+ sync to +24 st
            if (byte == 0) std::snprintf(out, size_t(n), "OFF");
            else if (byte < 64) {
                const float u = float(byte) / 63.0f;
                std::snprintf(out, size_t(n), "DET %.0fc", double(60.0f * u * u));
            } else {
                std::snprintf(out, size_t(n), "SYN+%.0f", double(24.0f * float(byte - 64) / 63.0f));
            }
            return;
        case Fmt::Pulse:   // va.cpp: below 32 the saw, then a pulse from 50% to 8%
            if (byte < 32) std::snprintf(out, size_t(n), "SAW");
            else std::snprintf(out, size_t(n), "PW %d%%", int(100.0f * (0.5f - 0.42f * float(byte - 32) / 95.0f) + 0.5f));
            return;
        case Fmt::Cents: std::snprintf(out, size_t(n), "%.0fc", double(v * 100.0f)); return;
        case Fmt::RateHz: std::snprintf(out, size_t(n), "%.1fHz", double(d.lo * std::exp2(d.oct * float(byte) / 127.0f))); return;
        case Fmt::Drawbar: std::snprintf(out, size_t(n), "%d", param_index(d, v)); return;
        case Fmt::CcVal: std::snprintf(out, size_t(n), "%d", byte); return;
        case Fmt::CcNum: {
            const int i = param_index(d, v);
            if (i == 0) std::snprintf(out, size_t(n), "OFF");
            else std::snprintf(out, size_t(n), "CC %d", i - 1);
            return;
        }
        case Fmt::Beat16: {
            const int i = param_index(d, v);
            std::snprintf(out, size_t(n), "%d.%d", i / 4 + 1, i % 4 + 1);
            return;
        }
    }
    out[0] = 0;
}

void master_text(int id, float v, char* out, int n) {
    v = clamp01(v);
    switch (id) {
        case kMVolume: {
            const float g = v;   // linear output level, as the harvested master takes it
            if (g < 0.0001f) std::snprintf(out, size_t(n), "-inf");
            else std::snprintf(out, size_t(n), "%+.1fdB", double(20.0f * std::log10(g)));
            return;
        }
        case kMSwing: std::snprintf(out, size_t(n), "%d%%", int(swing_amount(v) * 100.0f + 0.5f)); return;
        case kMFilter: {
            const int p = int(std::lround((v - 0.5f) * 200.0f));
            if (p > -4 && p < 4) std::snprintf(out, size_t(n), "OPEN");
            else std::snprintf(out, size_t(n), "%s %d%%", p < 0 ? "LP" : "HP", p < 0 ? -p : p);
            return;
        }
        case kMComp: std::snprintf(out, size_t(n), "%d%%", int(v * 100.0f + 0.5f)); return;
        case kMDelayTime: {
            int i = int(v * kDelayDivs);
            if (i >= kDelayDivs) i = kDelayDivs - 1;
            std::snprintf(out, size_t(n), "%s", kDelayDivNames[i]);
            return;
        }
        case kMDelayFb: std::snprintf(out, size_t(n), "%d%%", int(v * 95.0f + 0.5f)); return;
        case kMReverbSize: std::snprintf(out, size_t(n), "%.1fs", double(0.3f * std::exp2(4.4f * v))); return;
        case kMReverbTone: std::snprintf(out, size_t(n), "%d%%", int(v * 100.0f + 0.5f)); return;   // brightness: damping = 1 - v
        default: out[0] = 0; return;
    }
}

}  // namespace kern
