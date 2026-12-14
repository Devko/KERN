# 38: USB and connections

Read after [01 §8](01-target-platform.md#8-storage). On 2026-12-14 the owner asked what KERN does with each of
the Force's rear connections and for the missing ones to be built: USB storage (BACKLOG SM16), USB audio interfaces
(SM15), USB to a computer (SM17) and CV / Gate out (SM23), in that order. This document is the design of all four
and the list of what only the Force can settle. Nothing here ran on the Force: every statement about the device is
an assumption (A113-A119) with a read-only probe, [`spikes/usb/usb-probe.sh`](../../spikes/usb/README.md). Rules
that bind all four: userspace only, no kernel or driver change, no Akai content, no eMMC write
([CLAUDE.md](../../CLAUDE.md)). Paths without a folder are relative to `kern/`.

## 1. The rear panel and where each connection stands

The Force's quick guide lists these on the rear panel [V:S40]: DC power input and switch, **Link** (an Ethernet port
for Ableton Link), **USB-B** (to a computer), **USB-A** ports (for flash drives; how many is not said), inputs 1/2
(combo XLR / TRS, gain, line / instrument, +48 V), 1/4" TRS outputs (how many is not said), **MIDI Out, In and Thru**
(1/8" jacks, one 5-pin adapter each), **CV / Gate Out** (1/8" TS jacks, how many is not said) and a Kensington slot.
It lists no footswitch jack. A retailer's list agrees about the CV / Gate outputs [V:S35]. The counts and the
printed labels are what a **photo of the rear panel** settles: a picture of the back of the unit with the jacks and
their print readable, taken straight on, so that the USB-A ports, the CV / Gate jacks and the outputs can be counted
and any jack the guide leaves out shows up (SM18).

| Connection | KERN today | After this step | Rows |
|---|---|---|---|
| USB-A: storage | nothing | a stick or drive mounts read-only under Samples/USB; a tested copy-out primitive | SM16, §2 |
| USB-A: audio interface | nothing | `KERN_ALSA_CARD=usb` makes an interface the only audio device (S32_LE, S24_3LE or S16_LE, 4 or 2 channels) | SM15, §3 |
| USB-A: MIDI devices | out and in, rescanned every 2 s ([16](16-midi-machine.md)) | unchanged | SM8, SM14 |
| USB-B: computer | nothing | the gadget's MIDI card, if the Force's own setup leaves one, joins the MIDI slots; a probe settles whether it does | SM17, §4 |
| CV / Gate out | nothing | assumptions and a probe; no code | SM23, §5 |
| Link (Ethernet) | Wi-Fi status only ([23](23-settings.md)); card updates go over KERN's network | nothing new | SM18 |

## 2. USB storage (SM16)

**What is built.** `platform/posix/usb_volumes.hpp` (class `UsbVolumes`), run by `platform/force/usb_storage.cpp` on
a thread of its own, started and stopped from `engine/main.cpp`. Every 2 s it reads sysfs and mounts, read-only, every
partition of a USB mass-storage disk it may use, at `<KERN-DATA>/Samples/USB/<name>`. The sample browser, SAMPLER
and LOOP assignment, project samples and the audition already read below Samples/, so a stick needs no screen of its
own: SAMPLES > USB > the stick's name > its folders. `<name>` is the disk's model with unsafe characters made `_`, and
`-<n>` after it when the stick has several partitions or two equal sticks are in. A stick pulled out is detached
lazily (`MNT_DETACH`) and its folder removed; a sample already loaded stays in RAM. A crash of kern-engine with a stick in
leaves its mount on the card until the next start, which sweeps Samples/USB first (A114 covers the pull-out, not this). Nothing is mounted at start
that was not asked for, and `release_all()` at exit and at start unmounts whatever is left below Samples/USB, because
the starter cannot unmount the KERN card with a mount on it.

**What it will never mount** (the code, tested in `tests/test_platform_usb.cpp`):

