#!/bin/sh
# publish.sh: assembles kern.einblick.dev from release.sh's output folder, and optionally deploys it.
#
#   sh update/server/publish.sh build/release              # fills update/site/public/{stable,dev}/ and release.pub
#   sh update/server/publish.sh --deploy build/release     # the same, then `npx wrangler pages deploy --branch main` from update/site/
#
# <out> is release.sh's --out: it holds <channel>/{manifest.json, manifest.json.sig, kern-<seq>.tar} and, when
# card-zip.sh was run, card.json(.sig) with the two first-install zips it names (checked the same way). Each deploy
# replaces the whole site, so every channel found in <out> is copied again, and only the archive its manifest
# names (older archives stay in <out>, not on the site). Cloudflare Pages takes files up to 25 MiB; a larger
# release stops here. Every manifest is checked against update/release.pub with the kern-fetch a card carries,
# so a wrong key or a damaged copy never goes live. Nothing secret is copied: the private key stays where
# kern-sign keygen made it. Needs Node and wrangler only for --deploy (`npx wrangler login` once, in a browser).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
UPD=$(dirname "$HERE")
DEPLOY=0
[ "${1:-}" != --deploy ] || { DEPLOY=1; shift; }
[ $# = 1 ] || { sed -n '2,6p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 2; }
OUT=$1
SITE=${KERN_SITE:-$UPD/site}
PUB=${KERN_RELEASE_PUB:-$UPD/release.pub}
FETCH=${KERN_FETCH:-$UPD/../build/host/kern-fetch}
MAX=26214400

[ -f "$PUB" ] || { echo "no $PUB: make the release key first (kern-sign keygen, docs/concept/54 §3)" >&2; exit 1; }
[ -x "$FETCH" ] || { echo "no $FETCH: run 'make update-tools' in kern/" >&2; exit 1; }
# The pages (home, releases, the install guides from INSTALL.md and INSTALL-SHELL.md) are built from site/src before anything is copied.
if [ -f "$SITE/build.py" ]; then python3 -I "$SITE/build.py" --out "$SITE/public" || { echo "the site pages did not build" >&2; exit 1; }; fi
found=0
for d in "$OUT"/*/; do
	[ -f "$d/manifest.json" ] || continue
	ch=$(basename "$d")
	case $ch in '' | *[!a-z0-9-]*) continue ;; esac
	[ -f "$d/manifest.json.sig" ] || { echo "$d has no manifest.json.sig" >&2; exit 1; }
	"$FETCH" verify "$PUB" "$d/manifest.json" "$d/manifest.json.sig" >/dev/null || { echo "$d: the signature does not match $PUB" >&2; exit 1; }
	arc=$(sed -n 's/.*"archive": *"\([^"]*\)".*/\1/p' "$d/manifest.json")
	case $arc in kern-[0-9]*.tar) ;; *) echo "$d: the manifest names an odd archive '$arc'" >&2; exit 1 ;; esac
	[ -f "$d/$arc" ] || { echo "$d/$arc is missing" >&2; exit 1; }
	size=$(wc -c < "$d/$arc")
	[ "$size" -le "$MAX" ] || { echo "$d/$arc is $size bytes: Cloudflare Pages takes 25 MiB a file at most" >&2; exit 1; }
	rm -rf "$SITE/public/$ch"
	mkdir -p "$SITE/public/$ch"
	cp -p "$d/manifest.json" "$d/manifest.json.sig" "$d/$arc" "$SITE/public/$ch/"
	# The first-install downloads (card-zip.sh), when it was run for this channel: card.json names two zips.
	if [ -f "$d/card.json" ]; then
		[ -f "$d/card.json.sig" ] || { echo "$d has a card.json but no card.json.sig" >&2; exit 1; }
		"$FETCH" verify "$PUB" "$d/card.json" "$d/card.json.sig" >/dev/null || { echo "$d: card.json is not signed by $PUB" >&2; exit 1; }
		for k in card starter; do
			zn=$("$FETCH" field "$d/card.json" ${k}_zip); zs=$("$FETCH" field "$d/card.json" ${k}_size); zh=$("$FETCH" field "$d/card.json" ${k}_sha512)
			case $zn in kern-card-*.zip | kern-starter-abi*.zip) ;; *) echo "$d: card.json names an odd file '$zn'" >&2; exit 1 ;; esac
			[ -f "$d/$zn" ] || { echo "$d/$zn is missing" >&2; exit 1; }
			[ "$(wc -c < "$d/$zn" | tr -d ' ')" = "$zs" ] && [ "$(sha512sum "$d/$zn" | cut -d' ' -f1)" = "$zh" ] ||
				{ echo "$d/$zn does not match card.json" >&2; exit 1; }
			[ "$zs" -le "$MAX" ] || { echo "$d/$zn is $zs bytes: Cloudflare Pages takes 25 MiB a file at most" >&2; exit 1; }
			cp -p "$d/$zn" "$SITE/public/$ch/"
		done
		cp -p "$d/card.json" "$d/card.json.sig" "$SITE/public/$ch/"
		echo "$ch: first-install zips (card.json, kern-card, kern-starter)"
	fi
	echo "$ch: $(sed -n 's/.*"version": *"\([^"]*\)".*/\1/p' "$d/manifest.json") (release $(sed -n 's/.*"seq": *\([0-9]*\).*/\1/p' "$d/manifest.json"), $size bytes)"
	found=$((found + 1))
done
[ "$found" -gt 0 ] || { echo "no <channel>/manifest.json in $OUT" >&2; exit 1; }
cp -p "$PUB" "$SITE/public/release.pub"
echo "site ready: $SITE/public ($found channel(s))"
if [ "$DEPLOY" = 1 ]; then
	cd "$SITE" && npx wrangler pages deploy --branch main
else
	echo "deploy: cd $SITE && npx wrangler pages deploy --branch main"
fi
