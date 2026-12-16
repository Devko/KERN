# Updating a KERN card

A card that already runs KERN updates itself; the first install is the [install guide](../../INSTALL.md).

**In KERN (the player's route; it has updated the author's Force several times, what is still untried is in [UNVERIFIED.md](UNVERIFIED.md)).** The Force must be on
Wi-Fi: join the network in MPC's Wi-Fi settings first, KERN reuses it and shows its state in MENU > SETTINGS. Then
in MENU > SETTINGS, on CARD:

1. **CHECK** (push twice) asks the update server whether a newer KERN is out. Nothing is checked on its own.
2. **DOWNLOAD** fetches it, checks KERN's release signature and keeps it on the card. Nothing changes yet.
3. **INSTALL** (transport stopped) saves your project and restarts KERN on the new build. The old build stays on the
   card as `KERN.old-<id>`. If the new build does not run for 30 seconds, the next start returns to the old one.
4. **PREVIOUS** goes back to the build the install replaced. **FROM STICK** takes a release from
   `KERN-DATA/Update` on the card, or a `KERN-UPDATE` folder on a USB stick, without a network.

SYSTEM > UPDATES chooses the line: **STABLE** (default) only offers releases that were tested and promoted;
**DEV** offers every build and is for people who want to test. A release that needs a newer starter or firmware
says so in a few words (`NEW STARTER`, `OLD FIRMWARE`); the starter install ([INSTALL.md](../../INSTALL.md)) stays a manual step. The card
must hold `KERN/share/update/release.pub`, KERN's release key (a build made without it cannot verify and refuses every
release); `make dist` copies it from `kern/update/release.pub`. Design: [54](../concept/54-online-update.md).

**With a card reader (verified path).** Build a new card folder ([BUILD.md](BUILD.md)), power the Force off, pull the card, replace
`KERN/` on it (keep `KERN-DATA/`), and put it back. Keep the old `KERN/` under another name
(for example `KERN.old-<build id>`) so you can go back.

**Over SSH (the developer's route; by hand, not scripted in this repository).** This updates a card
that already runs KERN: KERN-mode SSH ([DEV-SSH.md](DEV-SSH.md)) starts only when the card holds `KERN-DATA/ssh/authorized_keys` and
`ssh_host_ed25519_key`, so it is not the way to do a first install. The running build is not touched while the new
one is copied. The build writes no checksum list; make one on the PC. Pack on a PC with GNU tools (Linux, WSL) and
run the `ssh` lines from a shell where `< file` redirects work (Git Bash, WSL; not PowerShell). The Force's shell is
BusyBox 1.36: it has `tar`, `sha256sum`, `pidof`, `ps`, `killall`, no `pkill`, and wants `head -n 60`, not `head -60`.

```sh
# PC: $CARD is the finished card folder (build/force/card). A checksum list, and the files as one tar named KERN.new.up/
(cd "$CARD/KERN" && find . -type f -print0 | sort -z | xargs -0 sha256sum) > card.sha
tar -C "$CARD/KERN" --owner=0 --group=0 --transform 's,^\./,KERN.new.up/,' -cf card.tar .
# kh: a known_hosts file holding the Force's host key; <force-ip> is its address
SSH="ssh -i $HOME/.ssh/kern_force_ed25519 -p 2222 -o BatchMode=yes -o UserKnownHostsFile=kh -o StrictHostKeyChecking=yes root@<force-ip>"

# (a) copy next to the running build (stops if a KERN.new from before is still there)
$SSH 'set -e; cd /run/kern/card; [ ! -e KERN.new ] && [ ! -e KERN.new.up ] || exit 1; tar -xof -' < card.tar

# (b) verify every file and count them; only then give the folder its name KERN.new
$SSH 'cd /run/kern/card/KERN.new.up && sha256sum -c - > /tmp/kern-new.check 2>&1; rc=$?; grep -v ": OK$" /tmp/kern-new.check; rm /tmp/kern-new.check; [ $rc = 0 ] || exit 1; [ "$(find . -type f | wc -l)" = <number of files in card.sha> ] || exit 1; cd .. && mv KERN.new.up KERN.new && sync' < card.sha
```

A staged `KERN.new` changes nothing until the swap. When you want the new build, and with no unsaved work you mind
losing, swap and restart KERN **without a power cycle** (this interrupts playing; the old build runs until the
`kill`). On the Force, over the same `ssh`:

```sh
cd /run/kern/card
mv KERN KERN.old-<old build id> && mv KERN.new KERN && sync     # the fallback is KERN.old-*
kill -TERM $(pidof kern-engine) $(pidof kern-ui)                # both at once: kern-launch starts them again from the new KERN/bin
```

`kern-launch` (which keeps running) starts the engine again with the autosave (D7) and then the UI, so unsaved
edits of the open project come back, still marked unsaved: save them. The log (`KERN-DATA/logs/kern.log`) shows
`restarting` and the new build id. **Never** stop or restart the `kern` service itself (`systemctl stop kern`,
`kern-exit.sh`): that hands the Force back to MPC. To go back, swap the folders the other way
(`mv KERN KERN.new; mv KERN.old-<id> KERN`) and restart the same way. The older route, power off with the power key
and on again, also works [V:S22]. `make deploy` / `make restart`
([05 §4](../concept/05-dev-workflow.md#4-deploy-over-ssh)) are planned and do not exist. The in-KERN route above
does the staging, the swap and the rollback itself, with the same folder names (`KERN.new`, `KERN.old-<id>`);
[23 §7](../concept/23-settings.md#7-card-updates). KERN never writes its own update over a running build.

A project saved by a newer build may use a newer file version than an older build reads. Going back to an old
build can lose settings added by the newer one on its next save. Back up `KERN-DATA/Projects` before going back.
