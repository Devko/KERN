#include "xpm.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <string_view>

namespace kern {
namespace {
using View = std::string_view;

constexpr View space = " \t\r\n";

View trim(View v) {
    auto first = v.find_first_not_of(space);
    return first == View::npos ? View{} : v.substr(first, v.find_last_not_of(space) + 1 - first);
}

// No external references, custom entities, DTD, CDATA or arbitrary instructions.
bool decode(View v, std::string& out) {
    while (!v.empty()) {
        auto i = v.find('&');
        out.append(v.substr(0, i));
        if (i == View::npos) break;
        v.remove_prefix(i);
        if (v.starts_with("&amp;")) out += '&';
        else if (v.starts_with("&quot;")) out += '"';
        else if (v.starts_with("&apos;")) out += '\'';
        else if (v.starts_with("&lt;")) out += '<';
        else if (v.starts_with("&gt;")) out += '>';
        else return false;
        v.remove_prefix(v.find(';') + 1);
    }
    return true;
}

struct Element {
    View key, type, number;
    std::string text;
    std::vector<Element> children;
    bool unique(std::initializer_list<View> keys) const {
        for (auto k : keys) {
            bool seen = false;
            for (auto& c : children) if (c.key == k) {
                if (seen) return false;
                seen = true;
            }
        }
        return true;
    }
    const Element* child(View name) const {
        for (auto& e : children) if (e.key == name) return &e;
        return nullptr;
    }
    View value(View name) const {
        auto* e = child(name);
        return e ? View(e->text) : View{};
    }
};

struct Reader {
    View src;
    unsigned count = 0;

    bool take(View prefix) {
        if (!src.starts_with(prefix)) return false;
        src.remove_prefix(prefix.size());
        return true;
    }

    bool spaces() {
        auto pos = src.find_first_not_of(space);
        src.remove_prefix(std::min(pos, src.size()));
        return pos != 0;
    }

    bool name(View& key) {
        constexpr View alpha = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_";
        if (src.empty() || alpha.find(src.front()) == View::npos) return false;
        size_t n = src.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789.-");
        if (n > 96) return false;
        key = src.substr(0, n);
        src.remove_prefix(n);
        std::string lower(key);
        for (char& c : lower) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        for (View word : {"signed", "protected", "signature", "encrypted", "licence", "license", "drm"})
            if (lower == word) return false;
        return true;
    }

    bool attrs(Element& e) {
        std::array<View, 16> keys{};
        int used = 0;
        while (spaces() && !src.empty() && src.front() != '/' && src.front() != '>' && src.front() != '?') {
            View attr;
            if (used == 16 || !name(attr)) return false;
            for (int i = 0; i < used; ++i) if (keys[i] == attr) return false;
            keys[used++] = attr;
            spaces();
            if (!take("=")) return false;
            spaces();
            if (src.empty() || (src.front() != '"' && src.front() != '\'')) return false;
            const char q = src.front();
            src.remove_prefix(1);
            auto end = src.find(q);
            if (end > 1024) return false;
            auto val = src.substr(0, end);
            if (val.find_first_of("<&") != View::npos) return false;
            if (attr == "type") e.type = val;
            if (attr == "number") {
                if (val.empty()) return false;
                e.number = val;
            }
            src.remove_prefix(end + 1);
        }
        return true;
    }

    bool element(Element& e, unsigned depth) {
        if (depth > 24 || ++count > 64000 || !take("<") || !name(e.key) || !attrs(e)) return false;
        if (take("/>")) return true;
        if (!take(">")) return false;
        for (;;) {
            auto end = src.find('<');
            if (end == View::npos) return false;
            View text = trim(src.substr(0, end));
            src.remove_prefix(end);
            if (take("</")) {
                if (!take(e.key)) return false;
                spaces();
                return take(">") && (text.empty() || (e.children.empty() && decode(text, e.text)));
            }
            if (!text.empty()) return false;
            if (!element(e.children.emplace_back(), depth + 1)) return false;
        }
    }

