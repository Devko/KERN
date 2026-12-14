# 01: Target platform: the Akai Force

What KERN runs on, what it talks to, and what is not yet known. Device facts come from the read-only M0 probe of
the owner's Force on MPC OS 3.10.1 (S12), from an earlier survey of the same unit on firmware 3.9.0 with
MockbaMod 4.51 (S1, S2) where the probe did not look, and from third-party reverse engineering of the surface
MCU (S4, S10).

## 1. Summary

| Area | Fact | Tag |
|---|---|---|
| SoC | Rockchip RK3288 (device tree `rockchip,rk3288-c`), 4 cores, ARMv7 with `neon vfpv3 vfpv4 idiva idivt lpae`, CPU part 0xc0d r0p1, 126 MHz to 1.8 GHz, governor `performance` | [V:S12 "Identity", "CPU"] |
| Cores | 4 online; Akai's kernel command line isolates cores 2 and 3 (`isolcpus=2-3`), which is why `nproc` reports 2 | [V:S12 "CPU", "Kernel config"] |
| RAM | 2016 MB, no swap; 1.2 GB available with MPC running, which locks 686 MB; 1.86 GB available with MPC stopped | [V:S12 "Memory", "Threads and IRQs"], [V:S13] |
| Thermals | 31 C two minutes after boot; one trip point per zone, critical at 113 C | [V:S12 "Thermal"] |
| OS | MPC OS 3.10.1 (build 20261106132031) on az0x 5.0.18 (Yocto scarthgap): systemd 255, BusyBox 1.36.1, glibc 2.39, libstdc++ `GLIBCXX_3.4.32` (GCC 13), libasound 2, freetype; no bash, Python, rsync, curl, gdb, strace or `aplay` | [V:S12 "Identity", "Libraries", "Services"] |
| Kernel | `6.18.44-az01 SMP PREEMPT_RT`, HZ 1000, high-resolution timers; no RT group scheduling, no cpusets; security modules `capability` and `loadpin` only | [V:S12 "Kernel config", "RT scheduling", "Starter hook points"] |
| Audio | ALSA only. Card "ADA2": the on-board codec on the SoC's I2S, one PCM, 4 channels out and 2 in, S32_LE, 44.1 kHz only; MPC uses 128-frame periods. Card "Force": the surface MCU, MIDI only | [V:S12 "ALSA", "USB"], [V:S13] |
| Surface | STM32 MCU on USB `09e8:0040` at full speed, behind the internal hub `09e8:5040`; rawmidi `hw:0,0,0` Public, `hw:0,0,1` Private, `hw:0,0,2` MIDI Port | [V:S12 "ALSA", "USB"] |
| Display | DRM `card0`, one connector `DSI-1`, 800x1280 at 60 Hz; device tree `inmusic,panel-rotation` = 270; MPC draws 1280x800 with the CPU and has the RGA 2D unit rotate it into an 800x1280 buffer; no plane rotation, no compositor | [V:S12 "Identity", "DRM and display"], [V:S13] |
| GPU | Mali-T760, kernel driver `panfrost`, render node `renderD128`; Mesa 24.0.7 with `panfrost_dri.so` in the rootfs, unused by MPC | [V:S1 "Display ownership"; V:S12 "GPU userspace"] |
| Touch | `ILI2117 Touchscreen` on `event0`, multitouch protocol B (other units may have an ILI2116); power button on `gpio-keys`, `event1` | [V:S12 "Input"; V:S2 02:560] |
| Storage | `/` ext4 read-only on eMMC `mmcblk0p6`, no device-mapper, 17 MB free; `/data` ext4 on `mmcblk0p8` holds the upper directories of the `/etc` and `/var` overlays; internal 16 GB card `mmcblk1p1`; the SD slot is a USB card reader, the drive bay a USB-SATA bridge; Akai's `edisksd`, started by MPC, mounts removable drives `noexec` at `/media/<label>` | [V:S12 "Storage", "Starter hook points", "USB"] |

## 2. CPU and kernel

- Four cores reporting CPU part 0xc0d, variant 0, revision 1. 0xc0d is ARM's id for the Cortex-A12, a core
  ARM renamed Cortex-A17 in 2014, which is what Rockchip calls the RK3288's cores (general knowledge, not
  from S12). 14 frequency steps from 126 MHz to 1.8 GHz; governors `ondemand` and `performance`; Akai's firmware
  already sets `performance`, and all four cores sat at 1.8 GHz [V:S12 "CPU"]. sysfs shows the cache levels
  but not their sizes; 32 KiB L1D per core and 1 MB shared L2 are Rockchip's figures.
