# Spike: the Force's network in KERN mode (settings menu)

**Question.** How does the network come up when KERN runs instead of MPC, where are its settings kept,
and what can KERN's SETTINGS > NETWORK page read without writing anything
([23](../../docs/concept/23-settings.md))?

**Answer** (2026-12-13, owner's Force, MPC OS 3.10.1, MPC running, read-only; S27):

- The network is Akai's `connman` 1.42 (`connmand -n`, D-Bus name `net.connman`) driving
  `wpa_supplicant` 2.10 over D-Bus (`-u`). Both are system services enabled in `multi-user.target`,
  not started by `acvs` or MPC, so they run in KERN mode too; S22's SSH into KERN with MPC never
  running shows the link came up. MPC most likely joins networks through the same service: its binary names `net.connman` 7 times [A87].
- Interfaces: `wlan0` (Broadcom BCM4345 over SDIO, up), `eth0` (down; connman's Wired technology off),
  `sit0`. Bluetooth is soft-blocked by rfkill.
- Stored networks: `/var/lib/connman/<service>/settings` (4 Wi-Fi, 2 wired) and a global
  `/var/lib/connman/settings` (`[WiFi] Enable=true`). `/var` is an overlay whose upper directory is
  `/data/system/var/overlay`, so every one of these lives on the eMMC. connman rewrites them by itself:
  the connected network's file at the connect (08:01:51, `Modified=` that time) and the global file
  17 minutes into the session (08:18). That is the Force's own service at work in either mode, not a
  KERN write; a join, forget or Wi-Fi switch from KERN would add writes of KERN's making there.
- No `connmanctl`, `iw` or `bluetoothctl` on the device. `busctl` (systemd 255) is, and answers
  connman's read-only queries in JSON: `GetServices` (the services connman sees now, connected first,
  with `Name`, `State`, `Strength` 0-100, `Security`, `IPv4.Address`), `GetTechnologies` (`Powered`,
  `Connected` per technology), `GetProperties` (`State` = `online` here, `OfflineMode`).
  `/proc/net/wireless` gives the link quality without D-Bus (49 / 70 at -61 dBm, where connman said 58).
- Also seen: the backlight `/sys/class/backlight/mipi-backlight` (0-255, MPC had it at 106), the clock
  synchronized by `systemd-timesyncd` (time zone Europe/Berlin), Akai's network MIDI service
  (`az01-network-midi`), a web server on port 80.

**Consequence.** The owner chose (2026-12-13) that KERN shows the network and never changes it: new
networks are joined in MPC's Wi-Fi settings, which KERN mode then reuses. KERN reads with
`busctl ... GetServices` and `/proc/net/wireless`; it calls no method that changes connman's state.

## Run

Read-only; MPC may keep running (or run it in KERN mode over `kern-devssh`, port 2222):

```sh
ssh root@<force> sh -s < spikes/settings-net/net-probe.sh > net-probe.txt
```

It writes nothing on the device (no files, nothing to `/proc` or `/sys`), runs no scan and no connect,
and calls `systemctl` with `cat`, `status` and `is-active` only. Wi-Fi keys are never printed: a stored
network's file shows its key names, and values only for a short list of non-secret keys. The output is
redacted on the device (addresses, MACs, network names and their hex in connman's ids, the host name);
read it before storing it anyway. The first run (S27) found two bugs that this version fixes: the device
has no `connmanctl` (now `busctl`), and non-secret keys were printed twice.
