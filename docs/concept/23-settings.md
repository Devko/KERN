# 23: Settings

Read after [08](08-interaction-model.md) and [ADR-0010](adr/0010-control-grammar.md). On 2026-12-13 the owner
asked for a menu for the network and "all the other settings". MENU's page 3, SETTINGS, has been a greyed
placeholder since the MVP ([08 §4](08-interaction-model.md#4-global-assignments)); this document fills it,
on the panel and on the touchscreen, in the "Instrument panel" look. Paths without a folder are relative to
`kern/`. Work items are SE1-SE9 (§8), BACKLOG §2.1a.

## 1. Where settings are today

| Setting | Where it is changed | Where it is kept | In effect |
|---|---|---|---|
| MIDI CLOCK (INT, SEND, FOLLOW, FOLLOW+SEND) | SHIFT + TAP TEMPO, Q6 | `session.cfg` `clock=` | At once |
| CLICK OUT (MAIN, 3/4, BOTH; LV26) | SHIFT + TAP TEMPO, Q7 | `session.cfg` `click_out=` | At once |
| TEMPO GLIDE (OFF, 1, 2, 4 bars; LV29) | SHIFT + TAP TEMPO, Q8 | `session.cfg` `tempo_glide=` | At once |
| START IN (STEP SEQ, CLIP; LV28) | Nowhere: `Cmd::StartInClip` exists, no control sends it | `session.cfg` `start_clip=` | Next start |
| Audio input on or off (RESAMPLE's INPUT, SM2) | Environment `KERN_AUDIO_INPUT=0` | `kern-launch`'s environment | Next start |
| ALSA period and periods (AU3) | Environment `KERN_ALSA_PERIOD`, `KERN_ALSA_PERIODS` | The same | Next start |
| Theme (Instrument panel, Graphite & Light) | `kern-ui --theme`, `KERN_UI_THEME` | The same | At UI start; the desktop reloads on file change |
| Record settings, click level and sound, count-in | SHIFT + REC, SHIFT + TAP TEMPO | The project | At once |
| Set list position | MENU pad 5 | `session.cfg` `setpos=` | At once |

The first group is the rig's: the same for every project on the card. Those with no control at all
(START IN, input, period, theme) are the ones the owner cannot change from the Force today. The record and
click settings belong to the project and stay on their pages; SETTINGS does not repeat them.

## 2. The network in KERN mode

`spikes/settings-net` read the owner's Force on 2026-12-13 with MPC running, without writing [V:S27]:

- The network is Akai's `connman` 1.42 driving `wpa_supplicant` 2.10 over D-Bus, two system services
  enabled in `multi-user.target`, independent of `acvs` and MPC [V:S27]. They run in KERN mode as well:
  KERN's dev SSH was reached on a boot where MPC never ran [V:S22]. `wlan0` (BCM4345) is up, `eth0` down
  with connman's Wired technology off, Bluetooth soft-blocked [V:S27].
- connman keeps its networks in `/var/lib/connman`, and `/var` is an overlay with its upper directory on
  `/data`: the eMMC [V:S12 "Storage"] [V:S27]. The Force reuses the 4 Wi-Fi networks stored there in
  either mode. MPC most likely joins networks through the same service [A87].
- connman rewrites those files by itself: the connected network's at each connect, the global one during
  the session [V:S27]. That is Akai's service doing what it always does, in MPC mode and KERN mode alike,
  not a KERN write [A88].
- The device has no `connmanctl` or `iw`; `busctl` (systemd 255) answers connman's read-only queries
  `GetServices`, `GetTechnologies`, `GetProperties` in JSON, with each service's `Name`, `State`,
  `Strength` (0-100) and address [V:S27].

**Owner's decision (2026-12-13):** KERN shows the network and never changes it. New networks are joined in
MPC's Wi-Fi settings; KERN mode then reuses them. A join, a forget or a Wi-Fi switch from KERN would make
connman write to the eMMC on KERN's behalf, beside the starter, the one eMMC write the owner allows
([HANDOVER §2](HANDOVER.md#2-the-owners-rules)). So KERN calls only connman's query methods, and nothing
under `/var/lib/connman` is read by KERN either.

## 3. The menu

Seven sections, each one page of up to eight rows, one row per Q-Link. A row is a choice (a value from a
list), a reading (shown, not changed) or an action (push twice). The rows marked *next start* are stored
at once and used the next time KERN starts; the row shows what runs now beside what is stored until then.

| Section | Q | Row | Values | Kind | In effect |
|---|---|---|---|---|---|
| AUDIO | 1 | INPUT | OFF, ON | Choice | Next start (`KERN_AUDIO_INPUT` still wins) |
| | 2 | BUFFER | 128 x 3, 128 x 2, 64 x 3 | Choice | Next start (`KERN_ALSA_PERIOD/PERIODS` still win) |
| | 3 | CLICK OUT | MAIN, 3/4, BOTH | Choice | At once (the same setting as SHIFT + TAP TEMPO Q7) |
| | 6 | RENDER | 1 CORE, AUTO, 2 CORES, 3 CORES (default AUTO) | Choice | Next start (`KERN_RENDER_CORES` still wins; `session.cfg` `render_cores=`; [49](49-render-workers.md)) |
| | 7 | AUDITION | OFF, ON (default ON) | Choice | At once (SN14b, [13 §5](13-presets.md); `session.cfg` `preset_audition=`) |
| | 8 | KEEP INSERT | OFF, ON (default OFF) | Choice | At once (FX7b, [13 §8](13-presets.md#8-inserts); `session.cfg` `keep_inserts=`) |
| MIDI | 1 | MIDI CLOCK | INT, SEND, FOLLOW, FOLLOW+SEND | Choice | At once (SHIFT + TAP TEMPO Q6) |
| | 2 | MIDI IN | OFF, SELECTED, MULTI | Choice | At once ([16 §8](16-midi-machine.md#8-midi-in); `session.cfg` `midi_in=`) |
| | 3 | MIDI THRU | OFF, DIN>USB, USB>DIN, BOTH | Choice | At once (`session.cfg` `midi_thru=`) |
| | 4 | MIDI CH | ALL, 1-16 | Choice | At once (SELECTED listens to one channel; `session.cfg` `midi_chan=`; [36 §5](36-midi-learn.md#5-the-rest-of-midi-in)) |
| | 5 | MIDI LEARN | OFF, ON | Choice | At once; not kept, off at every start ([36](36-midi-learn.md)) |
| | 6 | CLEAR MAP | | Action | Push twice: every learned controller forgotten (the map is `KERN-DATA/MidiMap.txt`, not a setting) |
| | 7 | MIDI DELAY | AUTO, 0 to 40 MS (2 ms steps) | Choice | At once ([39](39-midi-timing.md); `midi_delay=`) |
| | 8 | CLK OFFSET | -20 to +20 MS (1 ms steps) | Choice | At once (`midi_offset=`) |
| SET | 1 | START IN | STEP SEQ, CLIP | Choice | Next start |
| | 2 | TEMPO GLIDE | OFF, 1, 2, 4 BARS | Choice | At once (SHIFT + TAP TEMPO Q8) |
| | 3-8 | EXP SOURCE, EXP FORMAT, EXP STEMS, MIDI FILE, EXPORT, EXP STATE | [35 §6](35-export.md#6-controls) | Choices (not saved), an action, a reading | At once; EXPORT only with the transport stopped |
| SCREEN | 1 | BRIGHTNESS | 10-100 % in steps of 10 | Choice | At once |
| | 2 | THEME | PANEL, GRAPHITE | Choice | At once (kern-ui rebuilds under the new theme) |
| | 3 | SAVER | OFF, ON | Choice | At once (`session.cfg` `saver=`; the idle saver, [46](46-idle-saver.md); default ON) |
| | 4 | SAVER TIME | 1, 2, 5, 10, 20, 30 MIN | Choice | At once (`saver_time=`; default 5 MIN) |
| NETWORK | 1 | STATUS | ONLINE, CONNECTED, CONNECTING, NO NETWORK, WI-FI OFF, - | Reading | Every 2 s |
| | 2 | NETWORK | the network's name | Reading | |
| | 3 | SIGNAL | 0-100 % | Reading | |
| | 4 | ADDRESS | the IPv4 address | Reading | |
| | 5 | DEV SSH | ON :2222, OFF | Reading | |
| | 6 | CLOCK | the time, SYNCED or NOT SYNCED | Reading | |
| CARD | 1 | BUILD | the card's `kern.id` (build id, date) | Reading | |
| | 2 | FREE | free of total on the card | Reading | |
| | 3 | UPDATE | the card update's state, from the MVP thread's design (SE7) | Reading | |
| SYSTEM | 1 | AKAI MPC | push twice: save, stop KERN, start MPC (MENU page 4's action) | Action | At once |
| | 2 | RESET | push twice: every row above back to its default | Action | At once |
| | 3 | RESUME | OFF, NEXT BAR | Choice | At once (`session.cfg` `resume_restart=`; LV32: after an engine restart that cut a running set, play again from the first bar line) |

Notes:

- BUFFER leaves out 64 x 2: M2's soaks found its playback queue too short for a spinning audio thread
  [V:S25] [V:S26] [A04]. The labels carry the measured round trips (9.6, 6.7 and 5.3 ms [V:S23]). The
  default stays 128 x 3 until AU3.
- BRIGHTNESS writes `/sys/class/backlight/mipi-backlight/brightness` (0-255) [V:S27] at start and on each
  change: a file in `sysfs`, so nothing reaches the eMMC. MPC sets its own level when it starts, so the
  two do not meet. The default is 50 %; what the panel shows on a boot where MPC never ran is not known
  [A89].
- DEV SSH is ON when something listens on TCP port 2222 (`/proc/net/tcp`): `kern-devssh` runs only with
  a key on the card (PL9). The row says so; turning it on or off is the card's business, not a setting.
- The clock is the Force's own, set by `systemd-timesyncd` over the network [V:S27]; SYNCED when
  `/run/systemd/timesync/synchronized` exists. Jam and resample file names do not use it.
- SET, not SESSION: four letters fit a pad legend and an OLED header, and the Force prints no SESSION
  button that it could be mistaken for.

## 4. Controls

**Panel** (the STEP control map, `personalities/step/menu.cpp`). MENU opens the menu as before; pad 3 of
row 1, SETTINGS, is no longer greyed.

| Control | On MENU's SETTINGS page |
|---|---|
| Row 1 pads | The menu pages, as on every MENU page (pad 3 lit full) |
| Row 2 pads 1-7 | The sections, AUDIO .. SYSTEM; the open one full, the others dim; NETWORK amber while it is not online |
| Q-Link n | Row n of the open section: a choice steps one value per two detents, as every list-valued Q-Link in KERN does; a reading or an action does nothing |
| Q-Link touch | Shows the row (G9); the screen highlights it |
| Jog | The cursor: the previous / next row. SHIFT + jog: the previous / next section |
| Jog push | On a choice: the next value (round). On an action: arm, then a second push within 3 s does it (as AKAI MPC on page 4 today) |
| OLED n | Row n: the row's name, its value large; *next start* rows show `NEXT` and the running value while they differ; the cursor's OLED inverts its header |
| MENU | Back to the mode before, as on every MENU page |

The Q-Links edit without a cursor, as on every other KERN page: the eight rows are the eight knobs. The
jog and push are for the rows a knob cannot do (actions) and for the player who would rather not reach
for a knob. Nothing in SETTINGS needs SHIFT, DELETE or COPY; with DELETE or COPY held, the page's controls
do nothing (the control review's R3, BACKLOG UI18).

**Touchscreen** (`ui/app/settings.cpp`). MENU's SETTINGS page shows the SETTINGS screen, as pad 5 shows
SET LIST. Left, the seven sections as a ruled column (a tap is that section's pad); right, the open
section's rows as a ruled table: the Q-Link number, the name, the value. A choice shows all its values as
ruled cells, the stored one reversed (a tap takes another, with the command its Q-Link would send); a
reading shows its text; an action is a cell to hold for 0.9 s, as PROJECTS' DELETE, which then does the
panel's two pushes on that row. Rows waiting for the next start say `NEXT START · NOW <value>` in amber
and frame the stored value. The panel's cursor is the screen's highlight; a tap on a row moves it (a
Q-Link touch). The screen acts only while the panel shows the page, so the two never disagree. The strip
mirrors the eight Q-Links as everywhere else: a drag on a choice turns its Q-Link, a tap is the push.

## 5. Storage

The rig's settings stay in `KERN-DATA/session.cfg`, where CLICK OUT and its neighbours already are. New
keys: `audio_input=`, `buffer=`, `brightness=`, `theme=`. Unknown keys are ignored and missing ones take
their defaults, so a card from before this change reads as before. The engine owns the values: a change
is a command (`Cmd::Setting`, or the existing command for the four settings that had one), the engine
publishes the value, and the storage thread writes `session.cfg` when it changes, as it does for CLICK
OUT. RESET sends each row's default.

At start, `kern-engine` reads `session.cfg` before it opens the audio device, so INPUT and BUFFER apply
there; the environment variables still win, for development. kern-ui follows THEME from the engine's view
(the reload path the desktop already uses for theme files): `default.theme` or `graphite.theme` from the
folder its theme came from, which on the card is `share/theme/` (`make dist` copies both); `--theme` or
`KERN_UI_THEME` still win.

The readings (NETWORK, CARD) are gathered by the storage thread every 2 s at ordinary priority: the
address from `getifaddrs`, the link from `/proc/net/wireless`, the network's name and state from one
`busctl --json=short ... GetServices` (a process started every 2 s only while MENU shows SETTINGS),
the card's space from `statvfs`, `kern.id` once. They reach the view through a sequence-locked box, so
the audio thread never waits for them.

## 5a. PADS: the velocity curve and PAD TEST

The owner finds the pads' sensitivity uncontrollable (workflow review WM9). What the pads send from soft
to hard has never been logged in KERN mode [A75], and that waited for an SSH run (AU14). The eighth
section, PADS (row 2 pad 8), measures it on the Force itself and sets the curve in the same place:

| Q | Row | Values | Kind |
|---|---|---|---|
| 1 | CURVE | SOFT+, SOFT, LINEAR, HARD, HARD+ | Choice, at once |
| 2 | MIN VEL | 1, 16, 32, 48, 64 | Choice, at once |
| 3 | LAST HIT | the strike's velocity > what it plays at | Reading |
| 4 | RANGE | softest-hardest strike of the last 16 hits | Reading |
| 5 | AT 127 | how many of the last 16 hits came in at 127 | Reading |
| 6 | PRESSURE | the last hit's first pressure value, its highest, and the delay to the first | Reading |
| 7 | CLEAR | push once: forget the hits | Action |

- While PADS is open, pad rows 3-8 are test pads. A hit is logged (the strike as the surface sent it,
  before the curve) and plays the selected track's note at the curved velocity, so the curve can be
  heard; while REC records it is only logged. Each test pad stays lit by its last strike, amber at 127,
  so a pad that reads weaker than its neighbours shows. The screen draws the curve with the last 16 hits
  on it and lists the last eight.
- CURVE is an exponent on the strike (0.5, 0.7, 1, 1.5, 2.2); MIN VEL maps the strike's 1..127 onto
  MIN..127. Every curve keeps 127 at 127: if firm hits all arrive at 127 [A75], no curve spreads them,
  and the dynamics stay in pressure and in NOTE's drum layout (LV31). LINEAR at MIN 1 is the strike as
  sent, as before. A fixed velocity (NOTE held, Q4) is not curved.
- The curve is applied by the control map (`settings::pad_curve`, `StepMap::pad_velocity`) to every
  played pad: NOTE's keys, the STEP keys, a step's note key. Stored in `session.cfg` as `pad_curve=` and
  `pad_floor=`; RESET puts both back.
- Two minutes of hits on PAD TEST answer AU14 without SSH: RANGE and AT 127 say whether the strike
  spreads at all, PRESSURE how soon and how far pressure follows.

## 6. What SETTINGS never does

- It calls no connman method that changes state (`Connect`, `Disconnect`, `Remove`, `SetProperty`,
  `Scan`), and does not touch `wpa_supplicant`, `rfkill` or any file under `/var` or `/data`.
- It changes nothing of Akai's: no unit, no configuration file, no time zone, no host name.
- The only file it writes outside the card is the backlight's `sysfs` attribute.

## 7. Card updates

The card updater is built ([54](54-online-update.md), SE7, SE10; the earlier `KERN.next/` / `KERN.prev/` plan
did not land). A release is staged as `KERN.new/` on the card and swapped in at a restart the player asked
for; the old build stays as `KERN.old-<id>`, and a build that does not confirm within 30 s is swapped back at
the next start. SETTINGS rows:

- CARD, rows 3-7, all push-twice: CHECK (ask the update server), DOWNLOAD (fetch, verify KERN's release
  signature, stage), INSTALL (save, restart on the staged build; transport stopped), PREVIOUS (restart on the
  build it replaced; transport stopped) and FROM STICK (a release in `KERN-DATA/Update` or a USB stick's
  `KERN-UPDATE` folder, no network). The CARD summary line shows the state while a build is AVAILABLE or STAGED.
- SYSTEM > UPDATES: STABLE (default; only promoted releases) or DEV (every build).

The file work runs in `kern-update` off the audio thread (`Storage::upd_poll` starts it); the engine only
decides whether a request is allowed (`Engine::update_command`). Wi-Fi is not touched: it stays status-only
([§2](#2-the-network-in-kern-mode)), joined in MPC. DISCARD as a row is open (54 UP5).

## 8. Work

| # | Work | Owner | State |
|---|---|---|---|
| SE1 | The settings table (`core/settings.hpp`): sections, rows, values, defaults, kinds | *settings* | Done |
| SE2 | `session.cfg` keys, `Cmd::Setting`, the engine's values in the view, INPUT and BUFFER at start | *settings* | Done |
| SE3 | NETWORK and CARD readings on the storage thread (`platform/posix/sysinfo.cpp`) | *settings* | Done |
| SE4 | MENU's SETTINGS page on the panel: pads, Q-Links, jog, OLEDs | *settings* | Done |
| SE5 | The SETTINGS screen | *settings* | Done |
| SE6 | BRIGHTNESS on the Force and its boot default [A89]; the readings in KERN mode | *settings* | Owner: device run |
| SE7 | The update rows (CHECK, DOWNLOAD, INSTALL, PREVIOUS, FROM STICK, UPDATES) | *settings* | Done, see [54](54-online-update.md); needs one run on the Force |
| SE8 | PADS: velocity curve, MIN VEL and PAD TEST (§5a, WM9) [A75] | *pads* | Done; the owner's hits settle AU14 |
| SE9 | Wi-Fi join, forget and on/off from KERN | | No: the owner's decision of 2026-12-13 (§2) |
