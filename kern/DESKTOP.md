# KERN on a Windows PC (desktop simulator)

KERN runs on the PC without the Force: the same `kern-engine` and `kern-ui` as on the card, and a virtual
Force panel that speaks the panel's real MIDI messages ([05 §3](../docs/concept/05-dev-workflow.md#3-desktop-build-and-the-virtual-surface)).
It runs in WSL2 (Linux inside Windows); WSLg shows its window on the Windows desktop and plays its sound
through Windows.

One window: the touchscreen on the left, the panel on the right (8 OLEDs and Q-Links, 64 pads, launch
column, both track rows, every button, jog, crossfader), the keyboard legend under the touchscreen and a
MIDI OUT box under the crossfader.

## 1. Once: WSL2 with Ubuntu 24.04

In PowerShell:

```powershell
wsl --update
wsl --install -d Ubuntu-24.04        # skip if `wsl -l -v` already lists Ubuntu-24.04
```

Windows 11, or Windows 10 22H2 with the Store version of WSL (that is what `wsl --update` installs), has
WSLg: Linux windows and sound with no further setup. Open "Ubuntu 24.04" from the Start menu once and set
a user name and password. A distribution you already use (the one that builds the Force card) is fine
if `g++ --version` in it says 12 or newer.

## 2. Once: the code inside WSL

Build inside WSL's own disk, not on `D:` (`/mnt/d` is slow from Linux, and Windows line endings break the
shell scripts). Clone the repository into WSL:

```sh
git clone https://github.com/Devko/KERN.git ~/kern
```

Later updates: `git -C ~/kern pull`.

## 3. Once: setup and build

In the Ubuntu window:

```sh
cd ~/kern/kern
sh tools/desktop-setup.sh
```

It installs the build packages (asks for the Ubuntu password once), builds SDL3 3.4.22 into
`~/ws/deps/sdl3-desktop`, builds KERN into `build/desktop-gcc/` and writes a few synthesized test samples
into `~/.kern/Samples` (`tools/make-test-samples.py`: a drum kit, a three-zone multisample, a two-bar
loop; generated, no recorded audio). KERN itself adds `KERN Factory` there on its first start (13 §2: the
samples the SAMPLER, LOOP and GRAIN presets load onto an empty track). About two minutes; run it again any time, finished steps are skipped.
After a `git pull`, `make -j8` rebuilds.

## 4. Run

```sh
cd ~/kern/kern && make run
```

Or from Windows: copy `kern\tools\windows\kern-desktop.cmd` to the Windows desktop and double-click it
(it runs `make run` in `~/kern/kern` of the default WSL distribution; `wsl --set-default Ubuntu-24.04`
makes that the one, or set `KERN_WSL_DISTRO`).

Closing the window or Ctrl+Esc ends KERN (engine, UI and panel). F11: full screen. F12: a screenshot,
`kern-vsurface.png` in the current folder.

## 5. Controls

**Mouse**

| On | Does |
|---|---|
| Touchscreen | Left button = one finger: tap, hold, drag |
| Pad | Press; the higher on the pad, the louder. Drag while held: pressure (aftertouch) |
| Button | Press while held |
| Right click on a pad or button | Latch it held (a dot shows it); right click again lets go. For two-handed gestures: latch SHIFT, COPY, DELETE, a pad |
| Q-Link | Wheel or drag up/down turns it; hovering touches it (the OLED shows the value). With SHIFT, DELETE or KNOBS held, hovering touches nothing: click the knob to touch it (SHIFT + click = back to the saved value, DELETE + click = clear its recorded moves, KNOBS + click = that bank) |
| Jog | Wheel or drag; PUSH in the middle |
| Crossfader | Drag |

**Keyboard** (the legend in the window shows the same)

