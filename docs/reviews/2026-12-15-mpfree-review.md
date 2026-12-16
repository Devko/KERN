# MPFree review: what KERN can learn (2026-12-15)

Roland found [jferments/mpfree](https://github.com/jferments/mpfree) [V:S41] and asked two things: could its
autorun replace KERN's starter, and is there anything else worth copying. This file answers both. Nothing here
was run on a device.

## Source and licence

- MPFree is a Rust pad player for the **MPC One (Gen 1) on MPC OS 3.10.1**, started from a USB stick. MIT licence,
  "The MPFree contributors", 2026 [V:S41]. KERN is C++ for the Force, so **no code is proposed for reuse**; MIT
  would allow it with the notice, but every row below is an idea to build in KERN's own code.
- I read the README and about ten manual and developer pages through a summarising fetch, not line by line, and
  only the pages named below. Quotes of wording are paraphrases. Statements about MPFree carry [V:S41].

## Can the autorun replace the starter? No

- The script is `autorun.sh`, Akai's **Developer-mode autorun** [V:S41 installing.md]: Developer mode on, YES on
  MPC's screen, the script runs once. That is ADR-0007 option F and install route 1 [A58]. Rejected as a *boot*
  path because MPC must run and the owner must tap YES at every boot; it stays an *install* route.
- MPFree's own boot from the stick (what the README calls the start-up helper, "three small files in the MPC's
  storage") is kernel-level: a systemd soft-reboot into the stick's root filesystem, and opt-in kexec and chain
  routes [V:S41 mpfree-app.md, stick-autoboot.md]. That is Akai's kernel and boot chain, which KERN's rules put
  out of bounds. **Research stopped there; no workaround was looked for.**
- MPFree also keeps a persistent hook installed once, so it does not remove an install step either. Its docs say
  the eMMC is never written; that sits oddly with "three small files in the MPC's storage", and I did not resolve
  it.
- Result: the starter and its one eMMC write stay. What is worth doing is testing the autorun as KERN's install
  route: [spikes/autorun-a58](../../spikes/autorun-a58/README.md).

## Ideas worth taking

Each row is in [BACKLOG](../BACKLOG.md) as an **Idea** (owner's picks on 2026-12-15: LV43, LV44 and LV45 are planned for 2026-12-16 with the A58 test; SM32 is wanted). "KERN today" is from the backlog and a grep of `kern/`,
not a full audit. None touches the hard rules.

| Backlog | MPFree does | KERN today | Proposal |
|---|---|---|---|
| UI43 | A status chip (green, yellow, red) and a System status page of nine areas, each with plain-language problem cards and a "Try" hint; a red problem shows briefly on the hint line and never covers the screen during play [V:S41 when-something-goes-wrong.md] | CPU in the header; xrun and fault state is in logs | One page under MENU: sound, CPU per track, memory, storage, MIDI, project. Same rule: never over the performance screen |
| SE11 | "Save a report": a plain-text session summary on the stick, without serials, addresses or project names, for bug reports [V:S41] | Logs on the card, redacted by hand by the owner's rule | SETTINGS > SAVE REPORT writes `KERN-DATA/reports/<time>.txt` (versions, firmware build, xruns, per-track cost, last log lines, redacted). Useful once outside owners run KERN |
| LV43 | Keeps the last 10 saves of each project, reopened from "Earlier saves"; a save is written aside and swapped in, and the newest is checked, with a fall back to the one before [V:S41 saving.md] | Atomic write (`file_write_atomic`) and an autosave rotation exist in `storage.cpp` | Check whether the rotation is reachable from PROJECTS; if not, add an EARLIER SAVES list. Check the open-previous-on-bad-newest fall back |
| LV44 | User-made XY layouts: up to 8 settings per axis from synth, pads, mixer, effects, macros, outside gear; added by SHIFT + touch on any control; range, curve, set/add mode, go back or stay on release; stored in the song, a copy in a library [V:S41 xy-layouts.md] | XYFX on master filter and delay (LV8), fixed | A layout for the XY surface that the owner builds. Check the SHIFT + touch binding against [key-bindings](../cheatsheet/bindings.md) first: it is taken by "saved value" (LV15) |
| SM30 | Patches: up to 8 zones per patch (key range, velocity range, instrument), layers over the same keys, switched by tile, footswitch or program change; held notes are not cut [V:S41 patches.md] | A keyboard plays the selected track or a track by channel (SM14, SM22) | Keyboard splits and layers over tracks. Footswitch part only if a footswitch input exists (no jack in the Force's guide [V:S40]; a MIDI footswitch via CC does) |
| LV45 | Set list "Show" view: NOW and NEXT, arm then GO, per song "let it finish / fade / cut"; changes made on stage are kept as recovery copies before the next song opens [V:S41 set-lists.md]. It has no preload yet | Set list with preload and launch-line landing (LV23, LV29) | KERN is ahead on loading. Take two things: a per-song end behaviour, and recovery copies of on-stage edits. The two-step arm/GO is already how LV23 lands |
| SM31 | Looper: reverse, half and double speed, downbeat snapping [V:S41 README] | Input looper (SM19) and LOOP machine; reverse and half speed exist only as effects (FX9, FX13) | Reverse and half/double speed for loops. Lower priority |
| SQ19 | A tracker view and a note list beside the piano roll [V:S41 README] | Piano roll (SQ15) | A note list view. Low |
| SN28 | Alternative tunings, with Scala `.scl` files [V:S41 README] | Equal temperament | A tuning table per project, `.scl` import from the card. Low; touches every pitched machine |
| PL27 | A user manual (getting started, making music, reference), as a website and a printable PDF, with "Coming from an MPC" [V:S41 SUMMARY.md] | Install guides, cheat sheet PDF, the force-gap list | A short manual for outside owners, with a "Coming from the stock Force" page built on the gap list. The site generator exists (`update/site/build.py`) |
| PL28 | A one-page factory content policy: no Akai content shipped, what is imported from the owner's own device, font licences [V:S41 README] | `THIRD_PARTY_NOTICES.md`, the CLAUDE.md rule | One page for outside readers |
| SM32 | First start imports the owner's own kits and samples, and the manual covers moving beats from the MPC into MPFree [V:S41] | Q10 (sample import from MPC folders) is open | **Owner decision, 2026-12-15: wanted, with Akai's expansions as the focus.** Scope: reading plain files on his own Force, nothing shipped, no work on signed packages, encryption or DRM. A project import reads Akai's project format; later. Q10 first |

## Noted, no row

- **Install tool**: MPFree's creator lists removable drives only and asks before erasing. That is the safety bar
  for PL26's open idea of a Windows script.
- **Crashing plug-ins**: a plug-in that crashes four times in a minute is disabled, so a bad one cannot stop the
  music [V:S41 when-something-goes-wrong.md]. MR8 stage B (community machines) should decide the same before
  loading third-party code.
- **Quiet-notes shedding under load** and a status chip: KERN has a voice budget (AU16) and a CPU guard (AU8).
- **Hosted CI**: MPFree runs automated checks on every pull request. KERN has none by the owner's decision of
  2026-12-12 (no budget); nothing to take.
