# The starter's files on a KERN card

What `data-kern/kern-boot.sh` checks on the card besides KERN itself ([README](../README.md#open-points),
point 4). The card is exFAT with the volume label `KERN`.

| Path on the card | Content | Checked by `kern-boot.sh` |
|---|---|---|
| `KERN/kern.id` | from the KERN build (`make TARGET=force dist`) | must exist |
| `KERN/bin/kern-launch` | from the KERN build | must exist; started as `/bin/sh KERN/bin/kern-launch force` |
| `KERN/install/STARTER_ABI` | `1`, LF line end | must equal the stub's `KERN_STUB_ABI` and `/data/kern/VERSION` |
| `KERN/install/tested-firmware` | one `/etc/version` build per line, LF | a missing build only sets `KERN_FW_UNTESTED=1` |
| `KERN-DATA/` | empty folder (`.keep` here, so `make dist` ships it) | not checked; `kern-launch` writes its logs and data there when it exists |

The two `install/` files are in this folder. The KERN build does not produce them yet; the MVP thread's
`dist` target should, together with an empty `KERN-DATA/`.

## How `kern-boot.sh` starts KERN

```sh
systemd-run --no-block --unit=kern --description=KERN \
	--setenv=KERN_RUN_DIR=/run/kern --setenv=KERN_FW="$fw" --setenv=KERN_FW_UNTESTED="$untested" \
	-p "ExecStopPost=/bin/sh /data/kern/kern-exit.sh" \
	/bin/sh /run/kern/card/KERN/bin/kern-launch force
```

So `kern-launch` gets the argument `force` and, besides systemd's own service environment (no `HOME`, working
directory `/`), `KERN_RUN_DIR=/run/kern` (its pid file), `KERN_FW` (`/etc/version`) and `KERN_FW_UNTESTED`
(`1` if the build is not in `install/tested-firmware`). The card is mounted at `/run/kern/card`, exFAT,
`exec,nodev,nosuid`, so every file shows as mode 0755.

**Back to MPC from KERN's menu.** `kern-exit.sh` starts `acvs` at once; called while the engine and UI still
run, MPC would start next to KERN and both would want the display, the surface and the audio device. The menu
should instead run `systemctl --no-block stop kern`: systemd sends `kern-launch` SIGTERM, it stops the UI and
the engine, and the unit's `ExecStopPost=` then runs `kern-exit.sh`, which unmounts the card and starts MPC.
`kern-launch` exits 143 on SIGTERM today; systemd counts that as a failure, so `kern-exit.sh` also writes
`/run/kern-failed` and KERN stays off until the next reboot. Harmless, but `kern-launch` exiting 0 on SIGTERM
in force mode keeps the crash-loop flag for real crashes.

## SSH in KERN mode (dev)

On the first boot from the card, Akai's `sshd` was listening but refused root with `Permission denied
(publickey)`: the passwordless root login only appears after MPC has run (S20). Design:

- `KERN/bin/kern-devssh start` (in this folder) starts a second `sshd`, the root filesystem's own
  `/usr/sbin/sshd` binary, on port 2222 with a configuration, host key and `authorized_keys` in
  `/run/kern/ssh` (tmpfs), copied from the card's `KERN-DATA/ssh/` with mode 0600 (exFAT shows 0755, which
  `sshd` refuses for a host key). Key only; nothing on the eMMC; Akai's `sshd` and its files untouched.
- Opt-in: without `KERN-DATA/ssh/authorized_keys` and `KERN-DATA/ssh/ssh_host_ed25519_key` it does nothing.
- The keys are not in git. On the owner's PC: client key `~/.ssh/kern_force_ed25519`; the host key and
  `authorized_keys` are put on the card by hand.
- Tested 2026-12-12 with MPC running, from `/tmp` only: OpenSSH 9.6p1 accepted the configuration, listened on
  2222 and let root in with the new key; stopped and removed afterwards. `/tmp` is world-writable, so
  `StrictModes` refused the key there until the test set `KERN_DEVSSH_STRICT=no`; `/run/kern` is root's
  0755, so the real run keeps `StrictModes yes`. No firewall: the kernel has no `ip_tables` module, so
  `iptables.service` sets nothing. Not yet run in KERN mode.
- `kern-launch` (force mode) calls `sh "$BIN/kern-devssh" start` before it starts the engine; `make dist`
  copies `kern-devssh` with the rest of this folder.
