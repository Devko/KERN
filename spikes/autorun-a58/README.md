# Spike: Does Akai's Developer-mode autorun work from the Force's SD slot? (A58)

Written 2026-12-15, run 2026-12-16 (steps 1 and 2).

**Question**: with Developer mode on and MPC running, does a card in the Force's SD slot offer its root
`autorun.sh` to the owner on MPC's screen, and does the script run as root after YES? If yes, a new owner can
install the starter from the card with no PC terminal ([ADR-0007](../../docs/concept/adr/0007-boot-integration.md)
point 8, [UNVERIFIED](../../docs/guides/UNVERIFIED.md) item 3).

**Answer** (2026-12-16, [probe](../../docs/concept/probe/autorun-a58-2026-12-16.txt) [V:S42]): **yes**. With Developer mode on and MPC running, inserting the card shows "The drive KERN contains an autorun script. Do you want to run it now?"; YES runs `autorun.sh` as root (`uid=0`) from `/media/KERN`, mounted `rw,nosuid,nodev,noexec` (so scripts go through `sh`); NO runs nothing; Developer mode off shows no dialog; YES shows nothing on screen, so a real installer logs to the card. Step 2 passed too: the starter installer's dry run ran from the card with no terminal and printed its plan. The script's parent was `init`. Not tested: a real install (PL30), and a firmware after an Akai update (M1u).

**What is known** [V:S11 NOTES.md and USB_STICK.md, 2026-11-24 entry, a Live III on MPC OS 3.10.1.12, from a USB
drive]: with Developer mode on, a plain `autorun.sh` in the drive's root shows an AUTORUN SCRIPT dialog with YES and
NO, and on YES `az01-launch-MPC` runs it with `/bin/sh`. With Developer mode off nothing happens. Not known: the
SD slot on a Force (the slot is a USB card reader, `09e8:703b` [V:S12], so it may behave like a USB drive), the
mount flags and working directory at that moment, whether the prompt returns at every insertion, and the exact
dialog text. This spike uses the autorun only as Akai's documentation describes it; it does not look at how
Akai checks it.

## What the test never does

- It never stops MPC: the script runs inside MPC's session and MPC keeps running.
- Steps 1 and 2 write nothing to the eMMC. Step 1's script only reads and logs; step 2's script runs the starter
  installer **without** `--apply`, which exits after its read-only checks (`install.sh` line 159).
- Step 3 (a real install through autorun) is **not part of this run**. See the end.

## Before (on the PC)

1. **Note** whether Developer mode is on now (Preferences > Enhancements > Developer Panel [V:S11]). Put it back
   to that state at the end. The owner's Force has had it on [V:S12].
2. **The card**: use the KERN card, with the `kern-starter` folder on its root (INSTALL.md step 1). It is the
   route a new owner would use, and step 2 needs `kern-starter`. A spare card (any label except `KERN`) works
   for step 1.
3. Copy `autorun-1-probe.sh` to the card's root and **rename it `autorun.sh`**. Read the file first: 25 lines, no
   write except to `/tmp`, the journal and the card.
4. **Line endings must be LF.** The repo's `.gitattributes` keeps `spikes/autorun-a58/*.sh` as LF on a Windows
   checkout. Check in Git Bash: `head -1 autorun.sh | od -c | head -1` must not show `\r`. A CRLF script fails with
   `\r: command not found` in the log.
5. Eject the card properly.

## Step 1: does it run, as whom, from where (read-only)

Do not power the Force on with the KERN card in: with the card present the starter boots KERN and MPC never runs,
so there is no prompt to test. **Boot MPC without the card, then insert it.**

| # | Do | Expect / write down |
|---|---|---|
| 1a | Developer mode **off**, MPC running: insert the card | Expected: nothing on screen (what the notes say). Write down if a dialog shows |
| 1b | Developer mode **on**, remove and re-insert the card | A dialog "AUTORUN SCRIPT" with YES / NO? Its exact text, and how many seconds after insertion |
| 1c | Tap **NO** | Nothing runs: `ls /tmp/kern-a58.txt` over SSH finds no file. Does the dialog return by itself? |
| 1d | Remove and re-insert, tap **YES** | The script runs. MPC keeps running and its screen stays usable |
| 1e | Read the result (below) | `id` is root? `dir` is the card's mount, and with which options? Which shell? Parent process? |

Reading the result, either way (redact before storing: no IP, host name, serials):

