# KERN starter installer

This folder installs the **starter**: a small stub that lets an Akai Force start KERN from an SD card instead of
MPC. It is the only thing KERN writes to the Force's internal storage. The full guide, with the card and first boot, is
[INSTALL.md](https://github.com/Devko/KERN/blob/main/INSTALL.md) (also at <https://kern.einblick.dev/install/>).

> **KERN is beta. No warranty, use at your own risk.** You write to your own device's internal storage. The change
> is small, listed below and removable, but it has been made on one Force only. In the worst case a mistake or a power
> cut can leave the unit unable to start, which may need repair at your cost. Back up what you care about. KERN is not
> affiliated with Akai Professional or inMusic Brands, Inc.

- It works on **MPC OS 3.10.1** (`/etc/version` build `20261106132031`) and refuses any other build.
- Akai's files are not changed. Without the KERN card in the slot the Force starts MPC as on a stock unit.
- An Akai firmware update removes the starter; run this install again then.

## What it writes

About 1.4 KiB into the root filesystem (briefly remounted read-write, then read-only again) and about 6 KiB into
`/data/kern`: the unit `kern-boot.service`, a drop-in `acvs.service.d/50-kern.conf`, a symlink for the unit, and
`/data/kern/{kern-boot.sh,kern-exit.sh,VERSION,MANIFEST}`. `MANIFEST` lists every path with its checksum, so the
uninstaller removes exactly these. No firmware image, bootloader, kernel or driver is touched.

## Run it from the card (default)

The starter zip holds this folder and `autorun.sh`. Unzip it onto the top level of the exFAT card labelled `KERN`, next
to `KERN` and `KERN-DATA`. Switch Developer mode **on** (MPC: Preferences > Enhancements > Developer Panel), put the
card in the Force **while MPC runs**, and tap **YES** when MPC asks to run the card's autorun script. Nothing shows on
the screen; wait a minute, power off, take the card out and read `KERN-INSTALL-LOG.txt` on the PC: its first line is
`RESULT: INSTALLED` or `RESULT: NOT INSTALLED` with the reason. Then switch Developer mode **off**, put the card in
and power on. The confirmation is your YES; the installer makes the same checks and refusals as below. Tested on one Force (2026-12-16).

## Run it over ssh

The scripts run **on the Force**. You can also start them from a terminal on your PC with `ssh`.

1. Copy this whole `kern-starter` folder to the top level of the exFAT card labelled `KERN`, next to `KERN` and
   `KERN-DATA`. Put the card in the Force while MPC runs and wait a few seconds.
2. On the Force, in MPC: Preferences > Enhancements > Developer Panel, Developer mode **on**. Note the IP address
   from MPC's network page (`<force-ip>`).

   > **Developer mode means passwordless root on your network.** Use it on a network you trust, only for this
   > install, and switch it off again afterwards.

3. In PowerShell, Command Prompt or any shell. The first connection asks to trust the Force: `yes`. The list must
   contain `KERN`:

   ```
   ssh root@<force-ip> "ls /media"
   ```

4. One line at a time:

   ```
   ssh root@<force-ip> "sh /media/KERN/kern-starter/verify.sh"             # read-only report
   ssh root@<force-ip> "sh /media/KERN/kern-starter/install.sh"            # dry run: prints what it would write
   ssh -t root@<force-ip> "sh /media/KERN/kern-starter/install.sh --apply" # the install: type yes
   ssh root@<force-ip> "sh /media/KERN/kern-starter/verify.sh"             # expect INSTALLED, 7 of 7 entries
   ```

5. Switch Developer mode off, power the Force off and on with the card in: KERN starts instead of MPC.

The installer refuses, and writes nothing, on anything unexpected: not root, another firmware build, a target already
present, too little space. Do not edit the scripts to get past a refusal.

**No `/media/KERN`, or you are in WSL, Git Bash, Linux or macOS?** Send the folder to the Force instead (not in
PowerShell), from the folder that holds `kern-starter`, and use `/tmp/kern-starter` in place of
`/media/KERN/kern-starter` above:

```sh
tar -cf - -C kern-starter . | ssh root@<force-ip> \
  'rm -rf /tmp/kern-starter && mkdir /tmp/kern-starter && tar -xf - -C /tmp/kern-starter'
```

## Undo

- **Pull the card.** The Force starts MPC. Writes nothing.
- **Remove the starter:** Developer mode on, this folder on the card (or in `/tmp`) again, then
  `ssh root@<force-ip> "sh /media/KERN/kern-starter/uninstall.sh"` (dry run) and the same with `ssh -t` and `--apply`.
  Check with `verify.sh`: expect NOT INSTALLED. It has run once on the author's Force. It refuses if
  anything it would remove differs from what was written; if it fails halfway, stop and read its output.
- **Disable KERN, keep the starter:** delete `/data/kern/kern-boot.sh`. MPC then always starts.

## If something goes wrong

| Symptom | What to do |
|---|---|
| The Force boots MPC with the card in | Card label must be `KERN`, exFAT, with `KERN/kern.id` on it, and the starter installed. Developer mode on, `verify.sh` over `ssh` |
| Black screen with the card in | Power off, pull the card, power on: stock boot |
| Black screen **without** the card (not seen so far) | Developer mode on (Akai's `sshd` does not wait for MPC): `verify.sh`, then `uninstall.sh --apply` |
| `install.sh` refuses | Read its message. It wrote nothing |
| `/` stays read-write after a script | Reboot: it comes up read-only |

## What has been tested

On the author's Force (MPC OS 3.10.1), 2026-12-12: `verify.sh`, the dry run, `--apply` and `verify.sh` again, with MPC
running and no reboot, from a copy of this folder in `/tmp`; a reboot without the card (MPC came back); a boot with
the card (KERN started, sound, pads and touch worked). On 2026-12-16: `uninstall.sh` (dry run and `--apply`), then the
install through the card's `autorun.sh` with the scripts running from `/media/KERN`, then KERN booted from the card.
**Not run on any device:** the install after an Akai update, any other firmware or unit, and a Windows PC with only
the two zips.

Questions and problems: <https://github.com/Devko/KERN>.
