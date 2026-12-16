#!/bin/sh
# spikes/autorun-a58/autorun-2-installer-dryrun.sh: A58 test, step 2. READ-ONLY.
# Copy to the root of the card as `autorun.sh`; the starter folder (`kern-starter`) must be on the card's root.
# Runs the starter installer in its DRY-RUN mode (no `--apply`): it checks the device and prints what it
# would write; it writes nothing to the eMMC. It is called through `sh`, because the card is mounted noexec.
HERE=$(cd "$(dirname "$0")" 2>/dev/null && pwd)
OUT=/tmp/kern-a58-dryrun.txt
{
	echo "ran : $(date -u +%Y-%m-%dT%H:%M:%SZ) as $(id)"
	if [ -f "$HERE/kern-starter/install.sh" ]; then
		cd /tmp && sh "$HERE/kern-starter/install.sh" 2>&1
		echo "install.sh dry run exit status: $?"
	else
		echo "no kern-starter/install.sh next to this script ($HERE)"
	fi
} > "$OUT" 2>&1
while IFS= read -r line; do logger -t kern-a58 "$line"; done < "$OUT"
cp "$OUT" "${HERE:-/nonexistent}/a58-dryrun.txt" 2>/dev/null || true
exit 0
