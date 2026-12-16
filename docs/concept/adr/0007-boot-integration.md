# ADR-0007: Boot integration: a KERN starter stub in the root filesystem

- Status: **Accepted** (owner, 2026-12-12). The direction (a persistent starter installed once, no MockbaMod at
  runtime) was accepted first; the same day the owner accepted moving the starter's boot hook from `/etc` into
  the root filesystem, after the `/etc` timing reports below. The mechanism is proposed until M1 proves it on the
  device. Installed on the owner's Force on 2026-12-12 (`spikes/starter`, [V:S20]); the boots are still to test.
- Replaces the earlier proposals to hook into MockbaMod's boot script and to place the starter in `/etc`.

## Context

- A factory Force never reads the card: its launcher `/usr/bin/az01-launch-MPC` always starts MPC. The card
  hook MockbaMod uses exists only in MockbaMod's modified firmware image [V:S2 10-firmware-image-pipeline.md:15-21].
- **MockbaMod is not maintained for the newest Akai firmware** (owner, 2026-12-12). KERN cannot depend on it
  beyond the current setup.
- The brief keeps the bootloader, kernel, drivers, Akai's firmware images and their signing out of scope.
- Boot chain: `acvs.service` -> `az01-launch-MPC` -> `/usr/bin/MPC`. The unit sets no `User=`, so MPC runs
  as root, and `Restart=always` with 100 ms [V:S11 MPC_OS_REFERENCE.md:44; V:S12 "Services"]: a killed MPC is
  back at once, so the starter keeps `acvs` from starting rather than stopping MPC.
- `/` is ext4, mounted read-only; `/data` is ext4, read-write; `/etc` and `/var` are overlays whose upper
  directories are on `/data` [V:S11 MPC_OS_REFERENCE.md:47-52; V:S2 01-addons-filesystem.md:450-470].
- **systemd mounts the `/etc` overlay itself (`etc.mount`) a few seconds into boot, after it has read its unit
  files.** Units and drop-ins in `/etc`'s upper layer are not seen at boot until something runs
  `systemctl daemon-reload`. Reported on a Key 37 and a Live II [V:S11 ADDINS.md:97-103]. On the owner's Force
  the timing is the same (units loaded by 1.92 s, `etc.mount` at 4.80 s), but one link in the upper layer, for
  `sshd`, looks honoured; the root filesystem's own `/etc` enables `sshd` too [V:S20], so it is no counter-example [A50]. open-mpc writes a
  unit into the root filesystem for this reason [V:S11 ADDINS.md:105-113].
- `/etc` is unreliable in two more ways: `/etc/az01/overlayfs.conf` deletes `passwd`, `shadow`, `group`,
  `gshadow` and `ssh/` from the upper layer at every boot [V:S11 MPC_OS_REFERENCE.md:54-56], and MPC OS 3.10
  stacks read-only overlays on `/etc` [V:S11 ADDINS.md:135-146].
- An Akai update replaces the root filesystem and keeps `/data` [V:S11 ADDINS.md:112-113, 129, 147-148], on
  Gen1 MPCs; unchecked on the Force [A51].
- On Gen1 devices root can remount the root filesystem read-write [V:S11 ADDINS.md:109-111, 146-148]; on Gen2
  it is dm-verity and cannot [V:S11 ADDINS.md:121-124]. On the owner's Force `/` is plain ext4 on `mmcblk0p6`,
  no device-mapper device, 17 MB free [V:S12 "Starter hook points", "Storage"]; the remount worked at the
  install on 2026-12-12 (A57, settled [V:S20]).
