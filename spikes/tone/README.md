# Spike: audio without MPC (M0b)

**Question.** Does ADA2, the Force's analog I/O, play and record with MPC stopped (A01, risk R1)? Does it run
at 48 kHz (A03)? How much memory is available with MPC stopped (A32)? See
[ASSUMPTIONS.md](../../docs/concept/ASSUMPTIONS.md).

**Status.** Done 2026-12-12 on the owner's Force (MPC OS 3.10.1), with the owner's go-ahead, in two runs: the
full run (MPC stopped for 20 s), then a listening run (`m0b.sh listen`, MPC stopped for 59 s) while the owner
listened at the Force. Both times MPC came back by itself through the script's exit trap. Output, with
filesystem UUIDs redacted: `docs/concept/probe/m0b-2026-12-12_1027.txt` (source S13).

## Files

- `tone.c`: `kern-tone`, a test player and inspector built on the kernel's ALSA ioctls (`<sound/asound.h>`),
  because the device has no `aplay` and the spike should not depend on libasound. Static, about 350 KiB.
  `controls` lists the card's controls (reads only), `info` lists what the PCMs accept and tries each common
  rate, `play` plays three sines at -18 dBFS (440 Hz on outputs 1-2, 660 Hz on 3-4, 880 Hz on all) and times
  them, `ident` is for listening (output n beeps n times, then 2 s on all outputs, three rounds, about 44 s),
  `capture` records 3 s and prints level statistics per input.
- `build.sh`: cross-compiles it with Ubuntu's `arm-linux-gnueabihf-gcc` (13.3, in WSL here).
- `m0b.sh [full|listen]`: the run on the device. It stops `acvs`, runs `kern-tone`, and restarts `acvs` from an
  `EXIT` trap. `full` reads rates, capture, tones and memory; `listen` waits 8 s, so the codec drops to standby
  and the listener gets a cue, then plays `ident`. It runs detached (`setsid`) so a dropped SSH connection
  cannot leave MPC stopped.

## Running it

```sh
sh spikes/tone/build.sh                                   # in WSL or on Linux
ssh root@<force> 'cat > /tmp/kern-tone && chmod 755 /tmp/kern-tone' < spikes/tone/build/kern-tone
ssh root@<force> 'cat > /tmp/m0b.sh' < spikes/tone/m0b.sh
ssh root@<force> 'setsid sh /tmp/m0b.sh full > /tmp/m0b.log 2>&1 < /dev/null &'    # or: listen
ssh root@<force> 'cat /tmp/m0b.log; rm -f /tmp/kern-tone /tmp/m0b.sh /tmp/m0b.log'
```

Both files go to `/tmp`, which is RAM: nothing touches the eMMC. The card would be the obvious place, but
Akai's `edisksd` mounts it `noexec` [V:S12 "Storage"]. That is one more reason the starter mounts the card
itself (ADR-0007).

Before stopping MPC the run checked that nothing reboots the Force when MPC goes away: no process holds
`/dev/watchdog` (the kernel's `watchdogd` feeds it), systemd's runtime watchdog is off, and no unit depends
on `acvs` (the check is stored at the end of the log, repeated after both runs).

## Answer

- **A03, no**: ADA2 accepts 44100 Hz only, for playback and capture. 48000 Hz and every other common rate
  from 8 to 192 kHz are refused. By ADR-0005's rule the engine runs at 44.1 kHz.
- **A32, holds**: 1856 MB available with MPC stopped (1.2 GB while it runs).
- **A01, first half holds**: the outputs play with MPC stopped. In the full run a 4-channel S32_LE stream played
  6.50 s of audio in 6.50 s with no xruns, and the inputs delivered noise around -108 dBFS RMS, not digital
  silence. In the listening run the codec dropped to standby 5.5 s after MPC stopped, the player powered it up
  again (the same transitions MPC causes at boot), and the owner heard the sequence: 43.80 s of audio in
  43.82 s, no xruns. MPC had run before, so anything it sets up elsewhere and leaves on was still on; the boot
  where MPC never runs is the real test (M1).
- **Beyond the questions**: ADA2 has no ALSA mixer controls at all. Its codec driver (`jp07-codec`) depends
  only on GPIOs, and the codec provides the I2S clocks. The PCMs offer mmap and read/write interleaved access,
  S16/S24/S32, 2-4 playback channels and 2 capture channels, and periods from 1 frame. MPC draws a 1280x800
  frame and has the RGA, Rockchip's 2D blitter, rotate it for the portrait panel. MPC was back with audio
  running 7 s after `systemctl start acvs`.
