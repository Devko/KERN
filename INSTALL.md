# Install KERN on an Akai Force

You copy KERN to an SD card, put the card in the Force, and run the installer **on the Force** from a terminal on your
PC. Nothing runs on the PC except `ssh`, so this works on Windows 10 and 11 as they come.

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
- A **PC with an SSH client**. Windows 10 and 11, macOS and Linux have one: type `ssh` in PowerShell and it should
  print its usage. (If Windows says it is not found: Settings > Optional features > OpenSSH Client.)
- The Force and the PC on the **same network**.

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
4. Unzip the starter zip and copy its folder `kern-starter` onto the card's top level too.
5. Eject the card properly.

## 2. Turn on Developer mode

On the Force, in MPC: Preferences > Enhancements > Developer Panel. Switch Developer mode **on**. Open MPC's network
page and note the Force's **IP address** (`<force-ip>` below).

> **Developer mode means passwordless root on your network.** While it is on, anyone who can reach the Force can log in
> as root without a password. Use it on a network you trust, only for this install, and **switch it off again in step 5.**
> KERN does not need it afterwards.

## 3. Put the card in and check it

Put the card into the Force's card slot **while MPC is running** and wait a few seconds. On the PC, in PowerShell:

```
ssh root@<force-ip> "ls /media"
```

The first connection asks whether to trust the Force: type `yes`. The list that comes back must contain `KERN`.

- `KERN` is missing: take the card out, put it in again, wait, and retry. If it still does not show, use the
  [shell guide](INSTALL-SHELL.md), which does not need the card to be mounted.
- The login is refused: stop. Nothing here gets you root another way.

## 4. Run the installer

One line at a time, in PowerShell. Each command runs on the Force.

```
ssh root@<force-ip> "sh /media/KERN/kern-starter/verify.sh"
```

A read-only report. It must say the starter is not installed and the firmware is the tested build.

```
ssh root@<force-ip> "sh /media/KERN/kern-starter/install.sh"
```

A dry run. It writes nothing and prints every file it would write. Read it. It refuses, and writes nothing, on
anything unexpected: not root, another firmware build, a file already in place, too little space. Do not edit the
scripts to get past a refusal.

```
ssh -t root@<force-ip> "sh /media/KERN/kern-starter/install.sh --apply"
```

**The install.** It asks you to type `yes`.

```
ssh root@<force-ip> "sh /media/KERN/kern-starter/verify.sh"
```

It must now say `INSTALLED`, 7 of 7 entries.

## 5. Start KERN

1. Switch **Developer mode off** in MPC (step 2).
2. Power the Force off, leave the card in, power it on.
3. KERN's screen appears instead of MPC.

You can delete the `kern-starter` folder from the card now, or keep it for an uninstall.

**Power off:** a short press of the power key saves your work and powers the Force off.
**Back to MPC:** power off, pull the card, power on. To leave KERN without a power cycle: MENU, the AKAI MPC pad on the
top row (pad 4), and the same pad again within three seconds.
**Updates** need no zip and no PC: SETTINGS > CARD > CHECK ([UPDATE.md](docs/guides/UPDATE.md)).

## Undo

- **Pull the card.** The Force starts MPC. This is the everyday way back and writes nothing.
- **Remove the starter completely.** Turn Developer mode on, copy `kern-starter` to the card again, and run
  `uninstall.sh` the way you ran `install.sh`: first without `--apply` (a dry run), then
  `ssh -t root@<force-ip> "sh /media/KERN/kern-starter/uninstall.sh --apply"`. It removes exactly what
  `/data/kern/MANIFEST` lists. **`uninstall.sh` has not been run on a device yet.**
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

KERN has run on one Force, the author's. Not yet run on a device: this exact route from a Windows PC with only the two
zips (that MPC mounts the card as `/media/KERN` and that Windows' own `ssh.exe` logs in) [A149], `uninstall.sh`, and
the install after an Akai firmware update. The full list is in [UNVERIFIED.md](docs/guides/UNVERIFIED.md).