| Not mounted | How it is known |
|---|---|
| The KERN card | its reader's USB id 09e8:703b [V:S12 "USB"]; and the source device of the mount that holds the data folder |
| Anything not on USB (eMMC, the internal 16 GB card) | the sysfs path of the disk does not run through a USB host controller |
| A device already mounted | `/proc/self/mountinfo` names it as a source: Akai's `/media/...`, an earlier run |
| An unknown file system, an empty reader | the first sectors are not exFAT, FAT, NTFS or ext2/3/4; size 0 |
| A device named in `KERN_USB_EXCLUDE` (`vid:pid ...`) | the owner's escape hatch |

Mount options: `ro,noexec,nosuid,nodev,noatime`, exFAT / FAT / NTFS (`ntfs3`) / ext4 (`noload`, so a dirty journal
is not replayed) through the kernel's own drivers, which the Force's kernel has [V:S12 "Kernel config"]. No fsck, no
format, no `blkid`. `KERN_USB_STORAGE=0` turns the whole thing off; on a PC `KERN_USB_SIM=<folder>` shows that
folder as Samples/USB/SIM in the simulator.

**Writing.** `export_file(volume, src, rel)` (platform.hpp `usb_storage_export`) remounts the volume read-write, copies
`src` to `<volume>/KERN/<rel>` through a `.part` name, fsyncs it and the folder, renames, and remounts read-only, also
after a failure. `rel` may not be absolute, empty, contain `..` or an empty part: nothing is ever written outside
`<volume>/KERN/`. The stick is untrusted (ext and NTFS keep symlinks, and KERN runs as root), so every component below the
volume is opened with `openat` and `O_NOFOLLOW`, the file is made new (`O_EXCL`) under a `.part` name and renamed in the
directory descriptor already held: a symlink planted at `KERN`, below it, at the file name or at the temp name is refused
or replaced, never followed (`test_export_symlinks`). It is the primitive for the export rows (UC1, UC2); no command or screen calls it yet.

**Open (BACKLOG).**

| Id | What | Note |
|---|---|---|
| UC1 | EXPORT TO USB: a jam, a project, a RESAMPLE take, an input-looper loop copied to the stick (command, a button in the file sheet, a toast with progress) | needs a `Cmd` and a view field; the primitive is done |
| UC2 | JAM REC straight to the stick (a JAM TARGET setting CARD / USB) | a stick's write speed is unmeasured (A113); a 24-bit stereo jam is 0.95 GB an hour; the safe shape is record to the card, copy at stop (UC1) |
| UC3 | A project that uses USB samples keeps working without the stick | today a missing path raises the "missing sample" toast on load; an IMPORT button copies the file to Samples/Imported/ first |
| UC4 | Show the stick on screen: a USB chip in the header and the safe-to-remove state | a view field |
| UC5 | The drive bay's SSD (a USB-SATA bridge, `152d:0578` [V:S12 "USB"]) is a USB disk too and mounts the same way; a 1 TB NTFS volume is a long browse: folder listing is capped at `kSampleListMax` | check on the Force |

## 3. USB audio interfaces (SM15)

**What the kernel offers.** The Force's kernel has `SND_USB_AUDIO` built in, without the MIDI 2 option and without
the vendor-specific drivers [V:S12 "Kernel config"], so a class-compliant interface should become an ALSA card with a
`usbid`. The surface MCU is such a card already (card "Force", MIDI and audio-control interfaces, no PCM). That an
interface works with MPC not running is A115.