    bool read(Element& root) {
        if (src.size() > (2u << 20)) return false;
        for (unsigned char c : src) if (c < 32 && space.find(char(c)) == View::npos) return false;
        take("\xef\xbb\xbf");
        spaces();
        if (take("<?xml")) {
            Element decl;
            if (!attrs(decl) || !take("?>")) return false;
            spaces();
        }
        if (!element(root, 1)) return false;
        spaces();
        return src.empty();
    }
};

template<typename T>
bool number(View text, T& out, T low, T high) {
    if (text.starts_with("+")) text.remove_prefix(1);
    if (text.empty()) return false;
    auto last = text.data() + text.size();
    auto r = std::from_chars(text.data(), last, out);
    return r.ec == std::errc{} && r.ptr == last && out >= low && out <= high;
}

template<typename T>
bool field(const Element& e, View key, T& out, T low, T high) {
    const Element* found = nullptr;
    for (auto& c : e.children) if (c.key == key) {
        if (found) return false;
        found = &c;
    }
    return !found || number(View(found->text), out, low, high);
}

struct Mix {
    float pitch = 0, gain = 1, pan = 0;
    bool add(const Element& e) {
        float coarse = 0, fine = 0, volume = 1, balance = .5f;
        if (!field(e, "TuneCoarse", coarse, -127.f, 127.f) || !field(e, "TuneFine", fine, -100.f, 100.f) ||
            !field(e, "Volume", volume, 0.f, 4.f) || !field(e, "Pan", balance, 0.f, 1.f)) return false;
        pitch += coarse + fine * .01f;
        gain *= volume;
        pan += balance * 2 - 1;
        return true;
    }
};

// Most writers number pads from one. A zero in a list identifies a zero-based list.
int base(const Element& list) {
    for (auto& e : list.children) if (e.number == "0") return 0;
    return 1;
}

bool read_program(const Element& program, XpmKit& kit) {
    const bool keys = program.type == "Keygroup";
    kit.keygroup = keys;
    Mix master;
    const auto* instruments = program.child("Instruments");
    if ((!keys && program.type != "Drum") || !instruments || !master.add(program) ||
        !program.unique({"Instruments", "PadNoteMap"})) return false;
    std::array<int, 128> notes;
    notes.fill(-1);
    if (auto* map = program.child("PadNoteMap"); map && !keys) {
        const int start = base(*map);
        for (auto& p : map->children) {
            int id;
            if (p.key != "PadNote" || !number(p.number, id, start, start + 127)) return false;
            int& note = notes[id - start];
            if (note >= 0 || !p.unique({"Note"}) || !number(p.value("Note"), note, 0, 127)) return false;
        }
    }

    bool used[128]{};
    const int first = base(*instruments);
    for (auto& instrument : instruments->children) {
        int id;
        if (instrument.key != "Instrument" || !number(instrument.number, id, first, first + 127)) return false;
        const int pad = id - first;
        if (used[pad] || !instrument.unique({"Layers"})) return false;
        used[pad] = true;
        const auto* layers = instrument.child("Layers");
        if (!layers) continue;
        if (layers->children.size() > 4) return false;
        int low = 0, high = 127, choke = 0;
        KeyEnvelope env;
        if (keys) {
            if (!instrument.child("LowNote") || !instrument.child("HighNote") ||
                !field(instrument, "LowNote", low, 0, 127) || !field(instrument, "HighNote", high, low, 127) ||
                !field(instrument, "VolumeAttack", env.attack, 0.f, 1.f) ||
                !field(instrument, "VolumeDecay", env.decay, 0.f, 1.f) ||
                !field(instrument, "VolumeSustain", env.sustain, 0.f, 1.f) ||
                !field(instrument, "VolumeRelease", env.release, 0.f, 1.f)) return false;
        } else if (!field(instrument, "MuteGroup", choke, -1, 255)) return false;
        const int from = base(*layers);
        bool assigned[4]{};
        int ordinal = from;
        for (auto& layer : layers->children) {
            int n = ordinal++;
            if (layer.key != "Layer" || (!layer.number.empty() && !number(layer.number, n, from, from + 3))) return false;
            if (assigned[n - from] || !layer.unique({"Active", "SampleName", "SampleFile"})) return false;
            assigned[n - from] = true;
            auto active = layer.value("Active");
            if (active == "False" || active == "false" || active == "0") continue;
            if (layer.child("Active") && active != "True" && active != "true" && active != "1") return false;
            auto name = layer.value("SampleName"), file = layer.value("SampleFile");
            if (name.empty() && file.empty()) continue;
            const int note = keys ? low : notes[pad] >= 0 ? notes[pad] : pad + 36;
            int lo = 1, hi = 127;
            Mix mix = master;
            if (note > 127 || file.size() > 1024 || name.size() > 255 ||
                !field(layer, "VelStart", lo, 0, 127) || !field(layer, "VelEnd", hi, 1, 127) || lo > hi ||
                !mix.add(instrument) || !mix.add(layer) || std::abs(mix.pitch) > 127.f) return false;
            int root = 0;
            bool track = keys;
            if (keys) {
                if (!field(layer, "RootNote", root, 0, 128) || !layer.unique({"KeyTrack"})) return false;
                if (auto* key = layer.child("KeyTrack")) {
                    if (key->text == "0" || key->text == "False" || key->text == "false") track = false;
                    else if (key->text != "1" && key->text != "True" && key->text != "true") return false;
                }
            }
            // MPC keygroup RootNote uses 1..128. Zero delegates to the WAV root.
            kit.layers.push_back({pad, note, std::max(1, lo), hi, mix.pitch, mix.gain,
                                  std::clamp(mix.pan, -1.f, 1.f), keys ? high : note, root - 1, track,
                                  std::max(0, choke), env, std::string(name), std::string(file)});
        }
    }
    return !kit.layers.empty();
}
} // namespace

bool parse_xpm(const std::string& xml, XpmKit& out) {
    out.layers.clear();
    out.keygroup = false;
    Element root;
    if (!Reader{xml}.read(root)) return false;
    const Element* program = nullptr;
    if (root.key == "Program") program = &root;
    else if (root.key == "MPCVObject") {
        for (auto& e : root.children) if (e.key == "Program") {
            if (program) return false;
            program = &e;
        }
    }
    if (!program || !read_program(*program, out)) {
        out.layers.clear();
        out.keygroup = false;
        return false;
    }
    return true;
}
} // namespace kern