- Over SSH (Developer mode's root login, no key): `ssh root@<force-ip> 'journalctl -b -t kern-a58 --no-pager; cat /tmp/kern-a58.txt'`
- Without SSH: eject the card, read `a58-result.txt` on the PC. The script writes it next to itself if the card is writable.

**Optional 1f**, to settle ADR-0007's reason for rejecting option F: with Developer mode on and a **spare** card (not
labelled `KERN`) holding the same `autorun.sh`, reboot the Force. Expect the dialog at every boot, after MPC's screen
has come up; write down when. Never do this with the KERN card (the starter would boot KERN).

## Step 2: the installer's dry run from the card

1. Delete `autorun.sh`, copy `autorun-2-installer-dryrun.sh` to the card's root as `autorun.sh`.
2. As 1d: Developer mode on, insert, tap YES. Read `a58-dryrun.txt` or `journalctl -b -t kern-a58`.
3. Expected on the owner's Force: every check `ok`, then `REFUSE` lines for the targets that exist (the starter is
   already installed); the exit status is non-zero. That is the right result: the point is that the installer reads
   its folder from the card, runs through `sh`, and prints, with no terminal.

## After

- Delete `autorun.sh`, `a58-result.txt` and `a58-dryrun.txt` from the card; put Developer mode back as noted.
- Store the outputs, redacted, as `docs/concept/probe/autorun-a58-<date>.txt` and add a source row (S42) to
  [concept/README.md](../../docs/concept/README.md). Then move A58 to Settled or narrow it, and update UNVERIFIED
  item 3, PL12 and the install guides.
- How MPC comes back: it never stopped. If MPC hangs for any reason, power off, remove the card, power on
  (stock path, no card [ADR-0007 point 4]).

## Step 3 (not tomorrow): a real install through autorun

The installer cannot do it yet: `install.sh --apply` demands a terminal and a typed `yes` (line 166), and an
autorun has none. A mode that takes MPC's YES as the confirmation, and writes its log to the card, is a small
change to the starter, to be built after steps 1 and 2 say the route works. Running it needs the starter removed
first (`uninstall.sh --apply`, itself run once on a device, 2026-12-16, PL8) or an Akai update that removes it (M1u), and
the owner's go-ahead for each eMMC write (CLAUDE.md). The natural time is M1u.

## If A58 passes: how KERN would use the autorun

Analysis from the docs only (2026-12-15, owner: "best utilize it"); nothing run. The autorun is used only as Akai
documents it. It runs inside MPC's session, so it can never be KERN's boot path or run while KERN runs.

| Use | Gain | Needs |
|---|---|---|
| **First install** | A new owner copies the card zip, switches Developer mode on, inserts the card, taps YES. No PC terminal; replaces INSTALL.md's PowerShell `ssh` step, whose Windows `ssh.exe` is unverified (A149). The SSH route stays as the second route | A no-terminal mode of `install.sh` (the YES is the confirmation, the log goes to the card); `autorun.sh` in the card zip's root |
| **Reinstall after an Akai update** (R3, M1u) | The update removes the stub [A51]; the card's autorun puts it back with one YES, no SSH | The same mode |
| **Starter upgrade** (`NEW STARTER`, [doc 54](../../docs/concept/54-online-update.md): a release whose `starter_abi` differs is never installed by the online update) | The one case the online update cannot do now gets a no-SSH route | The same mode, refusing an ABI it does not know |
| **Remove KERN** | `uninstall.sh` from the card, same way (PL8 first) | An uninstall mode |
| **Read-only report** | A card script that writes the probe's output and the dry run to the card: a firmware-compatibility report from an owner's Force before and after an Akai update, for the compatibility matrix, without SSH. Pairs with SE11 | A redacting report script |

Design rules if built: a tiny readable `autorun.sh` that calls `sh kern-starter/install.sh --autorun`; check the starter files' SHA-512 against the card's signed `card.json` before writing anything (the script runs as root and the YES is the only gate); refuse untested firmware as `install.sh` does; idempotent (an installed, current starter exits at once); print and log a reminder to switch Developer mode off, because its SSH accepts root with an empty password.

Not a use: any boot path (a YES at every boot, MPC visible), anything while KERN runs, or a replacement for the dev SSH.

Open until the test: whether the dialog appears for the SD slot at all (fallback: a USB-A stick, the case open-mpc tested), whether it returns at every insertion, and whether the script's output can be seen on the screen (the log on the card is the plan).
