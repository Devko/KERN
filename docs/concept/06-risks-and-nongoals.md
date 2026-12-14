# 06: Risks and non-goals

## Risks

Likelihood and impact are judgements (H, M, L). "Test" names the milestone that retires or confirms the risk.

| Id | Risk | L | I | Mitigation | Test |
|---|---|---|---|---|---|
| R1 | **Analog audio depends on an initialization MPC performs with the surface MCU**, possibly an authentication exchange [S4]. Without MPC, the built-in jacks stay silent | L | H | Test before anything else is built. M0b, with MPC stopped after it had run: the stream runs in real time, the codec powers up for it, and the owner heard it at the outputs [V:S13]; on a boot where MPC never ran (a warm reboot into KERN), KERN opened ADA2 and the owner heard the pads [V:S21], and the same on two boots from power off [V:S22]. Retired on 2026-12-12. If the test fails: (a) **warm handoff**: let MPC start with the backlight off and the pads cleared, stop it once the hardware is up, then start KERN; this works only if audio stays enabled after MPC exits, and costs boot time; (b) a class-compliant USB audio interface on the Force's USB host port. The exchange itself is not studied or bypassed (non-goal) | M0b, M1 |
| R2 | Surface input needs MPC's start-up sequence | - | - | Retired: with MPC stopped and nothing sent, every control arrived, with no keep-alive [V:S18]. Output on Private worked only after an identity request or earlier Public output [V:S18]; KERN sends all output on Public | M1 (done) |
| R3 | **No root after an Akai update.** Every update replaces the root filesystem and removes the stub [A51], so KERN needs root once per firmware version. A firmware with neither Developer mode [A58] nor MockbaMod leaves KERN unusable on that Force until a route appears | M | H | Developer mode is on the owner's Force with 3.10.1 [V:S12 "Starter hook points"]; its autorun from the SD slot is checked before the owner updates [A58]; M1u tests the whole cycle (update, stock boot, reinstall) with a way back to the MockbaMod firmware confirmed beforehand [A54]. Any failure of the starter boots MPC: safe | Before M1u, M1u, each firmware update |
| R3b | **The stub cannot be written**: the Force's root filesystem cannot be remounted read-write. Retired for MPC OS 3.10.1: the install remounted it read-write and back on 2026-12-12 [V:S20]; a later firmware may differ (M1u) | L | H | If the remount still fails, the boot integration is reopened with the owner (no fallback that changes firmware images) | M1 |
| R4 | **Akai firmware updates** change device names, card order, glibc, Mesa, DRM behaviour, touch hardware, the surface protocol or the boot chain | M | M | See below | Each firmware update |
| R5 | The device's GPU userspace does not work on the T760, or stops working after a firmware update. M1 found it works: OpenGL ES 3.1 on panfrost through the root filesystem's Mesa 24.0.7, scanout at 60 Hz [V:S19] | L | M | Bundle Mesa (ADR-0009). Last resort: a CPU-drawn reduced UI on core 0 or 1, rotated by the RGA, as MPC itself does [V:S13] | M1 |
| R6 | Real-time scheduling refused | - | - | Retired: no RT group scheduling, and MPC itself runs RT threads as root under `acvs` [V:S12 "Kernel config", "Threads and IRQs"] | Probe (done) |
| R7 | Thermal throttling under the `performance` governor in a closed chassis [A20] | M | M | 1-hour soak with frequency and temperature logged; `schedutil` with a frequency floor if needed; the CPU guard | M3 |
| R8 | The 5 ms round trip is not reachable [A04] | L | L | Measured 3.83 ms at 64 x 2 and 6.73 ms at 128 x 2 [V:S23]; whether 64 x 2 holds an hour under load is open. 128 x 2 remains within the release ceiling (ADR-0005) | M2 |
| R9 | exFAT corruption at power loss or card removal [A33, A34] | M | M | Atomic saves, `.bak` files, autosave, locked binaries; power-cut test | M3 |
| R10 | Writes to the internal eMMC by accident: anything under `/data`, `/etc` or `/var`, whose overlays' upper directories are on `/data` [V:S12 "Storage"]; journald keeps its journal in RAM [V:S12 "Journald"]. The starter's install (stub in the root filesystem, `/data/kern`) is the one intended write (ADR-0007) | L | M | KERN logs to the card and redirects stdout and stderr; nothing under overlay paths at runtime. Check: `/sys/block/mmcblk0/stat` write sectors before and after a KERN session (a read-only check) | M1, every release |
| R11 | **Scope**: six personalities, an own UI kit, one developer | H | H | STEP only to M4; shared components; DRUM, LOOP and DRONE dropped 2026-12-14 (owner) | Roadmap review at M4 |
| R12 | The animated UI kit becomes a time sink | M | M | Kit scoped to what STEP needs at M4; a small animation core (springs, easing, timelines); design tokens fixed early | M3 |
| R13 | The surface protocol (single third-party source) is wrong in details. M1 found it was, in places: nearly all input on Public, absolute Q-Link CCs, jog and crossfader numbers, transport as CCs [V:S18]. A follow-up check settled the full pad repaint, LED values and labels; the OLED bitmaps are a bit stream of page bytes, not the 7-in-8 packing it suggests [V:S18] | M | L | Control maps are data | M1 |
| R22 | A message latches part of the surface in a bad state that only a power cycle clears: the OLEDs stayed dark, in MPC too, until the Force was switched off and on, probably after a partial-window OLED message [V:S18]. MPC restarts do not reset the surface MCU | M | M | Only messages measured to be safe in production (OLEDs as full-area frames); new message forms only in spikes with the owner at hand, the most suspect last; KERN's self-check notes when the OLEDs were last seen working | M1 |
| R14 | Surface bandwidth: LED, pad and OLED traffic delays input. It does near the link's limit: about 53 KB/s, where OLED frames cut pad pressure messages to a few per second; pads at 60 Hz plus up to 16 OLED frames per second in all left input unaffected [V:S18] | L | M | Diff-based output; OLEDs only when changed, as full-area frames, at most 8 per second in all (A47 settled); metering; pads first | M1 |
| R15 | Exit to MPC fails (MPC refuses state left by KERN) | L | M | Start Akai's own `acvs` rather than MPC directly; clear pads first; fallback: reboot | M1 |
| R20 | KERN and MPC both start (Akai renames `acvs.service` or the drop-in is not applied) and fight over audio, surface and screen | L | M | `kern-boot.sh` starts KERN only after checking that `acvs.service` exists and lists KERN's drop-in | M1, each firmware update |
| R16 | Hardware variance between units (touch controller [V:S2 02:560], audio board revisions) | M | L | Read ranges and names at runtime; record hardware revision in the compatibility matrix | M1, testers |
| R17 | Card speed too low for LOOP streaming: 34 MiB/s sequential through the slot's USB reader [V:S12 v1 "Card read speed"]; random reads unmeasured [A24] | L | M | Preload; recommend a card class; measure | M3 |
| R21 | Card streaming delays the surface: the SD card reader, the drive bay and the surface MCU share one USB 2.0 hub and controller [V:S12 "USB"] [A36] | L | M | Preload samples; stream in large reads on a low-priority thread; measure pad latency with a card read running | M3 |
| R18 | Security of the device as it is: root SSH with a weak or empty password, a VNC server without authentication [V:S1 "Access"; V:S2 09], ASLR turned off by MockbaMod's boot script [V:S3 boot_old.sh:168]; on 3.10.1, root `sshd` on port 22 [V:S12 "Starter hook points"] | - | M | Existing state, owner's choice. In KERN mode MockbaMod's chain (and its VNC add-on) does not run; KERN opens no network service, and its dev-mode SSH is key-only and off by default. Akai's Developer mode allows root SSH with an empty password [A58]: the install guide says to switch it off after installing | - |
| R19 | Legal: Akai binaries or content redistributed, or the name confusable with Akai's marks | L | H | KERN ships only its own code and open-source libraries (STRATA and Enaga MIT, SDL3 and NanoVG zlib, Mesa MIT); never reads factory content; no Akai marks in names (ADR-0002); name check before a public release | Each release |

