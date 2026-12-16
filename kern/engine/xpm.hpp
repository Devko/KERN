// Plain XPM drum and keygroup programs. Storage thread only. No path is opened by this parser.
#pragma once
#include "../core/sample_data.hpp"
#include <string>
#include <vector>

namespace kern {
struct XpmLayer {
    int pad, note, lo, hi;     // zero-based pad, MIDI note and inclusive velocity range
    float semis, gain, pan;    // combined program, instrument and layer settings
    int last = -1, root = -1;  // keygroup upper note and MIDI root (-1 uses the WAV)
    bool track = true;
    int choke = 0;
    KeyEnvelope env{};
    std::string name, file;    // untrusted references, validate inside the expansion before use
};

struct XpmKit {
    std::vector<XpmLayer> layers;
    bool keygroup = false;
};

// On failure out is empty. The caller must exclude locked content before reading.
bool parse_xpm(const std::string& xml, XpmKit& out);
} // namespace kern
