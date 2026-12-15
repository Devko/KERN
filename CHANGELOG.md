# Changelog

**No warranty, use at your own risk.** KERN is beta software: things can go wrong, including data loss and a Force that does not
start. Back up first, and read the notice in the [README](README.md) and [INSTALL.md](INSTALL.md).

KERN is in beta. Every build the update server offers on the DEV line has a section here and a GitHub release
(a pre-release), so you can see what changed before you press CHECK. STABLE is empty so far. A version label such as
`v0.03` is what CARD > BUILD shows; the build id next to it can stay the same between versions. Downloads and
signatures are on <https://kern.einblick.dev/>, not in the GitHub releases.

## v0.07
2026-12-15, DEV.
- Song chain editing on the pads: hold a slot (empty or filled) and press a pattern to put it there, COPY inserts before the slot, an
  empty slot appends.
- FIND lists every binding. Project RENAME, and sample file DELETE and RENAME on the unit.
- The project, set list and sample lists refresh when their page opens, so a file added or removed is there without a restart. A list
  that did not change stays quiet.

## v0.06
2026-12-15, DEV. Builds v0.04 and v0.05 were test builds that never went on the update line; their changes are in this one.
- RACK, a drum machine with per-pad sample zones. A pad and its steps can be split off to a track of their own (one undo step).
- Poly voices are budgeted by machine cost (measured on a Force): 64 VA POLY or 37 FM4 voices, a ceiling of 128, and the CPU sheds
  load before it runs out. The FX budget follows measured Force costs too, with a 30 % cap and a live 70 % CPU check.
- Perform FX levels: ECHO RISER, ECHO FREEZE, REVERB WASH and the delay THROW sit back at about the level of the song.
- The Q-Links and the touch screen's KNOBS follow the SOUND editor over MIXER and MASTER, with a tap back. SHIFT + MIXER opens the
  MOD page, and the MOD page has a screen with the track's two LFOs.
- A binding audit: scene and track-hold fixes, and six new screen pages.
- The updater keeps its cache under a different name, so CHECK can no longer replace a release waiting for FROM STICK on an exFAT card.
- Install guides: a first install without a script on the PC, in two short guides. The site has a home, an install and a releases page.

## v0.03
2026-12-14, DEV.
- SETTINGS > CARD: the update rows say what to do. The panel foot reads `push JOG twice`, the touch cell is held, and the
  CHECK row names the line it asks (`DEV` or `STABLE`) because that setting lives in SYSTEM.
- After CHECK finds a release the cursor moves on to DOWNLOAD, and after DOWNLOAD to INSTALL.
- MENU has a tab row on the screen: PROJECTS, SET LIST, SETTINGS and FIND, each with its pads printed. One view per MENU page.

## v0.02
2026-12-14, DEV. The first release installed over the air on a Force (v0.01 to v0.02).
- MENU is one view: the pinned pad map no longer covers it, and MODE on MENU lists its pages.
- First-install downloads on kern.einblick.dev: a card zip and a starter zip with a short README, the starter zip named
  with its release number.
- Docs, cheat sheet and media brought up to date with the build; the README redesigned.

## v0.01
2026-12-14, DEV. The first public DEV build: everything up to PR 94 (STEP with the machines,
effects, sampler, MIDI, song and live features listed in the README), with the online updater (STABLE and DEV lines,
signed releases, trial start and way back). No GitHub release: no public commit matches it.
