# kern/tools: building, and running on the Force

Every command runs from `kern/` unless it says otherwise. Two scripts touch the Force:
`force-run.sh check|log|fetch` read only; `force-run.sh run` is invasive (it stops MPC) and asks for a
typed `yes` every time.

| Script | Runs on | What |
|---|---|---|
| `desktop-setup.sh` | WSL / Linux | The whole desktop setup in one go: packages, SDL3, build, test samples ([DESKTOP.md](../DESKTOP.md)) |
| `build-sdl3-desktop.sh` | WSL / Linux | SDL3 3.4.22 for the desktop build (checksum pinned) |
| `make-test-samples.py` | WSL / Linux | Synthesized WAVs (kit, multisample, loop) into `~/.kern/Samples` for the SAMPLER |
| `windows/kern-desktop.cmd` | Windows | Double-click: `make run` in WSL |
| `make-sysroot.sh [bullseye\|focal]` | WSL / Linux | armhf sysroot with glibc 2.31 for the Force build |
| `build-sdl3-force.sh` | WSL / Linux | SDL3 3.4.22 for the Force: KMSDRM + GLES 2, no audio, no X11/Wayland |
| `force-run.sh` | WSL or Git Bash | Copies the card folder to `/tmp/kern` on the Force and runs it there |
| `force-session.sh` | the Force | Copied by `force-run.sh run`; stops MPC, runs KERN, restarts MPC |

## Desktop in WSL2 (WSLg)

WSLg gives Linux windows and PulseAudio sound on Windows 11 (and Windows 10 21H2+) without setup.
In an Ubuntu 24.04 WSL shell:

```sh
sudo apt update
sudo apt install build-essential g++ clang lld make cmake ninja-build pkg-config git curl \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev \
  libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgles-dev libgl-dev libdrm-dev libgbm-dev \
  libpulse-dev libasound2-dev mesa-utils
sh tools/build-sdl3-desktop.sh     # about 1 min; installs into ~/ws/deps/sdl3-desktop
make -j4                           # build/desktop-gcc/{kern-engine,kern-ui,kern-vsurface}
make test                          # host tests
make run                           # one window: touchscreen + virtual panel; Ctrl+Esc or Ctrl-C stops all
```

- `make TOOLCHAIN=clang` builds the same with Clang (build/desktop-clang).
- SDL3 elsewhere: `make SDL3_PREFIX=/path/to/sdl3`.
- No sound device (or a broken one): the engine runs on the null audio device (silent, clock keeps
  running, the UI still moves) and logs why. `KERN_AUDIO=null make run` forces it.
- `make run` uses `launch/kern-launch.sh desktop`: one window (`kern-ui --embed` draws the touchscreen
  into `kern-vsurface --screen`); closing it ends the session; a UI crash restarts the UI only
  (ADR-0003). `KERN_DESKTOP=windows make run` gives the UI its own window again (closing that one ends
  the session too).
- Desktop audio timing goes through WSLg's PulseAudio: fine for working, not for latency (A48).

## Force build (armhf)

Once, in WSL:

```sh
sudo apt install g++-arm-linux-gnueabihf binutils-arm-linux-gnueabihf clang lld qemu-user \
  xz-utils gpgv debian-archive-keyring cmake ninja-build pkg-config curl
sh tools/make-sysroot.sh           # Debian bullseye armhf, glibc 2.31 -> build/force/sysroot
sh tools/build-sdl3-force.sh       # -> build/force/sdl3
```

Then, each time:

```sh
make TARGET=force -j4              # build/force-gcc/{kern-engine,kern-ui}; TOOLCHAIN=clang also works
make TARGET=force check-glibc      # no GLIBC_ symbol newer than 2.31, only allowed NEEDED libraries
make TARGET=force test             # the host tests, built for armhf, under qemu-arm
make TARGET=force dist             # card folder: build/force/card/KERN
```

How the cross-build works, and why:

- The sysroot holds glibc 2.31, so the binaries run on any firmware with glibc 2.31 or newer (the
  Force has 2.39; 05 §2). `make-sysroot.sh focal` builds the same from Ubuntu 20.04 (also glibc 2.31)
  where deb.debian.org is unreachable. Package hashes are checked against the signed Release file.
- Ubuntu's cross GCC searches its own glibc 2.39 before `--sysroot`, so the Makefile spells out the
  include and library directories (see the `force` block in the Makefile).
