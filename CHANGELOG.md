# Changelog

**No warranty, use at your own risk.** KERN is beta software: things can go wrong, including data loss and a Force that does not
start. Back up first, and read the notice in the [README](README.md) and [INSTALL.md](INSTALL.md).

KERN is in beta. Every build the update server offers on the DEV line has a section here and a GitHub release
(a pre-release), so you can see what changed before you press CHECK. STABLE is empty so far. A version label such as
`v0.03` is what CARD > BUILD shows; the build id next to it can stay the same between versions. Downloads and
signatures are on <https://kern.einblick.dev/>, not in the GitHub releases.

## v0.10
2026-12-16, DEV. Shared view 84 and layout 89, so the UI and the engine ship together. None of this has run on a Force before this build; the tests ran on the PC and under ARM emulation.
- Effects: 15 more effect types (56 in all) and 47 factory presets. RETURN D takes the ambient types HUGE, SHIMMER, NIGHT (long
  reverbs with a freeze) and MOSAIC (loop, glitch, reverse, shuffle and cloud slices). TAPE STOP on the MASTER pads brakes the master
  and spins it back up. The CPU cost of the new types is reserved, not measured on a Force yet [A128], so watch the load display.
- Expansions and SAMPLER: sounds load progressively while you browse; the jog is silent, a push plays the pick, and assigning
  needs an explicit choice. The same scrolling, preview and assign flow works for SAMPLER and the Drum Rack, which now takes a WAV on a pad.
  Keygroups got more expressive (legato, glide, vibrato, layers queued by onset, band-limited playback up in pitch).
- Project safety: edits are guarded across save, autosave and recovery, kit recall, copy of clips, tracks and patterns, and live
  gestures. A copy or paste that cannot fit is refused instead of half done, a failed kit load rolls back, and a gesture stays bound to its
  original touch target.
- MIDI: FOLLOW stays in step with the clock, and panic notes are reserved a place so they still go out under load or on a stalled port.
- Screen: GRAPHITE is redrawn and shows the recording pass actually running, its destination and the launch countdown.
- Build: tests fail on a launch error and objects rebuild when compiler flags change.

## v0.09
2026-12-16, DEV. Shared view 81 and layout 86, so the UI and the engine ship together. Only the read-only file listing of the expansion work has run on a Force; browsing, playing and editing have not.
- Expansions, read-only: on a SAMPLER track, SHIFT + LOAD > EXPANSIONS browses the drum, keygroup and WAV sounds of plain expansion
  files you already own. KERN reads them in place, copies nothing, and skips locked or encrypted programs (it counts what it skips).
- Play and audition: pads or the stopped groove, a house, breaks or hip-hop pattern, or project-key chords, bass and melody for
  keygroups. Preview is immediate, and ASSIGN NEXT BAR switches on the bar (Cancel puts the original sound map back).
- Drum edits: four coloured pad quadrants, tuning, level, pan, decay and choke, a replacement hit above a velocity threshold, and filter,
  attack, release, START and LOOP positions, a pre-insert SEND B and layer choice. Save and reopen.
- Search by file name, pick a pack, and keep up to 128 favourites across restarts. 32 custom kit slots (`KERN-DATA/Kits/01.kit` to
  `32.kit`) hold a program's paths and your edits; no expansion audio or XML is ever stored or shipped.

## v0.08
2026-12-16, DEV. The UI, the surface and the engine move together: shared view 78 and layout 83, so update all of it at once (an update replaces the whole card folder anyway).
- STEP > QUANT > CREATE: groove transfer, protected variations, take comparison, harmony-based bass and a 16-bar section arc.
- NAVIGATE > STAGE: momentary ghost fills, four session snapshots that recall their XY layout, same-kit preparation and optional
  editable arrangement moves. Stage edits are protected: earlier saves, rename and recovery, stale queued rows rejected, up to 20
  outgoing stage copies kept. A failed stage write warns and lets the switch go ahead.
- Set endings: edit the outgoing CUT, RING or a 1, 2 or 4 bar fade with Q1 or by touch. RING waits up to four seconds for the decay and
  then launches at a bar boundary.
- XY layouts: learn separate X and Y assignments with up to eight targets each, mixer baselines stay intact during the preview.
- Sampling: slice preview, loop proposals and beat-count assignment. CAPTURE protects existing mappings and can record to a file only.
  Hold the FX comparison to hear a temporarily level-matched dry path.
- Fixes: Freeze trigger timing and thaw, monitor panic, hidden fader recall, CAPTURE and sample trim; NEXT REC is told apart from
  recording and the reviewed overdub default is back.
- Install: the starter can be installed from the SD card through Developer mode's autorun (an `autorun.sh` in the starter zip, a
  `KERN-INSTALL-LOG.txt` for the result). It has been tried once on one Force and is marked beta; the ssh route stays.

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
