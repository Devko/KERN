# Spike: analog round trip and duplex stability (M2)

**Question.** What analog round trip does ADA2 give a duplex passthrough at 32-, 64- and 128-frame periods with
2 and 3 periods per buffer, and how much of it is the converters and transport rather than the ALSA buffer
(A05)? Do capture and playback link and stay locked together (A06)? Which settings run without xruns, with
what margin, alone and under load (A04)? Target: under 5 ms round trip, 8 ms the ceiling
([ADR-0005](../../docs/concept/adr/0005-audio-block.md), [02 §5](../../docs/concept/02-architecture.md#5-audio-io),
[07 M2](../../docs/concept/07-roadmap.md#m2-audio-passthrough-at-target-latency)).

**Status.** Written 2026-12-12; `info` and `rt` **run the same day** on the owner's Force with the owner's go-ahead
(log: [S23](../../docs/concept/probe/lat-2026-12-12_rt.txt)); `soak` run for 10 minutes at 64 x 2 the same day (log:
[S25](../../docs/concept/probe/lat-2026-12-12_soak.txt)); `pass` not run. Before those runs: Built and the estimator's self-test passed on the host; nothing
has touched the Force. Every mode opens ADA2, which MPC holds while it runs, so every mode stops MPC and needs
the owner's go-ahead ([05 §8](../../docs/concept/05-dev-workflow.md#8-spikes)). Nothing is written to the
eMMC and no ALSA control is changed (ADA2 has none [V:S13]).

## Known before this spike

- ADA2: 44.1 kHz only, S32_LE, 4 playback and 2 capture channels, RW and mmap interleaved, periods of 1 to
  65536 frames [V:S13]. MPC runs 128-frame periods, 2 per buffer for capture and 3 for playback, RW interleaved
  [V:S12 "ALSA"]. The codec provides the I2S clocks [V:S13], so capture and playback share one clock.
- The MVP engine ran ADA2 at 44.1 kHz with 128 x 3 periods, SCHED_FIFO 80 on core 3 and `mlockall`,
  on a boot where MPC never ran [V:S21].
- The audio DMA's interrupts (41, 42) are on core 3, their threads at SCHED_FIFO 50 [V:S12 "Threads and IRQs"; A30].
- Which jack carries which output channel is not known: the M0b listening run did not note which jack gave
  how many beeps (Q11 in [07](../../docs/concept/07-roadmap.md#open-questions)). The guide places a cue to the
  headphones or to outputs 3/4 [V:S14 p.32]; the master and headphone volume knobs are analog and send nothing
  [V:S18]. Whether the master knob also scales outputs 3-4, and whether the headphone jack mixes 1-2 and 3-4
  (a cue-mix knob [A62]), is unknown. This tool does not need the map: its scan finds the cable.

## Files

- `lat.c`: `kern-lat`, C11, the kernel's ALSA ioctls (`<sound/asound.h>`), no libasound, static. Card lookup and
  `hw_params` are copied from [`spikes/tone/tone.c`](../tone/tone.c). Positions come from `SNDRV_PCM_IOCTL_DELAY`;
  the status and sync_ptr ioctls are not used, because Ubuntu's armhf toolchain builds with a 64-bit `time_t`.
  With `-DLAT_TEST` it builds the host self-test of the delay estimator instead.
- `build.sh`: cross-compiles `kern-lat` with Ubuntu's `arm-linux-gnueabihf-gcc` (13.3, in WSL), then builds and
  runs the self-test with the native `gcc`.
- `lat.sh MODE [ARGS]`: the run on the device, the pattern of [`spikes/drm/drm.sh`](../drm/drm.sh): runs from
  `/tmp`, refuses if `kern-engine`, `kern-ui`, `kern-launch`, `kern-surf`, `kern-drm`, `kern-tone` or `kern-lat`
  runs or if a process holds `/dev/watchdog`, stops `acvs`, logs frequency, governor, temperatures and the audio
  DMA's interrupt threads (read only), runs `kern-lat` under a time limit (SIGTERM, then SIGKILL), and restarts
  `acvs` from its `EXIT` trap. Every line it writes starts with `/proc/uptime`.

Build result on 2026-12-12 (`-Wall -Wextra`, no warnings with either compiler): `kern-lat` 468,216 bytes,
static, stripped.

Self-test (`build/kern-lat-test`): a known delay through a windowed-sinc low-pass at 0.45 fs, fractional
delays, gain, polarity, DC, a 10 Hz high-pass and noise:

```text
  ok   integer delay, clean                     true    37.00  est    37.00  err +0.000
  ok   fractional 0.25                          true   123.25  est   123.17  err -0.085
  ok   fractional 0.5                           true  1000.50  est  1000.50  err -0.000
  ok   fractional 0.75, near MAXLAG             true  4000.75  est  4000.83  err +0.085
  ok   negative lag                             true   -10.30  est   -10.21  err +0.091
  ok   inverted polarity                        true   211.60  est   211.68  err +0.079
  ok   -40 dB gain, DC offset 100x the burst    true    88.40  est    88.32  err -0.079
  ok   noise 6 dB over the burst, AC coupling   true   300.20  est   300.12  err -0.078
  ok   no burst, noise only                     (not found, as expected)
RESULT self-test: passed (0 of 9 cases failed)
```

The sub-sample error is under 0.1 frame (2.3 us), far below what the 5 ms question needs.

## How it measures

**The test signal** is a burst of 4096 pseudo-random +-1 samples (92.9 ms) at -20 dBFS with 32-sample
raised-cosine edges: a short, quiet hiss. Its autocorrelation is a single peak, so the delay comes out of a
cross-correlation over lags -256 to +4096 frames, with a parabola through the peak for the fraction. The
captured window's mean is removed first, so a DC offset does not matter; a negative peak means the path
inverts polarity. A burst counts as found when the correlation peak is at least 20 times the RMS of the
correlation elsewhere (noise alone gives about 5).

**The round trip** is split in two parts, both in frames:

- *Buffer part*: the tool runs like a passthrough. Both PCMs are linked, playback is filled with a whole buffer
  (N x P frames) of silence, both start together, and on each capture period the tool writes one playback
  period. A capture frame read in a block is written N x P frames later in the playback stream: the playback
  queue at wake-up, (N - 1) x P, plus the capture period, P. The tool measures this offset on every block
  rather than assuming it.
- *Remainder*: the burst goes out at a known playback frame index and is found at a capture frame index; the
  difference is what the path adds beyond the buffer: DAC and ADC filters, I2S FIFOs, the analog stages, and any
  start skew between the linked streams. This is A05's quantity, both directions together.

Total = buffer part + remainder: what a KERN passthrough at that setting would add between a jack in and a
jack out. 02 §5 estimated output buffer N x P plus input period P plus about 1 ms; by the arithmetic above that
counts one period twice (JACK reports n x P for the same scheme). The measurement decides; if it confirms,
02 §5 and ADR-0005's estimates drop by one period (64 x 2: 2.90 ms plus the remainder, not 4.35 ms plus it).

**Passthrough** copies the inputs to two outputs at the chosen setting, with the audio thread at SCHED_FIFO 80
on core 3 and `mlockall`, as `kern-engine` does ([02 §4](../../docs/concept/02-architecture.md#4-real-time-plan-without-kernel-changes)).
Per period it records:

- the interval between capture wake-ups (10 us histogram; min, p50, p99, p99.9, p99.99, max) against the
  nominal period;
- the capture backlog at wake-up (frames that arrived after the period was due: how late the thread woke);
  its resolution depends on how finely the DMA driver reports its position, which is unknown;
- the playback queue at wake-up, (N - 1) x P when on time; its minimum is the margin left before an underrun;
- the loop body time (wake-up to write done);
- drift: capture hardware position minus playback hardware position, relative to its value 1 s after start. With
  one clock it should stay within a few frames; a trend would mean the streams are not locked;
- xruns, with times; after an xrun both streams are prepared, refilled and restarted.

**Feedback guard.** With the cable in, a copy of the input to the output that feeds the cable would be a loop
at about unity gain. `pass` and `soak` therefore first play one burst on each output and route input 1 to
output 3 and input 2 to output 4 only if neither 3 nor 4 reaches an input (a path above -40 dB); otherwise to
outputs 1-2 under the same test; otherwise all outputs stay silent (the timing measurements do not need the
audio). The output carrying the cable is never in the route, so the passthrough is nearly silent: the input on
the cable sees only the silent loop output.

**Load (soak).** One busy thread per core 0, 1 and 2 at LOADPCT duty per 1 ms (default 70%, capped at 90%:
SCHED_FIFO loops near 100% meet the 950 ms/1 s RT throttle [V:S12 "RT scheduling"]), each over its own 512 KiB
of floats, so the three together exceed the 1 MB L2 and keep the memory bus busy. Cores 1 and 2 run SCHED_FIFO
70 (the render workers' class in 02 §4), core 0 SCHED_OTHER (the UI and system core). Note that FIFO 70 on
core 2 also delays the EHCI interrupt thread (FIFO 50), as KERN's own workers would until A30's change. WORKPCT
(default 0) spins that share of every period in the audio thread after the read, standing in for render time.
Every 10 s a line with core temperatures and `scaling_cur_freq` (read only); the RESULT gives the highest
temperature and the lowest frequency seen.

## The modes

| Mode | What | Measuring | MPC down |
|---|---|---|---|
| `info` | Period, periods and buffer ranges of both PCMs at 44.1 kHz, S32_LE, 4/2 channels; which test settings `HW_REFINE` accepts; the number of ALSA controls (read only) | under 1 s | about 15 s |
| `rt [-o OUT -i IN] [-r REPS] [PxN ...]` | Scan (one burst per output at 128 x 3, both inputs; finds the loop, prints gain, polarity, clipping), then per setting one settling take and REPS counted takes (default 10). Defaults 128x3, 128x2, 64x3, 64x2, 32x3, 32x2. A refused setting or an xrun is reported and the run goes on | about 1 minute | about 1.5 minutes |
| `pass SECS [PERIOD NPERIODS]` | Feedback guard, then passthrough at the setting (default 64 x 2) | SECS + 4 s | SECS + about 20 s |
| `soak SECS [PERIOD NPERIODS] [LOADPCT] [WORKPCT]` | `pass` plus load and the thermal log | SECS + 4 s | SECS + about 20 s |

"MPC down" adds the stop (1-3 s), the script's 3 s pause and MPC's restart (about 7 s until ADA2 runs again
[V:S13]). `lat.sh`'s limits: `info` 30 s, `rt` 300 s, `pass` and `soak` SECS + 120 s (`KERN_LAT_LIMIT`
overrides).

Each mode ends with `RESULT` lines; `rt` prints a table: setting, linked, takes, valid takes, xruns, buffer
part, remainder min/median/max, total min/median/max (frames and ms), and whether the slowest take is under
5 ms, 5-8 ms or over 8 ms.

## What the owner does

**Cable** (for `rt`; `pass` and `soak` run with or without it):

1. A mono 6.35 mm (1/4 inch) jack cable, TS, from **one rear output jack** to the **jack part of input 1's
   combo socket**. Use a line output, not the headphone jack (stereo, and possibly a mix of two pairs). Which
   output does not matter: the scan finds it and reports it as "output n -> input m". Noting the jack's panel
   label next to that line answers part of Q11.
2. Input 1's gain knob at minimum; if the input has a line/instrument or mic/line switch, line. If the Force
   has a phantom power switch for the inputs, off (phantom power is unverified on this unit; off is the safe
   state for a cable from an output).
3. If the cable is on a master output, the master volume knob at about half. The knob is analog [V:S18]: it
   changes the level reaching the input, not the timing. At minimum the burst may vanish (the scan then says no
   output reaches an input). The scan prints the loop gain and flags a capture peak above -1 dBFS as clipping.
4. Nothing else plugged into the inputs. Speakers or headphones on the other outputs may stay connected.

**Listening** is not needed. What can be heard: one 93 ms hiss at -20 dBFS per output during the scan (all
four outputs, so any connected speaker or headphone hears it once), then only on the cable's output. During
`pass` and `soak` the outputs carry the inputs' noise floor (about -108 dBFS RMS [V:S13]), which is inaudible.

**Suggested order**, each with its own go-ahead: `info`, then `rt` with the cable, then `pass 300` at the
candidate settings (64 x 2 first, then 64 x 3 and 128 x 2; MPC down about 5.5 minutes each), then
`soak 3600` at the setting chosen, with `LOADPCT` 70 and `WORKPCT` 60 (MPC down about 61 minutes).

## Running it

```sh
wsl -e sh -c 'cd <repo> && sh spikes/latency/build.sh'
ssh root@<force> 'cat > /tmp/kern-lat && chmod 755 /tmp/kern-lat' < spikes/latency/build/kern-lat
ssh root@<force> 'cat > /tmp/lat.sh' < spikes/latency/lat.sh
ssh root@<force> 'setsid sh /tmp/lat.sh rt > /tmp/lat.log 2>&1 < /dev/null &'    # or: info | pass 300 64 2 | soak 3600 64 2 70 60
ssh root@<force> 'tail -f /tmp/lat.log'                                           # until "== ... done"
ssh root@<force> 'cat /tmp/lat.log; rm -f /tmp/kern-lat /tmp/lat.sh /tmp/lat.log'
```

Both files go to `/tmp` (RAM). This needs root SSH, so the Force must be booted into MPC (no KERN card): in KERN
mode there is no root SSH [V:S21]. Redact the log before storing it under `docs/concept/probe/`.

## What it can and cannot measure

- **Absolute:** the total round trip and the remainder, in frames of the codec's own clock. The ms figures
  assume exactly 44100 Hz; the clock's tolerance (ppm) is irrelevant at this scale. Repeated takes show
  whether the remainder is constant; a spread of more than about one frame would point at a start skew between
  the linked streams that varies per start.
- **Not separable:** the remainder is DAC path plus ADC path plus start skew. A loopback cannot split the
  directions, so A05's "about 1.5 ms per direction" is checked as at most about 3 ms for both. Pad-to-sound
  latency (USB MIDI in, playback queue, DAC out) is a different path and is not measured here.
- **RW, not mmap:** 02 §5 plans mmap access. The buffer arithmetic is the same; mmap saves a copy, not latency.
- **Prefill:** the tool keeps the whole buffer full. An engine could run a 3-period buffer with only 2 periods
  queued (latency of 2, slack of 3); not measured.
- **Timing figures** come from `CLOCK_MONOTONIC` on the CPU, relative to the nominal period, not from the
  hardware clock. The capture backlog figure is only as fine as the DMA position the driver reports.
- **Relative only:** the load is synthetic; see A04 below.

## How the results settle the assumptions

- **A05** (converters add at most about 1.5 ms per direction): `rt`'s remainder, median over takes, at every
  setting (it should not depend on the setting). At most about 3 ms round trip holds A05. Together with the
  buffer part this gives the measured round trip per setting, and with it which settings meet 5 ms and 8 ms
  (ADR-0005's open period choice).
- **A06** (capture and playback run together, linked, same period): `rt` and `pass` report whether `LINK`
  succeeded; a linked start with a constant remainder over takes, and a drift range of a few frames over a
  1-hour `soak`, settle it. mmap access is already known to be offered [V:S13]; this tool does not use it.
- **A04** (64 or 128 frames, 2-3 periods, no xruns under full DSP load): M2's exit asks for a 1-hour soak per
  setting with `kern-bench` load on the render cores ([04 §4](../../docs/concept/04-performance.md#4-how-to-benchmark)).
  `kern-bench` does not exist yet. This tool's `soak 3600` stands in for the part that is about the I/O path:
  xruns, wake-up jitter and queue margin while cores 0-2 are busy at FIFO 70 and the memory bus is loaded,
  over an hour of heat; with WORKPCT the audio thread also gives up that share of every period. It cannot stand
  in for the engine's real render cost on core 3 (cache misses, cost varying per block, the fork-join with the
  workers, A46), for `kern-ui`'s GPU and display load, surface USB traffic, or card I/O. A clean soak here
  narrows A04 and rules settings out; settling it needs the engine skeleton and `kern-bench`.
- **A20** (no throttling at 1.8 GHz): the soak's thermal lines narrow it under synthetic load; M3 settles it.
- **A30**: `lat.sh` logs the audio DMA's interrupt threads (CPU, priority, policy) before and after; it changes
  nothing.

## Answer

Run 2026-12-12, 16:00-16:03 UTC, MPC stopped twice (about 15 s for `info`, about 45 s for `rt`), restarted by
the trap both times.

- `info`: playback periods 1-16384 frames, capture 1-32768; all six test settings accepted; the card has no
  ALSA controls.
- Scan: the cable was found from **output 2 to input 2** (gain -15.2 dB, peak -28 dBFS, no clipping). The
  owner plugged it into what the instructions called input 1: which panel jack is ALSA input 2 is unconfirmed
  (Q11). Output 1 reached input 2 at -63.8 dB, outputs 3 and 4 at about -86 dB: crosstalk, not a second cable.
- Round trip, 10 takes each, linked, 0 xruns at every setting, spread one frame:

| Setting | Buffer part | Remainder (A05) | Round trip |
|---|---|---|---|
| 128 x 3 | 384 frames, 8.71 ms | 0.92-0.95 ms | 9.63-9.65 ms |
| 128 x 2 | 256 frames, 5.80 ms | 0.92-0.95 ms | 6.73-6.75 ms |
| 64 x 3 | 192 frames, 4.35 ms | 0.92-0.95 ms | 5.28-5.30 ms |
| 64 x 2 | 128 frames, 2.90 ms | 0.92-0.95 ms | 3.83-3.85 ms |
| 32 x 3 | 96 frames, 2.18 ms | 0.92-0.95 ms | 3.10-3.12 ms |
| 32 x 2 | 64 frames, 1.45 ms | 0.92 ms | 2.37 ms |

A05 settled. The open point above holds: the buffer part is N x P, so 02 §5's old budget, which added the
capture period on top, was 1.45 ms too high at 64 x 2; 02 §5 now carries the measured table. A04 and A06 need
`soak` (an hour per setting under load) and the drift check.

**Soak, 10 minutes at 64 x 2** (16:08-16:19 UTC, the owner chose 10 minutes over an hour): load threads at
70% on cores 0-2 (busy 71.5/73.2/72.9%), the audio thread spinning 60% of each period (loop body p50 910 us of
1451). 1709 xruns, all in the first 15 s (the first 32 logged from 9 ms on, about one per 6 ms, each followed by
a restart), then none for 585 s. In steady state the playback queue at wake-up was at least 35 of 64 frames
(p50 55), the capture backlog at most 14 frames, the period interval 1177-1817 us (p99.9 1630). Drift -1..14
frames, flat after the first minute. Highest temperature 80.0 C, all cores at 1800 MHz throughout (A20).
The start-up burst is unexplained: candidates are the restart path itself (prefill to a full 128-frame buffer,
then 60% spin before the first write leaves little margin, and every restart repeats it) and the system
settling after MPC stops. The RESULT line's "linked NO" was a reporting bug, fixed.

**Second soak, 150 s at 64 x 2** (16:23-16:26 UTC, [S26](../../docs/concept/probe/lat-2026-12-12_soak2.txt)), load
threads from the start, the 60% work spin from 30 s (`KERN_LAT_WORK_AFTER=30`, added for this run): 0 xruns in
the first 30 s, then 277 in 120 s, in bursts with quiet stretches (none from 70 to 90 s). The playback queue
when a capture period arrives was 36-55 frames (p50 40 here, 55 in the first soak): 0.8-1.25 ms of audio. The
spin, 870 us between read and write, uses nearly all of it, so whether a run survives depends on the phase the
streams start in. The start-up burst of the first soak is the same mechanism; the device, the load threads and
MPC's stop are not the cause. For the engine: at 64 x 2 the work between reading a period and writing the
answer must stay under about 0.8 ms (55% of the period); 64 x 3 gives one more period (5.28 ms round trip).
