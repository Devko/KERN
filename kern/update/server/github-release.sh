#!/bin/sh
# github-release.sh: makes the GitHub pre-release for one DEV version on the public repository, with the version's
# section of CHANGELOG.md as its notes. Run by the release maker after publish.sh, once the public repository holds
# the commit the version was built from (docs/PUBLIC-REPO.md). Downloads stay on kern.einblick.dev, signed.
#
#   sh update/server/github-release.sh v0.03 <public commit sha> [--dry-run]
#
# Needs gh (signed in) or a GH_TOKEN. The tag is created on that commit. Releases of STABLE would drop --prerelease:
# promote by editing the release on GitHub (or pass --stable).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
LOG=${KERN_CHANGELOG:-$HERE/../../../CHANGELOG.md}
REPO=${KERN_PUBLIC_REPO:-Devko/KERN}
[ $# -ge 2 ] || { sed -n '2,10p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 2; }
VER=$1 SHA=$2; shift 2
PRE=true DRY=0
for a in "$@"; do case $a in --dry-run) DRY=1 ;; --stable) PRE=false ;; *) echo "unknown option $a" >&2; exit 2 ;; esac; done
case $VER in v[0-9]*) ;; *) echo "version looks like v0.03" >&2; exit 2 ;; esac
case $SHA in '' | *[!0-9a-f]*) echo "the commit is a hex sha" >&2; exit 2 ;; esac
BODY=$(awk -v h="## $VER" '$0 == h { on = 1; next } on && /^## / { exit } on { print }' "$LOG" | sed '/./,$!d')
[ -n "$BODY" ] || { echo "$LOG has no section '## $VER'" >&2; exit 1; }
BODY="$BODY

**No warranty, use at your own risk.** Beta software: things can go wrong, including a Force that does not start, data loss and damaged card files. Back up first. Not affiliated with Akai Professional or inMusic Brands, Inc.

Downloads, signatures and the update line: https://kern.einblick.dev/ . Changelog: https://github.com/$REPO/blob/main/CHANGELOG.md"
if [ "$DRY" = 1 ]; then printf 'tag %s on %s (prerelease=%s) in %s\n\n%s\n' "$VER" "$SHA" "$PRE" "$REPO" "$BODY"; exit 0; fi
gh api -X POST "repos/$REPO/releases" -f tag_name="$VER" -f target_commitish="$SHA" -f name="KERN $VER" \
	-f body="$BODY" -F prerelease=$PRE -F draft=false --jq '.html_url'