- libstdc++ and libgcc are linked statically (05 §2). Ubuntu's `libstdc++.a` was built for glibc 2.39
  with 64-bit `time_t`, so it calls a few functions glibc 2.31 lacks; `platform/force/sys_glibc_compat.c`
  supplies them on top of 2.31. If a link fails with a new `undefined reference` to a glibc symbol,
  add it there. The lasting fix is a cross GCC built against the sysroot (the build container of 05 §2).
- SDL3 loads libdrm, libgbm, libEGL and libGLESv2 from the device at run time; `kern-ui` links
  libEGL/libGLESv2 directly. `kern-engine` needs only glibc: the ALSA backend uses the kernel's PCM
  ioctls, as `spikes/tone` did, not libasound.

Card folder (02 §8): `KERN/bin/{kern-launch,kern-engine,kern-ui}`, `KERN/lib/libSDL3.so.0` (under its
soname: exFAT has no symlinks), `KERN/share/`, `KERN/kern.id` (build id, compiler, date).

## Running on the Force

The Force must accept key-based root SSH (05 §4). Its address changes (DHCP): look it up on the
router or the Force's network page and use it as `root@<ip>` below.

Use WSL (its OpenSSH works with the Force) or Git Bash on Windows. From Git Bash, point `CARD` at the
WSL build: `CARD=//wsl.localhost/Ubuntu/home/<you>/kern/build/force/card/KERN sh tools/force-run.sh run ...`.

```sh
sh tools/force-run.sh check root@<ip>        # READ-ONLY: firmware, glibc, acvs, ADA2, DRM, libs, memory
sh tools/force-run.sh run   root@<ip> 20     # INVASIVE: MPC stops, KERN runs up to 20 min (default 30)
sh tools/force-run.sh log   root@<ip>        # READ-ONLY: follow session.log and kern.log (Ctrl-C leaves KERN running)
sh tools/force-run.sh stop  root@<ip>        # end early; MPC comes back by itself
sh tools/force-run.sh fetch root@<ip>        # copy the logs to build/force/runs/<date>/
sh tools/force-run.sh clean root@<ip>        # remove /tmp/kern (refuses while a session runs)
```

What `run` does:

1. Checks the host key against the fingerprint in 05 §4 (`build/force/known_hosts`, recorded on the
   first connection); a mismatch stops before anything happens.
2. Asks for `yes`, then copies the card folder to `/tmp/kern` (RAM) with `tar` over `ssh`.
3. Starts `force-session.sh` detached (`setsid`), so a dropped SSH connection changes nothing. It
   refuses to run if any process holds `/dev/watchdog`, stops `acvs`, waits for MPC to exit, waits 3 s
   (the frozen screen is your cue), starts `kern-launch force`.
4. **How MPC comes back**: whatever ends the session (you quit, `stop`, the time limit, a crash loop
   of the engine, the session being killed), the script's `EXIT` trap kills any KERN process and runs
   `systemctl start acvs`, then waits until ADA2 plays again. MPC was back about 7 s after the start in
   M0b. If it ever is not, power-cycle the Force: nothing was written to the eMMC or the card, so it
   boots stock.

Nothing is written outside `/tmp` on the Force: binaries in `/tmp/kern`, logs in `/tmp/kern/logs`
(`kern.log` from kern-launch, the engine and the UI), the engine's data (autosave) in `/tmp/kern/data`,
and `/tmp/kern/session.log` (the session script). A reboot removes all of it; `fetch` copies it first.

While KERN runs, `kern-launch` restarts `kern-ui` if it crashes (audio keeps playing), and restarts
`kern-engine` once; a second engine failure within 2 minutes ends the session (and MPC returns).

### Tuning knobs

Set them for a device run with `KERN_ENV`, e.g.
`KERN_ENV="KERN_ALSA_PERIOD=64 KERN_ALSA_PERIODS=2" sh tools/force-run.sh run root@<ip>`.

| Variable | Default | Meaning |
|---|---|---|
| `KERN_ALSA_CARD` | `ADA2` | ALSA card id, resolved through `/proc/asound/<id>` |
| `KERN_ALSA_PERIOD` | engine's `AudioConfig::period` (128) | ALSA period in frames, rounded up to whole 64-frame blocks |
| `KERN_ALSA_PERIODS` | engine's `AudioConfig::periods` (3) | periods per buffer |
| `KERN_AUDIO=null` | unset | no audio device: silent, real-time paced |
| `KERN_SHM_PREFIX` | `kern` | shared-memory name prefix (tests use their own) |
