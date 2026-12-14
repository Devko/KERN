# Static instances for NanoVG (stb_truetype reads no variations and no OpenType features):
# pins the axes, and for Archivo maps the digits straight to their tabular glyphs (tnum), so numbers do
# not jitter while they change. Sources: github.com/google/fonts ofl/archivo, ofl/publicsans (OFL 1.1,
# no Reserved Font Name). Usage: python3 make_fonts.py Archivo[wdth,wght].ttf PublicSans[wght].ttf
import sys
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

def bake_tnum(f):
    gsub = f['GSUB'].table
    idx = {i for fr in gsub.FeatureList.FeatureRecord if fr.FeatureTag == 'tnum' for i in fr.Feature.LookupListIndex}
    sub = {}
    for i in idx:
        for st in gsub.LookupList.Lookup[i].SubTable:
            st = getattr(st, 'ExtSubTable', st)
            sub.update(getattr(st, 'mapping', {}))
    for t in f['cmap'].tables:
        for cp, g in list(t.cmap.items()):
            if g in sub: t.cmap[cp] = sub[g]

archivo, public = sys.argv[1], sys.argv[2]
for loc, out in [({"wdth": 125, "wght": 800}, "Archivo-ExpandedExtraBold.ttf"),
                 ({"wdth": 100, "wght": 700}, "Archivo-Bold.ttf"),
                 ({"wdth": 75, "wght": 700}, "Archivo-CondensedBold.ttf")]:
    f = instantiateVariableFont(TTFont(archivo), loc, updateFontNames=False)
    bake_tnum(f); f.save(out)
for w, out in [(500, "PublicSans-Medium.ttf"), (700, "PublicSans-Bold.ttf")]:
    instantiateVariableFont(TTFont(public), {"wght": w}, updateFontNames=False).save(out)
