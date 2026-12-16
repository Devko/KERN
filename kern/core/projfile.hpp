// KERN: project files. A chunked, versioned binary format, written byte by byte (never a struct
// cast), little-endian:
//
//   "KERNPROJ" u16 version u16 0
//   chunk* : tag[4] u32 length payload[length]
//   "END " 0
//
//   PERF  u8 mute quantize (legacy 0-2), count_in, f32 click_level, u8 click_sound, launch_quantize (v2)
//   MST2  u8 n, f32 master2[n] (v3: the master page's second bank, WARMTH)
//   HEAD  f32 bpm, u8 track_count, pattern, selected, metronome, u8 n, f32 master[n]
//   MKEY  u8 n, n x (u8 machine number, u8 len, char key[len]) (v6: the machines' registry keys,
//         core/machines.hpp; before TRCK. A reader maps the file's numbers through it, so a build
//         that numbers machines differently opens the file right)
//   TRCK  u8 index, machine, colour, mute, solo, char name[12], u8 n, f32 params[n]
//   SCNE  u8 scene, track, u32 mask, f32 value per set bit (low bit first)
//   VOIC  u8 track, u8 n, n x (u8 byte, value), char preset[18] (v5: the track's preset, 13-presets)
//   PATT  u8 pattern, track, length, count, then count x (u8 step, flags, note, velocity, length,
//         prob, nlocks, nlocks x (u8 param, value)). Patterns 0-15, up to 32 steps, 1X FWD only
//   PATX  u8 pattern, track, length, speed, mode, then as PATT from count (v7, SQ3 / SQ4: a track
//         a build before them cannot hold: pattern 16-127, length or a step past 32, a speed or
//         play mode). Written instead of PATT, so such a build skips the track rather than cut it
//   STPX  u8 pattern, track, count, count x (u8 step, cond, micro, retrig, retrig_mode)
//   METR  u8 meter_num 1..16, u8 meter_den index 0..2 = 4 / 8 / 16 (v15, SQ13; only when not 4/4)
//   STPC  u8 pattern, track, count, count x (u8 step, u8 n, n x u8 semitones above the step's note) (v14, SQ16)
//   PNAM  u8 pattern, colour, char name[9]; CHAN u8 on, len, len x u8 pattern (0-127 since v7)
//   SECT  u8 n, n x (u8 slot, repeats, set, scene_a, scene_b, morph, i8 energy, transpose,
//         f32 bpm, u32 mutes low, u32 mutes high) (v9, SQ7: the chain slots' song sections)
//   KITS  u8 kit_live, u8 n, u8 bank_kit[n] (v9, SQ10). TRCK and the other track chunks hold kit_live
//   KTRK  u8 kit, track, machine, colour, char name[12], u8 n, f32 params[n], u8 arp[6], u8 swing,
//         u8 nvoice, nvoice x (u8 byte, value), char preset[18], u8 nzones, zones as SMAP (v9: a
//         track of a kit a bank plays, not the live one)
//   XPAD optional per-drum edit after SMAP/KTRK: kit, track, note, six mix bytes,
//        velocity threshold, length and optional replacement WAV path.
//   XPS2 as XPAD with 10 XpadShape fields before the threshold. Note 128
//        addresses global keygroup controls and cannot carry a replacement.
//   XPS3 as XPS2 with ten KeyPerformance fields before the threshold, note 128 only.
//   SMAP / KTRK zones are followed by an optional drum rack trailer: u8 n, n x (u8 zone, i8 tune, i8 fine,
//         i8 level, i8 pan, u8 decay, u8 flags, u8 start), only if a pad is not default (docs 55)
//
// A reader skips chunks it does not know and the unread tail of chunks it does, so a newer file
// opens in an older build with what that build understands; new data goes in new chunks or on
// the end of a chunk. Only the active tracks (track_count) and non-empty data are written.
// Storage adds RVID (u64 saved revision) on named saves, and ASV1 ownership/generation/checksum
// on autosaves (engine/recovery.hpp). These optional chunks do not change musical project data.
//
// The file functions do I/O: call them from the storage thread only, never the audio thread.
#pragma once
#include <cstddef>
#include <cstdint>
#include "../ipc/catalog.hpp"   // kMachineKeyLen
#include "project.hpp"

