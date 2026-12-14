# Installing KERN on an Akai Force

KERN is a standalone groovebox that runs from an SD card in the Force's card slot. With the card inserted the
Force boots into KERN, and MPC never starts. Without the card it boots Akai's firmware as normal.

> **No warranty, use at your own risk.** KERN is beta software from one author, tried on one Force. It comes with no
> warranty or guarantee of any kind. Things can go wrong: KERN can crash, lose or corrupt projects and samples, damage
> the SD card's files, or fail to start. The starter install (§5) and the updates write to the Force's internal storage
> or to the card, and in the worst case a mistake, a power cut or an unexpected firmware can leave the unit unable to
> start, which may need repair at your cost. Back up what you care about first. Changing a device can affect any
> warranty Akai or the seller gives you. KERN is not affiliated with Akai Professional or inMusic Brands, Inc.

Read this first:

- **Status: beta.** There is no STABLE release yet; DEV builds (beta) are on the update site. The card is a zip you
  download from [kern.einblick.dev](https://kern.einblick.dev/) (§3), or you build it yourself on a PC (§3b). Only
  one Force has been used so far: the author's, on MPC OS 3.10.1.
- **One step writes to the Force's internal storage**: the *starter*, a stub of about 1.4 KiB in the root
  filesystem plus a few KiB under `/data/kern`, written once per firmware version
  ([ADR-0007](docs/concept/adr/0007-boot-integration.md)). Everything else lives on the SD card. You do it at
  your own risk, on your own device, and it is removable (§6).
- KERN works in userspace only. It does not touch Akai's bootloader, kernel, drivers, firmware images or update
  signing, and it ships no Akai software or content. This guide does not cover any of those.
- Where a step has not been run on a device, or its source is unsettled, the text says so and cites the open
  assumption (`[A##]`, [ASSUMPTIONS.md](docs/concept/ASSUMPTIONS.md)). Sources `[V:S#]` are in
  [docs/concept/README.md](docs/concept/README.md#sources).

Want to try KERN first? The [desktop simulator](kern/DESKTOP.md) runs it on a PC with no Force.

## 1. What you need

| Item | Notes |
|---|---|
| An Akai Force on **MPC OS 3.10.1** (`/etc/version` build `20261106132031`) | The only firmware KERN has run on [V:S12 "Identity"]; it has been tried on no other. The starter installer refuses any other build |
| A microSD/SD card for the Force's card slot | Format **exFAT**, volume label **`KERN`** (upper case). The starter mounts only exFAT. A plain 16 GB card is enough: the author's is one, at about 45 Mbit/s by the owner's figure. No minimum size or speed has been measured (R17, R21 in [06](docs/concept/06-risks-and-nongoals.md#risks)) |
| A PC: Windows 10 22H2 / 11, Linux or macOS | To unpack the zip, copy it to the card and run the starter install over SSH. To **build** the card yourself (§3b) you need Windows with **WSL2 + Ubuntu 24.04**, or native Ubuntu 24.04, with about 10 GB free in the Linux file system and network access for packages and the sysroot |
| Force and PC on the same network | For SSH, §2 |
| A card reader on the PC | To copy the card, §4 |

## 2. Root access on the Force (SSH)

The starter install needs a root shell on the Force once, over SSH.

**What is known.** On the author's Force (MPC OS 3.10.1) root SSH on port 22 works in MPC mode: the journal logs
`Accepted none for root`, i.e. no password and no key [V:S12 "Starter hook points"]. The owner states (2026-12-14)
that Akai's **Developer mode** (MPC: Preferences > Enhancements > Developer Panel) is what switches on root SSH
without a password. That Force also carries leftovers of the third-party MockbaMod in `/data`, so the statement was
not tested on a Force without them: [A60] stays open for that controlled check (Developer mode on, no leftover).
Akai's Developer mode is also reported to start `sshd` with root login and an empty password on other models
[V:S11 NOTES.md] [A58]. KERN has **no dependency on MockbaMod**; the install needs root once, and this guide does
not tell you to install or use MockbaMod.

> **Warning: Developer mode means passwordless root on your network.** Anyone who can reach the Force's port 22
> while it is on can log in as root with no password. Use it only on a network you trust, only for the starter
> install, and **switch it off again as soon as the install is done**. KERN does not need it afterwards
> ([R18](docs/concept/06-risks-and-nongoals.md#risks)).

What to try, in order:

1. Switch Developer mode on in MPC's preferences (menu path as above; reported for 3.10.1 [V:S11 NOTES.md]).
2. From the PC (WSL's or Git Bash's OpenSSH; Windows' bundled `ssh-keyscan` fails on the Force's key exchange):

   ```sh
   ssh -o UserKnownHostsFile=$HOME/.kern_known_hosts -o StrictHostKeyChecking=accept-new root@<force-ip>
   ```

   `<force-ip>` is on the Force's network page in MPC (DHCP, so it changes). Empty password if asked.
3. If that is refused, the root route on your firmware is unknown. Stop there. Nothing in KERN will help you get
   root by other means.

SSH while KERN runs is a different thing (§7).

## 3. Get the card

Download two zips from [kern.einblick.dev](https://kern.einblick.dev/) (the page lists them under *First install*
for the STABLE or DEV line you pick; DEV is the line with releases today) [A149]:

| Zip | What it is |
|---|---|
| `kern-card-<version>.zip` | The card's contents: `KERN/` (the same files as the release archive an update downloads) and `KERN-DATA/` (the demo project NOCTURNE and a template). No Akai file |
| `kern-starter-abi<N>-r<seq>.zip` | The starter installer's folder `kern-starter/` for §5: its own `README.md` (what it writes, how to run and undo it), `install.sh`, `verify.sh`, `uninstall.sh`, the stub and its data. It never goes on the card |

Both are described by `card.json` on the same page, signed with KERN's release key (`card.json.sig`); the page shows
their SHA-512. To check a download without KERN's tools, compare the hash (`sha512sum`, or `certutil -hashfile <file>
SHA512` on Windows). Updating a card later needs no zip: §8.

Go on with §4. If you would rather build the card from source, §3b does that.

## 3b. Build the card yourself

Skip this section if you use the zip. All commands run in WSL (or Ubuntu). Work on the Linux disk (`~`), not `/mnt/c` or `/mnt/d`: it is slow there
and Windows line endings break the shell scripts. WSL setup and the clone are the same as for the simulator:
[kern/DESKTOP.md §1-2](kern/DESKTOP.md).

```sh
git clone https://github.com/Devko/KERN.git ~/kern      # the public repository
cd ~/kern/kern
```

### 3.1 Toolchain, once

```sh
sudo apt update
sudo apt install build-essential g++ clang lld make cmake ninja-build pkg-config git curl \
  g++-arm-linux-gnueabihf binutils-arm-linux-gnueabihf qemu-user xz-utils gpgv debian-archive-keyring
sh tools/make-sysroot.sh        # Debian bullseye armhf sysroot (glibc 2.31) -> build/force/sysroot
sh tools/build-sdl3-force.sh    # SDL3 3.4.22 for the Force (checksum pinned) -> build/force/sdl3
```

- The sysroot's glibc is 2.31 so that the binaries run on any firmware with glibc 2.31 or newer; the Force has
  2.39 [V:S12 "Libraries"]. `make-sysroot.sh` checks package hashes against Debian's signed Release file.
  `sh tools/make-sysroot.sh focal` uses Ubuntu 20.04 ports where deb.debian.org is unreachable.
- Both scripts download from the network. The cross compiler is GCC 13 (Ubuntu 24.04's
  `g++-arm-linux-gnueabihf`); `TOOLCHAIN=clang` also works ([ADR-0006](docs/concept/adr/0006-build-and-compilers.md)).
- `cmake`: Ubuntu 24.04's is enough for SDL3 as far as the scripts go. The author's PC builds with a `cmake`
  from a Python virtual environment; whether the distribution's package would do there was not checked (§10).

### 3.2 Build, check, test, assemble

```sh
make TARGET=force -j4             # build/force-gcc/{kern-engine,kern-ui}
make TARGET=force check-glibc     # no GLIBC_ symbol newer than 2.31; only the allowed shared libraries
make TARGET=force test            # the host tests, built for armhf, under qemu-arm
make TARGET=force dist            # the card folders
```

- `test` runs the whole suite in parallel under `qemu-arm`. It took about 20 minutes on the author's PC. It must
  say `all <n> test binaries passed`. Build on a commit whose tests pass.
- `dist` writes `build/force/card/` with two folders:
  - `KERN/`: the program. `bin/` (`kern-launch`, `kern-engine`, `kern-ui`, `kern-devssh`), `lib/libSDL3.so.0`
    (under its soname: exFAT holds no symlinks), `share/` (fonts, themes, licence and third-party notices),
    `install/` (`STARTER_ABI`, `tested-firmware`) and `kern.id`.
  - `KERN-DATA/`: your data (projects, samples, presets, logs). It holds the demo project NOCTURNE, which is
    generated by KERN's own tools. KERN's factory samples are generated by KERN on first start. No Akai content
    is involved.
- `kern.id` reads `<build id> <toolchain> <date>`. The build id is a hash of the engine/UI contracts, not a git
  commit.

## 4. Copy to the SD card

1. Format the card **exFAT** with the volume label **`KERN`**. The starter finds the card by that label. (Windows:
   right-click the card in Explorer, Format, File system exFAT, Volume label `KERN`.)
2. Extract `kern-card-<version>.zip` **into the card's root**, so that `KERN/` and `KERN-DATA/` are at the top.
   (Built it yourself: copy **the contents of** `build/force/card/` instead. From Windows Explorer that folder is
   `\\wsl.localhost\Ubuntu-24.04\home\<user>\kern\kern\build\force\card`.)
3. Eject the card properly.

Never delete `KERN-DATA/` when you update a card. Replacing `KERN/` alone is an update.

Do not put anything from Akai's firmware or factory content on the card.

## 5. Install the starter (the one eMMC write)

**This step is invasive.** It remounts the root filesystem read-write for a moment, writes two files, one symlink
and one directory into it, writes four files into `/data/kern`, then returns `/` to read-only. It changes none of
Akai's files: the stub sits beside Akai's `acvs.service`, not inside it. It is done **once per firmware
version**. An Akai update replaces the root filesystem and removes the stub; `/data/kern` stays, inert [A51].
Without the SD card nothing changes at boot: MPC starts as on a stock Force, 3.5 s later [V:S20].

Details of every file, every refusal and the rollback cases:
[spikes/starter/README.md](spikes/starter/README.md) and [ROLLBACK.md](spikes/starter/ROLLBACK.md).

The Force is in its normal MPC mode, reachable by SSH (§2). With the zip, extract `kern-starter-abi<N>-r<seq>.zip`
somewhere (it makes a folder `kern-starter`) and run the commands from the folder that holds it, in WSL, Git Bash
or Linux; the first command is then:

```sh
tar -cf - -C kern-starter . | ssh root@<force-ip> \
  'rm -rf /tmp/kern-starter && mkdir /tmp/kern-starter && tar -xf - -C /tmp/kern-starter'
```

(In WSL the folder may be on the Windows disk: `/mnt/c/Users/<you>/Downloads/...`; the starter is small and
the line endings stay as they are in the zip.) Windows' own `ssh.exe` and `tar.exe` in `cmd.exe` (not PowerShell,
which damages a binary pipe) should run the same line, but this was not tried [A149]. Built the card yourself:
from the repository root, `cd ~/kern` and use `-C spikes/starter .` in place of `-C kern-starter .`. The rest is the
same either way:

```sh
ssh root@<force-ip> 'sh /tmp/kern-starter/verify.sh'            # read-only report
ssh root@<force-ip> 'sh /tmp/kern-starter/install.sh'           # dry run, read-only: prints the plan
ssh -t root@<force-ip> 'sh /tmp/kern-starter/install.sh --apply'   # INVASIVE: asks you to type yes
ssh root@<force-ip> 'sh /tmp/kern-starter/verify.sh'            # expect INSTALLED, 7 of 7 entries
```

(The Force has no `rsync`, hence `tar` over `ssh`.) Read the dry run before `--apply`. The installer refuses on
anything unexpected: not root, a firmware build other than the tested one, `acvs.service` not as on 3.10.1, a
target path already present, too little space.

The installer's own `install.sh`, `uninstall.sh` and `verify.sh` are not on the card. The install ran on the
author's Force on 2026-12-12 over SSH with MPC running, with no reboot needed, and the checks passed [V:S20].

### 5.1 Undoing it

- **Remove the card**: the Force boots MPC. This is the everyday way back.
- **Disable KERN, keep the stub**: delete `/data/kern/kern-boot.sh` (or `rm -r /data/kern`). The stub's
  condition then fails and MPC starts. This is also an eMMC write.
- **Remove the stub completely**: `sh /tmp/kern-starter/uninstall.sh` (dry run), then
  `ssh -t ... 'sh /tmp/kern-starter/uninstall.sh --apply'`. It removes exactly what `/data/kern/MANIFEST` lists.
  **`uninstall.sh` has not been run on a device yet** (§10).
- **An Akai firmware update** also removes the stub, and then KERN needs the install again [A51].
- Other failures: [ROLLBACK.md](spikes/starter/ROLLBACK.md).

## 6. First boot

1. Switch Developer mode off in MPC (§2), then power the Force off.
2. Insert the KERN card, power on.
3. KERN's screen appears instead of MPC. In the logged boots `kern-launch` started about 6 s after power-on
   [V:S22]. Sound, pads, OLEDs and touch work with MPC never having run [V:S21] [V:S22].
4. If the card has no `KERN/kern.id`, the wrong label, or is not exFAT, the Force boots MPC after a wait of at
   most 3 s: look at the card on the PC.
5. Logs are on the card: `KERN-DATA/logs/kern.log` (the last three boots are kept).

The starter checks the running firmware against the card's `KERN/install/tested-firmware`; an untested build only
sets a warning flag for KERN, while the installer itself refuses an untested build (§5).

**Power off**: a short press of the power key saves and powers off [V:S22].

**Back to MPC**, either way:

- Power off, pull the card, power on. Always works.
- From KERN: MENU, the AKAI MPC pad on the top row (pad 4), and the same pad again within 3 seconds
  (SETTINGS > SYSTEM > SWITCH TO AKAI MPC does the same). KERN saves, stops and starts MPC ([ADR-0007](docs/concept/adr/0007-boot-integration.md) point 6).
  Controls are in the [cheat sheet](docs/cheatsheet/kern-cheatsheet.pdf).

If KERN's engine fails twice within two minutes, `kern-launch` ends and the Force starts MPC; KERN stays off
until the next reboot.

## 7. SSH while KERN runs (development)

**Players do not need this section.** SSH to the Force is needed once, for the install (§2), and Developer mode can
be switched off afterwards. In KERN mode the card ships no SSH key, so KERN's own `sshd` stays off, and updates
come through the menu (§8, "In KERN"), not through SSH. Everything below is the developer's door.

In KERN mode MPC does not run, and Akai's `sshd` on port 22 refused root there (key only) [V:S21]. KERN starts
its **own** `sshd` on **port 2222**, root, **key login only** (`PasswordAuthentication no`,
`PermitEmptyPasswords no`, `PermitRootLogin prohibit-password`), and only if the card holds keys. It never accepts
a password, so it is not the passwordless root of Developer mode. It runs the root filesystem's `sshd` binary with a
configuration in `/run` (RAM); nothing is written to the eMMC [A55].

KERN ships no key. **Make your own pair**; do not reuse a key from anywhere else, and do not copy someone else's
card folder. On the PC, once:

```sh
ssh-keygen -t ed25519 -f ~/.ssh/kern_force_ed25519 -N ""            # client key
mkdir -p /path/to/card/KERN-DATA/ssh
cp ~/.ssh/kern_force_ed25519.pub /path/to/card/KERN-DATA/ssh/authorized_keys
ssh-keygen -t ed25519 -f /path/to/card/KERN-DATA/ssh/ssh_host_ed25519_key -N ""   # the Force's host key
```

Only the public key goes on the card (`authorized_keys`); the private key stays on your PC. Without both files in
`KERN-DATA/ssh/` the dev `sshd` stays off, which is the default of a fresh card. The card's host key is a secret of
that card: do not hand out a card, or an image of one, that contains these files. To close the door again, delete
`KERN-DATA/ssh/` from the card. Then, with KERN running:

```sh
ssh -i ~/.ssh/kern_force_ed25519 -p 2222 root@<force-ip>
```

The shell is BusyBox `ash`: no `bash`, `python3`, `rsync`, `curl` or `timeout`. The first cold boot showed it
working on boot B of two [V:S22]; `kern-devssh` creates the `sshd` privilege-separation directory it needs.

## 8. Updating the card

**In KERN (the player's route; built and tested on a PC, not yet run on a Force, see §10).** The Force must be on
Wi-Fi: join the network in MPC's Wi-Fi settings first, KERN reuses it and shows its state in MENU > SETTINGS. Then
in MENU > SETTINGS, on CARD:

1. **CHECK** (push twice) asks the update server whether a newer KERN is out. Nothing is checked on its own.
2. **DOWNLOAD** fetches it, checks KERN's release signature and keeps it on the card. Nothing changes yet.
3. **INSTALL** (transport stopped) saves your project and restarts KERN on the new build. The old build stays on the
   card as `KERN.old-<id>`. If the new build does not run for 30 seconds, the next start returns to the old one.
4. **PREVIOUS** goes back to the build the install replaced. **FROM STICK** takes a release from
   `KERN-DATA/Update` on the card, or a `KERN-UPDATE` folder on a USB stick, without a network.

SYSTEM > UPDATES chooses the line: **STABLE** (default) only offers releases that were tested and promoted;
**DEV** offers every build and is for people who want to test. A release that needs a newer starter or firmware
says so in a few words (`NEW STARTER`, `OLD FIRMWARE`); the starter install (§5) stays a manual step. The card
must hold `KERN/share/update/release.pub`, KERN's release key (a build made without it cannot verify and refuses every
release); `make dist` copies it from `kern/update/release.pub`. Design: [54](docs/concept/54-online-update.md).

**With a card reader (verified path).** Build a new card folder (§3.2), power the Force off, pull the card, replace
`KERN/` on it (keep `KERN-DATA/`), and put it back. Keep the old `KERN/` under another name
(for example `KERN.old-<build id>`) so you can go back.

**Over SSH (the developer's route; by hand, not scripted in this repository).** This updates a card
that already runs KERN: KERN-mode SSH (§7) starts only when the card holds `KERN-DATA/ssh/authorized_keys` and
`ssh_host_ed25519_key`, so it is not the way to do a first install. The running build is not touched while the new
one is copied. The build writes no checksum list; make one on the PC. Pack on a PC with GNU tools (Linux, WSL) and
run the `ssh` lines from a shell where `< file` redirects work (Git Bash, WSL; not PowerShell). The Force's shell is
BusyBox 1.36: it has `tar`, `sha256sum`, `pidof`, `ps`, `killall`, no `pkill`, and wants `head -n 60`, not `head -60`.

```sh
# PC: $CARD is the finished card folder (build/force/card). A checksum list, and the files as one tar named KERN.new.up/
(cd "$CARD/KERN" && find . -type f -print0 | sort -z | xargs -0 sha256sum) > card.sha
tar -C "$CARD/KERN" --owner=0 --group=0 --transform 's,^\./,KERN.new.up/,' -cf card.tar .
# kh: a known_hosts file holding the Force's host key; <force-ip> is its address
SSH="ssh -i $HOME/.ssh/kern_force_ed25519 -p 2222 -o BatchMode=yes -o UserKnownHostsFile=kh -o StrictHostKeyChecking=yes root@<force-ip>"

# (a) copy next to the running build (stops if a KERN.new from before is still there)
$SSH 'set -e; cd /run/kern/card; [ ! -e KERN.new ] && [ ! -e KERN.new.up ] || exit 1; tar -xof -' < card.tar

# (b) verify every file and count them; only then give the folder its name KERN.new
$SSH 'cd /run/kern/card/KERN.new.up && sha256sum -c - > /tmp/kern-new.check 2>&1; rc=$?; grep -v ": OK$" /tmp/kern-new.check; rm /tmp/kern-new.check; [ $rc = 0 ] || exit 1; [ "$(find . -type f | wc -l)" = <number of files in card.sha> ] || exit 1; cd .. && mv KERN.new.up KERN.new && sync' < card.sha
```

A staged `KERN.new` changes nothing until the swap. When you want the new build, and with no unsaved work you mind
losing, swap and restart KERN **without a power cycle** (this interrupts playing; the old build runs until the
`kill`). On the Force, over the same `ssh`:

```sh
cd /run/kern/card
mv KERN KERN.old-<old build id> && mv KERN.new KERN && sync     # the fallback is KERN.old-*
kill -TERM $(pidof kern-engine) $(pidof kern-ui)                # both at once: kern-launch starts them again from the new KERN/bin
```

`kern-launch` (which keeps running) starts the engine again with the autosave (D7) and then the UI, so unsaved
edits of the open project come back, still marked unsaved: save them. The log (`KERN-DATA/logs/kern.log`) shows
`restarting` and the new build id. **Never** stop or restart the `kern` service itself (`systemctl stop kern`,
`kern-exit.sh`): that hands the Force back to MPC. To go back, swap the folders the other way
(`mv KERN KERN.new; mv KERN.old-<id> KERN`) and restart the same way. The older route, power off with the power key
and on again, also works [V:S22]. `make deploy` / `make restart`
([05 §4](docs/concept/05-dev-workflow.md#4-deploy-over-ssh)) are planned and do not exist. The in-KERN route above
does the staging, the swap and the rollback itself, with the same folder names (`KERN.new`, `KERN.old-<id>`);
[23 §7](docs/concept/23-settings.md#7-card-updates). KERN never writes its own update over a running build.

A project saved by a newer build may use a newer file version than an older build reads. Going back to an old
build can lose settings added by the newer one on its next save. Back up `KERN-DATA/Projects` before going back.

## 9. Troubleshooting

| Symptom | Likely cause | What to do |
|---|---|---|
| The Force boots MPC with the card in | Card label is not `KERN`, card is not exFAT, `KERN/kern.id` or `KERN/bin/kern-launch` is missing, the starter is not installed (or an Akai update removed it), or KERN failed twice and handed back | Check the card on the PC. In MPC mode over SSH: `sh /tmp/kern-starter/verify.sh`, `journalctl -b -u kern-boot` (the journal is in RAM and lost at reboot). Read `KERN-DATA/logs/kern.log` |
| Black screen with the card in | KERN started but draws nothing | Power off, pull the card, power on: stock boot. With dev SSH: `systemctl stop kern`; MPC follows |
| Black screen **without** the card | The stock path is broken | Over SSH (Akai's `sshd` does not depend on MPC): `verify.sh`, then `uninstall.sh --apply`. Case 4 in [ROLLBACK.md](spikes/starter/ROLLBACK.md) |
| `install.sh` refuses | Firmware build not tested, a target already present, `/` or `/data` not as expected | Read its message. It writes nothing when it refuses. Do not edit the script to get past a check |
| Pads or OLEDs stay dark | A bad message to the panel latches the OLEDs until a power cycle (R22) | Power the Force off and on |
| No dev SSH on 2222 | No keys on the card, or `sshd -t` rejected the configuration | `KERN-DATA/logs/kern.log` has a `kern-devssh:` line saying why |
| `ssh` to port 22 refused in MPC mode | Developer mode off (or its setting did not stay on) | Switch Developer mode on, and off again after the install (§2) |
| Clicks in the audio | Under investigation; not xruns per the logs | [BACKLOG](docs/BACKLOG.md) |
| Build fails with an undefined glibc symbol | Ubuntu's `libstdc++.a` calls a function glibc 2.31 lacks | Add it to `kern/platform/force/sys_glibc_compat.c` ([tools/README](kern/tools/README.md)) |
| Tests fail under `qemu-arm` but pass on the host | 32-bit `long`, ARM float rounding, or load-sensitive timing | Re-run only the failing test; see its `.log` in the test directory |

## 10. What only the author has confirmed (not verified for other setups)

Owner answers of 2026-12-14 are folded into the text above: Developer mode gives passwordless root SSH, a plain
16 GB card is enough, and no firmware other than build `20261106132031` has been tried. What is still open:

1. **Root access without MockbaMod's leftovers [A60].** The author's Force has both Developer mode and the
   leftovers; a run with Developer mode on and the leftovers gone has not been made.
2. **Developer mode's `autorun.sh` route [A58]** (installing from the SD card without SSH) is untested and not
   described here.
3. **`uninstall.sh` has not been run on a device**; there is no uninstall from KERN's menu yet.
4. **The starter after an Akai update** (milestone M1u) and any firmware other than the tested build.
5. **A fresh build from nothing** (§3.1): the commands are those of the scripts and
   [tools/README](kern/tools/README.md); the author's PC has an older setup (a `cmake` in a Python virtual
   environment). Whether the distribution's `cmake` suffices was not checked.
6. **Clone URL and branch for outside users**, once the public repository carries this code.
7. **The menu route back to MPC** (MENU, pad 4, twice) on the current card.
8. **The dev SSH host-key command** in §7 (`ssh-keygen`): the design needs an ED25519 host key in
   `KERN-DATA/ssh/`; how the author made theirs is not written down.
9. **The in-KERN update on a Force** ([54](docs/concept/54-online-update.md) UP3, A143-A148): CHECK, DOWNLOAD,
   INSTALL, PREVIOUS and a deliberately bad build have run on a PC and under BusyBox, not on a Force. It also
   needs the owner's release key (UP1) and the site at kern.einblick.dev (UP2).