- Akai's disk daemon `edisksd` mounts removable drives at `/media/<label>` (a number is appended if the name is
  taken) with `nodev,noexec,nosuid,nosymfollow` unless `/etc/edisksd/main.conf` says otherwise; FAT also gets
  `showexec` [V:S11 AZ0X_SOURCE.md:105-117, from inMusic's published `edisksd` source]. On the Force it starts
  only when MPC asks for it over D-Bus [V:S12 "Starter hook points"], so in KERN mode it does not run.
- The SD slot is a USB card reader (`09e8:703b`): the card is `/dev/sdX`, and on the owner's Force the kernel
  lists its partition at 3.05 s, before `/data` is mounted at 4.57 s. udev creates `/dev/disk/by-label/`;
  `blkid` is on the device, `findfs` is not [V:S12 "Starter hook points", "USB"].
- Root access: on firmware 3.9.0 through MockbaMod [V:S1 "Access"]. On 3.10.1 the owner's Force accepts
  key-based root SSH [V:S12 "Starter hook points"], from MockbaMod's leftovers or from Developer mode, unknown
  which [A60]. MPC OS 3.10.1 adds Akai's own
  **Developer mode** (Preferences > Enhancements > Developer Panel): it starts `sshd` with root login and an
  empty password, and offers an unsigned `autorun.sh` in a drive's root to run as root after a YES prompt
  [V:S11 NOTES.md, 2026-11-24 entry and settings notes; Live III and Key 37]. Present on the owner's Force with
  3.10.1 and switched on [V:S12 "Starter hook points"]; its autorun from the SD slot works: MPC offers it when the card is inserted while MPC runs, YES runs it as root from `/media/KERN` (`noexec`), tested 2026-12-16 [V:S42; A58].
- A factory reset formats `/data` [V:S2 02:559].

## Options considered

| Option | Verdict |
|---|---|
| A. One hook line in MockbaMod's boot script | Rejected: MockbaMod does not exist for the newest firmware |
| B. MockbaMod's ALTMPC slot (an alternative program MockbaMod starts in MPC's place when a flag file exists) | Rejected: same, plus a start-up race and a slot MidiLoop also uses |
| C. Ask MockbaMod's authors for an official hook | Moot for the same reason |
| D. KERN's own firmware patcher (a modified Akai update image) | Set aside: outside the brief's scope, repeat work for every Akai release, the highest risk of a device that does not boot |
| E. The starter entirely in `/etc` (upper layer on `/data`) | Rejected: units there are not loaded at boot [A50]; `/etc` is also pruned at boot and stacked read-only on 3.10 |
| F. Akai's Developer-mode `autorun.sh` at every boot | Rejected as a boot path: it needs a YES on MPC's screen at every boot, so MPC shows. Kept as an install route |
| **G. A stub in the root filesystem, the logic in `/data`, KERN on the card** | **Chosen** |

## Decision

**1. What is installed.** None of Akai's files is edited: the drop-in sits beside Akai's unit, not inside it.

| Where | File | Purpose |
|---|---|---|
| Root filesystem | `/usr/lib/systemd/system/kern-boot.service` | One-shot with `RemainAfterExit=yes`; `RequiresMountsFor=/data`, `Before=acvs.service`, `ConditionPathExists=/data/kern/kern-boot.sh`; runs `/bin/sh /data/kern/kern-boot.sh` |
| Root filesystem | `/usr/lib/systemd/system/multi-user.target.wants/kern-boot.service` | Symlink that enables it |
| Root filesystem | `/usr/lib/systemd/system/acvs.service.d/50-kern.conf` | `After=kern-boot.service`; `ExecCondition=` that skips acvs while `/run/kern-active` exists (systemd 255 [V:S12 "Services"]) |
| `/data` | `/data/kern/kern-boot.sh`, `kern-exit.sh`, `VERSION` | The decision at boot (about 60 lines of `sh`) and the way back to MPC |

The root filesystem part is about 1 KiB, the `/data` part a few KiB. KERN itself runs as a transient unit
(`systemd-run --unit=kern`), so it needs no unit file on the eMMC. The stub is enabled from
`multi-user.target`, not from `acvs.service`, and stays active after it ran, so a later `systemctl start acvs`
does not run it again.

**2. Writing the stub.** `kern-install` remounts `/` read-write, writes the three entries through a
non-recursive bind mount of `/` (so they land in the root filesystem itself, not in an overlay that may be
stacked on `/usr` or `/etc`), syncs, remounts `/` read-only, runs `systemctl daemon-reload` and checks the
result with `systemctl show acvs -p DropInPaths` and `systemctl show kern-boot -p FragmentPath` [V:S20]. The
bind mount also shows the root filesystem's own `/etc`; the installer logs its
`systemd/system/multi-user.target.wants/`, which settles A50.

**3. At boot**, `kern-boot.sh`:

1. waits for the partition labelled `KERN` (`/dev/disk/by-label/KERN`; `blkid -L KERN` as a fallback), at
   most 3 s. On the owner's Force the card is there 1.5 s before `/data` [V:S12 "Starter hook points"], so the wait is a margin;
