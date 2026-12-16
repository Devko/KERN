#!/bin/sh
# KERN starter install from the card, through Akai's Developer-mode autorun.
#
# Developer mode on, this card inserted while MPC runs, YES on MPC's prompt: MPC runs this file as root. It runs
# the starter installer from the folder next to it (kern-starter/install.sh --autorun), which writes the starter
# to the Force's internal storage exactly as the typed `install.sh --apply` does. Your YES is the confirmation.
# Nothing shows on the Force's screen: read KERN-INSTALL-LOG.txt in the card's root afterwards.
HERE=$(cd "$(dirname "$0")" 2>/dev/null && pwd) || exit 1
LOG="$HERE/KERN-INSTALL-LOG.txt"
TMP=/tmp/kern-install-log.$$
if [ -f "$HERE/kern-starter/install.sh" ]; then
	cd /tmp && sh "$HERE/kern-starter/install.sh" --autorun > "$TMP" 2>&1
	rc=$?
else
	rc=127
	echo "no kern-starter/install.sh next to autorun.sh ($HERE)" > "$TMP"
fi
{
	if [ $rc = 0 ]; then echo "RESULT: INSTALLED"; else echo "RESULT: NOT INSTALLED (exit status $rc). Read the lines below."; fi
	echo "When: $(date +%Y-%m-%dT%H:%M:%S)"
	echo "Next: switch Developer mode OFF in MPC (Preferences > Enhancements > Developer Panel): its SSH takes root"
	echo "      without a password. Then power the Force off and on with this card in: KERN starts instead of MPC."
	echo
	cat "$TMP"
} > "$LOG" 2>&1
rm -f "$TMP"
# Installed: stop MPC offering this file at every insertion.
[ $rc = 0 ] && mv "$HERE/autorun.sh" "$HERE/autorun.sh.done" 2> /dev/null
sync
exit $rc
