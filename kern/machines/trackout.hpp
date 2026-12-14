// A track's chain output for one block, and a render lane's scratch (BACKLOG AU6, docs/concept/49-render-workers.md).
// Their own header so the engine can hold them without the mixer's.
#pragma once
#include <cstdint>

#include "kern_abi.h"

namespace kern::mach {

// One track's way into the buses for a block (AU6, docs/concept/49-render-workers.md): what its insert
// chain made, held aside so the chains of different tracks can run on different cores and the audio
// thread sums them afterwards in track order. A render lane's own scratch (the mono track's right side
// while an insert runs) goes with it: one lane per thread that processes tracks.
template <int N>
struct TrackOutT {
    float l[N];          // the dry sound, after the chain: strip, inserts, duck, fader, pan, EXPORT's fade, the crossfader
    float r[N];
    float send[4][N];    // sends A-D (mono), the planes `live` names; the others were not written
    float cue_l[N];      // the cue's copy (as the chain made it), when `cued`
    float cue_r[N];
    float peak;          // LV42: the largest sample of l and r after the chain and any project fade, before the crossfader
    uint8_t live;        // bit k: send[k] holds this block's feed
    bool cued;
    bool reset;          // the chain held a NaN: it was cleared, nothing of this block is added (AU-1b)
};
struct MixLane {
    float pair_r[int(KERN_BLOCK_FRAMES)];
};

using TrackOut = TrackOutT<int(KERN_BLOCK_FRAMES)>;

}  // namespace kern::mach
