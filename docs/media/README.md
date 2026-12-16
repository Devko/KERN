# README media

Images and sound for the root [README](../../README.md). All made from KERN's own code; nothing from Akai.

| File | How it was made |
|---|---|
| `banner.png` | `python3 kern/ui/tools/readme-banner.py`: the wordmark and a step strip, drawn with the UI's fonts and track colours. No Akai artwork |
| `01-perform.png` ... `10-spectrum.png`, `tour.gif` | `python3 kern/ui/tools/readme-media.py`: kern-ui on the real engine (null audio) playing NOCTURNE from slot 8, default.theme; three sessions for the screens (the third: RETURN D's type sheet and the spectrum), four interleaved passes for the tour. The tour: about 26.6 s at 12 fps, 720 px wide, 64 colours |
| `nocturne-excerpt.mp3` | `kern/tools/showcase` render of NOCTURNE, 2:34.6 to 3:15.3 (the break into the drop), 128 kbit/s; re-rendered 2026-12-14 from `main` `c6603e0` and the project file of the same run (file v15) |

Keep the folder small: about 5 MB in all.

The README's "DEV release" badge is a static shields.io badge: change the version in the README when a new DEV
release goes up. Screens and tour last re-shot 2026-12-16 (build e8e22f9e, v0.10). The cloud recipe: SDL3 built with `-DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_UNIX_CONSOLE_BUILD=ON`, `make SDL3_PREFIX=...` in `kern/`, then the script (about 3 minutes). Avoid screens that show MENU's AKAI MPC pad.
