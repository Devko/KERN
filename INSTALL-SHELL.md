# Install KERN on an Akai Force from a shell

This is the second way to install: you send the installer to the Force over the network and run it there, so it does
**not** go on the SD card and the card does not have to be mounted while you install. You need a shell where `tar` can
pipe binary data: **WSL, Git Bash, Linux or macOS** (not PowerShell). On plain Windows use the
[main install guide](INSTALL.md), which copies the installer to the card and runs it from there with Akai's
Developer-mode autorun instead.

> **KERN is beta. No warranty, use at your own risk.** It is beta software from one author, tried on one Force. Things
> can go wrong: KERN can crash, lose or corrupt projects and samples, damage the SD card's files, or fail to start. The
> install writes to the Force's internal storage, and in the worst case a mistake, a power cut or an unexpected
> firmware can leave the unit unable to start, which may need repair at your cost. Back up what you care about first.
> Changing a device can affect any warranty Akai or the seller gives you. KERN is not affiliated with Akai
> Professional or inMusic Brands, Inc.

## What you need

- An **Akai Force on MPC OS 3.10.1** (`/etc/version` build `20261106132031`). It is the only firmware KERN has run on,
  and the installer refuses any other.
- An **SD card**, 16 GB is enough.
- A PC with **`ssh` and `tar`** in a shell as above, on the **same network** as the Force.

**What it changes:** one thing on the Force's internal storage, the *starter*: about 1.4 KiB in the root filesystem and
a few KiB under `/data/kern`, written once per firmware version. It is a small stub that asks "is a KERN card in?"
before MPC starts. No Akai file is edited, and without the card the Force starts MPC as on a stock unit. You can
remove it again (see Undo at the end).

## 1. Make the card

1. Download two zips from [kern.einblick.dev/releases](https://kern.einblick.dev/releases/#dev) (line **DEV**, box
   *Download for a first install*): `kern-card-<version>.zip` and `kern-starter-abi<N>-r<seq>.zip`.
2. Format the card **exFAT** with the volume label **`KERN`**, in capitals.
3. Unzip the card zip onto the card, so that the folders `KERN` and `KERN-DATA` are in the card's top level.
4. Eject the card properly. Keep it out of the Force for now.
5. Unzip the starter zip on the PC, anywhere. It makes a folder `kern-starter`.

## 2. Turn on Developer mode

On the Force, in MPC: Preferences > Enhancements > Developer Panel. Switch Developer mode **on**. Open MPC's network
page and note the Force's **IP address** (`<force-ip>` below).

> **Developer mode means passwordless root on your network.** While it is on, anyone who can reach the Force can log in
> as root without a password. Use it on a network you trust, only for this install, and **switch it off again in step 5.**
> KERN does not need it afterwards.

## 3. Send the installer to the Force

In the folder that holds `kern-starter`:

```sh
tar -cf - -C kern-starter . | ssh root@<force-ip> \
  'rm -rf /tmp/kern-starter && mkdir /tmp/kern-starter && tar -xf - -C /tmp/kern-starter'
```

The first connection asks whether to trust the Force: type `yes`. The Force has no `rsync`, hence `tar` over `ssh`.
`/tmp` is in RAM: the copy is gone after a reboot, which is fine. If the login is refused, stop: nothing here gets you
root another way.

## 4. Run the installer

One line at a time. Each command runs on the Force.

```sh
ssh root@<force-ip> "sh /tmp/kern-starter/verify.sh"
```

A read-only report. It must say the starter is not installed and the firmware is the tested build.

```sh
ssh root@<force-ip> "sh /tmp/kern-starter/install.sh"
```

A dry run. It writes nothing and prints every file it would write. Read it. It refuses, and writes nothing, on
anything unexpected: not root, another firmware build, a file already in place, too little space. Do not edit the
scripts to get past a refusal.

```sh
ssh -t root@<force-ip> "sh /tmp/kern-starter/install.sh --apply"
```

**The install.** It asks you to type `yes`.

```sh
ssh root@<force-ip> "sh /tmp/kern-starter/verify.sh"
```

It must now say `INSTALLED`, 7 of 7 entries.

## 5. Start KERN

1. Switch **Developer mode off** in MPC (step 2).
2. Power the Force off, put the card in, power it on.
3. KERN's screen appears instead of MPC.

**Power off:** a short press of the power key saves your work and powers the Force off.
**Back to MPC:** power off, pull the card, power on. To leave KERN without a power cycle: MENU, the AKAI MPC pad on the
top row (pad 4), and the same pad again within three seconds.
**Updates** need no zip and no PC: SETTINGS > CARD > CHECK ([UPDATE.md](docs/guides/UPDATE.md)).

## Undo

- **Pull the card.** The Force starts MPC. This is the everyday way back and writes nothing.
- **Remove the starter completely.** Turn Developer mode on, send `kern-starter` to `/tmp` again (step 3), and run
  `uninstall.sh` the way you ran `install.sh`: first `ssh root@<force-ip> "sh /tmp/kern-starter/uninstall.sh"` (a dry
  run), then `ssh -t root@<force-ip> "sh /tmp/kern-starter/uninstall.sh --apply"`. It removes exactly what
  `/data/kern/MANIFEST` lists. It has run once on the author's Force, which was on the stock path afterwards.
- An **Akai firmware update** also removes the starter. KERN then needs this install again [A51].
- Anything worse: [ROLLBACK.md](spikes/starter/ROLLBACK.md).

## If something goes wrong

| Symptom | Likely cause | What to do |
|---|---|---|
| The Force starts MPC with the card in | Label not `KERN`, card not exFAT, starter not installed (or an Akai update removed it), or KERN failed twice and handed back | Check the card on the PC. Developer mode on, send the folder again, `sh /tmp/kern-starter/verify.sh` over `ssh`. The log is `KERN-DATA/logs/kern.log` on the card |
| Black screen with the card in | KERN started but draws nothing | Power off, pull the card, power on: stock boot |
| Black screen **without** the card | The stock path is broken (not seen so far) | Developer mode on, send the folder, then `verify.sh` and `uninstall.sh --apply` over `ssh`: Akai's `sshd` does not wait for MPC. [ROLLBACK.md](spikes/starter/ROLLBACK.md) case 4 |
| `install.sh` refuses | Untested firmware, a target already present, little space | Read its message. It wrote nothing |
| `ssh` to the Force is refused | Developer mode is off, or did not stay on | Switch it on again |
| Pads or OLEDs stay dark | A bad message to the panel latches them | Power the Force off and on |

## Tested

This is the route used on the author's Force on 2026-12-12: the installer from a copy in `/tmp`, over `ssh`, with MPC
running and no reboot. A boot without the card brought MPC back; a boot with the card started KERN. On 2026-12-16
`uninstall.sh` ran once on that Force [V:S44]. Not yet run on a device: the install after an Akai firmware update
([UNVERIFIED.md](docs/guides/UNVERIFIED.md)).
