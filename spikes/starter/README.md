# Spike: the starter, installed and removed (M1)

**Question.** Can the starter of [ADR-0007](../../docs/concept/adr/0007-boot-integration.md) be written to the
owner's Force, checked and removed again with every eMMC write listed, checksummed and reversible, without
editing any of Akai's files? ([07 M1](../../docs/concept/07-roadmap.md#m1-the-surface-lights-up-and-reads-input),
the starter bullet and the exit "removing the starter leaves no trace".)

**Status.** Written 2026-12-12 at the desk; syntax-checked with `sh -n` (Git Bash) and `dash -n` (WSL).
**Installed** on the owner's Force the same day with the owner's go-ahead: `verify.sh`, the dry run, `--apply`
and `verify.sh` again, MPC running, no reboot (log `docs/concept/probe/starter-2026-12-12.txt`, [V:S20]). Then
one reboot without a KERN card: MPC started, the owner found it normal. The boot with a KERN card worked, and on
2026-12-16 `uninstall.sh` and the install through the card's autorun ran once each (`docs/concept/probe/autorun-install-2026-12-16.txt`,
[V:S44]). Paths, unit names and mounts come
from the probe ([V:S12]); everything about how the device reacts is open (below).

## Files

| File | What | Where it goes |
|---|---|---|
| `install.sh` | Checks, prints the plan, with `--apply` writes the starter and `MANIFEST` | Runs on the Force from `/tmp` |
| `uninstall.sh` | Removes exactly what `MANIFEST` lists, then checks | Runs on the Force from `/tmp` |
| `verify.sh` | Read-only report: installed or not, checksums, stock path, run flags, eMMC write counter | Runs on the Force (also as `sh -s` over SSH) |
| `stub/kern-boot.service` | The one-shot unit, `Before=acvs.service`, `ConditionPathExists=/data/kern/kern-boot.sh` (941 bytes) | `/usr/lib/systemd/system/` |
| `stub/50-kern.conf` | Drop-in: `After=kern-boot.service`, `ExecCondition=` false while `/run/kern-active` exists (475 bytes) | `/usr/lib/systemd/system/acvs.service.d/` |
| (made by `install.sh`) | Symlink `kern-boot.service -> ../kern-boot.service` | `/usr/lib/systemd/system/multi-user.target.wants/` |
| `data-kern/kern-boot.sh` | The decision at boot: card by label within 3 s, mount `exec`, checks, flag, `systemd-run --unit=kern` | `/data/kern/` |
| `data-kern/kern-exit.sh` | The way back: unmount the card, clear the flag, `systemctl start acvs` | `/data/kern/` |
| `data-kern/VERSION` | Starter version `1` | `/data/kern/` |
| (made by `install.sh`) | `MANIFEST`: every path with sha256 and size, `/` read-only before, the firmware build, sha256 of `acvs.service` and `az01-launch-MPC`, `complete <date>` at the end | `/data/kern/` |
| `ROLLBACK.md` | How the stock Force comes back, case by case | - |
| `zip/README.md` | The user-facing README that `kern/update/card-zip.sh` puts into `kern-starter-abi<N>.zip` in place of this file and `ROLLBACK.md`; the scripts' messages point to it | - |

`--apply` writes about 1.4 KiB into the root filesystem (two files, one symlink, one directory) and about
6 KiB into `/data/kern` (four files). The dry run prints the exact sizes and checksums.

## Read-only and invasive

- **`verify.sh` is read-only**: `systemctl show`, file reads, `/proc`, `/sys`. No mount, no `blkid`.
- **The dry runs of `install.sh` and `uninstall.sh` are read-only**: the same kind of reads, then the plan.
  They still need an SSH session on the Force, so the owner is asked as for any device session.
