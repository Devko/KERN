# A01: a boot where MPC never ran, and what can be tested before the starter

Proposal, 2026-12-12. Desk research only: nothing was run on the Force; ASSUMPTIONS (A01) and 07 (M1) cite it. Outcome: A01 settled the same day on two boots from power off through the starter, route H (S22).
Tags as in `docs/concept/README.md` (Conventions); "probe" lines refer to
`docs/concept/probe/probe-2026-12-12_1004.txt` (S12) and `m0b-2026-12-12_1027.txt` (S13), which record the
same boot of the owner's Force.

**Conclusion.** There is no userspace way, without an eMMC write, to boot the Force so that `acvs` never
starts. A01's full test depends on the starter (ADR-0007), installed with the owner's OK. Available now, with
no eMMC write and the owner's go-ahead for stopping MPC: a weaker **early-stop test** that stops `acvs` over
SSH after a cold power-on, before MPC first opens ADA2, and lets the codec's own kernel log decide whether the
run counts. It answers whether the outputs need MPC to have opened the audio device; it cannot answer whether
they need something MPC does in its first seconds of life.

---

## (a) Proposed text for the "How to verify" cell of A01 (ASSUMPTIONS.md)

> Two steps. **(1) Early-stop test, before the starter**, no eMMC write, with the owner's go-ahead (it stops
> MPC like M0b): switch the Force off and on, stop `acvs` over SSH as soon as a root login succeeds, then play
> `kern-tone ident` and capture it through a cable from output 1 to input 1. The codec driver logs every
> power change (`jp07_codec_set_bias_level`); on the probed boot MPC first opened ADA2 at 23.85 s, 16.8 s
> after it started [V:S13], and the run counts only if the log shows no change between the driver's `0 -> 1`
> at boot and the test's own open. It shows whether the outputs need MPC to have opened ADA2; it cannot
> exclude what MPC does in its first seconds. **(2) Full test, M1, after the starter is installed**
> (ADR-0007): from power off, boot with a test card whose launcher, before anything is sent to the surface,
> plays and captures the same ident, writes to the card `acvs`'s state, the codec's power lines and which
> processes hold `/dev/snd/*`, then starts `acvs`. Settled when (2) is audible and the capture holds the tone.
> No route without an eMMC write gives a boot where `acvs` never starts: runtime masks live in `/run`, which
> a reboot empties; `sshd` listens 11 ms before `acvs` starts [V:S12 "Starter hook points", "Services"];
> `/etc`'s upper layer is on `/data` [V:S12 "Storage"] and may not be read at boot [A50]; Developer mode's
> autorun runs from MPC [A58]

"When" cell, if the owner agrees: `Step 1 before the starter; step 2 M1`.

---

## (b) Proposed paragraph for 07-roadmap.md, M1

To replace the clause "the R1 audio test on a boot where MPC never ran" at the end of the starter bullet with
its own bullet:

> - The R1 audio test (A01), in two steps. **Before the starter**, with the owner's go-ahead: the early-stop
>   test. After a cold power-on, `acvs` is stopped over SSH before MPC first opens ADA2 (23.85 s on the probed
>   boot [V:S13]), and `kern-tone ident` plays while a cable from an output to an input records it; the codec's
>   power log decides whether the run counts. It writes nothing to the eMMC and shows whether the outputs need
>   MPC to have opened ADA2, not whether they need anything MPC does in its first seconds. If it is silent
>   where M0b was audible, R1 has hit: the owner answers Q4 before the starter is installed. **After the
>   starter is installed**: from power off, a boot with a test card whose launcher plays and records the same
>   ident before sending anything to the surface, logs to the card, then starts `acvs`. Only this boot is one
>   where MPC never ran; no userspace route without the starter's eMMC write gives one.

---

## (c) Reasoning

### 1. What "MPC never ran" requires

The claim behind R1 is that MPC runs an exchange with the surface MCU before analog audio is enabled [S4, read
as a summary] (A01). Whatever MPC might set up therefore can live in three places, and a clean test must start
with all three untouched by MPC:

| Where | State survives | Evidence |
|---|---|---|
| MPC's process | Nothing after it exits | - |
| Linux: the codec driver, ALSA | Until reboot (soft or warm) | At boot the driver takes the codec from off to standby by itself (`0 -> 1` at 4.04 s); MPC's first open moved it to on at 23.85 s [V:S13] |
| Hardware: the surface MCU, the audio board | MPC restarts do not reset the MCU; a power cycle does. Whether a warm `reboot` does is unknown | The OLED latch stayed through MPC restarts and cleared only when the Force was switched off and on [V:S18] (R22) |

Hence the requirements, all four:

1. **Cold power-on**: the Force switched off and on, not `reboot`, so the MCU and the audio board start from
   reset (the assumption that switching off resets them rests on R22's observation [V:S18]).
2. **`acvs`'s main process never starts on that boot**: `systemctl show acvs -p ExecMainStartTimestampMonotonic`
   is 0, the journal has no `az01-launch-MPC` lines, `edisksd` is inactive (only MPC activates it
   [V:S12 "Starter hook points"]).
3. **The codec's power log** shows only the driver's `0 -> 1` until the test opens ADA2.
4. **Nothing else** is sent to the surface before the tone, so a result cannot be put down to KERN's own
   surface traffic; the holders of `/dev/snd/*` (`ls -l /proc/*/fd`) are recorded, since `az01-network-midi`
   and other Akai services run without MPC [V:S12 "Services"] and what they open is not known.

No MIDI traffic between any process and the surface is recorded or analysed: the exchange stays out of scope
([06 Non-goals](../../docs/concept/06-risks-and-nongoals.md#non-goals)). Recording which device nodes a process holds is what M0b
already did [V:S13].

### 2. Boot order on the owner's Force

From the probe (one boot; both probe files and the M0b follow-up record the same boot):

| Time (s) | Event | Source |
|---|---|---|
| 1.93 | Boot transaction queued (includes the start jobs of `acvs` and `sshd`) | [V:S12 "Starter hook points"] |
| 4.04 | Codec driver: bias `0 -> 1` (off to standby) | [V:S13] |
| 4.32 | `Reached target Sound Card` | [V:S12 "Starter hook points"] |
| 4.57 / 4.80 | `/data` mounted / `/etc` overlay mounted | [V:S12 "Starter hook points"] |
| 6.50 | `Reached target Login Prompts` (`getty@tty1`, `serial-getty@ttyS2`) | [V:S12 "Starter hook points", "Services"] |
| 6.95 | `sshd` main process started | [V:S12 "Starter hook points"] |
| 6.97 | `Reached target Network` | [V:S12 "Starter hook points"] |
| 7.004 | `sshd`: listening on port 22 | [V:S12 "Starter hook points"] |
| 7.015 | `acvs` main process (`az01-launch-MPC`) started | [V:S12 "Services"] |
| 7.96 | MPC's first RGA frame (MPC draws on the screen) | [V:S13] |
| 9.34 | MPC asks D-Bus for `edisksd` | [V:S12 "Starter hook points"] |
| 20.21 | `sshd` reloaded (SIGHUP): Developer mode's SSH settings, probably from MPC [A55] | [V:S12 "Starter hook points"] |
| 23.85 | Codec bias `1 -> 2 -> 3`: MPC's first open of ADA2 | [V:S13] |

`acvs` is ordered after `az01-script-runner`, `az01-network-midi`, `az01-usbsata-fixer`, `touch-fw-update` and
`xmos-update` [V:S12 "Services"]; `az01-script-runner` is ordered after `network.target`. So `acvs` starts
right after the network target, 11 ms after `sshd` listens.

**Can SSH beat `acvs`?** No. A stop issued while `acvs`'s start job is still queued would cancel it, but the
queue empties 11 ms after port 22 opens; an SSH key exchange on this CPU, plus DHCP and link setup on the
owner's LAN, takes far longer (general knowledge, not measured). Worse, every root login on record came after
the 20.21 s reload: the journal shows `Accepted none for root` at 118.9 s and later, none before
[V:S12 "Starter hook points", probe lines 1526-1565]. Whether a root login works before that reload, or on a
boot without MPC at all, is open [A55, A60].

**Can SSH beat MPC's first open of ADA2?** Probably, by a margin of 3.6 s if logins need the 20.21 s reload,
about 16 s if they do not. Timings vary between boots; the codec log decides afterwards (requirement 3).

### 3. The options

| Option | eMMC write | Within the rules | What it shows | How stock comes back |
|---|---|---|---|---|
| **A. `systemctl mask --runtime acvs`, then reboot** | No: the mask is a link under `/run/systemd/`, tmpfs [V:S12 "Storage"] | Yes | Nothing: a reboot empties `/run`, so the mask is gone before systemd loads units at 1.69-1.92 s [V:S12 "Starter hook points"] | Nothing changed |
| **B. `systemctl mask` or `disable` without `--runtime`** | Yes: a link or whiteout in `/etc`'s upper layer on `/data` [V:S12 "Storage"]. `acvs`'s enable link is in the root filesystem's `/etc` (dated with the firmware; the upper layer holds only `sshd`'s link) [V:S12 "Starter hook points"] | No: not the one permitted write (ADR-0007), and it may not even be read at boot [A50] | - | - |
| **C. Stop `acvs` over SSH before it starts** | No | Yes | Not reachable: `acvs` starts 11 ms after `sshd` listens (§2) | - |
| **D. Early stop over SSH after a cold power-on** (proposed now) | No: `kern-tone` and the script in `/tmp`, logs copied off over SSH | Yes, with the owner's go-ahead (stops MPC; [05 §8](../../docs/concept/05-dev-workflow.md#8-spikes)) | Whether the outputs work on a power-on where MPC never opened ADA2. Not excluded: whatever MPC did in its first seconds (it draws at 7.96 s, holds the surface's `midiC0D0` while running [V:S13]); the snapshot of MPC's open files at the stop narrows this but cannot rule out an open and close before it | The run's `EXIT` trap runs `systemctl start acvs`, as in M0b; otherwise a power cycle boots MPC |
| **E. A login at the console before 7.0 s** (`getty@tty1` or `serial-getty@ttyS2`, up at 6.50 s) | No | Doubtful: `ttyS2` needs the chassis opened; the credentials for a console login are unknown; a window of about 0.5 s; nothing in the repository documents this route | Not proposed | - |
| **F. `systemctl soft-reboot`** (systemd 254 or later; the device has 255 [V:S12 "Services"]) | No | Yes, but untested on Akai's units | Nothing beyond M0b: the kernel, the codec driver and the surface MCU keep their state through a userspace restart (systemd's documented behaviour, general knowledge) | - |
| **G. Developer mode's `autorun.sh`** [A58] | No (the script itself could write; a test script need not) | Yes, used only as the docs describe it; its checks are not studied | Nothing for A01: it runs from MPC after a YES on MPC's screen, so MPC has run (ADR-0007, option F). It stays an install route for the starter | - |
| **H. The starter** (ADR-0007) with a test launcher on the card | Yes: the stub and `/data/kern`, the one permitted write, after the owner's OK | Yes | The full A01 test: `acvs`'s `ExecCondition=` skips MPC on that boot (ADR-0007 §1, §3) | Without the card the Force boots stock (ADR-0007 §4); `kern-exit.sh` starts `acvs` (§6); `kern-install --remove` deletes the stub (§10) |
| Excluded by rule, not considered further | | `systemd.mask=` or a rescue target on the kernel command line; `kexec`; unbinding or rebinding the codec or ALSA drivers; whatever `az01-script-runner` runs (not documented in the repository and possibly part of Akai's autorun path); MPC's "Load Untrusted OS" | | |

Only H gives a boot where MPC never ran. D is the strongest test without an eMMC write.

### 4. The early-stop test (D), concretely

A new mode of `spikes/tone/m0b.sh` (say `early`), same safety rules as M0b ([05 §8](../../docs/concept/05-dev-workflow.md#8-spikes)):

1. The owner switches the Force off, waits about 10 s, switches it on, with a cable from output 1 to input 1.
2. The PC retries `ssh` with a 1 s connect timeout until a login succeeds; the first command uploads
   `kern-tone` and the script to `/tmp` and starts the script detached (`setsid`), with its `EXIT` trap set
   before the stop.
3. The script records `cat /proc/uptime`, MPC's open device nodes (`ls -l /proc/<pid>/fd`), then runs
   `systemctl stop acvs` (`Restart=always` does not fire on a stop [V:S12 "Services"]; A17).
4. It records the codec's power lines (`dmesg | grep jp07_codec_set_bias_level`), the holders of `/dev/snd/*`,
   waits a few seconds (the frozen splash is the owner's cue), then plays `kern-tone ident` while capturing
   from input 1 (a capture running alongside, or a duplex mode in `kern-tone`), and prints the capture's level
   against M0b's noise floor of about -108 dBFS RMS [V:S13].
5. The trap starts `acvs`; the PC copies the log, which is redacted before it goes under `docs/concept/probe/`.

**Reading the result.**

| Codec log before the stop | Heard, tone in the capture | Meaning |
|---|---|---|
| Only `0 -> 1` | Yes | The outputs do not need MPC to have opened ADA2 on this power-on. R1 is less likely; A01 stays open for MPC's first seconds |
| Only `0 -> 1` | No | Something MPC does after start enables audio. R1 has hit before the starter is installed: Q4 (warm handoff or USB interface) goes to the owner first |
| A `1 -> 2` before the stop | - | MPC had opened ADA2: the run is a repeat of M0b; try again |

The same `ident` with the same cable, run once M0b-style (MPC fully up, then stopped) as the reference, makes
the capture levels comparable. It also answers Q11 (which jack gives which beep count).

**Risk.** MPC is stopped during its start-up, which M0b never did; it may be writing to `/data` (its crash
database, settings) at that moment. Whether a stop then leaves anything inconsistent is unknown; MPC handles a
`systemctl stop` at steady state cleanly [V:S13].

### 5. The full test (H), and what it needs from the starter

- **SSH may not exist on that boot.** The only logins on record arrived after the 20.21 s `sshd` reload,
  probably applied by MPC [A55], and used the `none` method (see the note below). So the test launcher on the
  card must run on its own: play and record, write its log and the capture's level to the card, then hand back
  through `kern-exit.sh`, so MPC's start is the owner's cue that the test has ended. The owner reads the log
  from the card on the PC.
- **Audio first, surface after.** KERN's pad boot chooser (ADR-0007 §5) sends to the surface; for this test
  boot the launcher runs before any surface output, so the answer cannot be blamed on KERN's own surface
  traffic. A second boot with the chooser first shows whether the order matters.
- **From power off**, not `reboot` (§1).
- The record: `acvs`'s `ExecMainStartTimestampMonotonic` (expected 0), `edisksd` inactive, the codec's power
  lines, holders of `/dev/snd/*`, uptime at each step, `/sys/block/mmcblk0/stat` write sectors before and after
  (R10).

### 6. Side finding for A60 and 05 §4 (not part of the proposal)

The probe's journal records every root login as `Accepted none for root` [V:S12 "Starter hook points", probe
lines 1547-1565], not `Accepted publickey`. In OpenSSH, `none` succeeding means the account was let in with an
empty password (general knowledge), which fits Developer mode's settings [A58] rather than a key. A60, 05 §4
and HANDOVER §3 call the access key-based; the owner or the next read-only check (A60's
`sshd -T`, `journalctl -u sshd -b`) should settle which. It matters here: if root SSH exists only through
Developer mode's settings applied after MPC starts [A55], test D's window is 20.21-23.85 s on the probed
boot, and test H has no SSH at all.
