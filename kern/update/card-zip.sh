#!/bin/sh
# card-zip.sh: makes the first-install downloads of a published release (docs/concept/54-online-update.md §11):
#   kern-card-<version>.zip     the SD card's contents: KERN/ (exactly the release archive's files) and KERN-DATA/
#                               (the demo content). Extracted to the root of an exFAT card labelled KERN.
#   kern-starter-abi<N>-r<seq>.zip   the starter installer's folder (spikes/starter, without its card/ folder): plus autorun.sh at its top level: what the
#                               one eMMC write runs, from the card through Akai's Developer-mode autorun (INSTALL.md step 3) or
#                               from the PC over SSH.
#   card.json, card.json.sig    a flat JSON manifest of the two zips (names, sizes, SHA-512), signed with the
#                               release key like manifest.json, so a page or a person can check a download.
# Runs on the release maker's PC (Linux, WSL) after release.sh, once per channel; needs GNU tar, python3, sha512sum.
#
#   sh update/card-zip.sh --out build/release --channel dev --key ~/keys/kern-release.key
#
# It reads <out>/<channel>/{manifest.json,kern-<seq>.tar}, checks the archive against the manifest's SHA-512,
# and writes the three files next to them. A promoted STABLE release gets the same KERN/ as its DEV original (the
# archive is the same). The zips hold no Akai file and no private key. publish.sh puts them on the site.
set -eu

OUT= CHANNEL=stable KEY= CONTENT= STARTER=
while [ $# -gt 0 ]; do
	[ $# -ge 2 ] || { echo "$1 needs a value" >&2; exit 2; }
	case $1 in
	--out) OUT=$2 ;; --channel) CHANNEL=$2 ;; --key) KEY=$2 ;; --content) CONTENT=$2 ;; --starter) STARTER=$2 ;;
	*) echo "unknown option $1" >&2; exit 2 ;;
	esac
	shift 2
done
usage() { sed -n '2,16p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 2; }
[ -n "$OUT" ] && [ -n "$KEY" ] || usage
case $CHANNEL in '' | *[!a-z0-9-]*) echo "--channel: lowercase letters, digits and - only" >&2; exit 2 ;; esac

HERE=$(cd "$(dirname "$0")" && pwd)
KERN=$(cd "$HERE/.." && pwd)
CONTENT=${CONTENT:-$KERN/content}               # holds KERN-DATA/ (the demo project)
STARTER=${STARTER:-$KERN/../spikes/starter}     # install.sh, verify.sh, uninstall.sh, stub/, data-kern/
SIGN=${KERN_SIGN:-$KERN/build/host/kern-sign}
FETCH=${KERN_FETCH_HOST:-$KERN/build/host/kern-fetch}
[ -x "$SIGN" ] && [ -x "$FETCH" ] || { echo "no kern-sign / kern-fetch: run  make update-tools  in kern/" >&2; exit 1; }
[ -f "$KEY" ] || { echo "no key file $KEY" >&2; exit 1; }
D=$OUT/$CHANNEL
[ -f "$D/manifest.json" ] || { echo "no $D/manifest.json: run release.sh first" >&2; exit 1; }
for f in install.sh verify.sh uninstall.sh stub data-kern; do
	[ -e "$STARTER/$f" ] || { echo "no $STARTER/$f: this is not the starter folder" >&2; exit 1; }
done
[ -d "$CONTENT/KERN-DATA" ] || { echo "no $CONTENT/KERN-DATA" >&2; exit 1; }

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
field() { "$FETCH" field "$D/manifest.json" "$1"; }

SEQ=$(field seq); VERSION=$(field version); ARCHIVE=$(field archive); SHA=$(field sha512); ABI=$(field starter_abi)
DATE=$(field date)
case $ARCHIVE in kern-[0-9]*.tar) ;; *) echo "the manifest names an odd archive '$ARCHIVE'" >&2; exit 1 ;; esac
[ -f "$D/$ARCHIVE" ] || { echo "no $D/$ARCHIVE" >&2; exit 1; }
[ "$(sha512sum "$D/$ARCHIVE" | cut -d' ' -f1)" = "$SHA" ] || { echo "$D/$ARCHIVE does not match the manifest's SHA-512" >&2; exit 1; }
case $VERSION in '' | *[!A-Za-z0-9._+-]*) echo "the version '$VERSION' is not a plain label" >&2; exit 1 ;; esac

# The release's KERN/ folder, as release.sh packed it.
mkdir "$WORK/card" "$WORK/card/KERN"
tar -xf "$D/$ARCHIVE" -C "$WORK/card/KERN"
[ -f "$WORK/card/KERN/kern.id" ] && [ -f "$WORK/card/KERN/bin/kern-launch" ] || { echo "the archive is not a KERN card folder" >&2; exit 1; }
# The starter in this checkout must be the one the release expects, or the card would not start.
[ "$(head -n 1 "$STARTER/card/KERN/install/STARTER_ABI" | tr -d ' \r\n')" = "$ABI" ] ||
	{ echo "the starter in $STARTER is not ABI $ABI, the release's: check out the commit the release was built from" >&2; exit 1; }
[ "$(head -n 1 "$WORK/card/KERN/install/STARTER_ABI" | tr -d ' \r\n')" = "$ABI" ] || { echo "the archive's STARTER_ABI is not the manifest's" >&2; exit 1; }
cp -R "$CONTENT/KERN-DATA" "$WORK/card/KERN-DATA"
mkdir -p "$WORK/starter"
for f in install.sh verify.sh uninstall.sh stub data-kern; do
	cp -R "$STARTER/$f" "$WORK/starter/"
