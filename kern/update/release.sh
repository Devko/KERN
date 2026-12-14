#!/bin/sh
# release.sh: packs a built card folder into a signed KERN release, or promotes one channel's release to
# another without rebuilding (docs/concept/54-online-update.md §3, §4). Runs on the release maker's PC
# (Linux, WSL): needs GNU tar, python3, sha512sum, and kern-sign / kern-fetch (make update-tools).
#
# Make a release (every build goes to DEV; STABLE only gets what was promoted):
#   sh update/release.sh --card build/force/card --key ~/keys/kern-release.key --seq next --version 0.3.0-dev1 \
#       --out build/release --channel dev [--notes "What changed, one line"] [--min-fw 20261106132031]
#
# Promote a tested DEV release to STABLE: the same archive, a new signed manifest of channel stable.
#   sh update/release.sh --promote 12 --from dev --channel stable --key ~/keys/kern-release.key --out build/release \
#       [--notes "Note for the players"]
#
# --card     the folder `make TARGET=force dist` made: it holds KERN/ (and KERN-DATA/, which is not shipped)
# --key      the private key file (kern-sign keygen); kept offline, never in the repository
# --seq      the release number: a whole number, or `next` (one more than the highest in --out). One counter for
#            every channel, and the only thing cards compare: a card installs only a larger number than it runs
# --version  a label for people, e.g. 0.3.0 (letters, digits . _ + -)
# --channel  stable (default) or dev (or another name: lowercase letters, digits, -): the folder it is published in
# --out      writes <out>/<channel>/{manifest.json, manifest.json.sig, kern-<seq>.tar}: those folders are what
#            the web server serves (see update/server/README.md)
#
# The release is refused if the build's own share/update/release.pub is not the public half of --key: a
# card that installed such a release would no longer trust the next one.
set -eu

CARD= KEY= SEQ= VERSION= OUT= NOTES= MINFW= CHANNEL=stable PROMOTE= FROM=
while [ $# -gt 0 ]; do
	[ $# -ge 2 ] || { echo "$1 needs a value" >&2; exit 2; }
	case $1 in
	--card) CARD=$2 ;; --key) KEY=$2 ;; --seq) SEQ=$2 ;; --version) VERSION=$2 ;; --out) OUT=$2 ;;
	--notes) NOTES=$2 ;; --min-fw) MINFW=$2 ;; --channel) CHANNEL=$2 ;; --promote) PROMOTE=$2 ;; --from) FROM=$2 ;;
	*) echo "unknown option $1" >&2; exit 2 ;;
	esac
	shift 2
done
usage() { sed -n '2,24p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 2; }
[ -n "$KEY" ] && [ -n "$OUT" ] || usage
case $CHANNEL in '' | *[!a-z0-9-]*) echo "--channel: lowercase letters, digits and - only" >&2; exit 2 ;; esac
[ -z "$MINFW" ] || case $MINFW in *[!0-9]*) echo "--min-fw is a firmware build number (digits)" >&2; exit 2 ;; esac

HERE=$(cd "$(dirname "$0")" && pwd)
KERN=$(cd "$HERE/.." && pwd)
SIGN=${KERN_SIGN:-$KERN/build/host/kern-sign}
FETCH=${KERN_FETCH_HOST:-$KERN/build/host/kern-fetch}
[ -x "$SIGN" ] && [ -x "$FETCH" ] || { echo "no kern-sign / kern-fetch: run  make update-tools  in kern/" >&2; exit 1; }
[ -f "$KEY" ] || { echo "no key file $KEY" >&2; exit 1; }
OUTDIR=$OUT/$CHANNEL
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

# The manifest, written by python (JSON quoting) from KERN_M_* variables.
write_manifest() {
	python3 -I - << 'PY'
import json, os, datetime
e = os.environ
m = {
    "format": 1,
    "product": "kern",
    "channel": e["KERN_M_CHANNEL"],
    "seq": int(e["KERN_M_SEQ"]),
    "version": e["KERN_M_VERSION"],
    "date": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d"),
    "kern_id": e["KERN_M_ID"],
    "archive": e["KERN_M_ARCHIVE"],
    "size": int(e["KERN_M_SIZE"]),
    "sha512": e["KERN_M_SHA"],
    "files": int(e["KERN_M_FILES"]),
    "starter_abi": int(e["KERN_M_ABI"]),
    "min_fw": e["KERN_M_MINFW"],
    "notes": e["KERN_M_NOTES"],
}
if e.get("KERN_M_FROM"):
    m["promoted_from"] = e["KERN_M_FROM"]
with open(e["KERN_M_OUT"], "w", newline="\n") as f:
    json.dump(m, f, indent=2, ensure_ascii=True)
    f.write("\n")
PY
}

