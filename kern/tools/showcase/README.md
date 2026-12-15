# Showcase song: NOCTURNE

Melodic techno in F minor at 118 BPM, 144 bars, 4:53. KERN's own machines and KERN's factory pad
sample only (no Akai content). `nocturne.cpp` writes the project with the core's types and
serializer, so the file is exactly what the engine saves, and renders it through the real `Engine`
on the host. The header comment says what each track and section does.

    tools/showcase/build.sh                                    # after the desktop engine builds
    build/desktop-gcc/nocturne OUT                             # OUT/Projects/NOCTURNE/project.kern + OUT/nocturne.wav
    build/desktop-gcc/nocturne OUT --excerpt                   # ~65 s: MELODY, BREAK, BUILD, PEAK
    build/desktop-gcc/nocturne OUT --stems                     # each track of PEAK alone, LUFS / peak / balance
    build/desktop-gcc/nocturne OUT --no-render                 # the project file only
    build/desktop-gcc/nocturne OUT --template                  # OUT/Templates/MELODIC/project.kern (WM12)

    build/desktop-gcc/nocturne OUT --perf-fx [SHORT]           # level of each performance effect against the PEAK mix

`--perf-fx` plays PEAK for 8 bars, presses each PERFORM effect at 127, 96 and 64 from bar 3, and prints the
momentary loudness (BS.1770, 400 ms blocks) against the mix without it. At full, ECHO RISER is +0.1 dB,
ECHO FREEZE -1.2 dB and REVERB WASH +0.5 dB against the song (first +3.4 and +5.6 dB; the half-way fix at -3 dB
was too quiet on the Force). `--perf-fx THROW` plays the THROW pad (WM16) on five tracks: with the delay return
at x1.6 while held (was x1.0) a throw on the REESE adds +2.3 dB over the song (was +1.2), on the CLAP +0.5 (was +0.2); `SHORT` is the effect's five-character name (ECHO).

A full render takes a few seconds. It prints integrated loudness (BS.1770, gated), sample peak, L/R
balance, the side level under 120 Hz and the largest second difference (where to look for a click).

## On the Force

`content/KERN-DATA/Projects/NOCTURNE/project.kern` is the generated file; `make TARGET=force dist`
copies `content/` onto the card without overwriting (`cp -n`). Open NOCTURNE in the project list and
press PLAY: the chain is on, and the song sections set the mutes, the repeats and the morph. The
AIR track (GRAIN) names `KERN Factory/Pad/Pad C3.wav`, which KERN writes into `KERN-DATA/Samples/`
on its first start. Regenerate the file after a project-format change:
`build/desktop-gcc/nocturne /tmp/n --no-render && cp /tmp/n/Projects/NOCTURNE/project.kern content/KERN-DATA/Projects/NOCTURNE/`.

Live: PERFORM macro 1 ARP OPEN, 2 SPACE, 3 BASS DRIVE, 4 DARK (master filter); the crossfader
morphs to scene B (DEEP: darker, further into the sends).

## The MELODIC template (workflow review WM12)

`content/KERN-DATA/Templates/MELODIC/project.kern` is NOCTURNE without its steps: the 16 sounds,
both kits (bank B plays kit 2, the choir), sends, master, scenes A / B, the four PERFORM macros,
118 BPM and the swing; patterns A1-B8 shaped as the song's (drums 64 steps at 1X, the melodic tracks
64 at 1/2X: eight bars, two a chord); default pattern names, no chain, no sections. On MENU, hold
NEW (row 1 pad 8): row 2 lights the templates, a press opens a copy as the next PROJECT nn.
Regenerate it with the song: `build/desktop-gcc/nocturne /tmp/n --template && cp
/tmp/n/Templates/MELODIC/project.kern content/KERN-DATA/Templates/MELODIC/`. A render prints the
limiter's gain reduction (WM15): the excerpt peaks at 2.5 dB, 1.0 dB on average, inside the 3 dB the
review asks of a template.

## History (Roland's taste checks, 2026-12-13)

- v1, 122 BPM: too much at once, the kick too heavy. Reworked after how Böhmer, Bodzin and the
  Afterlife acts build theirs: at most seven parts at once, one melodic voice in front, two bars a
  chord, an off-beat eighth bass, eighth-note arp (16th arps push it towards trance).
- v2 -> v3: a reese bass, the lead filtered to ~1.6 kHz. "Arp is great."
- v4: more relaxed: 118 BPM, 53.5 % swing, softer clap and hats, less drive on the reese.

Load on the Force is not measured yet: 16 tracks, the pad's MIN9 chords on VA POLY (5 voices) and
WAVE POLY in the break, inside the engine's 16-voice poly budget.