**What is built** (`platform/force/audio_alsa.cpp`, `platform/posix/alsa_cards.hpp`, `tests/test_audio_alsa_usb.cpp`):
`KERN_ALSA_CARD=usb` picks the first USB card that offers a playback stream at 44.1 kHz and is not the panel
(`alsa_list_cards`, reading `/proc/asound/cardN/usbid` and `stream0..3`); `KERN_ALSA_CARD=<id>` names one. For any card
but ADA2 the open tries S32_LE, then S24_3LE, then S16_LE, each with 4 channels and then 2, and the engine renders
what it is granted (the engine already copes with 2: CLICK OUT 3/4 plays on MAIN). The converters are plain
round-to-nearest with the clip and NaN rules of the S32 one. **ADA2's path is unchanged**: S32_LE, the channels asked
for, and a refusal is a failure (the test checks one `HW_PARAMS` call). The period, periods and the 64-frame engine
block stay as they are; the interface is opened non-blocking with raw ioctls like ADA2, so the engine needs no
`libasound`. The capture side is not touched: inputs 1/2 stay ADA2's and an interface's inputs are not used (UC9).

**How to use it today.** Set `KERN_ALSA_CARD=usb` in the environment of `kern-launch` (the card's `kern.env` if the
launch script reads one; otherwise by hand over SSH). Outputs 1/2 of the Force then fall silent: the interface is
the only device. There is no setting for it, by design: a card choice that survives a power cycle and picks a device
that may not be plugged in is a way to start KERN with no sound. A missing card at start leaves the engine running
silent ([02 §11](02-architecture.md#11-failure-handling)); a card that goes away is retried every second (AU-6), so a
plugged-back interface returns.

**Not built, and why.**

| Id | What | Why it waits |
|---|---|---|
| UC6 | A cue pair on the interface beside ADA2 (LV22, AU9) | two sound cards with separate clocks: the interface's stream drifts against ADA2's, so it needs a ring buffer and a drift-tracking resampler (a few ppm, on the audio thread); worth building only after A116 says the interface runs steadily at all |
| UC7 | More than 4 outputs (a multitrack out, a stem out) | the engine has one stereo master and the group buses; a multitrack render is SM26's |
| UC8 | A device list and a choice on SETTINGS | only once A115 is settled: no value in a picker for something that may not work |
| UC9 | The interface's inputs as inputs 1/2 or as a mixer channel (SM3) | capture is S32_LE x 2 on ADA2; the same walk-down as playback, with the same drift question when the output is ADA2's |

## 4. USB to a computer (SM17)

Two things were asked for: KERN as a MIDI device to a DAW, and the card's files from the computer.

**MIDI to a DAW.** On Linux that is the USB gadget MIDI function (`f_midi`), which turns the device port into a
class-compliant MIDI device and appears on the Force as an ALSA card with rawmidi nodes, exactly like a keyboard on a host
port, except that its card has no `usbid` and its parent device is the gadget. What the Force's own USB setup
leaves in place in KERN mode is unknown, and KERN does not look at how it is set up (that is the kernel's and
Akai's USB configuration, out of bounds for research, [CLAUDE.md](../../CLAUDE.md)); with nothing on USB-B the probe
saw only the OTG controller's host side [V:S12 "USB"]. KERN only asks the question it needs: is there a MIDI card. So:

- KERN **creates and changes no gadget**. Defining one would take over the controller from Akai's own setup, which is
  beyond the rules above. KERN only uses a MIDI card that is already there.
- `platform/posix/midi_card_kind.hpp` classifies a card as USB (has `usbid`), **Computer** (no `usbid`, its sysfs device
  path runs through `/gadget`, or its id contains `KERN_MIDI_COMPUTER_CARD`) or Other. `RawmidiOut` now opens USB and
  Computer cards and still never the panel's or a built-in one; a Computer card takes one of the four MIDI slots, so the
  MIDI machine's PORT USB reaches the DAW and MIDI THRU / MIDI IN see it like any USB device. The rule that the path
  contains `/gadget` is itself A117, to be read off the probe.

The probe lists the sound cards and the realpath of each card's device, with the computer cable plugged in, in both
modes; it does not read the kernel's configuration, the gadget set-up or the controller. If the answer is "no MIDI function in KERN mode", SM17's first half
is closed as **No** unless the owner decides that KERN may set up a gadget (the owner's call, not this thread's).

**Files from the computer.** Exporting the KERN card as a mass-storage gadget would give a PC a block device that
KERN has mounted read-write: a corrupted exFAT volume. Not done. What exists: KERN's network (the card-update path,
SSH on port 2222 in KERN mode, A55) reaches the card's files while KERN runs, and the owner's own tooling already
copies cards that way. A drag-and-drop from a PC is that path plus a front end (UC10). Link's Ethernet port is `eth0`
(down with no cable, in MPC mode [V:S27]); whether a cable there brings KERN's network up as Wi-Fi does is A120.

## 5. CV / Gate out (SM23)

The panel has CV / Gate Out jacks [V:S40] [V:S35]. How they are driven is the whole question, and no probe has looked.
Three shapes are possible; each has a different answer:

| Driven by | What KERN would do | Allowed? |
|---|---|---|
| A DAC or GPIO the SoC reaches through `spidev`, `i2c-dev`, `gpiochip` or a PWM node | open the node, write the pitch and gate from the engine's note stream on a thread of its own | yes: userspace, no driver change, if the nodes exist and are not held by MPC alone |
| The same, but only a kernel driver Akai wrote (no node for userspace) | nothing | no: it would mean a driver change |
| The surface MCU, by a message on its MIDI ports | a pitch and a gate as messages | only if the message is in the surface protocol KERN already speaks ([01 §5](01-target-platform.md#5-surface-usb-midi)); never if it sits behind the MCU authentication, which CLAUDE.md puts out of scope |

The probe's last section lists only the device nodes that exist (`/dev/spidev*`, `/dev/i2c-*`, `/dev/gpiochip*`,
`/dev/iio*`) and which program holds which of them open while MPC runs: names of files, nothing about drivers, the device
tree or MPC's own contents. That list answers the row (A118). A pure software design is ready in outline
and waits on it: `engine/cv.{hpp,cpp}` would map a track's notes to a pitch value (1 V per octave, 0 V = C0 by default)
and a gate level, with glide and a per-jack range and offset (A119), on the storage-priority thread, never the audio
thread. No file is added now: code for a device nobody has seen would only be guessed at.

## 6. Assumptions

| Id | Settles | By |
|---|---|---|
| A113 | KERN, as root, mounts a plugged-in stick read-only and it reads at card-like speed; writes are unmeasured | probe, then a stick run (UC2) |
| A114 | A stick pulled while mounted with files open is cleaned up by the lazy unmount without a stall in audio or on the card | a pull test |
| A115 | A USB interface shows up as an ALSA card with a playback stream at 44.1 kHz, with MPC not running | probe |
| A116 | That interface plays 64 x 3 or 128 x 3 periods for ten minutes with no xruns beside the surface traffic | `KERN_ALSA_CARD=usb` run |
| A117 | The device port offers a MIDI gadget card in KERN mode whose device path runs through `/gadget` | probe with the cable plugged in |
| A118 | The CV / Gate jacks are driven through a device node userspace can open | probe |
| A119 | The jacks' number, range and sense (V/oct, gate level) | the panel photo, then a meter |
| A120 | A cable on Link's port brings `eth0` up with an address, and SSH on port 2222 answers on it in KERN mode as on Wi-Fi | a run with a cable in |

## 7. The probe

[`spikes/usb/usb-probe.sh`](../../spikes/usb/README.md) is read-only (it writes no file, mounts nothing, opens no PCM
or rawmidi device). Run it four ways: MPC running and KERN mode, each with a stick, a USB interface and a USB keyboard
on the host ports, and each again with the computer on USB-B. Its sections map to A113 (who, block devices), A115
and A116 (sound cards), A117 (the gadget card, in the sound-card section) and A118 (CV / Gate nodes). It reads no
kernel configuration, no gadget or controller set-up, no device tree and no driver names (the owner's rule for research
on the kernel and drivers); an earlier draft did, and the owner may allow more if a question needs it. The output is redacted for
serials, addresses and the hostname before it is stored under `docs/concept/probe/`.
