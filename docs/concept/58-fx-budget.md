# 58: FX budget from measured cost

"FX FULL: 21 % OF 20 %" on the owner's Force in TREMOR (2026-12-15), with the load display under 20 %. The FX budget
of [25 §4](25-effects.md#4-cpu-and-memory) was a sum of guessed cost classes (S 0.5 %, M 2 %, L 8 % [A90] [A128]) that
was never compared with what the audio thread spends. Backlog rows FX6 (the budget) and FX8 (the Force bench of every type, done here). Code
paths are relative to `kern/`.

## 1. What was wrong

- The classes were ceilings made before any effect ran on the Force. Reverbs (HALL, PLATE, SPACE, LONG) were L, 8 % each,
  and measure about 1 % on the Force [A128]; ROOM, GATED, AMP, VINYL, TUNE, HARMONY, TAPE SAT and GATE at its worst
  setting cost three to seven times a typical insert and were M (2 %), so two classes were wrong in both directions.
- The cap (20 %) was a fixed share of the block whatever the rest of the set did. TREMOR (24 tracks, a delay and a
  reverb in most) sat at 20.0 %, so any edit that added a slot was refused while the real load had room.
- Nothing looked at the real load, so there was no way to say yes to a light set or no to a set that is already near the
  guard.

## 2. The rule now

1. **Per-type cost** (`FxDesc::cost`, `machines/fx.cpp`): the mean time one slot of the type takes at its dearest setting
   (every byte 0, 64 or 127), in hundredths of a percent of the block, measured on the Force with `--fx-bench` (§3). The
   stock returns A, B, C (RETURN at OFF) cost what DIGITAL, HALL and CHORUS cost.
2. **Static cap** `kFxBudgetBp` = 30 % (core/fx_budget.hpp): all slots together, summed before anything runs. It is what
   a project load or a stopped transport is checked against, and it never depends on the moment.
3. **Live check** `kFxLiveGuard` = 70 % (the same line as `Engine::kCpuGuard`): an edit that adds cost is refused when the
   audio thread's recent peak (`cpu_peak_`, the load display's number) plus the cost it adds would pass 70 %. It only looks
   at edits that add: turning a slot off, bypassing it or moving to a cheaper type is never refused. A preset load goes through
   the same check (`preset_fx_fit`: the insert that adds the most stays as it was).
4. **Heavy pool** of 4 (reverbs and LONG on inserts) is memory, not CPU, and stays [25 §4].

Toasts: `FX FULL: 30.4 % OF 30 %` (static), `FX FULL: CPU 66 % + 5.1 % PAST 70 %` (live), `FX FULL: 4 HEAVY INSERTS (REVERB, LONG)`.
View field `fx_cost_tenths` keeps its meaning (tenths of a percent), now rounded from hundredths.

The poly voice budget ([56 §8](56-poly-bench.md#8-the-weighted-budget-built-2026-12-15)) works the same way: a weighted static
sum plus a load-based safety net; the two budgets are separate and add up under the 70 % line only through the live checks.

## 3. The bench

`kern-engine --fx-bench` (`engine/fx_bench.cpp`) runs each type in an `FxUnit` as the mixer does (`set` once a block, then
`process_insert`, or `process_add` for a type that only goes on a return) over a steady saw-under-noise signal, 20,000
blocks after a warm-up, 3 repetitions (the fastest counts: a host's other work only adds time). For each type it prints
the mean and p99 per block, at the type's default bytes and at the worst of every byte 0, 64, 127, then the per-mille table
`FxDesc::cost` is filled from. `tools/bench-fx.sh` runs it on the Force on core 3 and refuses while MPC or KERN runs.

`KERN_BENCH_FX=<type key>` with `--poly-bench` (`KERN_BENCH_FXN` tracks, default 4) puts one type on insert 1 of the poly
bench's tracks, to check the sum in a whole engine run: the difference between a run with and a run without, over the
count, is the type's cost including the mixer around it.

Force numbers (2026-12-15, build 92b86a05, KERN paused 183 s, full output in `/mnt/project-files/kern/fx-bench/fx-bench-force.txt`),
worst mean of the default and the three extremes, per-mille of the block, which is what `FxDesc::cost` holds (x10, hundredths of a percent):

| type | ‰ | type | ‰ | type | ‰ | type | ‰ |
|---|---|---|---|---|---|---|---|
| DIGITAL | 5.3 | PLATE | 12.9 | ENSEMBLE | 8.1 | EQ | 4.1 |
| TAPE | 5.9 | SPACE | 12.8 | FLANGER | 6.1 | AUTOFILT | 4.4 |
| LONG | 9.7 | ROOM | 17.9 | PHASER | 13.2 | COMB | 6.1 |
| MULTITAP | 29.2 | SPRING | 14.4 | TREMOLO | 1.7 | COMP | 2.5 |
| DUB | 15.0 | GATED | 19.7 | DOUBLER | 14.5 | GATE | 1.9 |
| REVERSE | 15.6 | CHORUS | 9.2 | DRIVE | 3.6 | TRANSIENT | 2.6 |
| HALL | 13.1 | DISTORT | 19.0 | CRUSH | 2.4 | HALF | 12.9 |
| AMP | 35.5 | TAPE SAT | 12.3 | VINYL | 12.2 | TUNE | 32.4 |
| HARMONY | 36.2 | RING | 6.9 | SHIFT | 17.7 | STUTTER | 4.5 |
| GRAIN | 22.8 | | | | | | |

A slot costs 0.2 % to 3.6 % of a block, a reverb about 1.3 %, against 0.5 / 2 / 8 % before. Three things the numbers show:

- **The cloud is no guide per type.** The cloud-to-Force ratio runs from 0.3 to 9 between types (DIGITAL 7.6x, LONG 9x, HALL 8x,
  ROOM 3.3x, TUNE 7x, GATE 0.3x), so the ratio of [A151] is a median for synths only. The first cloud sweep is kept
  (`fx-bench/fxbench-x86.txt`) as what a PC says.
- **TUNE and HARMONY spike.** Mean 3.2-3.6 %, p99 15.5 %: about one block in a hundred takes 15 % (the pitch analysis). The budget counts
  the mean, as the poly budget does; four of each in a set could line up, which the live check (§2) sees as a peak.
- **A slot's dearest setting is mostly not its default** for MULTITAP (1.9 to 2.9 %), GRAIN (1.5 to 2.3 %), PHASER, DISTORT and EQ.
  The cost is the worst of the four settings measured, so a knob turn never adds cost.

TREMOR (24 tracks) sums to 10.7 % with these costs, against 18.0 % in the old classes [A128].

First Force run: the bench left each engine dirty, so later reps timed no effect (LONG and SPACE read 0.1 %); fixed in `fx_bench.cpp`
(`clear_step` between runs, and a run without an engine now stops with an error). Only the second run is in the table.

## 4. Open

- The cap (30 %) and the guard (70 %) come from the Force's sets at 19-26 % and the poly budget (37 %, [56 §8](56-poly-bench.md#8-the-weighted-budget-built-2026-12-15));
  they are the numbers to move after a heavy set (TREMOR, 24 tracks) is watched on the Force with the new costs and the
  render-time log. This build is not on the Force yet (a card swap needs the owner's go).
- The bench times one slot alone on one core. Two slots of the same type share the code cache, and a set with 30 slots
  spreads over RENDER workers when they are on ([49](49-render-workers.md)); neither is in the sum, so the sum is a ceiling.
- Effect tails after MIX 0 (cost 0 once dead) and the pool's memory ([25 §4](25-effects.md#4-cpu-and-memory)) are unchanged.
