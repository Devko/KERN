// SM32. Handwritten dummy drum programs only.
#include "engine/xpm.hpp"

#include <cmath>
#include <cstdio>

using namespace kern;

namespace {
int failures;
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #test); ++failures; } } while (0)

const std::string drum = R"(<?xml version="1.0"?>
<MPCVObject>
<Version><File_Version>2.1</File_Version></Version>
<Program type="Drum">
  <Volume>0.5</Volume><Pan>0.5</Pan><TuneCoarse>-2</TuneCoarse>
  <Instruments>
    <Instrument number="3">
      <Layers>
        <Layer number="1"><Active>False</Active><SampleName>off</SampleName></Layer>
        <Layer number="2"><SampleName>A &amp; B</SampleName><SampleFile/>
          <VelStart>0</VelStart><VelEnd>75</VelEnd><Pan>0.25</Pan><TuneFine>-25</TuneFine></Layer>
        <Layer number="3"><SampleFile>sub\B.wav</SampleFile><Volume>0.4</Volume>
          <VelStart>76</VelStart><VelEnd>127</VelEnd><Active>True</Active></Layer>
        <Layer number="4"><SampleName></SampleName><SampleFile></SampleFile></Layer>
      </Layers>
      <Volume>0.5</Volume><TuneCoarse>4</TuneCoarse><Pan>0.75</Pan>
    </Instrument>
  </Instruments>
  <PadNoteMap><PadNote number="3"><Note>52</Note></PadNote></PadNoteMap>
</Program></MPCVObject>)";

std::string change(const char* from, const char* to) {
    auto copy = drum;
    return copy.replace(copy.find(from), std::string(from).size(), to);
}
} // namespace

int main() {
    XpmKit kit;
    CHECK(parse_xpm("\xef\xbb\xbf" + drum, kit));
    CHECK(kit.layers.size() == 2);
    if (kit.layers.size() == 2) {
        const auto& a = kit.layers[0];
        const auto& b = kit.layers[1];
        CHECK(a.pad == 2 && a.note == 52 && b.note == 52);
        CHECK(a.name == "A & B" && a.file.empty() && b.file == "sub\\B.wav");
        CHECK(a.lo == 1 && a.hi == 75 && b.lo == 76 && b.hi == 127);
        CHECK(a.semis == 1.75f && b.semis == 2.f);
        CHECK(a.gain == .25f && std::abs(b.gain - .1f) < .0001f);
        CHECK(a.pan == 0.f && b.pan == .5f);
    }
    CHECK(parse_xpm("<Program type='Drum'><Instruments><Instrument number='1'><Layers>"
                    "<Layer><SampleName>Hat</SampleName></Layer></Layers></Instrument></Instruments></Program>", kit));
    CHECK(kit.layers.size() == 1 && kit.layers[0].note == 36 && kit.layers[0].hi == 127);
    CHECK(parse_xpm("<Program type='Drum'><Instruments>"
                    "<Instrument number='128'><Layers><Layer><SampleName>High</SampleName></Layer></Layers></Instrument>"
                    "<Instrument number='127'><Layers><Layer><Active>False</Active></Layer></Layers></Instrument>"
                    "</Instruments><PadNoteMap><PadNote number='128'><Note>10</Note></PadNote></PadNoteMap></Program>", kit));
    CHECK(kit.layers.size() == 1 && kit.layers[0].pad == 127 && kit.layers[0].note == 10);
    for (const auto& bad : {change("Drum", "Keygroup"), change("0.4", "nan"), change("0.4", "1e90"),
                            change("<SampleFile/>", "<SampleName>duplicate</SampleName>"),
                            change("<Instruments>", "<Instruments/><Instruments>"),
                            change("</Layers>", "</Layers><Layers/>"),
                            change(">76<", ">128<"), change(">75<", ">-1<"), change(">76<", ">7x<"),
                            change("number=\"2\"", "number=\"1\""), change("A &amp; B", "&foo;"),
                            change("</Layer>", "</Other>"), change("<Volume>", "<Signature/><Volume>"),
                            change("<MPCVObject>", "<!DOCTYPE a><MPCVObject>"), drum + drum,
                            drum.substr(0, drum.size()-1), std::string(3 << 20, 'a')}) {
        CHECK(!parse_xpm(bad, kit));
        CHECK(kit.layers.empty());
    }
    // Same dimensions as the redacted discovery, generated names and note order.
    std::string full = "<MPCVObject><Program type='Drum'><Instruments>";
    std::string mapping = "<PadNoteMap>";
    for (int pad = 1; pad <= 128; ++pad) {
        const auto id = std::to_string(pad);
        full += "<Instrument number='" + id + "'><Layers>";
        for (int l = 1; l <= 4; ++l) {
            full += "<Layer number='" + std::to_string(l) + "'><Active>True</Active><SampleFile/><SampleName>";
            if (l == 1 && pad <= 53) full += "Test" + id;
            full += "</SampleName></Layer>";
        }
        full += "</Layers></Instrument>";
        mapping += "<PadNote number='" + id + "'><Note>" + std::to_string(128-pad) + "</Note></PadNote>";
    }
    full += "</Instruments>" + mapping + "</PadNoteMap></Program></MPCVObject>";
    CHECK(parse_xpm(full, kit));
    CHECK(kit.layers.size() == 53 && kit.layers.front().note == 127 && kit.layers.back().note == 75);
    const std::string keys = R"(<Program type="Keygroup"><Instruments>
        <Instrument number="1"><LowNote>24</LowNote><HighNote>48</HighNote>
        <VolumeAttack>0.25</VolumeAttack><VolumeDecay>0.4</VolumeDecay>
        <VolumeSustain>0.75</VolumeSustain><VolumeRelease>0.2</VolumeRelease>
        <Layers><Layer><SampleName>Low</SampleName><RootNote>37</RootNote>
        <VelEnd>59</VelEnd></Layer><Layer><SampleName>High</SampleName>
        <VelStart>60</VelStart><KeyTrack>False</KeyTrack></Layer></Layers></Instrument>
        </Instruments></Program>)";
    CHECK(parse_xpm(keys, kit) && kit.keygroup && kit.layers.size() == 2);
    if (kit.layers.size() == 2) {
        const auto& a = kit.layers[0];
        CHECK(a.note == 24 && a.last == 48 && a.root == 36 && a.hi == 59);
        CHECK(a.env.attack == .25f && a.env.sustain == .75f && a.env.release == .2f);
        CHECK(!kit.layers[1].track && kit.layers[1].lo == 60);
    }
    auto invalid = keys;
    invalid.replace(invalid.find("48"), 2, "12");
    CHECK(!parse_xpm(invalid, kit) && kit.layers.empty());
    CHECK(parse_xpm(change("<Layers>", "<MuteGroup>4</MuteGroup><Layers>"), kit));
    CHECK(!kit.keygroup && !kit.layers.empty() && kit.layers[0].choke == 4);
    return failures ? 1 : 0;
}
