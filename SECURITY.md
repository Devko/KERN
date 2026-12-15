# Security

## Reporting a problem in KERN

Use GitHub's private vulnerability reporting on this repository (Security tab, "Report a vulnerability").
Please do not open a public issue for a security problem. KERN is a hobby project by one author; expect a
reply in days, not hours.

In scope: KERN's own code (engine, UI, tools, the starter scripts, the online-update client) and the way KERN's
card and starter change the Force. Out of scope: Akai's firmware, bootloader, kernel, drivers, update signing
and the MPC software. Reports about those belong to the manufacturer, and this project does not research
them (see [CONTRIBUTING.md](CONTRIBUTING.md#what-this-project-does-not-do)).

## What installing KERN changes, and the risks you take

- KERN runs from the SD card. Without the card the Force boots Akai's firmware as normal.
- The **starter** is the one write to the Force's internal storage: about 1.4 KiB in the root filesystem plus
  `/data/kern`, once per firmware version. `spikes/starter/uninstall.sh` removes it. You install it on your own
  device at your own risk; the software comes without warranty ([LICENSE](LICENSE)).
- **Developer mode means passwordless root on your network.** Installing the starter needs root, and on the
  Force that comes from Akai's Developer mode, which starts `sshd` with root login and no password. Anyone who
  can reach the Force's port 22 while it is on has full control of the unit. Use it on a network you trust,
  or with the Force connected only to your PC, and switch Developer mode off again after the install
  ([INSTALL.md](INSTALL.md) steps 2 and 5).
- KERN's own development SSH (`kern-devssh`, port 2222) is opt-in: it does nothing unless you put your own
  `authorized_keys` and host key on the card, and it takes only keys, never a password. Do not put a key on a
  card you hand to someone else.
- Only the firmware builds listed in `KERN/install/tested-firmware` are tested. The installer refuses an
  untested build.

## Keys

The online-update client verifies signed releases against the public key `release.pub`. The matching private
key is held by the maintainer and is never in this repository. If you see a private key in the tree or its
history, report it as above.
