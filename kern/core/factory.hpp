// KERN: the factory project, what plays on power-up. Eight tracks voiced from STRATA's factory kit
// (kick, clap, closed and open hat, rolling bass, dub chords, pluck lead, rim), 124 BPM in G minor,
// four patterns made for a set: A1 GROOVE, A2 BREAK, A3 BUILD (two bars, a filter sweep and a
// roll), A4 DROP (the lead in 12 against 16). Scene B is a wash for the crossfader.
#pragma once
#include "project.hpp"

namespace kern {

void factory_project(Project& p);

enum FactoryTrack : int { kFKick = 0, kFClap, kFHat, kFOpenHat, kFBass, kFChords, kFLead, kFPerc };

}  // namespace kern
