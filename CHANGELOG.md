# Changelog

**No warranty, use at your own risk.** KERN is beta software: things can go wrong, including data loss and a Force that does not
start. Back up first, and read the notice in the [README](README.md) and [INSTALL.md](INSTALL.md).

KERN is in beta. Every build the update server offers on the DEV line has a section here and a GitHub release
(a pre-release), so you can see what changed before you press CHECK. STABLE is empty so far. A version label such as
`v0.03` is what CARD > BUILD shows; the build id next to it can stay the same between versions. Downloads and
signatures are on <https://kern.einblick.dev/>, not in the GitHub releases.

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
