#include "factory.hpp"
#include "scales.hpp"

#include <cstdio>

namespace kern {

namespace {

constexpr float b(int byte) { return float(byte) / 127.0f; }

// G minor around the bass and the kick (the kick's 49 Hz is G).
enum : int { G1 = 43, A1n = 45, Bb1 = 46, C2 = 48, D2 = 50, Eb2 = 51, F1 = 41, F2 = 53, G2 = 55,
             Bb2 = 58, C3 = 60, D3 = 62, Eb3 = 63, F3 = 65, G3 = 67, Bb3 = 70, C4 = 72, D4 = 74,
             F4 = 77, G4 = 79, Bb4 = 82 };

// Length table indices (params.cpp kLengthSteps).
enum : int { kLen16th = 2, kLen3_4 = 3, kLen1 = 4, kLen2 = 6, kLen4 = 8, kLen8 = 10, kLen16 = 12 };

void set(Project& p, int t, int param, float v) { p.tracks[t].params[param] = v; }
float index_value(const Project& p, int t, int param, int index) {
    return param_value_of_index(param_def(track_machine(p, t), param), index);
}
void set_index(Project& p, int t, int param, int index) { set(p, t, param, index_value(p, t, param, index)); }

Step& trig(Project& p, int pat, int t, int s, int note, int vel, int len = kLen1, int prob = 100) {
    Step& st = step_at(p, pat, t, s);
    step_make_trig(p, t, st);
    st.note = uint8_t(note);
    st.velocity = uint8_t(vel);
    st.length = uint8_t(len);
    st.prob = uint8_t(prob);
    return st;
}

void lengths(Project& p, int pat, int len) {
    for (int t = 0; t < kBankTracks; t++) track_slot(p, pat, t).length = uint8_t(len);
}

void scene(Project& p, int sc, int t, int param, float v) {
    p.scenes[sc].mask[t] |= 1u << param;
    p.scenes[sc].value[t][param] = v;
}

void name(Project& p, int t, const char* n, int colour) {
    std::snprintf(p.tracks[t].name, sizeof p.tracks[t].name, "%s", n);
    p.tracks[t].colour = uint8_t(colour);
}

// --- the sounds --------------------------------------------------------------------------------

void sounds(Project& p) {
    static constexpr MachineId kMachines[kBankTracks] = {
        MachineId::Kick, MachineId::Snare, MachineId::Hat, MachineId::Hat,
        MachineId::Va, MachineId::VaPoly, MachineId::Va, MachineId::Perc,
    };
    for (int t = 0; t < kBankTracks; t++) track_init(p.tracks[t], kMachines[t], t);
    name(p, kFKick, "KICK", 0);
    name(p, kFClap, "CLAP", 6);
    name(p, kFHat, "HAT", 2);
    name(p, kFOpenHat, "OPEN HAT", 10);
    name(p, kFBass, "BASS", 4);
    name(p, kFChords, "CHORDS", 13);
    name(p, kFLead, "LEAD", 8);
    name(p, kFPerc, "RIM", 3);

    // KICK: STRATA's 909 (the machine defaults): 49 Hz, a wide FM drop, knock and tick, a little
    // drive. Not ducked; it is the duck.
    set(p, kFKick, 1, b(80));                         // SWEEP: less drop, more fundamental
    set(p, kFKick, 2, b(48));                         // SWP TIME: the sweep lands sooner
    set(p, kFKick, 4, b(82));                         // DECAY: a longer 49 Hz body
    set(p, kFKick, 5, b(64));                         // TONE: round (~300 Hz), the dirt's low harmonics kept
    set(p, kFKick, 3, b(88));                         // CLICK: the beater through the mix
    set(p, kFKick, 6, b(40));                         // DIRT: 147 / 245 Hz, the kick on small speakers
    set(p, kFKick, 7, b(110));                        // PUNCH: the knock, 250 Hz-1 kHz
    set(p, kFKick, 8, b(28));                         // DRIVE: a little glue on the hit
    set(p, kFKick, kPVolume, 0.8f);
    set(p, kFKick, kPVelocity, index_value(p, kFKick, kPVelocity, 119));

    // CLAP: the SNARE in clap mode, all noise tuned down, a 909 clap's 10 ms spacing; a room.
    set(p, kFClap, 0, b(40));
    set(p, kFClap, 1, b(127));
    set(p, kFClap, 2, b(36));
    set_index(p, kFClap, 3, 1);
    set(p, kFClap, 4, b(54));
    set(p, kFClap, 5, b(28));
    set(p, kFClap, 6, 0.0f);
    set(p, kFClap, 7, b(111));
    set(p, kFClap, kPReverb, 0.24f);
    set(p, kFClap, kPDelay, 0.06f);
    set(p, kFClap, kPVolume, 0.6f);                   // 4-5 LU under the kick

    // HATS: the 808 six squares, the band at 2.8 kHz with the noise up. Closed and open share
    // choke group 2: a closed hit cuts the open one.
    set(p, kFHat, kPPan, b(58));
    set(p, kFHat, 13, 0.32f);   // WIDTH: the highs out of the middle, the mono sum unchanged
    set(p, kFHat, 1, b(114));                         // TONE: the band at ~6.2 kHz, not 2.5
    set(p, kFHat, kPVolume, 0.58f);
    set(p, kFHat, kPDuck, 0.15f);
    set(p, kFOpenHat, 1, b(110));                     // TONE: ~5.5 kHz, a shade darker
    set(p, kFOpenHat, 2, b(70));
    set(p, kFOpenHat, 4, b(60));
    set(p, kFOpenHat, 5, b(50));
    set(p, kFOpenHat, 7, b(73));
    set(p, kFOpenHat, kPPan, b(70));
    set(p, kFOpenHat, 13, 0.3f);
    set(p, kFOpenHat, kPReverb, 0.12f);
    set(p, kFOpenHat, kPVolume, 0.5f);
    set(p, kFOpenHat, kPDuck, 0.25f);

    // BASS: STRATA's ROLL (the VA defaults): 24 dB at 450 Hz, a short three-octave wow, the sub
    // for weight, TON under the rumble. Dry and centred; it breathes a little with the kick.
    set(p, kFBass, 10, b(52));                        // DRIVE: warm, a little dirt
    set(p, kFBass, 12, b(54));                        // DECAY: a touch longer, less spike
    set(p, kFBass, kPVolume, 0.86f);
    set(p, kFBass, kPDuck, 0.4f);
    set(p, kFBass, kPLength, index_value(p, kFBass, kPLength, kLen16th));

    // CHORDS: the dub stab (STRATA's TSTAB): one saw a voice, 12 dB at 1 kHz, a short decay with
    // some envelope, spread wide; it lives in the delay and the reverb and pumps with the kick.
    set(p, kFChords, 1, 0.0f);                        // WAVE: saw
    set_index(p, kFChords, 3, 3);                     // CHORD: MIN7
    set(p, kFChords, 4, b(76));
    set(p, kFChords, 5, b(40));
    set(p, kFChords, 6, b(75));
    set(p, kFChords, 7, b(40));                       // DETUNE: wider voices
    set_index(p, kFChords, 8, 1);                     // F.MODE LP12
    set(p, kFChords, 9, 0.0f);                        // FLT DECAY: tied to DECAY
    set(p, kFChords, 10, b(30));
    set(p, kFChords, 12, b(55));
    set(p, kFChords, kPDelay, 0.5f);
    set(p, kFChords, kPReverb, 0.46f);
    set(p, kFChords, kPChorus, 0.45f);
    set(p, kFChords, kPDuck, 0.55f);
    set(p, kFChords, kPVolume, 0.6f);

    // LEAD: STRATA's PLUCK on a 33% pulse, a fast sweep with bite; the cutoff rides a two-bar
    // LFO, and it is off to the right in the delay.
    set(p, kFLead, 1, b(64));
    set(p, kFLead, 3, 0.0f);
    set(p, kFLead, 4, b(66));                         // CUTOFF: presence
    set(p, kFLead, 5, b(64));
    set(p, kFLead, 6, b(90));
    set(p, kFLead, 7, 0.0f);
    set_index(p, kFLead, 8, 0);
    set(p, kFLead, 9, b(40));
    set(p, kFLead, 10, b(50));
    set(p, kFLead, 12, b(30));
    set(p, kFLead, kPPan, 0.62f);
    set(p, kFLead, kPDelay, 0.42f);
    set(p, kFLead, kPReverb, 0.3f);
    set(p, kFLead, kPDuck, 0.3f);
    set_index(p, kFLead, kPLfoRate, 5);               // 2 bars
    set(p, kFLead, kPLfoDepth, 0.72f);                // +44%
    set_index(p, kFLead, kPLfoDest, 5);               // CUTOFF (param 4)
    set(p, kFLead, kPVolume, 0.5f);                   // over the bass, under the kick
    set(p, kFLead, kPLength, index_value(p, kFLead, kPLength, kLen16th));

    // RIM: the PERC as a rimshot, high, short and inharmonic, into the delay on the left.
    set(p, kFPerc, kPPan, 0.35f);
    set(p, kFPerc, 13, 0.25f);
    set(p, kFPerc, kPDelay, 0.36f);
    set(p, kFPerc, kPReverb, 0.18f);
    set(p, kFPerc, kPVolume, 0.68f);

    // Scene B, the WASH: everything opens into the sends, the bass ducks under the kick.
    scene(p, 1, kFKick, 4, b(90));
    scene(p, 1, kFClap, kPReverb, 0.6f);
    scene(p, 1, kFHat, 4, b(44));
    scene(p, 1, kFOpenHat, 4, b(80));
    scene(p, 1, kFBass, 4, b(34));
    scene(p, 1, kFBass, kPDuck, 0.8f);
    scene(p, 1, kFChords, 4, b(100));
    scene(p, 1, kFChords, kPReverb, 0.85f);
    scene(p, 1, kFChords, kPDelay, 0.8f);
    scene(p, 1, kFChords, 12, b(80));
    scene(p, 1, kFLead, kPDelay, 0.8f);
    scene(p, 1, kFLead, kPReverb, 0.6f);
    scene(p, 1, kFPerc, kPDelay, 0.75f);
}

// --- the patterns --------------------------------------------------------------------------------

void hats(Project& p, int pat, int bars, bool open) {
    static const int kVel[4] = {84, 52, 100, 66};   // 1 e & a: the & is the open hat's
    for (int s = 0; s < 16 * bars; s++) {
        if ((s % 4) == 2) {
            if (open) trig(p, pat, kFOpenHat, s, C3, 104);
        } else {
            trig(p, pat, kFHat, s, C3, kVel[s % 4], kLen1, (s % 4) == 1 ? 75 : 100);
        }
    }
}

void groove(Project& p) {   // A1
    const int P = 0;
    for (int s = 0; s < 16; s += 4) trig(p, P, kFKick, s, C3, 118);
    step_at(p, P, kFKick, 0).velocity = 127;
    step_at(p, P, kFKick, 0).flags |= kStepAccent;
    trig(p, P, kFClap, 4, C3, 110);
    trig(p, P, kFClap, 12, C3, 112);
    trig(p, P, kFClap, 15, C3, 58, kLen1, 30);   // a ghost, now and then
    hats(p, P, 1, true);
    // The bass on the offbeats with 16th pickups, the turn on F.
    static const int kBass[16] = {0, 0, G1, G1, 0, 0, G1, Bb1, 0, 0, G1, G1, 0, 0, F1, G1};
    for (int s = 0; s < 16; s++)
        if (kBass[s]) trig(p, P, kFBass, s, kBass[s], (s % 4) == 2 ? 112 : 84, kLen16th);
    step_at(p, P, kFBass, 15).flags |= kStepSlide;
    // Two stabs: Gm7, then Cm7 on the and of three.
    trig(p, P, kFChords, 3, G2, 100, kLen1);
    trig(p, P, kFChords, 10, C3, 92, kLen1);
    // A call from the lead, now and then.
    trig(p, P, kFLead, 11, Bb3, 96, kLen16th, 55);
    trig(p, P, kFLead, 14, G3, 90, kLen16th, 45);
    trig(p, P, kFPerc, 3, C3, 100);
    trig(p, P, kFPerc, 11, C3, 92);
    trig(p, P, kFPerc, 13, C3, 64, kLen1, 40);
}

void brk(Project& p) {   // A2: no kick, no bass; the chords become a pad, the lead sings
    const int P = 1;
    lengths(p, P, 32);
    track_slot(p, P, kFHat).length = 16;
    track_slot(p, P, kFOpenHat).length = 16;
    track_slot(p, P, kFPerc).length = 16;
    for (int s = 2; s < 16; s += 4) trig(p, P, kFOpenHat, s, C3, 58);
    for (int s = 0; s < 16; s += 2) trig(p, P, kFHat, s, C3, s % 4 ? 34 : 50, kLen1, 80);
    const int pads[2][2] = {{G2, 7}, {Eb2 + 12, 4}};   // Gm9, Ebmaj7
    for (int k = 0; k < 2; k++) {
        Step& st = trig(p, P, kFChords, 16 * k, pads[k][0], 88, kLen16);
        step_set_lock(st, 3, index_value(p, kFChords, 3, pads[k][1]));
        step_set_lock(st, 11, 0.55f);              // ATTACK
        step_set_lock(st, 12, 0.75f);              // DECAY
        step_set_lock(st, 13, 0.55f);              // SUSTAIN
        step_set_lock(st, 14, 0.62f);              // RELEASE
        step_set_lock(st, 4, b(60));               // darker
        step_set_lock(st, kPReverb, 0.75f);
        step_set_lock(st, kPVolume, 0.27f);        // five held saws: far below a stab's level
    }
    const int melody[4][3] = {{0, D4, kLen4}, {6, F4, kLen2}, {12, G4, kLen4}, {22, Bb3, kLen8}};
    for (const auto& m : melody) {
        Step& st = trig(p, P, kFLead, m[0], m[1], 90, m[2]);
        step_set_lock(st, 7, b(40));               // GLIDE
        step_set_lock(st, 12, 0.7f);               // DECAY
        step_set_lock(st, 13, 0.55f);              // SUSTAIN
        step_set_lock(st, kPDelay, 0.6f);
        step_set_lock(st, kPVolume, 0.34f);        // the break breathes: 4-5 LU under the groove
    }
    Step& clap = trig(p, P, kFClap, 28, C3, 100);
    step_set_lock(clap, kPReverb, 0.7f);
    trig(p, P, kFPerc, 7, C3, 70);
    trig(p, P, kFPerc, 14, C3, 60, kLen1, 50);
}

void build(Project& p) {   // A3: two bars that lift into the drop
    const int P = 2;
    lengths(p, P, 32);
    for (int s = 0; s < 28; s += 4) trig(p, P, kFKick, s, C3, 112);
    for (int s = 28; s < 32; s++) trig(p, P, kFKick, s, C3, 80 + 12 * (s - 28));
    trig(p, P, kFClap, 4, C3, 100);
    trig(p, P, kFClap, 12, C3, 100);
    for (int s = 16; s < 24; s += 2) trig(p, P, kFClap, s, C3, 70 + 3 * (s - 16));
    for (int s = 24; s < 32; s++) trig(p, P, kFClap, s, C3, 90 + 4 * (s - 24));
    for (int s = 0; s < 32; s++) {
        if ((s % 4) == 2) trig(p, P, kFOpenHat, s, C3, 80 + s);
        else trig(p, P, kFHat, s, C3, 50 + s * 2);
    }
    for (int s = 2; s < 32; s += 4) trig(p, P, kFBass, s, G1, 104, kLen16th);
    // Stabs on every offbeat, the filter opening with them.
    for (int k = 0; k < 8; k++) {
        Step& st = trig(p, P, kFChords, 2 + 4 * k, G2, 84 + 4 * k, kLen1);
        step_set_lock(st, 4, 0.3f + 0.07f * float(k));
    }
    static const int kArp[8] = {G3, Bb3, D4, F4, G4, F4, D4, Bb3};
    for (int s = 0; s < 32; s++)
        if (s >= 16 || (s % 2) == 0) trig(p, P, kFLead, s, kArp[s % 8], 70 + s, kLen16th);
    for (int s = 16; s < 32; s += (s < 24 ? 2 : 1)) trig(p, P, kFPerc, s, C3, 60 + 2 * (s - 16));
}

void drop(Project& p) {   // A4: the full weight, the lead in 12 against 16
    const int P = 3;
    for (int s = 0; s < 16; s += 4) trig(p, P, kFKick, s, C3, 122);
    step_at(p, P, kFKick, 0).velocity = 127;
    trig(p, P, kFClap, 4, C3, 112);
    trig(p, P, kFClap, 12, C3, 116);
    hats(p, P, 1, true);
    // A rolling bass between the kicks.
    static const int kBass[16] = {0, G1, G1, G1, 0, G1, G1, Bb1, 0, G1, G1, G1, 0, F1, G1, D2};
    for (int s = 0; s < 16; s++)
        if (kBass[s]) trig(p, P, kFBass, s, kBass[s], (s % 4) == 2 ? 118 : 88, kLen16th);
    step_at(p, P, kFBass, 2).flags |= kStepAccent;
    step_at(p, P, kFBass, 10).flags |= kStepAccent;
    trig(p, P, kFChords, 2, G2, 104);
    trig(p, P, kFChords, 5, G2, 84);
    Step& c = trig(p, P, kFChords, 10, C3, 100);
    step_set_lock(c, 3, index_value(p, kFChords, 3, 3));
    track_slot(p, P, kFLead).length = 12;
    static const int kArp[12] = {G3, Bb3, D4, G4, F4, D4, Bb3, D4, G4, Bb4, F4, D4};
    for (int s = 0; s < 12; s++) {
        Step& st = trig(p, P, kFLead, s, kArp[s], s % 3 == 0 ? 112 : 80, kLen16th, s % 3 == 0 ? 100 : 80);
        if (s % 3 == 0) st.flags |= kStepAccent;
    }
    trig(p, P, kFPerc, 3, C3, 100);
    trig(p, P, kFPerc, 7, C3, 76, kLen1, 60);
    trig(p, P, kFPerc, 11, C3, 96);
    trig(p, P, kFPerc, 14, C3, 84);
}

}  // namespace

void factory_project(Project& p) {
    project_init(p);
    p.bpm = 124.0f;
    p.key_root = 7;              // WM1: G minor (G = 7)
    p.key_scale = kScaleMinor;
    // The master a little hotter than the empty project's: full VOLUME into the limiter, more
    // glue (QUALITY.md, "Character": about -12 LUFS with the kick owning the peaks).
    p.master[kMVolume] = 1.0f;
    p.master[kMComp] = 0.45f;
    sounds(p);
    groove(p);
    brk(p);
    build(p);
    drop(p);
    p.pattern = 0;
    p.selected = 0;
}

}  // namespace kern