| Keys | Panel |
|---|---|
| Shift | SHIFT (hold) |
| Space / Backspace | PLAY / STOP (Backspace twice: panic) |
| R / O | REC / STOP ALL |
| Tab | MENU |
| F1 F2 F3 F4 | STEP SEQ, MATRIX, NOTE, CLIP |
| F5 F6 F7 F8 | LAUNCH, MIXER, MASTER, NAVIGATE (SHIFT + F8: XYFX) |
| 1-8 / Ctrl+1-8 | Track select row / assign row (mute, solo, ... by mode) |
| Shift+1-8 | Launch quantize |
| Z, D, C, V, E | UNDO, DELETE, COPY, SELECT, EDIT (hold the modifiers) |
| ; ' / | REC, UNDO, DELETE (hold), also with pad keys on, where R, Z and D are pads |
| T / K | TAP TEMPO / KNOBS |
| L / S | LOAD / SAVE |
| M / N / W / X | MUTE / SOLO / REC ARM / CLIP STOP |
| P | ARP |
| 9 / 0 | ASSIGN A / B |
| - / = | - / + |
| [ ] F A B G H J | Launch column: PAGE, PAGE 2, FILL, SCN A, SCN B, 1/8, 1/16, 1/32 |
| Arrows | Arrows |
| , / . | Jog left / right (repeats while held) |
| Enter | JOG PUSH |
| \` | Pad keys on/off: Q-I, A-K, Z-, play the bottom three pad rows (letters stop being buttons until \` again) |

A key's release lets go of what its press held, and switching to another window lets go of every key, so
SHIFT cannot get stuck.

## 6. Tonight's features on the desktop

| Feature | How |
|---|---|
| PERFORM, MASTER pads | PERFORM tab on the touchscreen; F7 (MASTER) for the master pads |
| Presets | SOUND tab, BROWSE |
| Set list | MENU (Tab), pad 5 = SET LIST; Shift+Tab = NEXT at the launch line; the list is `~/.kern/setlist.txt` |
| Panic | Shift+O: panic that keeps playing (SHIFT + STOP ALL); Backspace twice: full stop and panic |
| SAMPLER | SOUND tab, CHANGE, category SAMPLE, SAMPLER: the browser opens on SAMPLES with the folders of `~/.kern/Samples`. Tap a file to hear it; PICK a folder (or tap a file), then ASSIGN TO TRACK. "KERN Test Keys" gives three zones (C2, C3, C4), "KERN Test Kit" one zone a file, "KERN Test Loops" a loop to slice. UNDO takes an assign back |
| Machine browser | SOUND tab, CHANGE (or Shift+L, SHIFT + LOAD). Tabs FAV, RECENT, ALL, the categories and SEARCH (type "loop", "808", "pad"; SHOW). Tap a machine to take it (one UNDO step; CANCEL goes back to the sound you had), tap the star at a row's end to put a machine or preset in FAV. While the browser is open the pads are the same browser: row 1 FAV, RECENT and the categories, rows 2-8 the machines, SHIFT + pad stars. Stars and RECENT live in `~/.kern/Favourites.txt` |
| LOOP | Select a track, SOUND tab, CHANGE, SAMPLE, LOOP: on a track without a sample it starts with INIT and the factory loop "Beat" (two bars at 120 BPM). The track's trigs start it; a trig on step 1 of each bar keeps it in place. Change the tempo: the loop stays in time and at its pitch (SYNC BEATS; REPITCH speeds it up like a record). Q-Links: SYNC, BEATS, START, LENGTH, SLICES; notes from C3 up jump to slices. The presets TIGHT BREAK, CHOP GATE, ONE BAR, STUTTER show the moves. Your own loop: SAMPLES, tap a file, ASSIGN TO TRACK (one file; a folder is refused). [17](../docs/concept/17-loop.md) explains it |
| GRAIN | As LOOP, machine GRAIN: hold a pad or note; POSITION, SCAN, SPRAY, SIZE, DENSITY shape the cloud. [18](../docs/concept/18-grain.md) |
| RESAMPLE | F7 (MASTER), Shift+F7 opens RESAMPLE's page: its settings on the Q-Links (SOURCE, LENGTH, START); pad 23 (row 3, column 7) takes the master into the selected track, 4 bars from the next bar line, pad 24 drops the take; select a SAMPLER or LOOP track first and it plays the take. The takes are in `~/.kern/Samples/Resample`. The PC's microphone as INPUT only with `KERN_AUDIO_INPUT=1 make run` ([22](../docs/concept/22-resample.md)) |
| INPUT LOOPER | F7 (MASTER): row 4, columns 3-5 (pads 27-29): LOOP IN records the input from the next bar line (PLAY first, or Shift+F7, Q3 START NOW), plays it, then overdubs a layer each press; pad 28 UNDO (Shift: REDO), pad 29 MUTE, Delete + pad 27 CLEAR, Shift + pad 27 EXPORT a cycle into the selected SAMPLER or LOOP track. Q5-Q7 on RESAMPLE's page: LOOP LEN, MONITOR, LOOP LVL. Needs an input: `KERN_AUDIO_INPUT=1 make run` ([31](../docs/concept/31-input-looper.md)) |
| MIDI machine | SOUND tab, CHANGE, the MIDI machine. What a MIDI track sends out of the Force's MIDI port shows in the MIDI OUT box: notes, CCs, program, bend, clock with its tempo. USB MIDI devices are not visible inside WSL |

## 7. Where things are

- Projects, samples, presets, set list, `session.cfg`: `~/.kern/` in WSL. From Windows Explorer:
  `\\wsl.localhost\Ubuntu-24.04\home\<user>\.kern` (drop WAV files into `Samples` there).
  `KERN_DATA=/some/dir make run` uses another folder.
- Logs: in the terminal that ran `make run`.

## 8. When something is wrong

| Symptom | Fix |
|---|---|
| No window at all | `wsl --update`, `wsl --shutdown` in PowerShell, open Ubuntu again; `ls /mnt/wslg` must list files |
| No sound | KERN plays through Windows' default output via WSLg's PulseAudio; check that device. The terminal shows `audio: SDL could not open ...` and `kern-engine: audio null` when no sound server was found (KERN then runs silent); `KERN_AUDIO=null make run` runs silent on purpose |
| "waiting for kern-ui" on the touchscreen | kern-ui did not start or crashed; the terminal shows why. It is restarted on its own |
| Old KERN still running | `sh launch/kern-launch.sh stop` |
| Screen and panel in two windows wanted | `KERN_DESKTOP=windows make run` (the touchscreen window takes Space, Backspace, R, Shift, Tab, K, E and F1-F8 as the panel's window does; F9 there toggles the OLED mirror) |
| Sound timing | WSLg's audio adds latency; timing is measured on the Force only [A48] |

Native Windows (no WSL) is not supported: KERN's processes share POSIX shared memory and are started by a
POSIX shell script. A Windows backend would need its own shared memory and launcher (BACKLOG PL19).

More: [README.md](README.md) (the code), [tools/README.md](tools/README.md) (builds for the desktop and
the Force).
