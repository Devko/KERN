// SN10 / SN11 (BACKLOG, docs/concept/40-effects-backlog.md): the master's mastering stage and the
// sidechain, made the project's own instead of constants in the engine, and the choke groups.
//
// MASTERING (7 knobs): PSH, CLP, MNO and the drum bus's DRV, BOM, GLU, OTT. One byte each, in the
// encoder domain of machines/buses.hpp MasterField (master_value_from_byte), so a byte means what it
// always meant. The defaults are the values the engine used before they were editable: a project
// that never touches them renders as it did, to the sample.
//
// SIDECHAIN: which track fires the duck, its attack, hold and release (the release in milliseconds or
// as a note value of the tempo), and how deep the reverb return ducks. The duck itself is the one
// envelope of machines/chain.hpp's Duck; every track's DUCK knob and COMP's SC still read its curve.
//
// CHOKE: four groups across the project: a trig on a track cuts the others of its group.
//
// Saved as chunk MSTR (the two byte arrays) and CHOK (the groups), each only when off its defaults.
#pragma once
#include <cstdint>

namespace kern {

enum MasteringKnob : int { kMgPush = 0, kMgClip, kMgMono, kMgDrumDrive, kMgDrumBoom, kMgDrumGlue, kMgDrumLow, kMgKnobs };
constexpr int kMasteringBytes = 8;
// PSH 40 (+3.8 dB), CLP 16, MNO 60 (about 77 Hz), DRV 24, BOM 0, GLU 40, OTT 20 (engine.cpp before SN10).
constexpr uint8_t kMasteringDefault[kMasteringBytes] = {40, 16, 60, 24, 0, 40, 20, 0};

enum SidechainKnob : int { kScSource = 0, kScAttack, kScHold, kScRelease, kScSync, kScRevDuck, kScKnobs };
constexpr int kSidechainBytes = 8;
// Byte meanings:
//   source   0 KICKS (every track whose machine ducks, as before), 1..64 that track
//   attack   0.5 ms units (4 = the 2 ms it was), hold 2 ms units (10 = 20 ms), release 5 ms units
//   (32 = 160 ms); sync 1 = RELEASE is a note value (delay_division_byte, below); reverb duck 0..127
//   (44 = 0.35, the value before)
constexpr int kScByteSource = 0, kScByteAttack = 1, kScByteHold = 2, kScByteRelease = 3, kScByteSync = 4,
              kScByteRevDuck = 5, kScByteReleaseDiv = 6;
// The release's note value (the delay divisions' byte, 57 = 1/8).
constexpr uint8_t kSidechainDefault[kSidechainBytes] = {0, 4, 10, 32, 0, 44, 57, 0};
constexpr int kRevDuckDefaultByte = 44;

constexpr int kChokeGroups = 4;   // 1-4; 0 none

// Cmd::MasteringSet param.
constexpr int kMgBankMastering = 0, kMgBankSidechain = 1;

// The duck's times in seconds from the bytes; an integer over a power of ten, so the defaults are the
// very floats the engine passed before (0.002f, 0.020f, 0.160f).
constexpr float sc_attack_s(uint8_t b) { return float(b < 1 ? 1 : b) / 2000.0f; }
constexpr float sc_hold_s(uint8_t b) { return float(int(b) * 2) / 1000.0f; }
constexpr float sc_release_ms_s(uint8_t b) { return float((b < 1 ? 1 : int(b)) * 5) / 1000.0f; }
// The reverb duck, 0..1: the default byte is exactly the 0.35 it was, the rest a straight line from 0 to 1.
constexpr float sc_rev_duck(uint8_t b) { return b == kRevDuckDefaultByte ? 0.35f : float(b > 127 ? 127 : b) / 127.0f; }

}  // namespace kern
