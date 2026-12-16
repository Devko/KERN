# Install KERN on an Akai Force

You copy KERN to an SD card, put the card in the Force, and let the Force run the installer **from the card**: with
Akai's Developer mode on, MPC offers the card's `autorun.sh` and you tap YES. No terminal and no network are needed.
(If you prefer a terminal, the same installer runs over `ssh`: [the last section](#install-over-ssh-instead).)

> **KERN is beta. No warranty, use at your own risk.** It is beta software from one author, tried on one Force. Things
> can go wrong: KERN can crash, lose or corrupt projects and samples, damage the SD card's files, or fail to start. The
> install writes to the Force's internal storage, and in the worst case a mistake, a power cut or an unexpected
> firmware can leave the unit unable to start, which may need repair at your cost. Back up what you care about first.
> Changing a device can affect any warranty Akai or the seller gives you. KERN is not affiliated with Akai
> Professional or inMusic Brands, Inc.

Using Linux, macOS or WSL, or would rather not copy the installer to the card? [Install from a shell](INSTALL-SHELL.md)
does the same over the network. To build the card yourself instead of downloading it: [BUILD.md](docs/guides/BUILD.md).

## What you need

- An **Akai Force on MPC OS 3.10.1** (`/etc/version` build `20261106132031`). It is the only firmware KERN has run on,
  and the installer refuses any other.
- An **SD card**, 16 GB is enough.
- A **PC** that can read and write the card: to format it, unzip two files onto it and read one text file after the
  install. For the optional `ssh` route you also need an SSH client (Windows 10 and 11, macOS and Linux have one) and
  the Force on the same network.

**What it changes:** one thing on the Force's internal storage, the *starter*: about 1.4 KiB in the root filesystem and
a few KiB under `/data/kern`, written once per firmware version. It is a small stub that asks "is a KERN card in?"
before MPC starts. No Akai file is edited, and without the card the Force starts MPC as on a stock unit. You can
remove it again (see Undo at the end).

## 1. Make the card

1. Download two zips from [kern.einblick.dev/releases](https://kern.einblick.dev/releases/#dev) (line **DEV**, box
   *Download for a first install*): `kern-card-<version>.zip` and `kern-starter-abi<N>-r<seq>.zip`.
2. Format the card **exFAT** with the volume label **`KERN`**, in capitals. On Windows: right-click the card in
   Explorer, Format, File system *exFAT*, Volume label `KERN`.
3. Unzip the card zip onto the card, so that the folders `KERN` and `KERN-DATA` are in the card's top level.
4. Unzip the starter zip onto the card's top level too. It adds the folder `kern-starter` and the file `autorun.sh`
   (a starter zip made for this route; an older one has no `autorun.sh`, then use
   [the ssh route](#install-over-ssh-instead)).
5. Eject the card properly.

## 2. Turn on Developer mode

On the Force, in MPC: Preferences > Enhancements > Developer Panel. Switch Developer mode **on**. MPC only offers a
card's `autorun.sh` while it is on.

> **Developer mode means passwordless root on your network.** While it is on, anyone who can reach the Force can log in
> as root without a password. Use it on a network you trust, only for this install, and **switch it off again in step
> 4.** KERN does not need it afterwards.

## 3. Run the installer from the card

> **Tested on one Force.** This route has installed the starter once, on the author's unit (2026-12-16), and KERN
> booted from the card afterwards [V:S44]. If the log says `NOT INSTALLED` or anything looks wrong, use
> [the ssh route](#install-over-ssh-instead).

1. Put the card into the Force's card slot **while MPC is running**.
2. MPC asks: *"The drive KERN contains an autorun script. Do you want to run it now?"* Tap **YES**. This is your
   confirmation that the installer may write the starter to the Force's internal storage (about 1.4 KiB in the root
   filesystem and a few KiB under `/data/kern`). **NO** runs nothing.
3. **Nothing appears on the Force's screen.** Wait one minute. MPC stays usable.
4. Switch the Force off with the power key, take the card out, and open **`KERN-INSTALL-LOG.txt`** in the card's top
   level on the PC. Its first line says `RESULT: INSTALLED`, or `RESULT: NOT INSTALLED` and the reason below it. The
   installer refuses, and writes nothing, on anything unexpected: not root, another firmware build, a file already in
   place, too little space. Do not edit the scripts to get past a refusal.
5. After a successful install the card's `autorun.sh` is renamed `autorun.sh.done`, so MPC stops offering it.

## 4. Start KERN

1. Switch **Developer mode off** in MPC (step 2) if you have not yet. If the Force is already off, do it the next
   time MPC runs; until then anyone on your network can log in as root.
2. Put the card in the Force, power it on. KERN's screen appears instead of MPC.

You can delete the `kern-starter` folder and `autorun.sh.done` from the card now, or keep them for an uninstall.

**Power off:** a short press of the power key saves your work and powers the Force off.
**Back to MPC:** power off, pull the card, power on. To leave KERN without a power cycle: MENU, the AKAI MPC pad on the
top row (pad 4), and the same pad again within three seconds.
**Updates** need no zip and no PC: SETTINGS > CARD > CHECK ([UPDATE.md](docs/guides/UPDATE.md)).

## Install over ssh instead

Use this when MPC does not offer the autorun, or you want to watch the installer. With Developer mode on (step 2), put the card in while MPC runs and wait a few seconds. Note the Force's
**IP address** from MPC's network page (`<force-ip>`). In PowerShell, one line at a time:

```
ssh root@<force-ip> "ls /media"
```

The first connection asks whether to trust the Force: type `yes`. The list must contain `KERN`. If it does not, take the
card out and in again, or use the [shell guide](INSTALL-SHELL.md), which does not need the card to be mounted. If the
login is refused, stop: nothing here gets you root another way.

```
ssh root@<force-ip> "sh /media/KERN/kern-starter/verify.sh"
ssh root@<force-ip> "sh /media/KERN/kern-starter/install.sh"
ssh -t root@<force-ip> "sh /media/KERN/kern-starter/install.sh --apply"
ssh root@<force-ip> "sh /media/KERN/kern-starter/verify.sh"
```

A read-only report (it must say the starter is not installed and the firmware is the tested build); a dry run that
writes nothing and prints every file it would write; **the install**, which asks you to type `yes`; and a report that
must now say `INSTALLED`, 7 of 7 entries. Then continue with step 4.

## Undo

- **Pull the card.** The Force starts MPC. This is the everyday way back and writes nothing.
- **Remove the starter completely.** Turn Developer mode on, copy `kern-starter` to the card again, and run
  `uninstall.sh` the way you ran `install.sh`: first without `--apply` (a dry run), then
  `ssh -t root@<force-ip> "sh /media/KERN/kern-starter/uninstall.sh --apply"`. It removes exactly what
  `/data/kern/MANIFEST` lists. It has run once on the author's Force, which was on the stock path afterwards [V:S44].
- An **Akai firmware update** also removes the starter. KERN then needs this install again [A51].
- Anything worse: [ROLLBACK.md](spikes/starter/ROLLBACK.md).

## If something goes wrong

| Symptom | Likely cause | What to do |
|---|---|---|
| The Force starts MPC with the card in | Label not `KERN`, card not exFAT, starter not installed (or an Akai update removed it), or KERN failed twice and handed back | Check the card on the PC. Developer mode on, then `sh /media/KERN/kern-starter/verify.sh` over `ssh`. The log is `KERN-DATA/logs/kern.log` on the card |
| Black screen with the card in | KERN started but draws nothing | Power off, pull the card, power on: stock boot |
| Black screen **without** the card | The stock path is broken (not seen so far) | Developer mode on, then `verify.sh` and `uninstall.sh --apply` over `ssh`: Akai's `sshd` does not wait for MPC. [ROLLBACK.md](spikes/starter/ROLLBACK.md) case 4 |
| `install.sh` refuses | Untested firmware, a target already present, little space | Read its message. It wrote nothing |
| `ssh` to the Force is refused | Developer mode is off, or did not stay on | Switch it on again |
| Pads or OLEDs stay dark | A bad message to the panel latches them | Power the Force off and on |

## Not tested yet

KERN has run on one Force, the author's. On it, MPC offered the card's `autorun.sh` from the SD slot, YES ran it as root,
the installer's dry run and then the real install ran that way, `uninstall.sh` removed the starter once, and KERN
booted from the card after the autorun install (2026-12-16, [V:S42], [V:S44]). **Not yet run on a device:** a
Windows PC with only the two zips [A149], the ssh route with Windows' own `ssh.exe`, a Force that never had the
starter, and the install after an Akai firmware update. The full list is in [UNVERIFIED.md](docs/guides/UNVERIFIED.md).