namespace kern {

constexpr uint16_t kProjectFileVersion = 16;   // 2: PERF + u8 launch_quantize (0-7); 3: MST2 (PERF);
                                              // 4: KICK LEVEL is param 14 (sound pass; < 4 migrates)
                                              // 5: VOIC (presets; older readers skip it)
                                              // 6: MKEY (machine keys, 14 MR2; older readers skip it)
                                              // 7: PATX (SQ3 64 steps, 128 patterns; SQ4 speed and
                                              //    play mode; older readers skip it)
                                              // 8: SWNG (SQ11 swing per pattern, grid, a track's
                                              //    share; older readers skip it and play HEAD's
                                              //    master swing on every pattern, as before).
                                              //    Under 8, LV34 added MOTN (motion lanes) and RECS's
                                              //    motion res, which older readers skip, and steps
                                              //    with locks and no trig, which older builds keep
                                              //    but never play
                                              // 9: SECT (SQ7 song sections), KITS + KTRK (SQ10 a
                                              //    kit per pattern bank); older readers skip all
                                              //    three: plain chain slots, the live kit on every
                                              //    bank. Written only when used, so a project
                                              //    without them writes what version 8 wrote
                                              // 10: TRCK / KTRK name "" = not named (the track shows
                                              //    its preset or T<n>, 24-track-names.md). Below 10
                                              //    a "<machine> <n>" name reads as "". Older readers
                                              //    show a blank name
                                              // 11: FXTR, FXKT, FXPR (the effect slots, 25-effects.md FX1;
                                              //     older readers skip them and play no inserts or RETURN D).
                                              //     Under 11, WM3 added SRMP (section ramps); older
                                              //     readers skip it and the sections' MORPH /
                                              //     ENERGY land at once
                                              // 12: KEY (WM1 the project key, IN KEY / FREE);
                                              //    older readers skip it. Without it: C MAJOR,
                                              //    FREE (TRANSPOSE in semitones), as before
                                              // 13: GRPS (the group buses, 25-effects.md §10 FX11): each
                                              //    group's level, mute and two insert slots, and the
                                              //    tracks' groups; older readers skip it (every
                                              //    track plays into the mix)
                                              //    Under 12, LV37 added FOLW (a pattern's clips' follow
                                              //    actions); older readers skip it and every clip plays on
                                              // 14: STPC (SQ16 chords on steps); older readers skip it
                                              //    and play each step's lowest note
                                              // 15: METR (SQ13 the time signature: u8 num, u8 den index);
                                              //    written only when not 4/4; older readers skip it and
                                              //    play 4/4 bars
                                              // 16: XYLY (LV44 custom XY layouts); optional, omitted for defaults
// Enough for a full step pool: 65536 steps x (23 PATT + 5 STPX bytes) and the chunks' headers.
constexpr size_t kProjectFileMax = 1u << 22;

// What a read could not keep, for a toast. A track whose machine key this build does not have
// (a newer build's or a removed machine, 14 section 4) opens muted, as a KICK at its defaults,
// its steps kept, its voice and preset dropped (14 MR2; MR3 keeps it whole).
struct ProjectReadNotes {
    uint8_t missing_tracks;                  // tracks that lost their machine
    char missing_key[kMachineKeyLen];        // the first such machine's key
    uint8_t steps_lost;                      // 1: the step pool could not hold every pattern (a
                                             // file no KERN writes; what fit is kept)
    bool motion_lost;                        // LV34: some motion lanes did not fit (likewise)
    uint8_t fx_missing;                      // effect slots whose type this build lacks: loaded OFF
};

size_t project_write(const Project& p, uint8_t* buf, size_t cap);           // 0: does not fit
bool project_read(Project& p, const uint8_t* buf, size_t n, ProjectReadNotes* notes = nullptr);   // false: not a project

// Atomic save (02 §8): write `path`.tmp, fsync it, rename `path` to `path`.bak (the previous
// version), rename the tmp to `path`, fsync the directory. exFAT has no journal; after a power cut
// at any point the folder holds the old or the new file: `path`, or (cut between the two renames)
// only `path`.bak, which project_load_file falls back to.
bool project_save_file(const Project& p, const char* path, uint8_t* scratch, size_t cap);
// Reads `path`, or `path`.bak when `path` is missing or unreadable. *from_bak (may be null) says
// which one opened.
bool project_load_file(Project& p, const char* path, uint8_t* scratch, size_t cap, bool* from_bak = nullptr,
                       ProjectReadNotes* notes = nullptr);
// The same steps for any bytes; keep_bak = false skips the .bak rename (small state files).
bool file_write_atomic(const char* path, const uint8_t* data, size_t n, bool keep_bak);
// Reads a whole file into buf; returns the byte count, 0 when missing, empty or larger than cap - 1.
size_t file_read(const char* path, uint8_t* buf, size_t cap);

// Fault injection for the atomic-save tests: the next file_write_atomic stops dead (as at a power
// cut, nothing cleaned up) just before step `step`; 0 = off. Steps: 1 create tmp, 2 write (half
// the bytes reach the file), 3 fsync tmp, 4 rename to .bak, 5 rename tmp into place, 6 fsync dir.
// One shot: cleared when it fires. Not thread-safe; tests only.
void file_fault_inject(int step);

// Project names (folder names on the exFAT card, also read on Windows and macOS): 1..23 chars of
// A-Z a-z 0-9 space - _ . ( ) + & ! #, not starting or ending with a space or a dot, not a reserved
// Windows device name (CON, PRN, AUX, NUL, COM1-9, LPT1-9). No allocation: safe on any thread.
bool project_name_valid(const char* name);

}  // namespace kern