done
# The folder's README is the user-facing zip/README.md; the spike's own README.md and ROLLBACK.md stay in the repository.
[ -f "$STARTER/zip/README.md" ] || { echo "no $STARTER/zip/README.md" >&2; exit 1; }
cp "$STARTER/zip/README.md" "$WORK/starter/README.md"
[ -f "$STARTER/zip/autorun.sh" ] || { echo "no $STARTER/zip/autorun.sh" >&2; exit 1; }
cp "$STARTER/zip/autorun.sh" "$WORK/autorun.sh"   # the starter zip's top level, next to kern-starter/

CARDZIP=kern-card-$VERSION.zip
STARTZIP=kern-starter-abi$ABI-r$SEQ.zip
rm -f "$D"/kern-card-*.zip "$D"/kern-starter-abi*.zip
# Fixed time stamps and sorted names: the same input gives the same bytes. exFAT keeps no modes; the zip still marks
# the programs executable for anyone who unpacks it elsewhere.
KERN_Z_AUTORUN="$WORK/autorun.sh" KERN_Z_CARD="$WORK/card" KERN_Z_START="$WORK/starter" KERN_Z_OUT="$D" KERN_Z_CARDZIP=$CARDZIP KERN_Z_STARTZIP=$STARTZIP \
python3 -I - << 'PY'
import os, zipfile
e = os.environ
STAMP = (2026, 1, 1, 0, 0, 0)
def pack(root, top, dest):
    with zipfile.ZipFile(dest, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for base, dirs, files in os.walk(root):
            dirs.sort()
            rel = os.path.relpath(base, root)
            if rel != ".":
                zi = zipfile.ZipInfo((top + rel.replace(os.sep, "/") + "/"), STAMP)
                zi.external_attr = (0o40755 << 16) | 0x10
                z.writestr(zi, b"")
            for name in sorted(files):
                p = os.path.join(base, name)
                arc = top + os.path.relpath(p, root).replace(os.sep, "/")
                zi = zipfile.ZipInfo(arc, STAMP)
                zi.compress_type = zipfile.ZIP_DEFLATED
                exe = name.endswith(".sh") or "/bin/" in ("/" + arc)
                zi.external_attr = (0o100755 if exe else 0o100644) << 16
                with open(p, "rb") as f:
                    z.writestr(zi, f.read())
pack(e["KERN_Z_CARD"], "", os.path.join(e["KERN_Z_OUT"], e["KERN_Z_CARDZIP"]))
pack(e["KERN_Z_START"], "kern-starter/", os.path.join(e["KERN_Z_OUT"], e["KERN_Z_STARTZIP"]))
# autorun.sh at the zip's top level: unzipped onto the card it sits in the card's root, where Akai's Developer-mode
# autorun looks for it.
with zipfile.ZipFile(os.path.join(e["KERN_Z_OUT"], e["KERN_Z_STARTZIP"]), "a", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    zi = zipfile.ZipInfo("autorun.sh", STAMP)
    zi.compress_type = zipfile.ZIP_DEFLATED
    zi.external_attr = 0o100755 << 16
    with open(e["KERN_Z_AUTORUN"], "rb") as f:
        z.writestr(zi, f.read())
PY

csize=$(wc -c < "$D/$CARDZIP" | tr -d ' ');   csha=$(sha512sum "$D/$CARDZIP" | cut -d' ' -f1)
ssize=$(wc -c < "$D/$STARTZIP" | tr -d ' ');   ssha=$(sha512sum "$D/$STARTZIP" | cut -d' ' -f1)
KERN_C_CH=$CHANNEL KERN_C_SEQ=$SEQ KERN_C_VER=$VERSION KERN_C_DATE=$DATE KERN_C_ABI=$ABI \
KERN_C_CZ=$CARDZIP KERN_C_CS=$csize KERN_C_CH512=$csha KERN_C_SZ=$STARTZIP KERN_C_SS=$ssize KERN_C_SH512=$ssha \
KERN_C_OUT="$D/card.json" python3 -I - << 'PY'
import json, os
e = os.environ
m = {
    "format": 1,
    "product": "kern-card",
    "channel": e["KERN_C_CH"],
    "seq": int(e["KERN_C_SEQ"]),
    "version": e["KERN_C_VER"],
    "date": e["KERN_C_DATE"],
    "starter_abi": int(e["KERN_C_ABI"]),
    "card_zip": e["KERN_C_CZ"],
    "card_size": int(e["KERN_C_CS"]),
    "card_sha512": e["KERN_C_CH512"],
    "starter_zip": e["KERN_C_SZ"],
    "starter_size": int(e["KERN_C_SS"]),
    "starter_sha512": e["KERN_C_SH512"],
}
with open(e["KERN_C_OUT"], "w", newline="\n") as f:
    json.dump(m, f, indent=2, ensure_ascii=True)
    f.write("\n")
PY
"$SIGN" sign "$KEY" "$D/card.json" "$D/card.json.sig"
# The same check a site visitor can make: the card's own public key.
"$FETCH" verify "$WORK/card/KERN/share/update/release.pub" "$D/card.json" "$D/card.json.sig"
echo "first-install files for $VERSION (release $SEQ) written to $D: $CARDZIP ($csize bytes), $STARTZIP ($ssize bytes), card.json(.sig)"
echo "next: sh update/server/publish.sh --deploy $OUT"
