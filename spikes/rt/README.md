# Spike: fork-join cost and IRQ thread priorities (M2; A46, A30)

**Question.** On the Force's Cortex-A17 cores under Akai's PREEMPT_RT kernel, what does one fork-join between the
audio thread (core 3, FIFO 80) and two render workers (cores 1 and 2, FIFO 79) cost, with spin, spin-then-futex
and futex waits, at the 1.45 ms block of [ADR-0005](../../docs/concept/adr/0005-audio-block.md)? Is it under
10 us per join, as A46 assumes? And can the audio DMA's IRQ threads be re-prioritized and their IRQ's affinity set
at runtime, and put back, as A30 assumes? See [ASSUMPTIONS.md](../../docs/concept/ASSUMPTIONS.md),
[02 §4](../../docs/concept/02-architecture.md#4-real-time-plan-without-kernel-changes) and
[04 §6](../../docs/concept/04-performance.md#6-spreading-work-across-four-cores); roadmap
[M2](../../docs/concept/07-roadmap.md#m2-audio-passthrough-at-target-latency).

**Status.** Written 2026-12-12; `irqs`, `stopped` and `irqtest` **run the same day** on the owner's Force with the
owner's go-ahead (log: [S24](../../docs/concept/probe/rt-2026-12-12_join.txt)); the `join` with MPC running was
skipped (it would disturb MPC's audio and its numbers are biased). Before that run: Desk only: nothing has touched the Force. `irqs`, `plan` and `join`
leave MPC running; `stopped` and `irqtest` are **invasive** (they stop MPC) and each needs the owner's go-ahead
([05 §8](../../docs/concept/05-dev-workflow.md#8-spikes)). Nothing is written to the eMMC.

**Answer** (2026-12-12, MPC stopped about 1.8 minutes, then about 15 s):

- **A46 holds for the budget.** Spin-then-futex (spin 20 us), 60 s, 41,344 blocks: two joins per block cost
  9.9 us at the median and 18.4 us at p99.9, 1.27% of the 1451 us block; no overruns. The first join of a
  block costs 8.5 us median, 16.6 us p99.9, because the workers slept in the futex since the last block and
  wake in about 7 us; the second join, with the workers still spinning, costs 1.5 us median, 5.3 us p99.9.
  Pure spin (10 s): 1.5 us median, 2.3 us p99.9. Pure futex: 13.7 us median per join. For the engine: wake
  the workers into a spin a few microseconds before the block, so both joins cost what the second does.
- **A30 narrowed.** IRQ 41 is the audio DMA: 689.3/s with MPC's two 128-frame streams, 1.00 x their period
  rate; IRQ 42 stays at 0. Its thread and IRQ 42's were raised from FIFO 50 to FIFO 85 at runtime, read back,
  and restored. Their affinity was already core 3, so a move was not exercised; the IRQ did not fire during the
  test (no PCM ran). With MPC running IRQ 41 counts on core 3; on the KERN boot before it had counted on core 0,
  so something in the stock system moves it after MPC starts. The EHCI IRQ (55) is on core 2 at FIFO 50.
  Cores 2 and 3 are isolated. Open: the change's effect on xruns with audio running.

## Known before this spike

From the probe (S12), all read while MPC ran:

- Four A17 cores, governor `performance`; Akai's kernel is PREEMPT_RT, HZ 1000, `NO_HZ_IDLE` without
  `NO_HZ_FULL`, and isolates cores 2 and 3 (`isolcpus=2-3`) [V:S12 "CPU", "Kernel config"].
- RT throttling is at the kernel default: `sched_rt_runtime_us` 950000 per `sched_rt_period_us` 1000000
  [V:S12 "RT scheduling"].
- IRQ threads run SCHED_FIFO 50, except `irq/54-ff580000.usb` (FIFO 60) and the three `dw-mci` threads
  (FIFO 5). The DMA controller at `ffb20000` has IRQs 41 and 42, both with affinity 3, threads
  `irq/41-ffb20000.dma-controller` and `irq/42-...` at FIFO 50 on core 3; IRQ 41 had counted 471,654
  interrupts, all on CPU 3, IRQ 42 none. The EHCI controller (`ehci_hcd:usb2`: surface, SD card reader, drive
  bay) is IRQ 55 with affinity 2, thread FIFO 50 on core 2 [V:S12 "Threads and IRQs"].
- MPC's real-time threads: `AudioWorker0`-`3` at RR 20, one per core 0-3, `Audio Processing` at RR 20 on
  core 3, MIDI threads at RR 10 (three on core 2) [V:S12 "Threads and IRQs"]. MPC's PCMs run at 44.1 kHz with
  128-frame periods (capture buffer 256, playback 384) [V:S12 "ALSA"]: 344.5 period interrupts per second per
  direction, 689 for both.
- BusyBox has no `timeout`; the probe did not look for `chrt` or `taskset` [V:S12 "Libraries"]. `kern-rt` needs
  neither: it calls `sched_setscheduler` and writes `/proc/irq/<n>/smp_affinity_list` itself, which is what
  `chrt` and the A30 wording amount to.

Two consequences of 02 §3's layout that this spike makes visible, from the facts above and SCHED_FIFO's strict
priority order (desk reasoning, not measured):

- The audio DMA's IRQ thread (FIFO 50) sits on core 3 under the audio thread (FIFO 80). A period interrupt that
  arrives while the audio thread renders waits until the render ends; 02 §4 raises it to FIFO 85 for that reason.
- The EHCI IRQ (affinity 2, FIFO 50) sits on core 2 under render worker 2 (FIFO 79). While worker 2 renders or
  spins, surface input and card reads wait on core 2. 02 §4 raises it to FIFO 85 and keeps its affinity; the
  alternative is moving IRQ 55 to core 0. `irqs` measures its rate; `irqtest --ehci` tries the priority change.

## Files

- `rt.c`: `kern-rt`, C11, static armhf, no libraries beyond glibc and pthreads.
- `rtlib.h`: its pure helpers: nearest-rank percentiles, CPU-list parse and format, parsers for
  `/proc/interrupts` lines and `/proc/<pid>/stat`.
- `selftest.c`: host self-test of `rtlib.h` (percentiles on known data, strided phases, empty and single
  samples, CPU-list round trips, interrupt lines in the probe's shape and with more than 8 CPUs, stat lines with
  blanks and parentheses in the name).
- `build.sh`: cross-compiles `build/kern-rt` with Ubuntu's `arm-linux-gnueabihf-gcc` (`-march=armv7-a
  -mtune=cortex-a17 -mfpu=neon-vfpv4`, `-Werror`), strips it; builds and runs the self-test natively; builds
  `build/kern-rt-host` for a smoke test of the join logic (`KERN_RT_NOPRIO=1`, numbers meaningless).
- `rt.sh [irqs|plan|join|stopped|irqtest]`: the device runner, the pattern of
  [`spikes/drm/drm.sh`](../drm/drm.sh): runs from `/tmp`, logs with `/proc/uptime` stamps, refuses if a KERN
  process (`kern-engine`, `kern-ui`, `kern-launch`, `kern-surf`, `kern-drm`) or another `kern-rt` runs, puts
  every `kern-rt` call under a time limit (`kill -9` past it; BusyBox has no `timeout`). The invasive modes also
  refuse if MPC is not running at the start or a process holds `/dev/watchdog`, stop `acvs`, and restart it
  from an `EXIT` trap that first kills any `kern-rt` and runs `kern-rt irqrestore`.

Build result on 2026-12-12 (Ubuntu's `arm-linux-gnueabihf-gcc` 13.3, `-Wall -Wextra -Wshadow -Wformat=2
-Werror`): no warnings; `build/kern-rt` 464,112 bytes, static, stripped. Self-test: `selftest: 357 checks,
0 failed`. The host smoke test ran all three join modes, `irqs`, `irqtest` (plan) and `irqrestore` (on a
hand-written state file) in WSL; it showed the code paths work, not timing.

## `kern-rt join`: what it measures

`kern-rt join [SECS] [MODES] [WORK_US] [SPIN_US]`, defaults 30 s per mode, all modes, 100 us, 20 us.

- **Threads**: the leader is the main thread, pinned to core 3 at FIFO 80; workers 1 and 2 are created with
  explicit FIFO 79 on cores 1 and 2 (02 §3). It prints the policies it read back. `mlockall`, buffers touched
  before the run, 256 KiB worker stacks.
- **Period**: `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)` to deadlines 1,451,247 ns apart. Per block two
  joins (tracks, then buses, 02 §4): the leader stores the release time, bumps a sequence word (one cache line),
  issues `FUTEX_WAKE` only if a worker announced it sleeps, does its own share, then waits for a done counter on
  another cache line. All three threads burn `WORK_US` of a calibrated ALU loop (calibrated on core 3 at start).
- **Modes**: `spinfutex` spins `SPIN_US` on the word, then sleeps on a futex (A46's design; join 1 usually finds
  the workers asleep since the last block, join 2 usually finds them spinning). `futex` sleeps at once. `spin`
  never sleeps: capped at 10 s and skipped while MPC runs, because workers at FIFO 79 that never sleep starve
  everything below them on cores 1 and 2 (the EHCI IRQ thread, per-CPU kernel threads, MPC's audio threads).
- **Per join, per phase**: release-to-start latency of each worker; last finish to the leader seeing it; the
  **join overhead**: elapsed time from release to the leader seeing both done, minus the longest of the three
  work times. That is the time the join adds to the critical path. Then for all joins, and per block (two
  joins), and the leader's wake-up jitter per block. Each row: n, p50, p90, p99, p99.9, p99.99, max, and the
  count above the threshold (10 us per join, 20 us per block, 50 us for jitter).
- **Paths and interference**: how many waits ended spinning or on the futex, futex wakes issued, how often the
  leader finished last; work stretched by more than 20 us (the thread lost its core mid-work); gaps above 20 us
  between two clock reads while spinning (IRQs, RT throttling, kernel threads); block overruns.
- **RESULT line**: `RESULT join mode=... overhead_us p50 p99 p99.9 max per_block_p99.9 (% of 1451 us) ...
  mpc=running|stopped A46(<10us/join at p99.9)=holds|fails`.

## `kern-rt irqs` and `irqtest`

- `irqs [SECS]` (read-only): system lines (isolated CPUs, governor and current frequency per core, RT
  throttling values, clock resolution and read cost); every IRQ thread with policy, priority, allowed CPUs and
  last CPU; other kernel threads with an RT policy and `ksoftirqd/N`; user threads with an RT policy (MPC's);
  open ALSA substreams with rate, period and the period interrupts per second they imply; `/proc/interrupts`
  over SECS (default 5) as rates per CPU, with `smp_affinity_list`, `effective_affinity_list` and the IRQ
  thread's priority. Marks `ffb20000.dma-controller` (audio DMA, presumed) and `ehci`. Compares each audio DMA
  IRQ's rate with the period rate of the running substreams: with MPC running, about 689/s on one line would
  identify it as the I2S DMA for both directions. `RESULT irqs audio_dma=... ehci=... pcm_period_irqs=...`.
- `irqtest` without `--apply`: the plan only. With `--apply` (root, MPC not running, no state file left over):
  1. records each target IRQ's `smp_affinity_list` and each `irq/<n>-*` thread's policy and priority in
     `/tmp/kern-rt-irq.state` (fsync'ed) before changing anything;
  2. sets the threads to FIFO 85 (`--prio`) and the IRQs' affinity to core 3 (`--cpu`; already 3 per the probe),
     reads both back;
  3. runs `join` spinfutex for 10 s (`--secs`) and counts the target IRQs during it;
  4. restores from the state file, reads back, deletes the file only if every value is back.
  A signal (INT, TERM, HUP, its own ALRM) ends the join early; the restore still runs. After a `kill -9`,
  `rt.sh`'s `EXIT` trap runs `kern-rt irqrestore`. A reboot resets everything in any case. A restore checks the
  thread's name first, so a reused thread id is left alone. `--ehci` adds the EHCI IRQ thread's priority
  (its affinity stays); `--irq N` replaces the automatic choice.

## Modes of `rt.sh`

| Mode | MPC | Touches | Time |
|---|---|---|---|
| `irqs` | keeps running | Read-only | about 10 s |
| `plan` | keeps running | Read-only: `irqtest` without `--apply` | seconds |
| `join` | keeps running | `join 30 spinfutex,futex` at FIFO 79/80 on cores 1-3, above MPC's RR 20 audio threads: biased by MPC's load, and MPC's audio may drop out while it runs; keep MPC idle | about 70 s |
| `stopped` | **stopped** | `irqs`, then `join 10 spin`, `join 60 spinfutex`, `join 30 futex` | MPC down about 2.5 min |
| `irqtest` | **stopped** | `irqtest --apply` as above; `KERN_RT_IRQTEST_ARGS="--ehci"` adds the EHCI thread | MPC down about 1 min |

The pure spin run starves the EHCI IRQ thread and cores 1 and 2's kernel threads for its 10 s: surface input
and the card reader stall for that time; nothing reads either while MPC is stopped. `rt.sh` prints the last
kernel messages about RCU, throttling and USB afterwards.

## Running it

Build in WSL: `wsl -e sh -c 'cd <repo> && sh spikes/rt/build.sh'`. Copy (device access:
[05 §4](../../docs/concept/05-dev-workflow.md#the-owners-force-today)):

```
ssh root@<force> 'cat > /tmp/kern-rt && chmod 755 /tmp/kern-rt' < spikes/rt/build/kern-rt
ssh root@<force> 'cat > /tmp/rt.sh' < spikes/rt/rt.sh
```

Planned order, each step with the owner's go-ahead for the invasive ones:

1. `ssh root@<force> sh /tmp/rt.sh irqs` (about 10 s, MPC running). Identifies the audio DMA line by rate.
2. `ssh root@<force> sh /tmp/rt.sh plan` (seconds). Shows exactly what `irqtest` would change.
3. `ssh root@<force> sh /tmp/rt.sh join` (about 70 s, MPC running, nothing playing).
4. `setsid sh /tmp/rt.sh stopped > /tmp/rt.log 2>&1 < /dev/null &` (MPC down about 2.5 min). **Invasive.**
5. `setsid sh /tmp/rt.sh irqtest > /tmp/rt.log 2>&1 < /dev/null &` (MPC down about 1 min). **Invasive.**

Steps 4 and 5 can follow each other; each stops and restarts MPC once. The logs, redacted, go to
`docs/concept/probe/rt-<date>_<mode>.txt` and a new source in [docs/concept/README.md](../../docs/concept/README.md#sources).

## What settles what

- **A46** settles true if, with MPC stopped (step 4), the spinfutex join overhead is under 10 us at p99.9 over
  both joins (about 82,700 joins in 60 s), so two joins cost under 1.4% of the block. The max and the per-block
  p99.9 go into the record next to it; the CPU guard's 20% margin (02 §4) is the yardstick for the tail. If
  spinfutex fails but a variant passes, the record names the variant and the spin time; if all fail, 04 §6's
  one-worker fallback and the join count per block are the decision. Step 3 shows how much MPC's load moves
  the numbers, not the answer.
- **A30**: step 1 settles which line is the audio DMA (rate against the PCM periods) and the current
  priorities and affinities on this firmware. Step 5 settles "can be re-prioritized and moved at runtime" for
  the audio DMA IRQ threads (and the EHCI thread with `--ehci`): every value set, read back, restored, read back.
  A30's "measure" half, the effect on xruns, needs audio running and moves to M2's engine soak.

## What it cannot measure

- The effect of the IRQ priorities on audio: with MPC stopped no PCM runs, so the DMA IRQs do not fire during
  `irqtest`; their thread's allowed CPUs follow a new affinity only when the IRQ next fires. That is M2's
  engine soak with xrun counting.
- Real render work: the dummy loop is ALU only, with no memory traffic or cache pressure, so contention on the
  shared L2 between the three cores does not show.
- Whether the A17 holds 1.8 GHz under full load (A20): runs are short and light.
- Wake-up cost under the engine's real idle pattern: cores 1 and 2 idle between blocks here, and their idle
  states shape the futex wake-up latency; a busier engine may see less of it.
- The IRQ entry latency itself (no hardware timestamp); load from `kern-ui` and the GPU on core 0; more than
  one boot.
