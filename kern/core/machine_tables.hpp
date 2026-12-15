// KERN: the param tables of the built-in machines (defined in core/params.cpp, which holds their
// formats and curves), for the registry's descriptors (core/machines.cpp). Internal to core/.
#pragma once
#include "params.hpp"

namespace kern::machine_tables {

extern const ParamDef kKick[kTrackParams];
extern const ParamDef kSnare[kTrackParams];
extern const ParamDef kHat[kTrackParams];
extern const ParamDef kPerc[kTrackParams];
extern const ParamDef kVa[kTrackParams];
extern const ParamDef kVaPoly[kTrackParams];
extern const ParamDef kPolyWerk[kTrackParams];
extern const ParamDef kSubWerk[kTrackParams];
extern const ParamDef kSampler[kTrackParams];
extern const ParamDef kRack[kTrackParams];
extern const ParamDef kMidi[kTrackParams];
extern const ParamDef kLoop[kTrackParams];
extern const ParamDef kGrain[kTrackParams];
extern const ParamDef kWave[kTrackParams];
extern const ParamDef kWavePoly[kTrackParams];
extern const ParamDef kFm4[kTrackParams];
extern const ParamDef kEpiano[kTrackParams];
extern const ParamDef kOrgan[kTrackParams];
extern const ParamDef kStrings[kTrackParams];
extern const ParamDef kAcid[kTrackParams];
extern const ParamDef kPluck[kTrackParams];
extern const ParamDef kSuper[kTrackParams];
extern const ParamDef kNoise[kTrackParams];

}  // namespace kern::machine_tables
