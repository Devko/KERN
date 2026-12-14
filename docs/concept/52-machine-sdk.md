# 52: The machine SDK (MR8)

Read after [14 §5-§6](14-machines.md) (the registry, the machine API) and [ADR-0012](adr/0012-machine-registry.md)
(stage A in-tree, stage B a source SDK, no binary plugins). This is stage B: one header that says what a machine
may use and what it must keep, a template machine to copy, a test harness that checks the rules for every machine in
the registry, and the list of files a new machine touches. Code paths are relative to `kern/`. Three machines were
written against it as the proof: PLUCK, SUPER and NOISE ([53](53-pluck-super-noise.md)).

## 1. What is in it

| Piece | Where | What |
|---|---|---|
| The API header | `machines/sdk/machine_api.hpp` | The eight rules (§2), the `kMachineApiVersion` (1), and the helpers machines kept rewriting: `sdk::curve` (an exponential knob), `note_hz`, `lp_coef` (one-pole), `t60_mul` (a per-sample multiplier for a 60 dB fall), `noise` (private xorshift), `blep_saw`, `flush` (denormals), `clamp01`. Header only, same results on x86 and ARM |
| The template | `machines/sdk/template_machine.{hpp,cpp}` | A working polyphonic machine (a saw, a one-pole low-pass, an ADSR) on `PolyPool` with `// SDK:` comments at every place a machine makes a choice. Not registered: it is a file to copy |
| The harness | `tests/machine_contract.hpp` | `contract::run(spec, make, drop)`: the rules as checks, run against one machine |
| The harness run on the template | `tests/test_machine_template.cpp` | The template passes, plus its pitch and cutoff curve |
| The harness run on every machine | `tests/test_machine_contract.cpp` | Every `MachineId` through `MachineBank`, so a new machine is checked without writing a test; also names, descriptor lengths and `factory_preset_count >= 8` |

## 2. The rules

1. **No allocation, file, lock, system call, exception or RTTI** on the audio thread. Memory is taken in `init()`,
   which the engine calls once, before audio starts. The harness replaces `operator new` and fails a machine that
   calls it while rendering.
2. **No division and no `std::` math in a per-sample loop.** Take a reciprocal in `prepare()`; use `enaga::dsp::exp2`,
   `sin_turns`, `tanh` and the like, which give the same numbers on x86 and ARM, so goldens do not move.
3. **`render_add` adds** into the buffer, never clears it, and writes only `[0, frames)`.
4. **An idle machine costs nothing.** `render_add` returns at once and `active()` is false as soon as the last voice
   and its tail are silent. The mixer skips an inactive track.
5. **Finite and bounded for every byte 0-127 and every note 0-127.** The harness changes 16 random parameter sets
   during a note, plays notes 0, 24, 60, 96, 127 at velocity 1 and 127, and fails on a non-finite sample or one above
   64. Clamp what a knob can push to infinity: feedback, resonance, a delay time, a phase increment.
6. **Deterministic.** The same trigs and parameters give the same samples: a private seeded noise source, no clock,
   nothing address dependent. After `init()` a replay is bit-identical (the harness checks it).
7. **Parameters are read once a block**, in `prepare()`: the 16 bytes (`TrackParams`) become the numbers the voices
   use (a `Settings::make`). A sounding note keeps what it started with unless the knob is meant to move it.
8. **A trig carries its frame.** `Trig::frame` is where in the block the note starts (the harness checks that
   nothing sounds before it), `gate_frames` how long it is held, `held` that a `release()` will come. A machine
   without sustain ignores the gate.

## 3. Writing a machine

Copy `template_machine.{hpp,cpp}` to `machines/<name>.{hpp,cpp}` and rename. Then, in this order:

| Step | File | What |
|---|---|---|
| 1 | `core/params.hpp` | Append the id to `MachineId` (before `Count`). Never reorder: ids are in files |
| 2 | `core/params.cpp`, `core/machine_tables.hpp` | A `ParamDef` table of 16: SOUND bank 0-7 (one of them `CHORD` for a polyphonic machine), FILTER bank 8-14, VOLUME 15. `NONE` for an unused knob |
| 3 | `core/machines.cpp` | A descriptor: key (frozen, 23 chars), name (10), short name (4), category, tags, flags (`kMachPoly`, `kMachChord`, `kMachOwnFilter`, `kMachStereo`), energy tier, and `VOICE(allowed, defaults)` for the hidden voice bytes (LVL is byte 11) |
| 4 | `engine/machine_bank.{hpp,cpp}` | A member in `TrackMachines`, its `init()`, a case in `instance()`; a polyphonic machine also a case in `budget_poly()` so it shares the 16-voice budget |
| 5 | `engine/engine.cpp` | A case in `wide_of()` (what WID does to it) |
| 6 | `core/presets_factory.cpp` | **At least 8 factory presets** (`tests/test_factory_samples.cpp` checks) and a case in `table_for()`. Level them with `tools/preset_probe.cpp --only "<NAME>"` to about -19 LUFS, within 1.5 dB of the median |
| 7 | `ui/app/machines.hpp` | The label and the category fallback (a `static_assert` fails until it is there) |
| 8 | `tools/preset_probe.cpp` | A phrase in `phrase_for` for the probe |
| 9 | `tests/test_machines_registry.cpp` | Append the key to `kFrozen`; the descriptor checks follow |
| 10 | `tests/test_machine_contract.cpp` | Nothing: the loop covers the new id. A machine that cannot meet a rule sets an exemption flag in that file, with the reason |

Byte map: a machine owns bytes 0-3, 8-11, 24-31 and 40-43 of the voice; 4-7 are the chain's filter, 12-23 the chain's
FX, LFO and arp, 32-39 a hole (13 §8).

Cloud build without SDL: a stub header and an empty `libSDL3.so` are enough, only `platform/audio_sdl.cpp` uses it
(`make SDL3_PREFIX=/tmp/sdlstub $PWD/build/desktop-gcc/tests/test_machine_contract`; the target path must be
absolute).

## 4. What the harness found in the machines that existed

Run on every machine the first time (`tests/test_machine_contract.cpp` carries the exemptions):

| Machine | Finding | Exemption |
|---|---|---|
| ORGAN, STRINGS | `kill_all` leaves a tail: the output is not zero and the machine not inactive straight after it | `exempt_hard_cut` |
| ORGAN | A trig's `frame` is not honoured to the sample: sound appears before the frame it was given | `exempt_frame` |
| every machine before PLUCK | After `init()` the same trigs give different samples (noise and phase state survive `init()`) | `exact_replay = false` |
| SAMPLER, LOOP, GRAIN | Long parameter names (more than 3 characters) | `strict_names = false` |

None changes a golden. They are findings, not fixes: the first two show only on a panic and on a trig late in a block; the replay one matters for the render workers' reproducibility ([49](49-render-workers.md)) and is a row to
fix machine by machine (BACKLOG SN17b).

## 5. Cost and memory

`TrackMachines` holds every machine for every track, so a machine's size is paid 64 times: it was about 39 KB a track
before PLUCK. PLUCK adds about 48 KB a track (8 voices of a 1536-float line), SUPER and NOISE a few KB. The shared
pools of MR3 (one pool of N voices for the machines that need a long buffer) are the follow-up and the reason the
registry has a `pool` field; until then a machine with a large voice should keep its voice count in mind.

The cost field of the descriptor stays 0 for the new machines: the Force is not measured (MR4, BACKLOG AU7). The
harness prints the host's microseconds a 64-frame block with 8 notes, a relative number only (PLUCK 2.5, SUPER 7.5,
NOISE 1.2 on a desktop core).

## 6. Not done

- MR4: the per-machine cost from the Force's bench and the budget check on a machine change [A72].
- Golden render per machine (the harness checks determinism, not a stored hash; a stored hash would make every
  intended change a two-file edit, so it is for the owner to ask for).
- A machine outside the tree: no binary plugins (ADR-0012). A community machine is a pull request against this
  structure.