- NEON (128-bit, 4 x float32) and VFPv4 (FMA) [V:S12 "CPU"]. NEON on ARMv7 does not implement IEEE
  denormals; VFP code needs flush-to-zero set in FPSCR to avoid denormal stalls
  ([04 §5](04-performance.md#5-neon-strategy)).
- **PREEMPT_RT** is in the stock kernel, with HZ 1000, `NO_HZ_IDLE` and high-resolution timers
  [V:S12 "Kernel config"]: interrupt handlers run as threads with priorities, and spinlocks sleep. This is what
  makes a 1.45 ms block plausible without kernel changes. KERN changes nothing in the kernel; everything in
  [02 §4](02-architecture.md#4-real-time-plan-without-kernel-changes) is a runtime setting.
- **Cores 2 and 3 are isolated** by Akai's kernel command line (`isolcpus=2-3`): the scheduler places no task
  there unless the task is pinned. MPC pins its `AudioWorker2`, `AudioWorker3` and `Audio Processing` threads
  there [V:S12 "Kernel config", "Threads and IRQs"]. S1's `nproc` of 2 comes from this: `nproc` counts the cores
  a process may run on.
- RT limits: `sched_rt_runtime_us` 950000 of 1000000; no RT group scheduling and no cpusets; cgroup v2 with the
  `cpu` controller only [V:S12 "Kernel config", "RT scheduling"]. MPC runs as root under `acvs`
  (`LimitRTPRIO=0`) and still runs its audio threads SCHED_RR 20 and its MIDI threads RR 10
  [V:S12 "Threads and IRQs", "Services"].
- IRQ threads run SCHED_FIFO 50 (the USB OTG controller's at 60). The EHCI controller behind which the surface,
  the card reader and the drive bay sit has IRQ 55 on core 2; the DMA controller at `ffb20000`, presumably the
  I2S DMA, has IRQs 41 and 42 on core 3 [V:S12 "Threads and IRQs"; A30].
- Security modules: `capability` and `loadpin` (enforcing, trusting dm-verity devices); no IMA, EVM,
  AppArmor or SELinux; module signing off [V:S12 "Kernel config", "Starter hook points"]. LoadPin restricts where
  kernel modules and firmware load from. KERN loads no kernel modules; nothing restricts running programs
  beyond mount flags.

### Services and network

- `acvs.service` starts `/usr/bin/az01-launch-MPC` with `Restart=always` after 100 ms, as root, and pulls in
  `az01-script-runner.service` [V:S12 "Services"].
- Running alongside MPC: `edisksd` (activated by MPC over D-Bus), `az01-network-midi`, `az01-power-button`
  (emergency shutdown), `az01-script-runner`, `az01-unsupported-device-daemon`, `az01-usbsata-fixer`,
  `az0x-webserver`, `connman`, `systemd-networkd`, `sshd` [V:S12 "Services"].
- MPC sends crash reports to a hosted crash-reporting service (`crashpad_handler`) [V:S12 "Services"].

## 3. Memory

2016 MB (2065132 kB), no swap, a 32-bit kernel with 1.3 GB of high memory. With MPC running, 1.2 GB is
available and 686 MB is locked, all of it MPC's [V:S12 "Memory", "Threads and IRQs"]. With MPC stopped, 1856 MB
is available and 52 kB locked [V:S13]. KERN's budget:

| Use | Budget | Note |
|---|---|---|
| `kern-engine`, locked | 128-256 MB + sample memory | Code, pools, voice state, delay lines, command rings |
| Sample memory, locked | up to 768 MB | Preloaded kits and loops; LOOP streams longer material from the card |
| `kern-ui`, not locked | 100-150 MB | GPU buffers, glyph atlases, textures |
| Left for the OS | at least 400 MB | Page cache for streaming, systemd, sshd |

These are design budgets. At their upper ends they total about 1.57 GB of the 1.86 GB available.

## 4. Audio (ALSA)

- No audio server runs; MPC opens ALSA directly [V:S1 "Audio"]. With MPC not running, KERN is the only
  ALSA client.
- **Card "ADA2" is the analog I/O.** It is an ASoC card on the SoC (no `usbid`; PCM
  `inmusic,ada2-audio-codec-0`; the kernel carries Rockchip's I2S driver and two inMusic machine drivers), with
  one PCM device: 4 playback channels, 2 capture channels [V:S12 "ALSA", "Kernel config"]. Card "Force" is the
  surface MCU, with audio-control and MIDI-streaming interfaces and no PCM [V:S12 "USB"]. KERN finds devices by
  ALSA card id, never by number.
- **MPC's settings**, read while it ran: read/write interleaved access (not mmap), S32_LE, 44100 Hz, period
  128 frames, buffer 256 frames for capture (2 periods) and 384 for playback (3 periods), `avail_min` 128
  [V:S12 "ALSA"].
- **What ADA2 accepts**, read with MPC stopped [V:S13]: 44100 Hz only (every common rate from 8 to 192 kHz was
  tried); S16_LE, S24_LE and S32_LE; mmap or read/write interleaved access; 2-4 playback and 2 capture channels;
  periods of 1 to 65536 frames. The card has no ALSA mixer controls. Its codec driver (`jp07-codec`, compatible
  `inmusic,ada2-audio-codec`) depends only on GPIOs, and the DAI format is I2S with the codec providing the
  clocks. Which periods it sustains under load is open [A04].
- The ALSA high-resolution timer is built in (`SND_HRTIMER`) [V:S12 "Kernel config", "ALSA"].
- **Gating risk (R1).** A single third-party source says MPC authenticates with the surface MCU before analog
  audio is enabled [S4, summary only]. The handshake itself is out of scope. What matters is whether ALSA
  playback works with MPC stopped and on a boot where MPC never ran (A01). M0b tested the first half with
  `spikes/tone`, a static player, since the device has no `aplay` [V:S12 "Libraries"]: with MPC stopped, a
  4-channel stream ran in real time without xruns, the codec powered up from standby for it, and the inputs
  delivered analog noise. A second run was audible at the outputs: the owner heard it [V:S13]. On boots where MPC
  never ran, a warm reboot and two from power off, KERN played and the owner heard it [V:S21], [V:S22]: R1 is retired.
- ADA2 sits on I2S, not USB, so its latency floor is the ALSA buffer plus the converters, measured at 0.92-0.95 ms for the round
  trip [V:S23].

## 5. Surface (USB MIDI)

The pads, buttons, Q-Links, OLEDs and LEDs belong to an STM32F401 microcontroller that appears as a
class-compliant USB-MIDI device, vendor 0x09E8 (inMusic), product 0x0040 [V:S4; V:S12 "USB"]. It runs at full
speed behind the Force's internal high-speed hub (`09e8:5040`), which also carries the SD card reader and the
drive bay's USB-SATA bridge, all on one EHCI controller [V:S12 "USB"]. ALSA exposes it as card 0's rawmidi
device and as sequencer client 16 with three ports [V:S12 "ALSA"]:

| Port | Carries with MPC stopped [V:S18] | What MPC 3.10.1 does with it [V:S12 "ALSA"] |
|---|---|---|
| 0 Public | All input: pads on channel 10; buttons, Q-Links, jog wheel and crossfader on channel 1. Takes pad colours, button LEDs and OLED bitmaps | Writes (8.6 KB in the first two minutes); does not read |
| 1 Private | Input: only PLAY, STOP and REC, as notes, beside their CCs on Public. Takes the same output as Public, but only after an identity request or earlier Public output: LEDs sent there before either stayed dark (twice), while Public lit them at once; which one unlocks it was not separated. KERN sends all output on Public | Writes (2.1 KB) and reads (556 bytes), through rawmidi |
| 2 MIDI Port | The rear DIN MIDI in/out; nothing arrived during the runs | Reads and writes through the sequencer (MPC's client 129) |

S4 had the pads on Public and everything else on Private; with MPC stopped nearly everything arrives on Public
[V:S18], although MPC reads no Public input [V:S12 "ALSA"]. How MPC gets its input (perhaps it redirects the
MCU's events: S4 reads `62 00 01 02` as "set MIDI port to send events to?") does not matter to KERN, which
reads all three ports. Under MockbaMod, MidiLoop intercepted the Private port and MPC read it through its own
clients 133 and 134 [V:S1 "MIDI topology"]; on stock 3.10.1 MPC opens the port itself. KERN opens the ports
itself too (rawmidi, not the sequencer, for the lowest latency).

**Protocol.** Measured on the owner's Force with MPC stopped (M1, `spikes/surface`, S18) where tagged
`[V:S18]`; the output rows add the owner's observations. Where S4 and S10 disagreed, the measurement mostly
agrees with S10. Inputs are Note On 7F on press and Note Off (or Note On 00) on release unless stated.

| Function | Message | Status |
|---|---|---|
| Pad colour, one pad | `F0 47 00 40 65 00 04 <pad> <r> <g> <b> F7`, 7-bit colour; lights pads one by one on Public and on Private. Pad 0 is the top-left pad, so pad = row x 8 + column, row 0 at the top (the same order as the notes) | [V:S4; V:S3 env.sh `set_pad`; V:S18] |
| Pad colours, many at once | The same `65` message with several `<pad> <r> <g> <b>` entries: `F0 47 00 40 65 02 00 (<pad> <r> <g> <b>) x 64 F7` (264 bytes) set all 64 pads. S4's `64` message lit nothing in five forms: `64 01 40 <192 bytes RGB>` on Public and Private, with device byte 7F (as S10 writes it), with a start byte, with start and count, and with `<pad> <r> <g> <b>` entries | [V:S18] |
| "Clear pads" | `F0 47 00 40 62 00 01 02 F7`: MockbaMod uses it as a clear; S4 reads it as "set MIDI port to send events to?". Pad input still arrived on Public after it | [V:S3 env.sh `clear_pads`; V:S18]; its meaning is not needed: KERN clears with the `65` repaint |
| Pad press | Public, channel 10, notes 0x36-0x75: 0x36 top left, left to right, then row by row (0x75 bottom right). Velocity 1-127; firm hits give 127 | [V:S18] |
| Pad pressure | Polyphonic aftertouch on the pad's note, channel 10, while held: sent on change, at most every 10 ms, 0-127, then 0 before the Note Off. None was seen inside MPC [V:S7 DrumForce/docs/PROBE.md:161] | [V:S18] |
| Mode and edit buttons | Channel 1: NAVIGATE 0x00, KNOBS 0x01, MENU 0x02, MATRIX 0x03, NOTE 0x04, MASTER 0x05, CLIP 0x09, MIXER 0x0B, STEP SEQ 0x75, ARP 0x76, UNDO 0x43, DELETE 0x26, COPY 0x7A, SELECT 0x34, EDIT 0x25, SHIFT 0x31, TAP TEMPO 0x35. MATRIX gave 0x03 once (as S4 and S10 have it) and 0x0B twice, which the owner thinks were presses of MIXER by mistake. No buttons for XYFX, METRONOME or OVERDUB were found (A61) | [V:S18] |
| Transport | PLAY, STOP, REC send CC 0x76, 0x75, 0x77 (127 on press, 0 on release) on Public and, at the same time, notes 0x52, 0x51, 0x49 on Private. STOP ALL is note 0x5F on Public | [V:S18] |
| Launch column, track rows | Launch 1-8 (top to bottom) 0x38-0x3F; the row directly below the pads 0x60-0x67, the next row 0x29-0x30 (left to right); MUTE 0x5B, SOLO 0x5C, REC ARM 0x5D, CLIP STOP 0x5E | [V:S18] |
| Track row colours | The two track rows are RGB buttons: the pads' `65` message with pad numbers 64-79 lights them, 64-71 the bottom row (0x29-0x30), 72-79 the row directly below the pads (0x60-0x67), left to right. LED CCs leave them dark; CC values above 3 on their numbers light some other buttons instead. Their notes used as pad numbers light grid pads 41-48 (no alias) (check 12) | [V:S18] |
| Further buttons | LAUNCH 0x74, LOAD 0x23, SAVE 0x24, ASSIGN A 0x7B, ASSIGN B 0x7C (as S10 has them), – 0x37, + 0x36 | [V:S18] |
| Button LEDs | CC on channel 1, CC number = button note: 0 off, 1 dim and steady, 3 full and steady; 2 does not flash: the owner saw it "partially dim", many buttons dim but apparently not all alike. Public lights them at once; Private only after an identity request or earlier Public output (see the port table) | [V:S18] |
| Q-Links | Touch: notes 0x53-0x5A (Q-Link 1-8). Turn: CC 0x10-0x17 as an **absolute** value, not relative as S4 and S10 have it: each Q-Link counted up from 1 on its first turn after MPC stopped (Q-Link 2: 1 up to 80 and back), in steps of 1-3. The host can set the value: after CC 0x10 = 100 went out on both ports, Q-Link 1's next click gave 101 (one reading). The count may stop at 0 (a turn ended at exactly 0); KERN sets each Q-Link to 64 when the port opens and when it rests far from the centre, so it turns both ways (BACKLOG PL22) | [V:S18] |
| Q-Link OLEDs | 8 x 128x32 mono, `F0 47 00 40 0B <lenH> <lenL> <id y0 y1 x0 x1> <data> F7`. A full-area frame is `<id> 00 1F 00 7F` and 586 data bytes (len `04 4F`, 599 bytes in all): the 512 page bytes (page p = rows 8p to 8p+7, 128 columns, bit 0 = top row, page 0 first) are concatenated most significant bit first into one bit stream, which is cut into 7-bit MIDI data bytes, most significant bit first: 4096 bits in 586 bytes, the last padded with zeros. Stream bit k is pixel x = (k / 8) mod 128, y = 8 (k / 1024) + 7 - k mod 8, and goes to MIDI byte k / 7, bit 6 - k mod 7 (owner's photos, checks 10 and 11). The 7-in-8 packing S4 suggests shuffles the bits inside each group of 7 bytes. A partial-window message (rectangle 0, 31, 96, 127 on Q-Link 5), sent from check 2 on, probably latched the OLEDs dark, in MPC too, until a full power cycle of the Force: MPC restarts do not reset the surface MCU (R22, owner's report). Only full-area frames are sent | [V:S18]; the latch by the window is likely, not shown |
| Jog wheel | CC 0x64, relative: 1 per click right, 127 per click left; push note 0x6F | [V:S18] |
| Crossfader | CC 0x20, absolute 0-127, about 100 messages per full sweep | [V:S18] |
| Volume knobs | Master and headphone volume send nothing (analog) | [V:S18] |
| Identity | MPC sends `F0 7E 00 06 01 F7`; the product is also identified by `/sys/firmware/devicetree/base/inmusic,product-code` (`ADA2` on the owner's Force). The MCU answers the request (`F0 7E 7F 06 01 F7`) on Public and on Private: `F0 7E 00 06 02 47 40 00 19 00 00 04 03 7F` + 20 more bytes, not printed, then `F7`: Akai, family 0x0040, model 0x0019 | [S4; V:S12 "Identity"; V:S18] |

Input without MPC needs no start-up sequence and no keep-alive: with MPC stopped and nothing sent, every
control arrived, and nothing came unasked in 10 s hands-off [V:S18]. Output without MPC works too: MockbaMod
lights pads from its boot script before MPC starts [V:S3 MockbaMod/env.sh `set_pad`, boot_old.sh], and M1
lit pads, button LEDs and OLEDs [V:S18]. Output sent in the first seconds after MPC stops is cleared once, later output stays: pads sent about 5 s after the stop were dark 15 s later, pads sent a minute later stayed lit with no refresh, and pads re-sent every 500 ms stayed lit throughout (check 6) [V:S18]. A full pad repaint (264 bytes) at 60 Hz for 10 s took 76 us per write and
1.1 ms to drain, while pad input kept arriving and the owner saw smooth motion [V:S18]. Sustained, the link carries about 53 KB/s: full-area OLED frames near that rate cut pad pressure input to a few messages per second, while the pad repaint at 60 Hz plus up to 16 OLED frames per second in all left input unaffected [V:S18]. The USB link is full speed,
so input arrives on a 1 ms poll at best, on a bus it shares with the card reader [A36].

## 6. Display (DRM/KMS) and GPU

- `card0` is the display controller with one connector, `DSI-1`, the 7-inch panel: 800x1280 at 60 Hz, 73 MHz
  pixel clock; backlight `mipi-backlight`, 0-255 [V:S12 "DRM and display"]. MPC opens it directly as DRM master;
  there is no X11, Wayland or compositor [V:S1 "Display ownership"]. With MPC stopped, a KERN process is master on
  `card0` at open and sets the mode; CPU and GBM scanout both hold the 16.649 ms vblank with none missed [V:S19].
- **Rotation.** The device tree gives `inmusic,panel-rotation` = 270 [V:S12 "Identity", "DRM and display"].
  MPC scans out one 800x1280 XR24 framebuffer on plane 0 with plane rotation 0, so it rotates in its own
  drawing, not in the display controller [V:S12 "DRM and display"]. It draws a 1280x800 frame and has the RGA,
  Rockchip's 2D blitter (`/dev/video0`, a V4L2 memory-to-memory device), rotate it into the 800x1280 buffer: the
  kernel log shows the RGA set up for exactly that each time MPC starts [V:S13]. KERN draws a 1280x800 landscape
  UI too and rotates it in its final GPU pass; `kern-ui` uses 270 on the device. The connector reports "panel
  orientation" Left Side Up [V:S19].
- `/dev/fb0` (`rockchipdrmfb`, 800x3840 virtual, 32 bpp) exists as fbdev emulation; MockbaMod plays its boot
  video there [V:S12 "DRM and display"; V:S3].
- **GPU.** `card1` is the Mali-T760 with the upstream `panfrost` kernel driver, render node `renderD128`
  [V:S1]. The root filesystem ships Mesa 24.0.7: `libEGL`, `libGLESv2`, `libgbm`, `libdrm` and one Gallium
  driver under 35 names, `panfrost_dri.so`, `rockchip_dri.so` and `kms_swrast_dri.so` among them
  [V:S12 "GPU userspace"]. **MPC does not use it**: it maps only `/dev/dri/card0`, libdrm and freetype, so
  MPC 3.10.1 draws with the CPU and rotates with the RGA [V:S12 "GPU userspace"], [V:S13]. M1's GPU spike is the first to use it: it
  loads at run time and gives EGL on GBM with OpenGL ES 3.1 on "Mali-T760 (Panfrost)"; 4 blended full-screen layers
  take about 7.8 ms, and GPU output lands where CPU output does [V:S19] (ADR-0009).

## 7. Touch (evdev)

- On the owner's Force: `ILI2117 Touchscreen` on I2C bus 4, address 0x26, as `event0`
  (`/dev/input/by-path/platform-ff160000.i2c-event`). It reports `ABS_X`, `ABS_Y`, `ABS_MT_SLOT`,
  `ABS_MT_POSITION_X/Y`, `ABS_MT_TRACKING_ID` and `BTN_TOUCH`: multitouch protocol B [V:S12 "Input"]. Other
  units may have an ILI2116; Akai's touch firmware updater is conditioned on either device-tree node
  [V:S2 02:560]. MidiLoop scales injected touches for 1280x720 (ILI2116) or 2048x2048 (ILI2117)
  [V:S1 "Internal control"].
- KERN reads ranges and slot count with `EVIOCGABS` and maps them through the same rotation as the screen. On the
  owner's Force: 0-2048 on both axes, 10 slots; raw x follows framebuffer x and raw y framebuffer y, no swap or
  mirror; two and five contacts at once reported [V:S19]. It never hardcodes a resolution.
- The power button is `gpio-keys` (`event1`, `KEY_POWER`); `az01-power-button.service` handles an emergency
  shutdown [V:S12 "Input", "Services"].

## 8. Storage

| Mount | Device | FS | Mode | KERN use |
|---|---|---|---|---|
| `/` | eMMC `mmcblk0p6`, no device-mapper | ext4, 432 MB, 17 MB free | ro | Reads system libraries. The starter's stub (about 1 KiB) is written here once per Akai firmware version (ADR-0007); the remount worked at the install [V:S20] |
| `/data` | eMMC `mmcblk0p8` | ext4, 5.9 GB | rw | **Never written at runtime**; `/data/kern` (a few KiB) is written at install (ADR-0007) |
| `/etc`, `/var` | overlays, upper directories in `/data/system/` | overlay | rw | **Never written** |
| `/etc`, on top | Developer mode's read-only overlay from `/usr/lib/az0x/user-access/etc-overlay` | overlay | ro | |
| `/synths` | eMMC `mmcblk0p7` | ext4 | ro | |
| `/sdcard`, `/media/az01-internal-sd` | internal 16 GB card `mmcblk1p1` | ext4 | rw | Read-only import source (the user's MPC samples) |
| `/run/kern/card` | The KERN card in the SD slot. The slot is a USB card reader (`09e8:703b`), so the card is `/dev/sdX` (`sdb` on the owner's Force, after the drive bay's `sda`); mounted by the starter with `exec` | exFAT | rw | KERN's binaries, content, projects, logs; the starter's `exec` mount worked [V:S21] |
| `/media/<label>` | Removable drives mounted by `edisksd`: `nosuid,nodev,noexec,nosymfollow`, exFAT with `fmask=0022` | | rw | Not used. `edisksd` starts only when MPC asks for it, so in KERN mode it does not run |
| `<KERN-DATA>/Samples/USB/<name>` | A USB stick or drive on a host port (SM16): `/dev/sdX`, never the KERN card's reader or the drive bay while Akai has it | exFAT, FAT, ntfs3, ext4 | ro, noexec | Mounted by KERN itself (`mount(2)`, userspace), at start and every 2 s, below its own data folder; unmounted when pulled and at exit; [38 §2](38-usb-and-connections.md#2-usb-storage-sm16) [A113] |
| `/media/AkaiForce` | drive bay: USB-SATA bridge `152d:0578`, the owner's 1 TB SSD | ntfs3 | rw | Optional import and export |
| `/tmp`, `/dev/shm`, `/run` | tmpfs | tmpfs | rw | Shared memory, run flags |

[V:S12 "Storage", "Starter hook points", "USB"]. There is no `/root` overlay; `/srv` is an overlay on tmpfs.
exFAT is the kernel's own driver, not FUSE; it has no journal, so saves are written atomically
([02 §8](02-architecture.md#8-storage-and-projects)) [A33]. The card read 100 MiB sequentially at 34 MiB/s
[V:S12 v1 "Card read speed"]; random reads are unmeasured [A24].

## 9. Probe script spec (read-only)

[`spikes/probe/force-probe.sh`](../../spikes/probe/force-probe.sh) (v3, run on the owner's Force on 2026-12-12;
outputs under [`probe/`](probe/), source S12; see its [README](../../spikes/probe/README.md)): a POSIX `sh`
script for BusyBox that is piped over SSH and prints everything to stdout:

```
ssh root@<force> sh -s < spikes/probe/force-probe.sh > probe-<date>.txt
```

On Windows, `spikes/probe/run-probe.ps1 -Target root@<force>` does the same and stores the output under
`docs/concept/probe/`. The probe skips `blkid`, which can write a cache file. Its output passes through a
redaction filter on the device (addresses, serial numbers, UUIDs, volume ids, the host name).

**Rules.** It writes nothing on the device: no files (not even in `/tmp`), no sysfs or procfs writes, no
`systemctl` verbs except `show`, `cat`, `status` and `list-units`, no opening of PCM or rawmidi devices, no
`chrt`, `taskset` or governor changes, no mounts. It runs while MPC is running, which is the point: it records
MPC's own audio settings and thread priorities. Every section prints its command first; a missing tool
prints `n/a` and the script continues.

| Section | Reads | Answers |
|---|---|---|
| Identity | `uname -a`, `/etc/os-release`, `/sys/firmware/devicetree/base/{model,compatible}`, `inmusic,product-code`, firmware version files | Firmware and model, for the compatibility matrix |
| CPU | `/proc/cpuinfo`; `/sys/devices/system/cpu/{online,possible,present}`; per core `cpufreq/{scaling_governor,scaling_available_governors,scaling_available_frequencies,cpuinfo_min_freq,cpuinfo_max_freq,scaling_cur_freq,stats/time_in_state}`; `cpuidle/state*/{name,latency}`; `cpu0/cache/index*/{level,size,type}` | A41, A42, A20 |
| Thermal | `/sys/class/thermal/thermal_zone*/{type,temp,policy,trip_point_*_{temp,type}}`, `cooling_device*/{type,cur_state,max_state}` | A20 |
| Kernel config | `/proc/config.gz` (via `zcat`), filtered for `PREEMPT`, `HZ`, `NO_HZ`, `RT_GROUP_SCHED`, `CGROUP`, `CPUSETS`, `CPU_ISOLATION`, `HOTPLUG_CPU`, `CPU_FREQ_GOV_*`, `SND_*`, `DRM_*`, `EXFAT`, `FUSE`, `HIGH_RES_TIMERS`, `DM_VERITY`, `OVERLAY_FS`, `SECURITY*`, `LOADPIN`, `IMA`, `EVM`, `MODULE_SIG`, `LSM`; `/proc/cmdline` | A19, A30 |
| RT scheduling | `/proc/sys/kernel/{sched_rt_runtime_us,sched_rt_period_us,sched_rr_timeslice_ms}`; `/sys/kernel/realtime`; cgroup layout under `/sys/fs/cgroup` | A19 |
| Threads and IRQs | `/proc/interrupts`; `/proc/irq/*/smp_affinity_list`; for every task: comm, policy, rt_priority and CPU from `/proc/*/task/*/stat`; `Cpus_allowed_list` and `VmLck` from `/proc/<MPC>/status`; `/proc/<MPC>/limits` | A30, MPC's own RT settings |
| Services | `systemctl --version`; `systemctl show acvs -p Restart,RestartUSec,User,ExecStart,CPUAffinity,CPUSchedulingPolicy,LimitRTPRIO,LimitMEMLOCK,Slice,FragmentPath,DropInPaths`; `systemctl cat acvs`; `systemctl list-units` | A17, A19, A52 |
| Starter hook points | `/proc/self/mountinfo`; systemd's unit-loading timestamps against `etc.mount`, `data.mount`, `var.mount`; units in `/etc`'s upper layer and whether they are loaded; the entries of `/etc/az01/overlayfs.conf` (not its comments); the boot journal (mounts, `acvs`, `edisksd`); where `sshd`'s enablement comes from (wants directories, generators, presets, systemd's reload and re-exec lines); the kernel journal's card-reader lines; `ls -l /dev/disk/by-label/`, `findfs`, `blkid`, `systemd-run`; `/etc/edisksd/main.conf` and the removable mounts' options; `ls -l /usr/sbin/sshd /etc/ssh`; `/sys/kernel/security/lsm` | A50, A51, A52, A53, A55, A57, A58 |
| Journald | `/etc/systemd/journald.conf`, `journald.conf.d/*`; `ls -ld /var/log/journal /run/log/journal`; `journalctl --disk-usage` | A18 |
| ALSA | `/proc/asound/{version,cards,devices,pcm,timers}`; per card `id`, `usbid`, `stream*`, `pcm*/info`, `pcm*/sub*/{hw_params,sw_params,status}`, `midi*`; `/proc/asound/seq/clients`; `amidi -l`; `aplay -l`, `arecord -l` if present | A02, A03, A05, A29 |
| USB | for each `/sys/bus/usb/devices/*`: `idVendor`, `idProduct`, `manufacturer`, `product`, `speed`, `bInterfaceClass` | Surface and ADA2 links and speeds |
| Input | `/proc/bus/input/devices`; `ls -l /dev/input/by-path /dev/input/by-id` | A31 |
| DRM and display | `/sys/class/drm/*/{status,enabled,modes,dpms}`; `/sys/class/graphics/fb0/{virtual_size,bits_per_pixel,stride,rotate}`; `/sys/class/backlight/*/{brightness,max_brightness,bl_power}`; `inmusic,panel-rotation` (`od -b`); `/sys/kernel/debug/dri/*/state` only if debugfs is already mounted | A15, A16 |
| GPU userspace | `ls -l` of `libEGL*`, `libGLESv2*`, `libgbm*`, `libdrm*`, `libmali*`, `/usr/lib/dri/`; Mesa version strings; MPC's mappings of those from `/proc/<MPC>/maps` | A14, A59, ADR-0009 |
| Libraries | newest `GLIBC_2.*` and `GLIBCXX_3.4.*` symbol versions; `ls -l` of `libstdc++.so.6*`, `libasound.so.2*`, `libSDL*`, `libfreetype*`; which tools exist | A26, A49 |
| Memory | `/proc/meminfo`; `/proc/sys/vm/{overcommit_memory,min_free_kbytes,swappiness}`; `ulimit -a` | A32 |
| Storage | `/proc/mounts`; `df`; `/proc/filesystems`; per block device `queue/{scheduler,read_ahead_kb,rotational}`, `removable`, `size` and the `readlink` of `/sys/block/*` (bus path); `ls -la` of the removable drives' roots | A33, A43 |
| Card read speed | `dd if=<an existing file over 64 MiB on the card> of=/dev/null bs=1M count=256`, timed with `/proc/uptime`. A read; nothing is written. A second run reads from the page cache | A24 |

**Optional section, opt-in flag `--pads`.** A 30-second passive sequencer subscription to `16:0` and `16:1`
with `aseqdump` while the owner presses pads, buttons and Q-Links in a fixed order. MPC OS 3.10.1 has neither
`aseqdump` nor `timeout` [V:S12 "Libraries"], so the section prints that and the mapping moved to M1 [V:S18].

**Optional helper.** `spikes/probe/input-abs.c`, a small static binary that opens the touch device read-only
(no grab) and prints `EVIOCGNAME`, `EVIOCGABS` for the MT axes and the slot count. Only if the owner agrees to
run a binary; otherwise it runs in M1. It ran in M1 as `spikes/drm` [V:S19].

## 10. Still to measure

| What | Assumption | Where |
|---|---|---|
| Analog audio audible; analog audio on a boot where MPC never ran | Settled [V:S22] | M1 |
| Sustainable periods, round trip, duplex | A04, A05, A06 | M2 |
| IRQ thread priorities and affinity changed at runtime | A30 | M2 |
| Thermal soak at full load | A20 | M3 |
| DRM master and drawing without MPC; Mesa and GLES level on the T760 | A16, A59 | M1 |
| Touch device ranges and contacts | A31 | M1 |
| Surface input without MPC; pad and control map; OLEDs; LED values | A07-A13 | M1 |
| Starter: `/etc` timing, the card's `exec` mount, root filesystem writable, KERN's own `sshd`, what an Akai update keeps, Developer-mode autorun from the SD slot, way back to MockbaMod firmware | A50, A51, A53, A54, A55, A57, A58 | M1, M1u |
| Random card reads; exFAT save safety; card pulled mid-set; surface latency while the card streams | A24, A33, A34, A36 | M3 |
| DSP costs, compiler choice, SPINE timing, UI frame rate | A25, A27, A28, A37, A39 | M3 |