sign_and_check() {   # PUBFILE
	"$SIGN" sign "$KEY" "$OUTDIR/manifest.json" "$OUTDIR/manifest.json.sig"
	# The same check a Force makes: the card's own key, the kern-fetch that ships on it.
	"$FETCH" verify "$1" "$OUTDIR/manifest.json" "$OUTDIR/manifest.json.sig"
}

highest_seq() {
	m=0
	for f in "$OUT"/*/kern-*.tar; do
		[ -f "$f" ] || continue
		n=${f##*/kern-}; n=${n%.tar}
		case $n in '' | *[!0-9]*) continue ;; esac
		[ "$n" -le "$m" ] || m=$n
	done
	echo "$m"
}

# ---------------------------------------------------------------- promote

if [ -n "$PROMOTE" ]; then
	[ -n "$FROM" ] || usage
	case $PROMOTE in '' | *[!0-9]*) echo "--promote takes a release number" >&2; exit 2 ;; esac
	[ "$FROM" != "$CHANNEL" ] || { echo "--from and --channel are the same channel" >&2; exit 2; }
	SRC=$OUT/$FROM/kern-$PROMOTE.tar
	[ -f "$SRC" ] || { echo "no $SRC: release $PROMOTE was never published to $FROM here" >&2; exit 1; }
	# Everything about the release is read from the archive itself, so what is promoted is exactly what was tested.
	mkdir "$WORK/p"
	tar -xOf "$SRC" ./install/RELEASE > "$WORK/p/RELEASE" 2> /dev/null || { echo "$SRC holds no install/RELEASE" >&2; exit 1; }
	[ "$(sed -n 's/^seq=//p' "$WORK/p/RELEASE")" = "$PROMOTE" ] || { echo "the archive says it is another release number" >&2; exit 1; }
	VERSION=$(sed -n 's/^version=//p' "$WORK/p/RELEASE")
	ID=$(tar -xOf "$SRC" ./kern.id | head -n 1)
	ABI=$(tar -xOf "$SRC" ./install/STARTER_ABI | head -n 1 | tr -d ' \r\n')
	tar -xOf "$SRC" ./share/update/release.pub > "$WORK/p/release.pub" || { echo "the archive holds no release.pub" >&2; exit 1; }
	[ "$("$SIGN" pub "$KEY")" = "$(tr -d ' \r\n' < "$WORK/p/release.pub")" ] || { echo "the archive's release.pub is not the public key of $KEY" >&2; exit 1; }
	FILES=$(tar -tvf "$SRC" | cut -c1 | grep -c '^-')
	# The channel moves forward only: promoting an older release than the one STABLE has would be a downgrade.
	if [ -f "$OUTDIR/manifest.json" ]; then
		cur=$("$FETCH" field "$OUTDIR/manifest.json" seq || echo 0)
		[ "$PROMOTE" -gt "$cur" ] || { echo "$CHANNEL is at release $cur already: only a larger number can be promoted" >&2; exit 1; }
	fi
	if [ -z "$NOTES" ] && [ -f "$OUT/$FROM/manifest.json" ] && [ "$("$FETCH" field "$OUT/$FROM/manifest.json" seq || echo 0)" = "$PROMOTE" ]; then
		NOTES=$("$FETCH" field "$OUT/$FROM/manifest.json" notes | head -n 1)
		MINFW=$("$FETCH" field "$OUT/$FROM/manifest.json" min_fw || true)
	fi
	mkdir -p "$OUTDIR"
	cp "$SRC" "$OUTDIR/kern-$PROMOTE.tar"
	SHA=$(sha512sum "$OUTDIR/kern-$PROMOTE.tar" | cut -d' ' -f1)
	SIZE=$(wc -c < "$OUTDIR/kern-$PROMOTE.tar" | tr -d ' ')
	KERN_M_SEQ=$PROMOTE KERN_M_VERSION=$VERSION KERN_M_ARCHIVE=kern-$PROMOTE.tar KERN_M_SIZE=$SIZE KERN_M_SHA=$SHA KERN_M_ID=$ID \
	KERN_M_ABI=$ABI KERN_M_FILES=$FILES KERN_M_NOTES=$NOTES KERN_M_MINFW=$MINFW KERN_M_CHANNEL=$CHANNEL KERN_M_FROM=$FROM \
	KERN_M_OUT="$OUTDIR/manifest.json" write_manifest
	sign_and_check "$WORK/p/release.pub"
	echo "release $VERSION (seq $PROMOTE) promoted from $FROM to $CHANNEL: $OUTDIR (same archive, new manifest)"
	echo "next: copy $OUTDIR/ to the web server (kern-$PROMOTE.tar first, manifest.json and manifest.json.sig last)"
	exit 0