## Akai firmware updates

What an update can change, and what KERN does about it:

| Change | Effect on KERN | Defence |
|---|---|---|
| An Akai update replaces the firmware image | The root filesystem is replaced, so the stub is gone; `/data/kern` and the card stay [A51]. MockbaMod's patched launcher is gone too | The Force boots stock (safe); the stub is written again through Developer mode or SSH (R3); KERN warns on a firmware version it was not tested on |
| Akai changes `edisksd`, `etc.mount` or the `/etc` overlays | None for booting: the starter uses neither `/etc` nor `edisksd` | The card is found by label and mounted by the starter itself |
| ALSA card names or order | Devices not found | Discovery by card id and port name, never by number |
| glibc, libasound, libdrm versions | Binaries fail to load | glibc floor 2.31; static libstdc++; startup self-check |
| Mesa or panfrost changes | UI fails | Self-check of EGL/GLES at UI start; bundled Mesa (ADR-0009) |
| Surface protocol (MCU firmware update) | Pads or LEDs misbehave | Control maps as data; self-check reads the MCU identity and warns on an unknown version |
| Boot chain (`acvs`, unit names, systemd version) | Starter skips KERN, or both start | `kern-boot.sh` checks the unit and its drop-in before starting KERN (R20); `ExecCondition` needs systemd 243 or newer (3.10.1 has 255 [V:S12 "Services"]) |

**Startup self-check** (`kern-launch`, about 100 ms): expected devices present (audio card, surface ports,
DRM card, touch device), library versions within the tested range, card writable, firmware version and
starter version known. An unknown combination shows a warning and offers MPC; a missing device falls back to MPC
with a message.

**Compatibility matrix** (in `docs/compat.md` once code exists): firmware version, starter version, KERN
version, hardware revision, install route used (Developer mode or SSH), stub written and loaded at boot, result,
date, tester.

## Non-goals

- Changing or researching the bootloader, kernel, kernel command line, drivers, firmware update signing,
  Akai's autorun checks and signed packages, or the authentication between the Linux side and the surface MCU.
  This includes MPC's "Load Untrusted OS" option: it belongs to the firmware update path and is not researched.
- Modifying Akai's firmware images: an own firmware patcher was considered and set aside (ADR-0007).
- Writing to the internal eMMC at runtime. The one exception is the starter (a stub of about 1 KiB in the root
  filesystem and `/data/kern`), written at install once per Akai firmware version (ADR-0007).
- Depending on MockbaMod after the starter is installed.
- Redistributing or using Akai binaries or factory content.
- Running as a plugin, VST or add-on inside MPC; showing any of MPC's interface in KERN mode.
- Reading or writing MPC projects (user samples are imported read-only; projects are not).
- MPC Live, One or X support: a stretch goal, not designed for.
- Network services (web UI, network sync) in the first versions.
- An audio server (JACK, PipeWire).
- Switching personality without a restart (ADR-0008). Moot since 2026-12-14: no personality switch.
- Being a DAW: no unlimited audio tracks, no mixing and mastering workflow.