2. mounts it at `/run/kern/card` with `exec,nodev,nosuid`. These are flags of each mount, not of the file
   system, so this works whether or not `edisksd` has also mounted the partition `noexec` under `/media`
   (in KERN mode it has not: it starts only on MPC's request) [V:S21];
3. checks `KERN/kern.id` and the versions of the stub, `/data/kern` and KERN; that `acvs.service` exists and
   lists `50-kern.conf` (otherwise MPC and KERN could both start); and the firmware version against the
   card's list of tested versions (an untested version makes KERN warn and offer MPC);
4. if all holds: writes `/run/kern-active` (tmpfs) and starts KERN. On any failure it unmounts, writes
   nothing, and acvs runs Akai's normal start untouched.

**4. Without the card**: no flag, so acvs starts MPC exactly as on a stock Force; boot is delayed by at most
the 3 s wait.

**5. What is on the screen at power-on**: whatever Akai's system shows before acvs starts (bootloader and
kernel, out of scope), then KERN's splash and pad boot chooser (one pad per installed personality, a red pad
for Akai MPC, 2 s timeout to the default in `KERN-DATA/boot.cfg`). MPC's interface never appears, because
acvs never runs.

**6. Back to MPC**: MENU > Switch to Akai MPC saves, stops the engine and UI, clears the pads and hands over
to `/data/kern/kern-exit.sh` (it must not run from the card it unmounts). That script unmounts
`/run/kern/card`, removes `/run/kern-active` and runs `systemctl start acvs`: Akai's normal start, as if
KERN had never run. Back to KERN: reboot.

**7. Crash-loop guard**: if the engine fails to start twice within 2 minutes, `kern-launch` writes
`/run/kern-failed` and takes the way back to MPC. The starter skips KERN until the next reboot.

**8. Install routes.** Root is needed once per Akai firmware version. Each route shows what it will write and
waits for a confirmation.

- **Akai's Developer mode** (MPC OS 3.10.1 and later) [A58], **the default route** (owner, 2026-12-16): the starter
  zip puts `autorun.sh` in the card's root beside the `kern-starter` folder. Switch Developer mode on, insert the card
  while MPC runs, tap YES: the script runs `sh kern-starter/install.sh --autorun` (through `sh`, because the card is
  mounted `noexec`), which does what `--apply` does with the YES as the confirmation, and writes
  `KERN-INSTALL-LOG.txt` to the card (nothing shows on the Force's screen). On success `autorun.sh` is renamed
  `autorun.sh.done`. Switch Developer mode off afterwards: its SSH accepts root with an empty password. The route
  was tested up to the installer's dry run [V:S42]; the write itself is untested. The starter's installer stays
  `kern-starter/install.sh` ([spikes/starter](../../../spikes/starter/README.md)); `kern-install` in this text is its
  planned name.
- **SSH**, from MockbaMod or from Developer mode: `sh <card>/KERN/install/kern-install.sh`.

**9. After an Akai update**: the update replaces the root filesystem, so the stub is gone and `/data/kern`
stays [A51]. The Force boots as stock (safe) until the stub is written again by either route.

**10. Uninstall**: from KERN's menu, or `kern-install --remove`: deletes the stub (one more read-write remount)
and `/data/kern`. Deleting `/data/kern` alone disables KERN, because the stub's condition fails. A factory reset
deletes `/data/kern`; the inert stub then stays until the next Akai update.

**11. Developer access**: Akai's Developer mode where it exists, though its SSH settings arrive only after MPC
has started, so they may be missing in KERN mode [A55]. Otherwise, and for that case, KERN's dev mode on the card starts a
second `sshd` with key-only root login, its configuration and host keys copied from the card to `/run` (not
`/etc/ssh`, which is cleared at boot) [A55]. Off by default.

## Consequences

- KERN needs no MockbaMod after the install, changes no firmware image and puts nothing in `/etc`.
- eMMC writes: the stub (about 1 KiB in the root filesystem) and `/data/kern` (a few KiB), at install, once per
  Akai firmware version; nothing at runtime. Writing into Akai's installed root filesystem is the documented
  exception to the brief's "avoid eMMC writes" (owner, 2026-12-12).
- **Every Akai update removes the stub**, so KERN needs a reinstall after each update. That works as long as the
  new firmware offers root once: Developer mode [A58] or MockbaMod. A firmware with neither ends KERN on that
  Force until one appears; the Force keeps working as stock (R3). M1u tests this
  ([07](../07-roadmap.md#m1u-the-starter-after-an-akai-update)).
- Other owners can install KERN without MockbaMod if their Force has Developer mode [A58].
- Removing the card for one boot gives stock MPC; deleting `/data/kern` disables KERN; removing the stub needs
  root.
- The card is exFAT: FAT32 marks only `.exe`, `.com` and `.bat` files executable (`showexec`), and exFAT holds no
  symlinks, so shared libraries are stored under their soname ([02 §8](../02-architecture.md#8-storage-and-projects)).
- The [compatibility matrix](../06-risks-and-nongoals.md#akai-firmware-updates) records, per firmware version,
  whether the stub installs, whether KERN boots and which install route worked.