fi

# ---------------------------------------------------------------- make a release

[ -n "$CARD" ] && [ -n "$SEQ" ] && [ -n "$VERSION" ] || usage
[ "$SEQ" != next ] || SEQ=$(($(highest_seq) + 1))
case $SEQ in '' | *[!0-9]*) echo "--seq must be a whole number, or next" >&2; exit 2 ;; esac
case $VERSION in *[!A-Za-z0-9._+-]*) echo "--version: letters, digits and . _ + - only" >&2; exit 2 ;; esac
[ -d "$CARD/KERN" ] || { echo "$CARD/KERN is not a card folder" >&2; exit 1; }
for f in bin/kern-launch bin/kern-engine bin/kern-ui bin/kern-update bin/kern-fetch kern.id install/STARTER_ABI share/update/release.pub share/update/roots.pem install/update-url; do
	[ -f "$CARD/KERN/$f" ] || { echo "the card folder lacks KERN/$f (run make TARGET=force dist)" >&2; exit 1; }
done
if [ "$("$SIGN" pub "$KEY")" != "$(tr -d ' \r\n' < "$CARD/KERN/share/update/release.pub")" ]; then
	echo "KERN/share/update/release.pub is not the public key of $KEY: cards that install this release could not verify the next one" >&2
	exit 1
fi
for f in "$OUT"/*/kern-"$SEQ".tar; do
	[ ! -e "$f" ] || { echo "$f exists: a release number is used once" >&2; exit 1; }
done
mkdir -p "$OUTDIR"

# The build as a player's card gets it: everything under KERN/, plus install/RELEASE.
mkdir "$WORK/tree"
cp -a "$CARD/KERN/." "$WORK/tree/"
printf 'seq=%s\nversion=%s\n' "$SEQ" "$VERSION" > "$WORK/tree/install/RELEASE"

ARCHIVE=kern-$SEQ.tar
tar --sort=name --owner=0 --group=0 --numeric-owner -cf "$OUTDIR/$ARCHIVE" -C "$WORK/tree" .
SHA=$(sha512sum "$OUTDIR/$ARCHIVE" | cut -d' ' -f1)
SIZE=$(wc -c < "$OUTDIR/$ARCHIVE" | tr -d ' ')
ID=$(head -n 1 "$CARD/KERN/kern.id")
ABI=$(head -n 1 "$CARD/KERN/install/STARTER_ABI" | tr -d ' \r\n')
FILES=$(find "$WORK/tree" -type f | wc -l | tr -d ' ')
KERN_M_SEQ=$SEQ KERN_M_VERSION=$VERSION KERN_M_ARCHIVE=$ARCHIVE KERN_M_SIZE=$SIZE KERN_M_SHA=$SHA KERN_M_ID=$ID \
KERN_M_ABI=$ABI KERN_M_FILES=$FILES KERN_M_NOTES=$NOTES KERN_M_MINFW=$MINFW KERN_M_CHANNEL=$CHANNEL KERN_M_FROM= \
KERN_M_OUT="$OUTDIR/manifest.json" write_manifest
sign_and_check "$CARD/KERN/share/update/release.pub"
echo "release $VERSION (seq $SEQ, $SIZE bytes, $FILES files, SHA-512 ${SHA%"${SHA#????????????}"}...) written to $OUTDIR"
echo "next: copy $OUTDIR/ to the web server (kern-$SEQ.tar first, manifest.json and manifest.json.sig last)"
