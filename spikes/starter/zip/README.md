# KERN starter installer

This folder installs the **starter**: a small stub that lets an Akai Force start KERN from an SD card instead of
MPC. It is the only thing KERN writes to the Force's internal storage. Everything else lives on the SD card.

Read this file before you run anything. The full guide, with the card setup and first boot, is
[INSTALL.md](https://github.com/Devko/KERN/blob/main/INSTALL.md).

## Before you start

- **Firmware.** The installer works on **MPC OS 3.10.1** (`/etc/version` build `20261106132031`) and refuses any
  other build. KERN has run on one Force only, the author's.
- **No warranty, at your own risk.** KERN is beta and comes with no guarantee. You write to your own device's internal
  storage. The change is small, listed below and removable, but it has been made on one Force only. Things can go
  wrong; in the worst case a mistake or a power cut can leave the unit unable to start, which may need repair at your
  cost. Back up what you care about. KERN is not affiliated with Akai Professional or inMusic Brands, Inc.
- **Akai's own files are not changed.** The stub sits beside Akai's `acvs.service`, not inside it. Without the KERN
  card in the slot the Force starts MPC as on a stock unit, about 3.5 seconds later.
- **An Akai firmware update removes the stub.** KERN then needs this install again. `/data/kern` stays, inert.

### Developer mode: switch it off afterwards

The installer needs a root shell on the Force over SSH. On MPC OS 3.10.1 that is what Akai's **Developer mode**
gives you (MPC: Preferences > Enhancements > Developer Panel): root login on port 22 with **no password**.

> **While Developer mode is on, anyone who can reach the Force's port 22 can log in as root.** Use it only on a
> network you trust, only for this install, and **switch it off again as soon as the install is done.** KERN does
> not need it afterwards.

If your Force refuses the root login, stop. Nothing here helps you get root another way.

## What the install writes

`install.sh --apply` remounts the root filesystem read-write for a moment, writes the entries below, then returns
it to read-only. About 1.4 KiB go into the root filesystem and about 6 KiB into `/data/kern`.

| Where | What |
|---|---|
| `/usr/lib/systemd/system/kern-boot.service` | The one-shot unit that asks "is a KERN card in?" before MPC starts |
| `/usr/lib/systemd/system/acvs.service.d/50-kern.conf` | A drop-in (in a new directory) that keeps MPC from starting while KERN runs |
| `/usr/lib/systemd/system/multi-user.target.wants/kern-boot.service` | A symlink to the unit above |
| `/data/kern/kern-boot.sh` | The boot decision: a card labelled `KERN`, mounted, checked, KERN started |
| `/data/kern/kern-exit.sh` | The way back to MPC |
| `/data/kern/VERSION` | The starter version (`1`) |
| `/data/kern/MANIFEST` | Every path above with its checksum, so the uninstaller removes exactly these |

No firmware image, bootloader, kernel or driver is touched, and no Akai file is edited.

## Run it

You need the SD card ready first (INSTALL.md §4) and the Force in normal MPC mode, on your network, with Developer
mode on. `<force-ip>` is on the Force's network page in MPC.

Run these in a shell where `tar` and `ssh` work as in Linux: **WSL, Git Bash, Linux or macOS**. PowerShell damages
the binary pipe in the first command. Run them from the folder that holds this `kern-starter` folder. The Force has
no `rsync` and no `scp`, hence `tar` over `ssh`.

```sh
# 1. Copy this folder to the Force's /tmp (RAM; gone at the next reboot)
tar -cf - -C kern-starter . | ssh root@<force-ip> \
  'rm -rf /tmp/kern-starter && mkdir /tmp/kern-starter && tar -xf - -C /tmp/kern-starter'

# 2. Read-only report: is it installed, what is the firmware
ssh root@<force-ip> 'sh /tmp/kern-starter/verify.sh'

# 3. Dry run, read-only: prints every file it would write, with size and checksum
ssh root@<force-ip> 'sh /tmp/kern-starter/install.sh'

# 4. The install. This is the write. It asks you to type yes (that is why ssh -t)
ssh -t root@<force-ip> 'sh /tmp/kern-starter/install.sh --apply'

# 5. Check: expect INSTALLED, 7 of 7 entries
ssh root@<force-ip> 'sh /tmp/kern-starter/verify.sh'
```

Read the dry run before step 4. The installer refuses, and writes nothing, when something is not as expected: not
root; a firmware build other than the tested one; `acvs.service` not as on 3.10.1; a target path already present;
too little free space. Do not edit the scripts to get past a refusal.

Then **switch Developer mode off**, power the Force off, put the KERN card in and power on. KERN starts instead of
MPC.

## Undo it

- **Everyday way back to MPC: pull the card.** Power off, take the card out, power on. The Force starts MPC. This
  needs no SSH and writes nothing.
- **Disable KERN, keep the stub.** Delete `/data/kern/kern-boot.sh` (or `rm -r /data/kern`) over SSH. The stub's
  condition then fails and MPC always starts. This is also a write to internal storage.
- **Remove the stub completely.** Copy this folder again (step 1; Developer mode on), then:

  ```sh
  ssh root@<force-ip> 'sh /tmp/kern-starter/uninstall.sh'                  # dry run: must list exactly what MANIFEST lists
  ssh -t root@<force-ip> 'sh /tmp/kern-starter/uninstall.sh --apply'       # asks you to type yes
  ssh root@<force-ip> 'sh /tmp/kern-starter/verify.sh'                     # expect NOT INSTALLED, stock path intact
  ```

  > **`uninstall.sh` has not been run on a device yet.** It was written and checked on the desk only. It removes
  > exactly the entries in `/data/kern/MANIFEST` and refuses if any of them differs from what was written. If it
  > refuses, or fails halfway, stop and read its output; do not delete files by hand without knowing what wrote
  > them.
- **An Akai firmware update** replaces the root filesystem and so also removes the stub.

## If something goes wrong

| Symptom | What it means | What to do |
|---|---|---|
| The Force boots MPC with the card in | Wrong card label (must be `KERN`), card not exFAT, `KERN/kern.id` or `KERN/bin/kern-launch` missing, starter not installed or removed by an update | Check the card on a PC. In MPC mode over SSH: `sh /tmp/kern-starter/verify.sh` |
| Black screen with the card in | KERN started but draws nothing | Power off, pull the card, power on: stock boot |
| KERN crashes twice within two minutes | KERN gives up on its own and starts MPC | Nothing to undo; KERN stays off until the next reboot |
| Black screen **without** the card | The stock path is broken (not seen so far) | Over SSH with Developer mode on (Akai's `sshd` does not wait for MPC): `verify.sh`, then `uninstall.sh --apply` |
| `install.sh` refuses | Untested firmware, a target already present, `/` or `/data` not as expected | Read its message. It writes nothing when it refuses |
| `/` stays read-write after a script | Something had a file open for writing | Reboot: it comes up read-only |
| Pads or OLEDs stay dark | A bad message to the panel latches the OLEDs | Power the Force off and on |

A power cut is no worse than at any other time: the root filesystem is read-only, and the starter writes nothing to
internal storage while it runs.

## What has been tested

On the author's Force (MPC OS 3.10.1), 2026-12-12: `verify.sh`, the dry run, `--apply` and `verify.sh` again, with
MPC running and no reboot; a reboot without the card (MPC came back, 3.5 s later); a boot with the card (KERN
started, sound, pads and touch worked). **Not run on any device:** `uninstall.sh`, the install after an Akai update,
and any firmware other than the one above.

Questions and problems: <https://github.com/Devko/KERN>.
