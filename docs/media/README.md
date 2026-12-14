# README media

Images and sound for the root [README](../../README.md). All made from KERN's own code; nothing from Akai.

| File | How it was made |
|---|---|
| `01-perform.png` ... `06-shift.png`, `tour.gif` | `python3 kern/ui/tools/readme-media.py`: kern-ui on the real engine (null audio) playing NOCTURNE from slot 8, default.theme. The tour: 25.5 s at 12 fps, 720 px wide, 64 colours |
| `nocturne-excerpt.mp3` | `kern/tools/showcase` render of NOCTURNE, 2:34.6 to 3:15.3 (the break into the drop), 128 kbit/s |

Keep the folder small: about 5 MB in all.

**Stale since 2026-12-14:** the stills and the tour were shot on 2026-12-13. Since then the screens gained the
status chips, the pad map on hold, the QUANT sheet, the note grid, the clip matrix, the group and effect pages and
the idle saver; the six pages shown still exist and look nearly the same, but a re-shoot with `readme-media.py`
(a cloud build of `kern-ui` with the SDL3 flags in the script, four passes at 3 fps) would show the current header
and chips. Not done in the 2026-12-14 docs pass.
