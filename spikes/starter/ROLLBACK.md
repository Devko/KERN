# Starter rollback: how the stock Force comes back

Written 2026-12-12 at the desk. Run on a device so far: the plain removal (`uninstall.sh`, dry run and `--apply`) on the
owner's Force, 2026-12-16 [V:S44], and the way back by pulling the card; the other cases have not been run. Each case says what happens, then the
steps. **[owner]** marks a step that needs the owner physically at the Force; every other step runs over SSH
from the PC. Any step that writes to the eMMC (marked **[eMMC]**) needs the owner's explicit go-ahead first
(CLAUDE.md, [HANDOVER §2](../../docs/concept/HANDOVER.md#2-the-owners-rules)).

What the starter is ([ADR-0007](../../docs/concept/adr/0007-boot-integration.md)): three entries in the root
filesystem (`kern-boot.service`, its `multi-user.target.wants` symlink, the drop-in `acvs.service.d/50-kern.conf`)
and `/data/kern` (`kern-boot.sh`, `kern-exit.sh`, `VERSION`, `MANIFEST`). The flags `/run/kern-active` and
`/run/kern-failed` are on tmpfs and gone after every reboot.

Three facts carry most cases:

- **Without the card nothing changes the boot**: `kern-boot.sh` finds no `KERN` partition, writes no flag,
  and `acvs` starts MPC after at most a 3 s wait (ADR-0007, point 4).
- **Without `/data/kern/kern-boot.sh` the stub is inert**: `ConditionPathExists=` fails, and without
  `/run/kern-active` the drop-in's `ExecCondition=` lets `acvs` run.
- **Akai's files are not edited**: `acvs.service` and `az01-launch-MPC` keep their checksums, which
  `MANIFEST` records at install and `verify.sh` compares.

SSH in MPC mode works today on the owner's Force [V:S12 "Starter hook points"] (where it comes from: [A60]).
In KERN mode it may not exist [A55]: every KERN-mode case below therefore has a physical way out.

## 1. Uninstall works

1. Boot into MPC (Switch to Akai MPC, or remove the card and reboot **[owner]**).
2. Copy this folder to `/tmp/kern-starter` ([README](README.md#running-it)); `sh verify.sh`; read it.
3. `sh uninstall.sh` (dry run): it must list exactly the entries of `MANIFEST` and refuse nothing.
4. **[eMMC]** `ssh -t ... sh /tmp/kern-starter/uninstall.sh --apply`, type `yes`.
5. `sh verify.sh`: `NOT INSTALLED`, `stock path intact`. Reboot; MPC starts as before.

## 2. Uninstall fails

Read what `uninstall.sh` printed: it stops at the first failure, and its EXIT trap remounts `/` read-only.

| What failed | State | Next |
|---|---|---|
| It refused (a checksum or symlink differs, an unknown file, no manifest) | Nothing removed | Stop. Store the output, run `verify.sh`, ask the owner. A file that differs was not written by `install.sh`; do not delete it by hand without knowing what wrote it |
| After `rm /data/kern/kern-boot.sh`, before the root filesystem | Stub inert: the Force boots stock, with or without card | Re-run `uninstall.sh --apply` **[eMMC]**; `MANIFEST` is still there |
| `mount -o remount,rw /` refused (A57 held at the install [V:S20]; a later firmware may differ) | Stub inert, still on `/` | It is harmless; the next Akai update removes it [A51]. Reopen the boot integration with the owner (R3b) |
| `/` stays read-write (remount ro refused, e.g. a file open for writing) | Stub state as printed | Reboot: `/` comes up read-only, as after every boot seen [V:S12 "Storage"]. Then `verify.sh` |
| `MANIFEST` lost but files present | `uninstall.sh` refuses | **[eMMC]** by hand, after `verify.sh` shows the files and their checksums: `rm /data/kern/kern-boot.sh` first (inert), then remove the three root-filesystem entries the way `uninstall.sh` does (remount rw, bind mount of `/`, `rm`, `rmdir acvs.service.d`, umount, remount ro, `systemctl daemon-reload`) |

## 3. KERN crash-loops

Expected: the engine fails twice within 2 minutes, `kern-launch` writes `/run/kern-failed` and runs
`kern-exit.sh`, MPC starts; the starter skips KERN until the next reboot (ADR-0007, point 7). If `kern-launch`
dies some other way, the transient unit's `ExecStopPost=` runs `kern-exit.sh`, which also writes
`/run/kern-failed` (this spike's addition, [README](README.md#open-points)).

If MPC does not come:

1. Over SSH, if it answers [A55]: `systemctl stop kern` (the `ExecStopPost=` path), or
   `sh /data/kern/kern-exit.sh`.
2. Otherwise **[owner]**: switch the Force off, take the card out, switch it on: stock boot.
3. Before the next boot with the card: fix KERN on the card at the PC, or remove `/data/kern/kern-boot.sh`
   **[eMMC]** to keep the starter off.

## 4. The Force boots to a black screen

| When | Likely cause | Way out |
|---|---|---|
| With the card, nothing after the kernel | KERN started (`/run/kern-active` written) but draws nothing and does not crash | Over SSH: `systemctl stop kern` (MPC follows through `kern-exit.sh`). Without SSH **[owner]**: power off, card out, power on |
| With the card, long pause, then MPC | `kern-boot.sh` hung; `TimeoutStartSec=20` ended it before it wrote the flag | Nothing to undo; read `journalctl -b -u kern-boot` |
| **Without the card** | The stock path is broken: the drop-in's `ExecCondition=` fails (e.g. `/bin/sh` missing, which `install.sh` checks) or Akai's boot changed | Over SSH (`sshd` does not depend on `acvs` [V:S12 "Services"]): `verify.sh`, then `uninstall.sh --apply` **[eMMC]**. Without SSH **[owner]**: case 7 |

A power cut or hard power-off is no worse than any other: `/` is read-only, and the starter writes nothing to
the eMMC at runtime (R10).

## 5. Boot without the card

Expected: MPC after at most 3 s extra; `journalctl -b -u kern-boot` says `no partition labelled KERN`. Seen on
2026-12-12: MPC 3.5 s later than before the install, the owner found it normal [V:S20].
If not: case 4, last row.

**[owner]** Removing the card for one boot is also the everyday way back to MPC.

## 6. Removing /data/kern

`rm -r /data/kern` **[eMMC]** (or `rm /data/kern/kern-boot.sh` alone) disables KERN at the next boot: the
stub's condition fails and `acvs` runs. The three root-filesystem entries stay, inert, until
`uninstall.sh` or the next Akai update removes them. `uninstall.sh` copes with a missing `/data/kern` only
if `MANIFEST` survives; otherwise see case 2, last row.

A factory reset formats `/data` [V:S2 02:559] and so does the same, but it also deletes everything else of
the owner's on `/data` (MPC's settings among it): not a rollback step.

## 7. Last resort: Akai's firmware, reinstalled

**[owner]** Install Akai's official firmware the normal way, as for any Akai update (as M1u does,
[07](../../docs/concept/07-roadmap.md#m1u-the-starter-after-an-akai-update)). An update replaces the root
filesystem, with the stub in it, and keeps `/data` [A51; on Gen1 MPCs, unchecked on the Force], so
`/data/kern` stays, inert. This spike does not look into how the updater works or how updates are signed:
out of scope ([06 Non-goals](../../docs/concept/06-risks-and-nongoals.md#non-goals)). Going back to the
MockbaMod 3.9.0 image that way is [A54], unconfirmed.
