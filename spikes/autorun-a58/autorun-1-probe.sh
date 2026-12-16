#!/bin/sh
# spikes/autorun-a58/autorun-1-probe.sh: A58 test, step 1. READ-ONLY.
# Copy to the root of the card as `autorun.sh`. Writes nothing to the eMMC: it collects facts about how
# Akai's Developer mode ran it, into tmpfs (/tmp), the journal (RAM) and, best effort, the card.
OUT=/tmp/kern-a58.txt
HERE=$(cd "$(dirname "$0")" 2>/dev/null && pwd)
{
	echo "ran    : $(date -u +%Y-%m-%dT%H:%M:%SZ)"
	echo "argv0  : $0"
	echo "dir    : ${HERE:-unknown}   cwd: $(pwd)"
	echo "id     : $(id)"
	echo "shell  : $(readlink /proc/$$/exe)"
	echo "parent : $(tr '\0' ' ' < /proc/$PPID/cmdline 2>/dev/null)"
	echo "build  : $(cat /etc/version 2>/dev/null)"
	echo "acvs   : $(systemctl is-active acvs 2>&1)"
	echo "mount  : $(awk -v d="${HERE:-/nonexistent}" '$5 == d { print $5, $6 }' /proc/self/mountinfo)"
	echo "media  : $(ls /media 2>&1 | tr '\n' ' ')"
	echo "label  : $(blkid -c /dev/null 2>/dev/null | grep -c 'LABEL="KERN"') partition(s) labelled KERN"
	echo "end    : script finished"
} > "$OUT" 2>&1
while IFS= read -r line; do logger -t kern-a58 "$line"; done < "$OUT"
cp "$OUT" "${HERE:-/nonexistent}/a58-result.txt" 2>/dev/null || true
exit 0
