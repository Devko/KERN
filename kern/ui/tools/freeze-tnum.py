# Freezes Barlow Condensed's tabular figures (the 'tnum' feature, glyphs zero.tf..nine.tf) into the
# default digits, because NanoVG (fontstash) maps codepoints to glyphs without OpenType features.
# The result is renamed "Barlow Condensed TF" (OFL 1.1 allows modified versions; Barlow has no
# Reserved Font Name, the rename only keeps it apart from the upstream font).
#   python3 freeze-tnum.py BarlowCondensed-SemiBold.ttf ...   -> BarlowCondensedTF-SemiBold.ttf
import sys
from fontTools.ttLib import TTFont
DIG = ["zero","one","two","three","four","five","six","seven","eight","nine"]
for src in sys.argv[1:]:
    f = TTFont(src)
    for t in f["cmap"].tables:
        if not t.isUnicode(): continue
        for i, n in enumerate(DIG):
            if 0x30 + i in t.cmap: t.cmap[0x30 + i] = n + ".tf"
    for rec in f["name"].names:
        s = rec.toUnicode()
        s2 = s.replace("Barlow Condensed", "Barlow Condensed TF").replace("BarlowCondensed", "BarlowCondensedTF")
        if s2 != s: rec.string = s2
    out = src.replace("BarlowCondensed-", "BarlowCondensedTF-")
    f.save(out); print("wrote", out)
