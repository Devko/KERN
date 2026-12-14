# Spike: read-only device probe (M0)

**Question.** Which of the assumptions in [ASSUMPTIONS.md](../../docs/concept/ASSUMPTIONS.md) hold on the
owner's Force? Above all, the starter's: when systemd reads its units against when `/etc` is mounted (A50),
whether the root filesystem can be made writable (A57), how the card is found and mounted (A53), the systemd
version (A52), `sshd` (A55) and signs of Akai's Developer mode (A58). The full list of sections and the
assumptions they answer is in [01 §9](../../docs/concept/01-target-platform.md#9-probe-script-spec-read-only).

**Status.** Done. Written and run on 2026-12-12 on the owner's Force (MPC OS 3.10.1, MPC running), under
40 s per run. v1 ran first; v2 and v3 added read-only checks for the questions v1 raised (where `sshd`'s
enablement comes from, Developer mode's files, security modules, the panel rotation, listening ports) and
fixed two BusyBox incompatibilities (`netstat -p`, `od -A`). Kept outputs: `docs/concept/probe/probe-2026-12-12_0955.txt`
(v1: the card read speed, read before anything was cached) and `probe-2026-12-12_1004.txt` (v3: everything
else). Together they are source S12.

**Trimmed 2026-12-13** for a public release (licence audit): the script and both outputs no longer hold
Developer mode's files, strings searched in MPC's binary, MPC's `Enhancements` settings, the MPC binary's md5,
the listening ports or the comments of `/etc/az01/overlayfs.conf` (its entries stay). These touched Akai's
access tooling and the firmware update path, which CLAUDE.md leaves out of scope.

## What it does not do

It writes no files on the device (not even in `/tmp`) and nothing to `/proc` or `/sys`. It runs `systemctl`
only with `show`, `cat`, `status` and `list-units`, opens no PCM or rawmidi device, changes no scheduling,
mounts nothing, and does not run `blkid` (it can write a cache). Reading files can update their access times
where a file system is mounted without `noatime`; no file content changes. It runs while MPC runs, which is
the point: it records MPC's own audio settings and thread priorities.

The card speed test reads up to 256 MiB of one existing file on the card: run the probe while the Force is
idle, not while playing.

## Run

From the repository root, on Windows:

```powershell
.\spikes\probe\run-probe.ps1 -Target root@<force-ip>
```

From Git Bash or Linux:

```sh
ssh root@<force-ip> sh -s < spikes/probe/force-probe.sh > docs/concept/probe/probe-$(date +%F).txt
```

`-Pads` (or `sh -s -- --pads`) adds a 30-second passive dump of the surface ports while you press pads,
buttons and Q-Links in the order printed on the terminal. It needs `aseqdump` and `timeout`, which MPC OS 3.10.1
does not have; the control map moves to M1.

A second run reads the card's test file from the page cache, so only the first run after a boot gives a real
card speed.

## Redaction

The output passes through `redact()` on the device before it reaches the PC; its first line says
`redact: on`. It replaces private IPv4 addresses, MAC and Bluetooth addresses, UUIDs and MBR PARTUUIDs,
FAT/exFAT volume ids, serial numbers (`/proc/cpuinfo`, kernel command line, USB log lines, input `Uniq=`,
`by-id` names, also in systemd's escaped device unit names), password values, Akai's crash-report key, Wi-Fi
network names, and the host name at the start of `uname -a` and journal lines, each with a placeholder such
as `<ip>`. The card speed test prints the file's size, not its name. Kept on purpose: volume labels, device paths,
product codes and public addresses. The top-level folder names on the card stay visible in the storage listing.

The rules were tested on sample lines (each rule, plus look-alikes that must stay: firmware and Mesa versions,
dates, `serial8250`, `CONFIG_CGROUP_NET_CLASSID`), on a WSL dry run, and on the real output. v1's output showed
four gaps (the CPU serial after a tab, the reader's serial, the volume id and the PARTUUID in systemd's escaped
names, Akai's crash-report key); the rules were fixed and re-applied to v1's stored file on the PC, as its first
line says. Skim the output once before sharing it anyway.

## Answer

13 assumptions settled, 15 narrowed, one added (A59); details in
[ASSUMPTIONS.md](../../docs/concept/ASSUMPTIONS.md) and
[01](../../docs/concept/01-target-platform.md). For the starter (ADR-0007):

- **A52 settled**: systemd 255, so the drop-in's `ExecCondition=` works.
- **A57 likely**: `/` is plain ext4 on `mmcblk0p6`, mounted read-only, with no device-mapper device and 17 MB
  free. The remount itself needs a write and is tested at install (M1).
- **A53 mostly**: udev's `/dev/disk/by-label/` exists, `findfs` does not (`blkid` does). The SD slot is a USB card
  reader whose partition appears at 3.05 s, before `/data` at 4.57 s. `edisksd` starts only on MPC's request,
  so in KERN mode nothing else mounts the card. The `exec` mount is M1.
- **A50 open**: units load by 1.92 s and `etc.mount` comes at 4.80 s, as on other models, with no daemon-reload.
  Yet `sshd`, whose only visible enable link sits in `/etc`'s upper layer (MockbaMod's), starts at 6.93 s. Either
  Akai's root filesystem enables `sshd` too, or the upper layer was honoured. The installer's bind mount of `/`
  shows the root filesystem's own `/etc` and settles it in M1. The stub's place does not depend on the answer.
- **A17 settled**: `acvs` has `Restart=always` with 100 ms, which confirms the design: skip the start, never
  kill MPC.
- **A58 half**: Developer mode is on the owner's Force (setting on, `user-access` overlay mounted). Autorun from
  the SD slot is untested.

Beyond the starter: ADA2 is the I2S codec (4 out, 2 in, S32_LE; MPC uses 44.1 kHz and 128-frame periods);
Akai's kernel command line isolates cores 2 and 3; MPC draws with the CPU and leaves the rootfs's Mesa 24.0.7
unused (A59); the panel's device-tree rotation is 270; the card reads at 34 MiB/s and shares one USB hub with
the surface and the drive bay; the device has no `aplay`, so M0b needs its own test player.
