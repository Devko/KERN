// KERN: the few kit constants the harvested machines take from STRATA's core/project.hpp. Only
// what dsp code reads; KERN's own project model is kern/core.
#pragma once
#include <cstdint>

namespace kern::mach {

constexpr int kKitSoundParams = 16;
constexpr int kKitScanModes = 10;
constexpr int kKitLfoWaveIndex = kKitSoundParams + 0;
constexpr int kKitLfoDestIndex = kKitSoundParams + 3;
constexpr int kKitLfoWaves = 6;
constexpr uint8_t kKitLfoWaveMax = uint8_t(kKitLfoWaves - 1);
constexpr uint8_t kKitLfoDestMax = uint8_t(kKitSoundParams);   // OFF, then the 16

// TON (InsertChain::prepare with tone): the low-pass from 18 kHz down, the high-pass from 20 Hz up.
constexpr float kToneLpTopHz = 18000.0f;
constexpr float kToneLpOctaves = 6.1699f;
constexpr float kToneHpLowHz = 20.0f;
constexpr float kToneHpOctaves = 6.2288f;

constexpr int kSendFields = 26;
constexpr int kMasterFields = 15;   // KERN: + WRM

}  // namespace kern::mach
