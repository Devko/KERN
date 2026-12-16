# What only the author has confirmed

KERN has run on one Force. These are the steps of the guides that have not been run on a device, or whose source is
unsettled; the open assumption `[A##]` ([ASSUMPTIONS.md](../concept/ASSUMPTIONS.md)) says what would settle each.

Settled by the owner on 2026-12-14: Developer mode gives passwordless root SSH, a plain 16 GB card is enough, and no
firmware other than build `20261106132031` has been tried. What is still open:

1. **The first install from Windows with only the two zips [A149].** Not yet run: whether MPC mounts the card as
   `/media/KERN` when it is inserted while MPC runs (only the starter's own mount has been seen), and whether Windows'
   built-in `ssh.exe` logs in to the Force (Windows' bundled `ssh-keyscan` is known to fail on the Force's key
   exchange). The [shell guide](../../INSTALL-SHELL.md) does not depend on the card's mount; it was run, from a copy
   in `/tmp`, on 2026-12-12.
2. **Root access without MockbaMod's leftovers [A60].** The author's Force has both Developer mode and the
   leftovers; a run with Developer mode on and the leftovers gone has not been made.
3. **The install through Developer mode's `autorun.sh` [A58]** (INSTALL.md step 3, the default route). On the author's
   Force the SD slot offers the card's `autorun.sh`, YES runs it as root, the dry run and the real write
   (`install.sh --autorun`: the YES on MPC's screen replaces the typed `yes`) ran that way, and KERN booted from the
   card afterwards (2026-12-16, [spikes/autorun-a58](../../spikes/autorun-a58/README.md), [V:S44]). **Not yet run:** a
   run from a fresh Windows PC with only the two zips [A149], a Force that never had the starter (the test unit had
   it removed two minutes earlier), and the route on a firmware after an Akai update (M1u).
4. **`uninstall.sh` has run once on a device** (the author's, 2026-12-16 [V:S44]); other units and the case after a
   failed boot are untried. There is no uninstall from KERN's menu yet.
5. **The starter after an Akai update** (milestone M1u) and any firmware other than the tested build.
6. **A fresh build from nothing** ([BUILD.md](BUILD.md)): the commands are those of the scripts and
   [tools/README](../../kern/tools/README.md); the author's PC has an older setup (a `cmake` in a Python virtual
   environment). Whether the distribution's `cmake` suffices was not checked.
7. **Clone URL and branch for outside users**, once the public repository carries this code.
8. **The menu route back to MPC** (MENU, pad 4, twice) on the current card.
9. **The dev SSH host-key command** in [DEV-SSH.md](DEV-SSH.md) (`ssh-keygen`): the design needs an ED25519 host key in
   `KERN-DATA/ssh/`; how the author made theirs is not written down.
10. **A deliberately bad build through the in-KERN update** ([54](../concept/54-online-update.md) UP3, A143-A148). CHECK,
   DOWNLOAD, INSTALL and PREVIOUS have run on the author's Force (v0.01 to v0.03, 2026-12-14, and later builds from a stick);
   a build that fails to start on purpose, to see the swap back, has not. Nor has STABLE promotion: the STABLE line is empty.