- **`install.sh --apply` and `uninstall.sh --apply` write the eMMC**: the root filesystem (one read-write
  remount each) and `/data`. They run only after the owner's explicit go-ahead
  ([HANDOVER §2](../../docs/concept/HANDOVER.md#2-the-owners-rules)), need `ssh -t` and a typed `yes`.
  Neither stops MPC or starts KERN; the effect shows at the next boot.

What `install.sh` refuses: not root; a firmware build other than `20261106132031` (MPC OS 3.10.1
[V:S12 "Identity"]); systemd older than 243; `acvs.service` not loaded from `/usr/lib/systemd/system` or
already with drop-ins; a `kern-boot.service` systemd already knows; `/` not read-only, or not ext4 on
`179:6`; `/data` not read-write; no `/bin/sh`; under 256 KiB free on `/` or 1 MiB on `/data`; any target
path already present (whether `MANIFEST` exists or not); `/run/kern-active`; a missing tool.

## Running it

Nothing below has been run. From the repository root, in Git Bash or WSL, with the SSH options of
[05 §4](../../docs/concept/05-dev-workflow.md#the-owners-force-today) (or `kern/tools/force-run.sh`'s):

```sh
tar -cf - -C spikes/starter . | ssh root@<ip> 'rm -rf /tmp/kern-starter && mkdir /tmp/kern-starter && tar -xf - -C /tmp/kern-starter'
ssh root@<ip> 'sh /tmp/kern-starter/verify.sh'           # read-only
ssh root@<ip> 'sh /tmp/kern-starter/install.sh'          # dry run, read-only
ssh -t root@<ip> 'sh /tmp/kern-starter/install.sh --apply'    # INVASIVE: owner's go-ahead first
ssh -t root@<ip> 'sh /tmp/kern-starter/uninstall.sh --apply'  # INVASIVE: owner's go-ahead first
```

Keep each output, redacted ([05 §8](../../docs/concept/05-dev-workflow.md#8-spikes)), under
`docs/concept/probe/starter-<date>.txt`. `install.sh --apply` prints the root filesystem's own
`/etc/systemd/system/multi-user.target.wants/` for A50.

## How MPC comes back

Nothing in these scripts stops MPC. After an install, MPC comes back at every boot without the card, and
from KERN by Switch to Akai MPC, the crash-loop guard or the transient unit's `ExecStopPost=`; the way out
of every failure, physical ones included, is in [ROLLBACK.md](ROLLBACK.md).

## What a run would settle

| Id | How |
|---|---|
| A57 | `install.sh --apply`: the read-write remount of `/` and the return to read-only |
| A50 | `install.sh --apply` lists the root filesystem's own `multi-user.target.wants` through the bind mount: whether Akai enables `sshd` there |
| A53 | The first boot with the card: `journalctl -b -u kern-boot` shows the label found and the `exec` mount |
| A55 | The same boot: whether `sshd`, and Developer mode's SSH settings, are there when MPC never ran |
| A60 | Which root SSH the install ran over; read-only checks first, as A60 lists them (not in these scripts) |
| A01 | The boot where MPC never ran is the R1 audio test; settled on two boots from power off [V:S22] |

Risks checked on the way: R3b (remount), R10 (`verify.sh` prints `mmcblk0`'s written sectors since boot;
compare before and after a KERN session), R15 (Switch to Akai MPC through `kern-exit.sh`), R20 (`kern-boot.sh`
starts KERN only if `acvs` lists the drop-in). A51 and A58 belong to M1u.

## Open points

Where ADR-0007 or the docs leave a choice open, this spike made one, listed here for the owner:

1. **`TimeoutStartSec=20` in the stub** is not in ADR-0007. Without it a one-shot has no start timeout, and a
   hung `kern-boot.sh` would hold `acvs` back indefinitely.
2. **`ExecStopPost=` on the transient unit** runs `kern-exit.sh` however KERN ends, and a result other than
   `success` writes `/run/kern-failed`. ADR-0007 point 7 puts the guard in `kern-launch` only. That
   `systemd-run -p ExecStopPost=` works on systemd 255 is untested.
3. **`kern/launch/kern-launch.sh` does not do its part yet**: on a crash loop it exits 3; it writes no
   `/run/kern-failed` and does not call `/data/kern/kern-exit.sh`.
4. **Versions**: the ADR says the stub, `/data/kern` and KERN are checked against each other, not how. Here:
   one integer, `STARTER_ABI` = 1, in the stub (`KERN_STUB_ABI`), `/data/kern/VERSION` and the card's
   `KERN/install/STARTER_ABI`. The tested-firmware list on the card is `KERN/install/tested-firmware`. Both
   card file names are this spike's.
5. **Firmware identifier**: "3.10.1" appears on the device only in MPC's log; `/etc/version` holds the build,
   `20261106132031` [V:S12 "Identity"]. Installer and card list use the build.
6. **`/bin/sh`**: ADR-0007 runs `/bin/sh`; the probe found `sh` at `/usr/bin/sh` and did not look at `/bin`.
   `install.sh` refuses if `/bin/sh` is missing in the root filesystem.
7. **`MANIFEST`** is a fourth file in `/data/kern`; the ADR lists three. The `acvs.service.d` directory is
   created and removed by the scripts; the ADR does not mention it. The symlink is relative, like Akai's in
   that directory [V:S12 "Starter hook points"].
8. **Untested firmware**: `install.sh` refuses it; at boot the ADR lets KERN start with a warning and the
   offer of MPC. `kern-boot.sh` passes `KERN_FW_UNTESTED=1`.
9. **Confirmation**: the ADR says every install route waits for a confirmation. Over SSH that is a typed `yes`
   (needs `ssh -t`); the Developer-mode `autorun.sh` route has no terminal [A58]: `install.sh --autorun` takes the owner's YES on MPC's screen as the confirmation, and `zip/autorun.sh` logs to the card (2026-12-16; the dry run and the write through it ran on the Force, then KERN booted [V:S44]).
10. **`systemctl --no-block start acvs`** in `kern-exit.sh`, where the ADR says `systemctl start acvs`: it
    may run inside a unit's stop, where waiting for the job could stall.
11. **Remount to read-only can fail** (a file open for writing); the ADR is silent. The scripts warn, and a
    reboot restores read-only.
12. **`blkid -c /dev/null -L KERN`** as the fallback, so `blkid` writes no cache file, whose location on the
    device is unknown.
13. **Sizes**: the stub is about 1.4 KiB with its comments (ADR: about 1 KiB); `kern-boot.sh` is about 70
    lines (ADR: about 60). `KERN_RUN_DIR=/run/kern` for `kern-launch`'s pid file is this spike's choice.
14. **The card is mounted `-t exfat`**: a card in another format is not mounted, and MPC starts.
15. **Uninstall from KERN's menu** (ADR-0007 point 10) and the Developer-mode route (point 8) are not part
    of this spike.

## Install run (2026-12-12)

From `starter-2026-12-12.txt` [V:S20]. Before `--apply`, the open points above were checked for anything that
could keep the Force from booting into MPC without the card; none could:

- `acvs.service` has default dependencies (`After=basic.target`, wanted by `multi-user.target`), so the stub's
  `Before=acvs.service` makes no ordering cycle; after the install `acvs` lists `After=kern-boot.service`.
- `/bin/sh` is a link to `/usr/bin/busybox.nosuid` (`/bin` -> `usr/bin`), so the drop-in's `ExecCondition=` runs
  (point 6). Without it, `acvs` would be skipped, not failed.
- `sshd.service` does not depend on `acvs` and is enabled in the root filesystem's own `/etc`, so SSH stays as
  a way back if MPC does not start.
- `/usr` is not an overlay (only `/etc`, `/var` and `/srv` are), so the stub is written to the plain root filesystem.

Result: all checks passed; the two files, the symlink and the drop-in directory were written through the bind
mount, `/` returned to read-only, `systemctl daemon-reload`; `verify.sh`: INSTALLED, 7 of 7 entries with the
checksums of the dry run, `acvs.service` and `az01-launch-MPC` unchanged, MPC still running. No existing file
was changed. `systemctl show kern-boot -p UnitFileState` says `disabled` (the link is in `/usr/lib`, not
`/etc`), while `multi-user.target` lists it in `Wants`, which is what the boot reads. No partition labelled
`KERN` was present (the owner's media are labelled otherwise), so the next boot starts MPC after the 3 s card
wait. A50: the root filesystem's own `multi-user.target.wants` holds `sshd.service` (dated 2026-11-15) and
`acvs.service` among 15 links.

## Reboot without the card (2026-12-12)

With the owner's go-ahead, `systemctl reboot` with no `KERN` partition present [V:S20]. `kern-boot` started at
6.69 s, logged `starting MPC: no partition labelled KERN` at 10.08 s and finished with status 0; `acvs` started
MPC at 10.12 s, against 6.62 s in the boot before the install: 3.5 s later, the 3 s label wait plus the `blkid`
fallback. No flag in `/run`, `/` read-only, `verify.sh` again 7 of 7 and the stock path intact. `sshd` listened
at 7.52 s, before `acvs`, and was reloaded at 21.7 s, as in the probe's boot. The owner: "mpc is back normal".

## First boot with the KERN card (2026-12-12)

With the owner's go-ahead, `systemctl reboot` with the card in [V:S21]. KERN came up instead of MPC; the owner
played the pads (sound) and used touch. `kern-launch` started at 6 s of uptime from `/run/kern/card` (A53);
`kern-engine` opened ADA2 at 44.1 kHz, 128-frame periods, before it first talked to the surface. In KERN mode
Akai's `sshd` refused root by password, so nothing could be read until the owner was back in MPC
(`card/KERN/bin/kern-devssh` is the answer, see [card/README.md](card/README.md)). A short press of the power
button did nothing (MPC handles it); the owner switched off by holding it or pulling the cable, then booted
MPC without the card. The kernel journal is in RAM, so `kern-boot`'s own lines of that boot are lost; the
card's `KERN-DATA/logs/kern.log` is the record.

Gaps for KERN, found on this boot: no power-off from KERN mode, no root SSH in KERN mode (designed), the menu's
way back to MPC (see card/README.md).
